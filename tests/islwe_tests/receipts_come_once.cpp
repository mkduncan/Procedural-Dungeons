#include "test_harness.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/simulation/realization.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/flux_ledger.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

// Everything that is committed at this tick
std::vector<tx::FluxReceipt> receipts_at(const world::World& w, std::int64_t tick) {
    return w.flux_gate.committed_receipts_of(tick);
}

// How many of these receipts the gate takes again, each by itself, and with another amount, tick and receiver under the
// same id. It may take none, and say why with this code.
std::size_t taken_again(world::World& w, const std::vector<tx::FluxReceipt>& receipts, const std::string& code) {
    std::size_t taken = 0;
    for (const auto& r : receipts) {
        tx::FluxReceipt other = r;
        other.amount = r.amount / 2;
        if (code == "E_GATE_DUP_TX") other.tick = w.Omega.now.ticks;
        other.to_owner = StableId{7u, 7u};
        for (const tx::FluxReceipt& again : {r, other}) {
            const auto res = w.flux_gate.commit_batch({&again, 1u}, w.flux_gate.revision());
            taken += res.has_value() || res.error().code != code;
        }
    }
    return taken;
}

} // namespace

// 5.20 A receipt that comes again is refused after one step, after the gate has forgotten its id, and after loading.
// What the gate knows does not grow with the length of a game (§4.2).
void receipts_come_once() {
    const Seed128 s = seed128_from_u64(0ull, 42ull);
    world::World w = world::World::create(s, *config::resolve_rule_stack("default", s));
    simulation::run_world_genesis(w, 50u);

    constexpr int kSteps = 130; // 6.5 s of the world
    constexpr std::size_t kStepsKnown = 2u * tx::kReceiptKnownTicks / kEnvStepTicks20Hz;
    std::vector<std::vector<tx::FluxReceipt>> steps;
    std::size_t most = 0, most_known = 0, again = 0, tried = 0;
    for (int step = 0; step < kSteps; ++step) {
        const std::int64_t tick = w.Omega.now.ticks;
        simulation::step_world_tick(w, kEnvStepTicks20Hz);
        steps.push_back(receipts_at(w, tick));
        most = std::max(most, steps.back().size());
        most_known = std::max(most_known, w.flux_gate.known_receipts());
        const Blake3Hash hash = w.compute_authoritative_hash();
        const std::uint64_t revision = w.flux_gate.revision();
        for (const std::size_t ago : {std::size_t{1}, kStepsKnown / 2u, kStepsKnown + 1u, std::size_t{100}}) {
            if (ago > steps.size()) continue;
            const auto& then = steps[steps.size() - ago];
            again += taken_again(w, then, ago <= kStepsKnown / 2u ? "E_GATE_DUP_TX" : "E_GATE_OLD_TX");
            tried += then.size();
        }
        CHECK(w.flux_gate.revision() == revision && w.compute_authoritative_hash() == hash);
    }
    CHECK_MSG(tried >= 1'000u && again == 0u, "5.20 the gate took " + std::to_string(again) + " of " +
                                                  std::to_string(tried) + " receipts a second time");
    CHECK_MSG(most > 0u && most_known <= most * kStepsKnown, "5.20 the gate knows " + std::to_string(most_known) +
                                                                 " receipts, and a step makes " + std::to_string(most) +
                                                                 " at most");

    // After a step with many more than usual, the gate goes back to the room that it needs.
    tx::ConservationGate gate;
    std::uint64_t ordinal = 0;
    const auto commit = [&](std::int64_t tick, std::size_t n) {
        std::vector<tx::FluxReceipt> batch(n);
        for (auto& r : batch) {
            r.transaction_id = {7u, ++ordinal};
            r.interface_id = {7u, 1u};
            r.to_owner = {7u, 2u};
            r.tick = tick;
            r.amount = 1;
        }
        return gate.commit_batch(batch, gate.revision()).has_value();
    };
    bool committed = commit(0, 50'000u);
    const std::size_t room_then = gate.room_for_ids();
    for (std::int64_t step = 1; step <= 60; ++step)
        committed = commit(step * kEnvStepTicks20Hz, 500u) && committed;
    CHECK_MSG(committed && room_then >= 50'000u && gate.room_for_ids() <= 40'000u,
              "5.20 after 50,000 receipts in one step the gate has room for " + std::to_string(room_then) +
                  " ids, and after three seconds with 10,000 each for " + std::to_string(gate.room_for_ids()));

    // A creature that is taken out of its herd between the last step and the save
    const auto promote = [](world::World& in, ChunkCoord3D room) {
        const simulation::RealizationMove m{room, 0u, {5, 0}, {4, 1}, 0};
        return simulation::book_realization(in, {&m, 1u});
    };
    const auto path = std::filesystem::temp_directory_path() / "islwe_receipts_come_once.islwe";
    std::error_code ec;
    const auto saved_and_loaded = [&](const world::World& in) {
        std::filesystem::remove(path, ec);
        auto save = persistence::SaveContainer::create_new(path, in.Omega.world_id, s);
        CHECK(save.has_value() && save->save_world_snapshot(in, false, nullptr).has_value());
        auto file = persistence::SaveContainer::open_existing(path);
        CHECK(file.has_value());
        auto loaded = file->load_world_snapshot();
        CHECK(loaded.has_value());
        return std::move(*loaded);
    };
    const std::size_t kept = w.flux_gate.committed_receipts().size();
    CHECK_MSG(kept >= steps.back().size() && kept <= 3u * most, "5.20 the gate keeps " + std::to_string(kept) +
                                                                    " receipts whole, and a step makes " +
                                                                    std::to_string(most) + " at most");

    CHECK(promote(w, {3, 0, 3}));
    for (int load = 0; load < 2; ++load) {
        world::World loaded = saved_and_loaded(w);
        CHECK(loaded.compute_authoritative_hash() == w.compute_authoritative_hash());
        const auto between = receipts_at(w, w.Omega.now.ticks);
        CHECK(!between.empty());
        again = taken_again(loaded, between, "E_GATE_DUP_TX");
        for (const auto& then : steps)
            again += taken_again(loaded, then, "E_GATE_OLD_TX");
        CHECK_MSG(again == 0u, "5.20 after loading the gate took " + std::to_string(again) + " receipts a second time");
        // No save holds the books of the levels: the loaded world books the same creature again, in a new receipt.
        CHECK_MSG(promote(loaded, {3, 0, 3}), "5.20 no booking after load " + std::to_string(load + 1));
        w = std::move(loaded);
    }

    // To look at a place is no event in the world, in one that was saved before its first step neither.
    world::World fresh = world::World::create(s, *config::resolve_rule_stack("default", s));
    simulation::run_world_genesis(fresh, 50u);
    CHECK(fresh.Omega.now.ticks == 0 && promote(fresh, {3, 0, 3}));
    world::World loaded = saved_and_loaded(fresh);
    for (world::World* in : {&fresh, &loaded}) {
        const ChunkCoord3D room = in->Hcal.chambers.front().chunk;
        in->Hcal.gas_grids.erase(room);
        (void)simulation::enable_spatial_gas_grid(*in, room, 0u);
    }
    CHECK_MSG(fresh.compute_authoritative_hash() == loaded.compute_authoritative_hash(),
              "5.20 the loaded world goes on with receipt " + std::to_string(loaded.next_flux_tx_ordinal) +
                  ", the other with " + std::to_string(fresh.next_flux_tx_ordinal));
    std::filesystem::remove(path, ec);
}

} // namespace islwe::tests
