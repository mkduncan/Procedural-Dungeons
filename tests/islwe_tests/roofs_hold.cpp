#include "test_harness.hpp"

#include "infinite_world.hpp"
#include "play_core.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace islwe::tests {

namespace {

using runtime::ChunkArchetype;
using runtime::ChunkPlan;
using runtime::InfiniteWorldStreamer;
using runtime::RoofCare;

Vec3Mm in_world(ChunkCoord3D c, Vec3Mm local) {
    return {c.x * kChunkExtentMm + local.x, c.y * kChunkExtentMm + local.y, c.z * kChunkExtentMm + local.z};
}

Vec3Mm in_world(ChunkCoord3D c, float x, float y, float z) {
    const auto mm = [](float m) { return std::llround(static_cast<double>(m) * 1000.0); };
    return in_world(c, Vec3Mm{mm(x), mm(y), mm(z)});
}

std::string name_of(ChunkCoord3D c) {
    return "(" + std::to_string(c.x) + "," + std::to_string(c.y) + "," + std::to_string(c.z) + ")";
}

// A world with its rooms, as the game has them
struct Rooms {
    world::World w;
    std::unique_ptr<InfiniteWorldStreamer> st;

    Rooms(std::uint64_t s, config::WorldGenerator generator) {
        const Seed128 seed = seed128_from_u64(0x1517E2026ull, s); // As `--seed s` in the game
        w = world::World::create(seed, *config::resolve_rule_stack("default", seed, generator));
        simulation::run_world_genesis(w, 50u);
        st = std::make_unique<InfiniteWorldStreamer>(w, 1u, 0u, 1'024u);
        st->set_attached_world(&w);
    }

    [[nodiscard]] bool rock(Vec3Mm p) const { return st->eval_world_sdf_global_mm(p) < 0.0f; }

    // A heap hangs when there is a gap below each part of it.
    [[nodiscard]] bool hangs(Vec3Mm middle, std::int64_t radius_mm) const {
        int columns = 0, over_air = 0;
        for (int i = 0; i < 25; ++i) {
            Vec3Mm p{middle.x + (i % 5 - 2) * radius_mm * 2 / 5, middle.y, middle.z + (i / 5 - 2) * radius_mm * 2 / 5};
            if (!rock(p)) continue;
            ++columns;
            while (p.y > middle.y - 4'000LL && rock(p))
                p.y -= 100LL;
            bool air = true;
            for (const std::int64_t below : {0LL, 100LL, 200LL, 300LL})
                air = air && !rock({p.x, p.y - below, p.z});
            over_air += air ? 1 : 0;
        }
        return columns > 0 && over_air == columns;
    }

    // What lies in the rooms, and how much of it hangs in the air
    std::array<std::size_t, 2> heaps(std::string& wrong) const {
        std::array<std::size_t, 2> n{};
        for (const auto& [c, edits] : w.Dcal.sdf_edits) {
            for (const auto& e : edits) {
                const bool heap = e.kind == geometry::SdfEditKind::DepositTalus;
                if (!heap && e.kind != geometry::SdfEditKind::PlaceMasonry) continue;
                ++n[0];
                if (!hangs(in_world(c, e.local_center_mm), heap ? e.radius_mm : e.half_extents_mm.x)) continue;
                ++n[1];
                if (wrong.size() < 4'000u)
                    wrong += "\n  " + name_of(c) + " hangs in the air at y " + std::to_string(e.local_center_mm.y);
            }
        }
        return n;
    }

    // Of roofs and of walls. What people found in a passage is written down under the same head, but with no roof.
    [[nodiscard]] std::size_t falls(std::string& wrong) const {
        std::size_t n = 0;
        for (const auto& e : w.Theta.events) {
            if (e.type != world::WorldEventType::RoofCollapse || e.timestamp.ticks < 0 ||
                std::ranges::none_of(w.Rho.spans, [&](const auto& span) { return span.id == e.actor_id; }))
                continue;
            ++n;
            if (wrong.size() < 4'000u) wrong += "\n  " + name_of(e.location_chunk) + " " + e.summary;
        }
        return n;
    }
};

struct Counts {
    std::size_t rooms{0}, fell{0}, heaps{0}, hanging{0};
    std::size_t weak{0}, pillars{0}, old_falls{0}, bare{0}, blocks{0};
    std::size_t bare_mines{0};
    std::size_t not_whole{0}; // Pillars with a gap, heaps without an open dome, and blocks that hang
    std::string wrong;
};

// What holds the roof of a weak room, by the rock of this room and of all around it
void look_at_care(const Rooms& r, const ChunkPlan& plan, std::uint64_t s, Counts& n) {
    const ChunkCoord3D c = plan.coord;
    const float x = plan.roof_care_lx, z = plan.roof_care_lz, fl = plan.floor_ly, roof = plan.roof_care_roof_ly;
    const auto say = [&](const char* what) {
        ++n.not_whole;
        if (n.wrong.size() < 4'000u) n.wrong += "\n  seed " + std::to_string(s) + " " + name_of(c) + " " + what;
    };
    if (plan.roof_care == RoofCare::None) {
        ++n.bare;
        n.bare_mines += plan.archetype == ChunkArchetype::DelverMine ? 1u : 0u;
        return;
    }
    // Without dripstones, pillars and heaps: a pillar is not what it stands on.
    const auto bare_rock = [&](float y) {
        return r.st->eval_world_sdf_global_mm(in_world(c, x, y, z), nullptr, false) < 0.0f;
    };
    const auto first_rock = [&](float from, float to) {
        const float step = to > from ? 0.1f : -0.1f;
        while ((to - from) * step > 0.0f && !bare_rock(from))
            from += step;
        return from;
    };
    const auto gap = [&](float from, float to) {
        while (from < to && r.rock(in_world(c, x, from, z)))
            from += 0.1f;
        return from < to;
    };
    const bool pillar = plan.roof_care == RoofCare::Pillar;
    const float between = pillar ? roof - 0.5f : fl + 2.2f;
    const float foot = first_rock(between, fl - 6.0f), head = first_rock(between, pillar ? roof + 2.0f : 32.0f);
    if (!bare_rock(foot))
        say(pillar ? "has a pillar above no floor" : "has a heap above no floor");
    else if (!bare_rock(head))
        say(pillar ? "has a pillar below no roof" : "has a dome that is open to the top");
    else if (gap(foot, pillar ? head : fl + 1.2f))
        say(pillar ? "has a pillar with a gap" : "has no heap under its dome");
    else if (!pillar && head < roof + 1.0f)
        say("has no dome above its heap");
    if (pillar) {
        ++n.pillars;
        return;
    }
    ++n.old_falls;
    for (const auto& thing : plan.laid_things) {
        const float bx = thing.lx, bz = thing.lz;
        if (std::hypot(bx - x, bz - z) > plan.roof_care_r + 1.0f) continue;
        ++n.blocks;
        if (!r.rock(in_world(c, bx, thing.ly, bz)) && !r.rock(in_world(c, bx, thing.ly - 0.10f, bz)) &&
            !r.rock(in_world(c, bx, thing.ly - 0.20f, bz)))
            say("has a block that lies on nothing");
    }
}

Counts rooms_join(std::uint64_t s, config::WorldGenerator generator, std::int64_t reach) {
    Counts n;
    Rooms r(s, generator);
    std::vector<ChunkCoord3D> rooms;
    for (std::int64_t y = -1; y <= 1; ++y)
        for (std::int64_t z = -reach; z <= reach; ++z)
            for (std::int64_t x = -reach; x <= reach; ++x)
                rooms.push_back({x, y, z});
    for (const ChunkCoord3D& c : rooms)
        r.st->sync_chunk_to_world(r.w, c);
    r.st->sync_world_edits_from_dcal(r.w, false);
    simulation::step_world_tick(r.w, kEnvStepTicks20Hz);
    r.st->sync_world_edits_from_dcal(r.w, false);
    n.rooms = rooms.size();
    std::string fell;
    n.fell = r.falls(fell);
    if (generator >= config::WorldGenerator::V370 && !fell.empty()) n.wrong = "\n  seed " + std::to_string(s) + fell;
    const auto heaps = r.heaps(n.wrong);
    n.heaps = heaps[0], n.hanging = heaps[1];
    if (generator < config::WorldGenerator::V370) return n;
    for (const ChunkCoord3D& c : rooms) {
        const auto plan = r.st->ensure_plan(c.x, c.y, c.z);
        if (plan->archetype == ChunkArchetype::AncientDungeon ||
            plan->archetype == ChunkArchetype::SubterraneanSettlement)
            continue;
        const bool weak = std::ranges::any_of(r.w.Rho.spans, [&](world::StructuralSpan span) {
            span.column_support_mm = 0; // Of dripstones, or because it was weak
            return span.chunk == c && simulation::structure::support_needed_mm(span) > 0;
        });
        if (!weak) continue;
        ++n.weak;
        look_at_care(r, *plan, s, n);
    }
    return n;
}

// From rim to rim of a great cavern in one of the eight regions that meet at the start
std::vector<ChunkCoord3D> all_over_a_great_cavern(InfiniteWorldStreamer& st) {
    std::vector<ChunkCoord3D> rooms;
    for (std::int64_t i = 0; i < 8 && rooms.empty(); ++i) {
        const generation::speleogenesis::RegionCoord region{i % 2 - 1, i / 2 % 2 - 1, i / 4 - 1};
        const auto net = st.ensure_region_network(region, st.profile_of_region(region));
        if (!net || net->mega_caverns.empty()) continue;
        const auto& cavern = net->mega_caverns.front();
        const auto& at = cavern.center;
        const auto room = [](std::int64_t macro, std::int64_t cell, std::int64_t local_mm, std::int64_t out_mm) {
            return floor_div(macro * kMacroExtentMm + cell * kCellExtentMm + local_mm + out_mm, kChunkExtentMm);
        };
        for (std::int64_t y = -1; y <= 1; ++y)
            for (std::int64_t z = -4; z <= 4; ++z)
                for (std::int64_t x = -4; x <= 4; ++x)
                    rooms.push_back(
                        {room(at.macro.x, at.cell.x, at.local_mm.x, x * (cavern.span_x_mm / 2 + 16'000) / 4),
                         room(at.macro.y, at.cell.y, at.local_mm.y, y * (cavern.vault_height_mm / 2 - 10'000)),
                         room(at.macro.z, at.cell.z, at.local_mm.z, z * (cavern.span_z_mm / 2 + 16'000) / 4)});
    }
    return rooms;
}

// What the plans of these rooms give a weak roof, or of a great cavern when there are none. No room joins the world.
Counts weak_rooms(std::uint64_t s, std::vector<ChunkCoord3D> rooms) {
    Counts n;
    const Rooms r(s, config::WorldGenerator::V370);
    if (rooms.empty()) rooms = all_over_a_great_cavern(*r.st);
    n.rooms = rooms.size();
    for (const ChunkCoord3D& c : rooms) {
        const auto plan = r.st->ensure_plan(c.x, c.y, c.z);
        const bool mine = plan->archetype == ChunkArchetype::DelverMine;
        if (plan->archetype == ChunkArchetype::AncientDungeon ||
            plan->archetype == ChunkArchetype::SubterraneanSettlement ||
            simulation::structure::support_needed_mm(simulation::structure::span_of_room(
                plan->geo, runtime::room_span_mm(*plan), simulation::structure::timber_of_room_mm(mine), 80)) == 0)
            continue;
        ++n.weak;
        look_at_care(r, *plan, s, n);
    }
    return n;
}

constexpr float kStepS = 0.05f;

struct Fall {
    bool came_down{false}; // The roof has a hole where rock was,
    Vec3Mm hole{};
    bool flew{false}; // pieces fell,
    bool heard{false};
    bool lies{false}; // and lie as a heap.
    std::size_t hanging{0};
    int hits{0};
    float lost_hp{0.0f};
    bool bitten{false}; // In the step of the hit, so nobody knows what the rock took
    bool thrown{false}; // By a creature, before the rock was down
    float away_m{0.0f}; // How far from the player
    bool same_in_replay{false};
    std::string why;
};

// Somebody digs in a room until its roof comes down. The player stands in the room, or at `under`.
Fall undermine(std::uint64_t s, ChunkCoord3D c, std::optional<Vec3Mm> under) {
    Fall f;
    Rooms r(s, config::WorldGenerator::V370);
    simulation::ReplaySession log;
    r.st->set_world_command_sink([&log](const auto& command) { log.commands.push_back(command); });
    game::PlayCore p;
    r.st->sync_chunk_to_world(r.w, c);
    r.st->sync_world_edits_from_dcal(r.w, false);
    r.st->teleport_to_chunk(c.x, c.y, c.z, p.lx, p.ly, p.lz, true, true);
    if (under) {
        p.lx = static_cast<float>(under->x - c.x * kChunkExtentMm) * 0.001f;
        p.lz = static_cast<float>(under->z - c.z * kChunkExtentMm) * 0.001f;
        Vec3Mm feet{under->x, r.st->authoritative_character_body().pos.y_mm + 1'000LL, under->z};
        for (int i = 0; i < 400 && !r.rock(feet); ++i)
            feet.y -= 10LL;
        p.ly = static_cast<float>(feet.y - c.y * kChunkExtentMm) * 0.001f + 1.72f;
        r.st->sync_authoritative_body_from_local(p.lx, p.ly, p.lz, p.fps_ctrl);
    }
    const std::uint64_t first_edit = r.w.Dcal.sdf_edits[c].size();
    for (std::uint64_t n = 0; n < 400u; ++n) {
        if (n >= 20u && n < 60u && n % 4u == 0u && !f.came_down) {
            simulation::RecordedCommand dig{};
            dig.at_tick = r.w.Omega.now;
            dig.command_type = "excavate";
            dig.chunk = c;
            dig.arg0 = 3'000LL, dig.arg1 = 3'000LL, dig.arg2 = 3'000LL, dig.arg3 = 1'500LL; // In the rock below
            simulation::apply_recorded_command(r.w, dig);
            log.commands.push_back(dig);
        }
        for (int i = 0; i < 3; ++i)
            game::step_play_fixed_movement({}, r.w, *r.st, p, kStepS / 3.0f);
        const float hp = p.fps_ctrl.health_hp;
        const auto done = game::step_play_creatures(r.w, *r.st, p, false, n, kStepS);
        f.heard = f.heard || done.events.roof_fell;
        f.thrown = f.thrown || (done.events.player_attacked && f.hits == 0 && !done.events.hit_by_rock);
        if (done.events.hit_by_rock) {
            ++f.hits, f.lost_hp += hp - p.fps_ctrl.health_hp;
            f.bitten = f.bitten || done.events.player_attacked;
        }
        game::step_play_rooms(r.w, *r.st, p, false, true, true, n);
        f.flew = f.flew || r.st->active_fracture_shard_count() > 0u;
        const auto& edits = r.w.Dcal.sdf_edits[c];
        for (std::size_t i = first_edit; i < edits.size() && !f.came_down; ++i)
            if (edits[i].kind == geometry::SdfEditKind::CarveSphere && edits[i].local_center_mm.y > 6'000LL) {
                f.came_down = true;
                f.hole = in_world(c, edits[i].local_center_mm);
                const auto& at = r.st->authoritative_character_body().pos;
                f.away_m = static_cast<float>(
                    std::hypot(static_cast<double>(at.x_mm - f.hole.x), static_cast<double>(at.z_mm - f.hole.z)) *
                    0.001);
            }
        simulation::step_world_tick(r.w, kEnvStepTicks20Hz);
    }
    r.st->sync_world_edits_from_dcal(r.w, false);
    const auto& edits = r.w.Dcal.sdf_edits[c];
    for (std::size_t i = first_edit; i < edits.size(); ++i)
        f.lies = f.lies || edits[i].kind == geometry::SdfEditKind::DepositTalus;
    f.lies = f.lies && r.st->active_fracture_shard_count() == 0u;
    f.came_down = f.came_down && !r.rock(f.hole);
    f.hanging = r.heaps(f.why)[1];

    log.master_seed = r.w.Omega.master_seed;
    log.history_years = 50u;
    log.identity_hash = r.w.Omega.rules.identity_hash;
    log.gameplay_hash = r.w.Omega.rules.gameplay_hash;
    log.end_tick = r.w.Omega.now;
    log.expected_final_hash = r.w.compute_authoritative_hash(world::World::HashScope::WithoutPopulation);
    const auto again = simulation::run_verified_replay(log);
    f.same_in_replay = again.ok;
    if (!again.ok) f.why += " " + again.error;
    return f;
}

// What takes the timber of a room: acid water for three minutes, where the iron is rusted through already, as it is
// seven minutes after somebody came near, or a flare that burns out in each room
struct Timber {
    std::size_t roofs{0}, weaker{0}, fallen{0}; // Of rooms in natural rock
    std::size_t built{0}, built_weaker{0};      // And of mines and settlements, which have frames
    std::int32_t with_posts_mm{0}, left_mm{0};  // In a room in which somebody put up two posts
};

Timber timber_after(std::uint64_t s, config::WorldGenerator generator, bool flares) {
    Timber n;
    Rooms r(s, generator);
    for (std::int64_t i = 0; i < 27; ++i)
        r.st->sync_chunk_to_world(r.w, {i % 3 - 1, i / 9 - 1, i / 3 % 3 - 1});
    r.st->sync_world_edits_from_dcal(r.w, false);
    simulation::step_world_tick(r.w, kEnvStepTicks20Hz);
    constexpr ChunkCoord3D kPropped{0, 0, 0};
    const auto propped = [&]() -> const world::StructuralSpan& {
        return *std::ranges::find(r.w.Rho.spans, kPropped, &world::StructuralSpan::chunk);
    };
    for (int i = 0; i < 2; ++i) {
        simulation::RecordedCommand post{};
        post.at_tick = r.w.Omega.now;
        post.command_type = "place_shoring";
        post.chunk = kPropped;
        post.arg0 = 15'000LL + i * 1'000LL, post.arg1 = 9'000LL, post.arg2 = 15'000LL, post.arg3 = 1'200LL;
        simulation::apply_recorded_command(r.w, post);
    }
    n.with_posts_mm = propped().shoring_support_mm;
    const auto before = r.w.Rho.spans;
    if (flares) {
        r.w.Rho.fires.clear();
        for (std::size_t i = 0; i < r.w.Hcal.chambers.size(); ++i) {
            world::ActiveFire flare{}; // As `throw_flare_or_stone` books one
            flare.id = StableId{0xF1A2Eull, i + 1u};
            flare.chamber_index = static_cast<std::uint32_t>(i);
            flare.fuel_g = 560;
            flare.temperature_mK = 1'650'000;
            flare.active = true;
            r.w.Rho.fires.push_back(flare);
        }
        for (int step = 0; step < 600; ++step)
            (void)simulation::step_fire_and_deflagration(r.w, kEnvStepTicks20Hz);
    } else {
        for (auto& ch : r.w.Hcal.chambers)
            ch.water_mL = std::max<std::int64_t>(ch.water_mL, 1'000'000LL), ch.pH_q8 = 900;
        for (auto& span : r.w.Rho.spans)
            span.iron_corrosion_u16 = 49'152;
        for (int second = 0; second < 180; ++second)
            simulation::step_acid_mine_drainage(r.w, static_cast<std::int32_t>(kWorldTicksPerSecond));
    }
    for (std::size_t i = 0; i < before.size(); ++i) {
        const auto& span = r.w.Rho.spans[i];
        if (before[i].collapsed || before[i].chunk == kPropped) continue;
        const bool weaker = span.shoring_support_mm < before[i].shoring_support_mm;
        if (before[i].shoring_support_mm > simulation::structure::timber_of_room_mm(false)) {
            ++n.built;
            n.built_weaker += weaker ? 1u : 0u;
            if (flares) continue;
        }
        ++n.roofs;
        n.weaker += weaker ? 1u : 0u;
        n.fallen += simulation::structure::compute_hoek_brown_sf_q16(span) < 65'536LL ? 1u : 0u;
    }
    n.left_mm = propped().shoring_support_mm;
    return n;
}

} // namespace

// 4.72 No roof falls and no wall bursts because a room joins the world: a weak roof rests on a pillar, or a part of it
// fell long ago and left an open dome above its heap. Nothing hangs in the air. A roof that somebody undermines comes
// down in pieces, is heard, hits whoever stands below, and lies still on the floor (§6.3, §9.3). What always held a
// room does not rust away while somebody is near; posts that somebody put up do, and the frames of mines and
// settlements burn (§9.2).
void roofs_hold(std::uint64_t first_seed, std::uint64_t last_seed, bool whole) {
    Counts now, before, great;
    const auto add = [](Counts& sum, const Counts& n) {
        sum.rooms += n.rooms, sum.fell += n.fell, sum.heaps += n.heaps, sum.hanging += n.hanging;
        sum.weak += n.weak, sum.pillars += n.pillars, sum.old_falls += n.old_falls, sum.bare += n.bare;
        sum.blocks += n.blocks, sum.bare_mines += n.bare_mines, sum.not_whole += n.not_whole;
        if (sum.wrong.size() < 8'000u) sum.wrong += n.wrong;
    };
    for (std::uint64_t s = first_seed; s <= last_seed; ++s) {
        add(now, rooms_join(s, config::WorldGenerator::V370, whole ? 4 : 2));
        // So that it shows when this test counts nothing
        if (s < first_seed + 3u) add(before, rooms_join(s, config::WorldGenerator::V300, whole ? 4 : 2));
        if (whole && s < first_seed + 3u) add(great, weak_rooms(s, {}));
    }
    // Mines in a great cavern that got a pillar each while only their own rock was asked, and a cave below it whose
    // dome opened into it
    add(great, weak_rooms(2u, {{-47, 61, -110},
                               {-15, 63, -99},
                               {-21, 63, -116},
                               {-27, 61, -99},
                               {-34, 63, -93},
                               {-34, 63, -99},
                               {-40, 63, -105},
                               {-40, 63, -93},
                               {-40, 63, -88}}));
    const auto text = [](const Counts& n) {
        return std::to_string(n.rooms) + " rooms joined, " + std::to_string(n.fell) + " roofs or walls fell, " +
               std::to_string(n.hanging) + " of " + std::to_string(n.heaps) + " heaps hang in the air";
    };
    const std::string seeds = "4.72 seeds " + std::to_string(first_seed) + " to " + std::to_string(last_seed) + ": ";
    const auto care_of = [](const Counts& n) {
        return std::to_string(n.weak) + " weak roofs: " + std::to_string(n.pillars) + " on pillars, " +
               std::to_string(n.old_falls) + " above old falls with " + std::to_string(n.blocks) + " blocks, " +
               std::to_string(n.bare) + " without room for either; " + std::to_string(n.not_whole) + " not whole";
    };
    const std::string care = care_of(now);
    const std::string vault = "4.72 in great caverns: " + std::to_string(great.rooms) + " rooms, " + care_of(great) +
                              "; " + std::to_string(great.bare_mines) + " mines are left as they are" + great.wrong;
    std::cout << "[INFO] " << seeds << text(now) << "; " << care << now.wrong
              << "\n[INFO] 4.72 in worlds of 3.6.0: " << text(before) << "\n[INFO] " << vault << "\n";
    CHECK_MSG(now.fell == 0u && now.hanging == 0u, seeds + text(now) + now.wrong);
    CHECK_MSG(before.fell > 0u && before.hanging > 0u, "4.72 in worlds of 3.6.0: " + text(before));
    CHECK_MSG(now.pillars > 0u && now.old_falls > 0u && now.not_whole == 0u && now.bare * 50u <= now.weak,
              seeds + care + now.wrong);
    // A great cavern has its own arch, and a mine that it cuts through has no floor or no roof for a pillar.
    CHECK_MSG(great.not_whole == 0u && great.bare_mines > 0u, vault);

    std::size_t falls = 0u, hits = 0u;
    for (std::uint64_t s = first_seed; s <= std::min(last_seed, first_seed + (whole ? 7u : 1u)); ++s) {
        // A natural room or a mine, with a roof that is neither a great cavern's nor full of shafts
        std::vector<ChunkCoord3D> rooms;
        {
            const Rooms r(s, config::WorldGenerator::V370);
            for (std::int64_t i = 0; i < 25; ++i) {
                const ChunkCoord3D c{i % 5 - 2, -1, i / 5 - 2};
                const auto plan = r.st->ensure_plan(c.x, c.y, c.z);
                if (plan->archetype != ChunkArchetype::AncientDungeon &&
                    plan->archetype != ChunkArchetype::SubterraneanSettlement && !plan->portal_up && !plan->portal_down)
                    rooms.push_back(c);
            }
        }
        if (rooms.empty()) continue;
        const ChunkCoord3D room = rooms.front();
        const std::string who = "4.72 seed " + std::to_string(s) + " room " + name_of(room) + ": ";
        const Fall f = undermine(s, room, std::nullopt);
        CHECK_MSG(f.came_down && f.flew && f.heard && f.lies && f.hanging == 0u && f.same_in_replay &&
                      (f.hits == 0 || f.away_m < 2.5f),
                  who + "came down " + std::to_string(f.came_down) + " flew " + std::to_string(f.flew) + " heard " +
                      std::to_string(f.heard) + " lies " + std::to_string(f.lies) + " hanging " +
                      std::to_string(f.hanging) + " as in its replay " + std::to_string(f.same_in_replay) + ", " +
                      std::to_string(f.hits) + " hits " + std::to_string(f.away_m) + " m away" + f.why);
        if (!f.came_down) continue;
        ++falls;
        const Fall below = undermine(s, room, f.hole);
        const bool struck = below.hits == 1 && below.lost_hp >= 8.0f && (below.lost_hp <= 24.0f || below.bitten);
        CHECK_MSG(below.came_down && (struck || (below.hits == 0 && below.thrown)) && below.same_in_replay,
                  who + "below it " + std::to_string(below.hits) + " hits for " + std::to_string(below.lost_hp) +
                      " points, " + std::to_string(below.away_m) + " m away" + below.why);
        hits += static_cast<std::size_t>(below.hits);
    }
    std::cout << "[INFO] 4.72 " << falls << " undermined roofs came down, " << hits << " hit who stood below\n";
    CHECK_MSG(falls > 0u && hits * 2u >= falls, "4.72 undermined roofs came down");

    for (const bool flares : {false, true}) {
        const Timber stays = timber_after(first_seed, config::WorldGenerator::V370, flares);
        const Timber gone = timber_after(first_seed, config::WorldGenerator::V300, flares);
        const auto say = [](const Timber& n) {
            return std::to_string(n.weaker) + " of " + std::to_string(n.roofs) + " rooms and " +
                   std::to_string(n.built_weaker) + " of " + std::to_string(n.built) +
                   " with frames have less timber, " + std::to_string(n.fallen) +
                   " roofs do not stand, and a room with two posts has " + std::to_string(n.left_mm) + " of " +
                   std::to_string(n.with_posts_mm) + " mm left";
        };
        const std::string what = std::string("4.72 after ") +
                                 (flares ? "a flare in each room " : "three minutes of rust ") + say(stays) +
                                 "; in worlds of 3.6.0 " + say(gone);
        std::cout << "[INFO] " << what << "\n";
        CHECK_MSG(stays.roofs >= 15u && stays.weaker == 0u && stays.fallen == 0u && stays.built > 0u &&
                      stays.built_weaker == (flares ? stays.built : 0u) && gone.weaker * 10u >= gone.roofs * 9u,
                  what);
        CHECK_MSG(stays.left_mm < stays.with_posts_mm && stays.left_mm >= 1'200 && gone.left_mm < gone.with_posts_mm,
                  what);
    }
}

} // namespace islwe::tests
