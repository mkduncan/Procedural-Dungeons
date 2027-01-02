#include "islwe/simulation/realization.hpp"

#include "islwe/core/crypto.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/world/flux_ledger.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string_view>
#include <utility>

namespace islwe::simulation {

using world::RealizationTier;

namespace {

StableId account(const world::World& w, std::string_view tag, ChunkCoord3D room) {
    std::array<std::uint8_t, 24> scope{};
    encode_u64_le(scope.data() + 0, static_cast<std::uint64_t>(room.x));
    encode_u64_le(scope.data() + 8, static_cast<std::uint64_t>(room.y));
    encode_u64_le(scope.data() + 16, static_cast<std::uint64_t>(room.z));
    return derive_stable_id(w.Omega.world_key, tag, scope, 0u);
}
StableId herd_account(const world::World& w, ChunkCoord3D room) {
    return account(w, "ISLWE/REALIZE/HERD", room);
}
StableId one_by_one_account(const world::World& w, ChunkCoord3D room) {
    return account(w, "ISLWE/REALIZE/ONE-BY-ONE", room);
}

} // namespace

std::vector<RealizationTier> assign_realization_levels(std::span<const RealizationCandidate> candidates,
                                                       const RealizationBudgets& budgets) {
    std::vector<RealizationTier> levels(candidates.size(), RealizationTier::R0);
    std::vector<bool> has_one(candidates.size());

    struct Level {
        RealizationTier tier;
        std::int64_t from_q16;
        std::uint32_t budget;
    };
    const std::array<Level, 3> kLevels{{{RealizationTier::R4, kR4FromQ16, budgets.r4},
                                        {RealizationTier::R3, kR3FromQ16, budgets.r3},
                                        {RealizationTier::R2, kR2FromQ16, budgets.r2}}};
    std::vector<std::pair<std::int64_t, std::size_t>> asking; // Priority with its bonus, and place in the list
    for (const Level& level : kLevels) {
        asking.clear();
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            const RealizationCandidate& c = candidates[i];
            if (has_one[i] || (level.tier == RealizationTier::R4 && !c.may_be_active && c.now != RealizationTier::R4))
                continue;
            const std::int64_t priority = c.priority_q16 + (c.now >= level.tier ? kLevelBonusQ16 : 0);
            if (c.forced || priority >= level.from_q16) asking.emplace_back(priority, i);
        }
        if (asking.size() > level.budget) {
            const auto before = [&](const auto& a, const auto& b) {
                const RealizationCandidate &x = candidates[a.second], &y = candidates[b.second];
                if (x.forced != y.forced) return x.forced;
                if (a.first != b.first) return a.first > b.first;
                if (x.id != y.id) return x.id < y.id;
                return a.second < b.second;
            };
            std::ranges::nth_element(asking, asking.begin() + level.budget, before);
            asking.resize(level.budget);
        }
        for (const auto& [priority, i] : asking) {
            levels[i] = level.tier;
            has_one[i] = true;
        }
    }
    for (std::size_t i = 0; i < candidates.size(); ++i)
        if (!has_one[i] && candidates[i].priority_q16 >= kR1FromQ16) levels[i] = RealizationTier::R1;
    return levels;
}

bool book_realization(world::World& w, std::span<const RealizationMove> moves) {
    constexpr auto kMass = tx::ConservedQuantity::BiomassMg;
    const auto receipts = w.new_book();
    for (const RealizationMove& m : moves) {
        const std::int64_t adult_mg = species_catalog()[m.species].adult_mass_mg;
        const StableId herd = herd_account(w, m.room), one_by_one = one_by_one_account(w, m.room);
        // A save does not hold the books. After loading they begin with what is there.
        for (const auto& [owner, animals] : {std::pair{herd, m.before.in_herd}, {one_by_one, m.before.one_by_one}})
            if (!w.flux_gate.has_balance(owner, kMass, m.species) &&
                !w.flux_gate.set_balance(owner, kMass, m.species, animals * adult_mg))
                return false;
        // Fewer than none go the other way.
        const auto book = [&](StableId from, StableId to, std::int64_t animals) {
            if (animals == 0) return;
            if (animals < 0) std::swap(from, to);
            // No number from next_flux_tx_ordinal: that is part of the hash of the world, and it is no event in the
            // world that somebody looks at a place.
            std::array<std::uint8_t, 32> scope{};
            encode_stable_id_le(scope.data(), herd);
            encode_u64_le(scope.data() + 16, w.flux_gate.revision());
            // A loaded world counts its revisions anew, and can come to one that has booked this herd before the save.
            StableId id;
            std::uint64_t index = receipts->whole.size();
            do {
                encode_u64_le(scope.data() + 24, index);
                id = derive_stable_id(w.Omega.world_key, "ISLWE/REALIZE/PROMOTE", scope,
                                      static_cast<std::uint64_t>(w.Omega.now.ticks));
                index += std::uint64_t{1} << 32u;
            } while (w.flux_gate.knows(id));
            receipts->add({id, herd, from, to, w.Omega.now.ticks, kMass, m.species, std::llabs(animals) * adult_mg});
        };
        const std::int64_t came =
            m.after.in_herd + m.after.one_by_one + m.died - m.before.in_herd - m.before.one_by_one;
        const std::int64_t left_herd = m.after.one_by_one + m.died - m.before.one_by_one;
        if (came > 0) book(StableId{}, herd, came);
        book(herd, one_by_one, left_herd);
        if (came < 0) book(StableId{}, herd, came);
        book(one_by_one, StableId{}, m.died);
    }
    if (receipts->empty()) return true;
    if (!w.flux_gate.commit_book(receipts)) return false; // Not the last book of the world, which a save holds
    ++w.level_bookings;
    return true;
}

std::optional<AnimalCount> booked_animals(const world::World& w, ChunkCoord3D room, std::uint8_t species) {
    constexpr auto kMass = tx::ConservedQuantity::BiomassMg;
    const StableId herd = herd_account(w, room), one_by_one = one_by_one_account(w, room);
    if (!w.flux_gate.has_balance(herd, kMass, species)) return std::nullopt;
    const std::int64_t adult_mg = species_catalog()[species].adult_mass_mg;
    return AnimalCount{w.flux_gate.balance(herd, kMass, species) / adult_mg,
                       w.flux_gate.balance(one_by_one, kMass, species) / adult_mg};
}

} // namespace islwe::simulation
