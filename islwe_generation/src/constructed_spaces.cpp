#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/core/crypto.hpp"

#include <algorithm>
#include <array>
#include <queue>
#include <set>

namespace islwe::generation::constructed {

namespace {

void bsp_split_3d(const AabbMm& box,
                  int depth,
                  PhiloxCounter& ctr,
                  PhiloxKey key,
                  std::vector<AabbMm>& leaves)
{
    const std::int64_t sx = box.max.x - box.min.x;
    const std::int64_t sy = box.max.y - box.min.y;
    const std::int64_t sz = box.max.z - box.min.z;

    // Min room 6.0m x 4.2m x 6.0m (§9.1) -> need at least 2x to split cleanly
    const bool can_x = (sx >= 13'000LL);
    const bool can_y = (sy >= 9'200LL);
    const bool can_z = (sz >= 13'000LL);

    if (depth >= 5 || leaves.size() >= 28u || (!can_x && !can_y && !can_z)) {
        leaves.push_back(box);
        return;
    }

    int axis = -1;
    if (can_x && (!can_z || sx >= sz) && (!can_y || sx >= sy)) axis = 0;
    else if (can_z && (!can_y || sz >= sy)) axis = 2;
    else if (can_y) axis = 1;
    else if (can_x) axis = 0;
    else axis = 2;

    const std::int64_t frac_q16 = 26'214LL + static_cast<std::int64_t>(uniform_int(13'108u, ctr, key)); // 0.40..0.60
    AabbMm left = box;
    AabbMm right = box;
    if (axis == 0) {
        const std::int64_t split = box.min.x + std::clamp<std::int64_t>((sx * frac_q16) >> 16, 6'200LL, sx - 6'200LL);
        left.max.x = split - 400LL;
        right.min.x = split + 400LL;
    } else if (axis == 1) {
        const std::int64_t split = box.min.y + std::clamp<std::int64_t>((sy * frac_q16) >> 16, 4'400LL, sy - 4'400LL);
        left.max.y = split - 300LL;
        right.min.y = split + 300LL;
    } else {
        const std::int64_t split = box.min.z + std::clamp<std::int64_t>((sz * frac_q16) >> 16, 6'200LL, sz - 6'200LL);
        left.max.z = split - 400LL;
        right.min.z = split + 400LL;
    }

    bsp_split_3d(left, depth + 1, ctr, key, leaves);
    bsp_split_3d(right, depth + 1, ctr, key, leaves);
}

std::vector<bool> reachable_without_edge(const DungeonPlan& plan,
                                         std::uint32_t start,
                                         std::size_t forbidden_edge_idx)
{
    std::vector<bool> vis(plan.rooms.size(), false);
    std::queue<std::uint32_t> q;
    vis[start] = true;
    q.push(start);
    while (!q.empty()) {
        const std::uint32_t u = q.front();
        q.pop();
        for (std::size_t ei = 0; ei < plan.edges.size(); ++ei) {
            if (ei == forbidden_edge_idx) continue;
            const auto& e = plan.edges[ei];
            if (e.from == u && !vis[e.to]) {
                vis[e.to] = true;
                q.push(e.to);
            }
            if (!e.one_way_shortcut && e.to == u && !vis[e.from]) {
                vis[e.from] = true;
                q.push(e.from);
            }
        }
    }
    return vis;
}

} // namespace

bool verify_no_softlock_states(const DungeonPlan& plan) {
    const std::size_t n = plan.rooms.size();
    if (n == 0 || plan.entry_room >= n || plan.sanctum_room >= n) return false;

    // State tuple: (room, gate_bitmask [0..15], water_drained [0..1])
    constexpr int kMaxMask = 16;
    const std::size_t total_states = n * kMaxMask * 2u;
    auto encode = [n](std::uint32_t room, int mask, int drained) -> std::size_t {
        return (static_cast<std::size_t>(drained) * kMaxMask + static_cast<std::size_t>(mask)) * n + room;
    };

    // Build adjacency in state space
    std::vector<std::vector<std::size_t>> adj(total_states);
    for (std::uint32_t r = 0; r < n; ++r) {
        for (int mask = 0; mask < kMaxMask; ++mask) {
            for (int dr = 0; dr < 2; ++dr) {
                const std::size_t s = encode(r, mask, dr);
                // 1. Acquire any non-consumable emblem / toggle counterweight lever in room r
                for (const auto& p : plan.lock_plan.placements) {
                    if (p.placed_in_room == r && p.gate_bit < 4u) {
                        const int next_mask = mask | (1 << p.gate_bit);
                        if (next_mask != mask) adj[s].push_back(encode(r, next_mask, dr));
                    }
                }
                // 2. Operate reversible hydraulic sluice wheel in sluice room
                if (plan.lock_plan.has_water_puzzle && plan.lock_plan.sluice_wheel_room == r) {
                    adj[s].push_back(encode(r, mask, 1 - dr));
                }
                // 3. Traverse dungeon edges permitted by (mask, dr)
                for (const auto& e : plan.edges) {
                    const bool gate_ok = !e.gated || ((mask & (1 << e.gate_bit)) != 0);
                    const bool water_ok = !e.requires_drained_water || (dr == 1);
                    if (!gate_ok || !water_ok) continue;
                    if (e.from == r) adj[s].push_back(encode(e.to, mask, dr));
                    if (!e.one_way_shortcut && e.to == r) adj[s].push_back(encode(e.from, mask, dr));
                }
            }
        }
    }

    // Forward BFS from initial state (entry, 0, 0)
    std::vector<bool> reachable(total_states, false);
    std::queue<std::size_t> q;
    const std::size_t start_state = encode(plan.entry_room, 0, 0);
    reachable[start_state] = true;
    q.push(start_state);
    while (!q.empty()) {
        const std::size_t u = q.front();
        q.pop();
        for (std::size_t v : adj[u]) {
            if (!reachable[v]) {
                reachable[v] = true;
                q.push(v);
            }
        }
    }

    // Build reverse graph to check that from EVERY reachable state, BOTH sanctum and entry remain reachable!
    std::vector<std::vector<std::size_t>> radj(total_states);
    for (std::size_t u = 0; u < total_states; ++u) {
        for (std::size_t v : adj[u]) radj[v].push_back(u);
    }

    auto can_reach_room = [&](std::uint32_t target_room) -> std::vector<bool> {
        std::vector<bool> can(total_states, false);
        std::queue<std::size_t> rq;
        for (int mask = 0; mask < kMaxMask; ++mask) {
            for (int dr = 0; dr < 2; ++dr) {
                const std::size_t ts = encode(target_room, mask, dr);
                if (reachable[ts]) {
                    can[ts] = true;
                    rq.push(ts);
                }
            }
        }
        while (!rq.empty()) {
            const std::size_t u = rq.front();
            rq.pop();
            for (std::size_t p : radj[u]) {
                if (!can[p]) {
                    can[p] = true;
                    rq.push(p);
                }
            }
        }
        return can;
    };

    const auto can_sanctum = can_reach_room(plan.sanctum_room);
    const auto can_exit = can_reach_room(plan.entry_room);

    // Every reachable state MUST be able to reach both sanctum and exit (zero softlocks!)
    for (std::size_t s = 0; s < total_states; ++s) {
        if (reachable[s] && (!can_sanctum[s] || !can_exit[s])) {
            return false;
        }
    }
    return can_sanctum[start_state] && can_exit[start_state];
}

DungeonPlan generate_dungeon(const WorldKey& world_key,
                             ChunkCoord3D chunk,
                             AabbMm volume_bounds)
{
    DungeonPlan plan{};
    plan.bounds = volume_bounds;

    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    plan.dungeon_id = derive_stable_id(world_key, "ISLWE/DUNGEON/ID", scope, 0u);
    auto st = derive_philox_stream(world_key, "ISLWE/DUNGEON/BSP", scope, 0u);

    // Guarantee volume is at least large enough for 8 multi-story rooms
    if (volume_bounds.max.x - volume_bounds.min.x < 28'000LL) volume_bounds.max.x = volume_bounds.min.x + 30'000LL;
    if (volume_bounds.max.y - volume_bounds.min.y < 14'000LL) volume_bounds.max.y = volume_bounds.min.y + 18'000LL;
    if (volume_bounds.max.z - volume_bounds.min.z < 28'000LL) volume_bounds.max.z = volume_bounds.min.z + 30'000LL;

    std::vector<AabbMm> leaves;
    bsp_split_3d(volume_bounds, 0, st.counter, st.key, leaves);
    while (leaves.size() < 8u) {
        AabbMm b = leaves.back();
        leaves.pop_back();
        const std::int64_t mid = (b.min.x + b.max.x) / 2;
        AabbMm a = b; a.max.x = mid - 200;
        AabbMm c = b; c.min.x = mid + 200;
        leaves.push_back(a);
        leaves.push_back(c);
    }
    if (leaves.size() > 32u) leaves.resize(32u);

    plan.rooms.reserve(leaves.size());
    for (std::uint32_t i = 0; i < leaves.size(); ++i) {
        DungeonRoom r{};
        r.id = i;
        r.bounds = leaves[i];
        r.story_level = static_cast<std::int32_t>(floor_div(leaves[i].min.y - volume_bounds.min.y, 5'000LL));
        plan.rooms.push_back(r);
    }

    // Assign causal architectural roles (§9.1)
    const std::uint32_t n = static_cast<std::uint32_t>(plan.rooms.size());
    plan.entry_room = 0u;
    plan.sanctum_room = n - 2u;
    plan.secret_vault_room = n - 1u;

    plan.rooms[plan.entry_room].role = DungeonRoomRole::EntryVestibule;
    plan.rooms[plan.sanctum_room].role = DungeonRoomRole::SanctumAltar;
    plan.rooms[plan.secret_vault_room].role = DungeonRoomRole::SecretHollowVault;
    plan.rooms[plan.secret_vault_room].secret_wall_thickness_mm = 850; // 0.85 m ashlar hollow wall!

    static constexpr std::array<DungeonRoomRole, 6> kMidRoles = {
        DungeonRoomRole::PillaredNave,
        DungeonRoomRole::SpiralStepwellShaft,
        DungeonRoomRole::BridgeCrossing,
        DungeonRoomRole::Guardroom,
        DungeonRoomRole::CatacombCrypt,
        DungeonRoomRole::HydraulicSluiceChamber,
    };
    static constexpr std::array<const char*, 3> kTrapTelegraphs = {
        "protruding_35mm_plate",
        "visible_dart_embrasure",
        "audible_tripwire"
    };

    for (std::uint32_t i = 1; i + 2 < n; ++i) {
        plan.rooms[i].role = kMidRoles[(i - 1u) % kMidRoles.size()];
        if ((i % 3u) == 1u) {
            plan.rooms[i].has_fair_trap = true;
            plan.rooms[i].trap_telegraph = kTrapTelegraphs[i % kTrapTelegraphs.size()];
        }
    }

    // Build connected spanning backbone (0 -> 1 -> ... -> sanctum) + branch to secret vault + loop-back shortcut
    for (std::uint32_t i = 0; i + 2 < n; ++i) {
        plan.edges.push_back(DungeonEdge{i, i + 1u, false, 0u, false, false});
    }
    // Attach secret hollow vault to room right before sanctum (bidirectional once breached)
    plan.edges.push_back(DungeonEdge{std::max<std::uint32_t>(1u, plan.sanctum_room - 1u), plan.secret_vault_room, false, 0u, false, false});
    // Add one-way loop-back barred shortcut from sanctum toward entry vestibule (§9.1)
    if (n >= 5u) {
        plan.edges.push_back(DungeonEdge{plan.sanctum_room, 1u, false, 0u, true, false});
    }

    // Place up to 2 non-consumable lock/lever gates strictly on cut edges using visited_without_edge
    std::uint8_t next_gate_bit = 0u;
    const std::size_t cut_candidates[2] = {
        static_cast<std::size_t>(std::max<std::uint32_t>(1u, plan.sanctum_room / 2u)),
        static_cast<std::size_t>(std::max<std::uint32_t>(2u, plan.sanctum_room - 1u))
    };
    for (std::size_t ei : cut_candidates) {
        if (ei >= plan.edges.size() || plan.edges[ei].gated || plan.edges[ei].one_way_shortcut) continue;
        const auto vis = reachable_without_edge(plan, plan.entry_room, ei);
        // Find a room strictly inside visited_without_edge(entry, ei)
        std::uint32_t place_room = plan.entry_room;
        for (std::uint32_t r = 0; r < n; ++r) {
            if (vis[r] && r != plan.sanctum_room) place_room = r;
        }
        plan.edges[ei].gated = true;
        plan.edges[ei].gate_bit = next_gate_bit;
        LockKeyPlacement lkp{};
        lkp.gate_bit = next_gate_bit;
        lkp.mechanism = (next_gate_bit == 0u) ? GateMechanismKind::CounterweightLever : GateMechanismKind::KeyRingEmblem;
        lkp.placed_in_room = place_room;
        lkp.unlocks_edge_index = static_cast<std::uint32_t>(ei);
        plan.lock_plan.placements.push_back(lkp);
        ++next_gate_bit;
    }

    // Optional hydraulic sluice puzzle on edge 1 if room 0/1 holds wheel
    if (plan.edges.size() >= 3u) {
        plan.lock_plan.has_water_puzzle = true;
        plan.lock_plan.sluice_wheel_room = plan.entry_room;
        plan.edges[0].requires_drained_water = false;
        plan.edges[1].requires_drained_water = true;
    }

    plan.verified_no_softlock = verify_no_softlock_states(plan);
    return plan;
}

MinePlan plan_mine(const geology::GeologyContext& geo_ctx,
                   ChunkCoord3D chunk,
                   const WorldPosition& center_pos)
{
    MinePlan mp{};
    mp.chunk = chunk;
    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    mp.mine_id = derive_stable_id(geo_ctx.world_key, "ISLWE/MINE/ID", scope, 0u);
    mp.collar_mm = Vec3Mm{16'384, 24'000, 16'384};

    // Sample a 3x2x3 grid of candidate extraction blocks across real 3D Gcal ore/coal grades (§9.2)
    int profitable_count = 0;
    bool hit_aquifer_breach = false;
    for (int by = 0; by < 2; ++by) {
        for (int bz = 0; bz < 3; ++bz) {
            for (int bx = 0; bx < 3; ++bx) {
                const Vec3Mm off{
                    static_cast<std::int64_t>((bx - 1) * 9'000),
                    static_cast<std::int64_t>(-by * 8'000 - 4'000),
                    static_cast<std::int64_t>((bz - 1) * 9'000)
                };
                auto p_res = offset_world_position(center_pos, off);
                const WorldPosition sample_pos = p_res ? *p_res : center_pos;
                const auto geo = geology::sample_geology(geo_ctx, sample_pos);
                const auto& rock = geology::rock_unit_by_id(geo.rock_id);

                MineExtractionBlock blk{};
                blk.center_mm = Vec3Mm{16'384 + off.x, 18'000 + off.y, 16'384 + off.z};
                // J(b_k) = V_mineral - C_excavate(Mohs) - C_hoist(dist, lift) - C_shoring(GSI) - C_drainage(water, AMD)
                blk.mineral_value = geo.ore.present ? static_cast<std::int64_t>(geo.ore.grade_ppm) * 4LL : 600LL;
                blk.excavate_cost = (rock.mohs_q16 * 1200LL) >> 16;
                const std::int64_t lift_m = std::max<std::int64_t>(4LL, (mp.collar_mm.y - blk.center_mm.y) / 1000LL);
                const std::int64_t hdist_m = std::max<std::int64_t>(2LL, (std::abs(off.x) + std::abs(off.z)) / 1000LL);
                blk.hoist_cost = lift_m * 110LL + hdist_m * 45LL;
                blk.shoring_cost = std::max<std::int64_t>(200LL, (90 - geo.effective_gsi) * 75LL);
                blk.drainage_cost = (geo.ore.amd_reactive ? 1800LL : 400LL) + (geo.permeability_u16 / 16);
                blk.net_profit_j = blk.mineral_value - blk.excavate_cost - blk.hoist_cost - blk.shoring_cost - blk.drainage_cost;
                blk.mined = (blk.net_profit_j > 0);
                if (blk.mined) {
                    ++profitable_count;
                    mp.haulage_drifts.emplace_back(Vec3Mm{16'384, blk.center_mm.y, 16'384}, blk.center_mm);
                    if (geo.ore.emits_ch4) mp.has_ventilation_brattices = true;
                }
                if (geo.permeability_u16 > 40'000 && by == 1) hit_aquifer_breach = true;
                mp.blocks.push_back(blk);
            }
        }
    }

    mp.hoist_shaft_stations = {
        Vec3Mm{16'384, 24'000, 16'384},
        Vec3Mm{16'384, 14'000, 16'384},
        Vec3Mm{16'384,  6'000, 16'384},
    };
    mp.has_counterweight_hoist = (profitable_count > 0);
    mp.has_minecart_rails = (profitable_count >= 2);
    mp.has_gravity_sough = true;
    mp.has_oak_shoring = true;

    if (profitable_count == 0) {
        mp.abandoned = true;
        mp.abandonment_reason = "ore_depletion";
    } else if (hit_aquifer_breach) {
        mp.abandoned = true;
        mp.abandonment_reason = "unpumpable_aquifer_breach";
    }
    return mp;
}

HydraulicWorksPlan plan_hydraulic_works(const WorldKey& world_key,
                                        ChunkCoord3D chunk,
                                        bool has_river,
                                        std::int32_t river_width_mm)
{
    HydraulicWorksPlan h{};
    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    const auto st = derive_philox_stream(world_key, "ISLWE/HYDRAULICS", scope, 0u);
    const auto w = philox4x32_10(st.counter, st.key);

    if (has_river) {
        h.has_arched_bridge = true;
        h.bridge_perpendicular_to_river = true;
        h.bridge_approach_clearance_mm = std::max<std::int32_t>(3'200, river_width_mm / 2 + 2'000);
        h.has_sluice_gate = true;
        h.has_undershot_waterwheel = true;
        h.has_inverted_u_siphon = ((w[0] & 1u) == 0u);
        static constexpr std::array<const char*, 3> kMachines = {
            "forge_trip_hammer", "ore_stamp_mill", "ventilation_bellows"
        };
        h.driven_machine = kMachines[w[1] % kMachines.size()];
    }
    return h;
}

SettlementPlan plan_settlement(const WorldKey& world_key,
                               ChunkCoord3D chunk,
                               Vec3Mm origin_mm,
                               world::CultureId culture,
                               world::SpatialAnchorChannel& anchors)
{
    SettlementPlan sp{};
    sp.culture = culture;
    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    sp.hold_id = derive_stable_id(world_key, "ISLWE/HOLD/ID", scope, 0u);
    const auto st = derive_philox_stream(world_key, "ISLWE/HOLD/NAME", scope, 0u);
    const auto w = philox4x32_10(st.counter, st.key);

    static constexpr std::array<const char*, 3> kDelverNames   = {"Khar-Dum", "Varn-Hold", "Durn-Delve"};
    static constexpr std::array<const char*, 3> kDeepfolkNames = {"Sael-Vora", "Thul-Nai", "Orel-Vein"};
    static constexpr std::array<const char*, 3> kWardenNames   = {"Ironwatch", "Deepgate", "Stoneward"};
    if (culture == world::CultureId::Delver) sp.name = kDelverNames[w[0] % 3u];
    else if (culture == world::CultureId::Deepfolk) sp.name = kDeepfolkNames[w[0] % 3u];
    else sp.name = kWardenNames[w[0] % 3u];

    sp.hydraulics = plan_hydraulic_works(world_key, chunk, true, 4'000);

    static constexpr std::array<SettlementPlotKind, 7> kAllPlots = {
        SettlementPlotKind::CommonsHall,
        SettlementPlotKind::HydraulicForge,
        SettlementPlotKind::MushroomTerrace,
        SettlementPlotKind::Cistern,
        SettlementPlotKind::WatchBastion,
        SettlementPlotKind::LiftHeadframe,
        SettlementPlotKind::DeepObservatory,
    };

    for (std::size_t i = 0; i < kAllPlots.size(); ++i) {
        const std::int64_t gx = origin_mm.x + static_cast<std::int64_t>((i % 4u) * 8'500LL);
        const std::int64_t gz = origin_mm.z + static_cast<std::int64_t>((i / 4u) * 9'500LL);
        const AabbMm box{
            Vec3Mm{gx, origin_mm.y, gz},
            Vec3Mm{gx + 7'200LL, origin_mm.y + 5'200LL, gz + 7'800LL}
        };
        const StableId pid = derive_stable_id(world_key, "ISLWE/HOLD/PLOT", scope, static_cast<std::uint32_t>(i));
        world::SpatialAnchor anc{pid, "settlement", box, 100u};
        if (anchors.try_reserve(anc)) {
            sp.plots.push_back(SettlementPlot{pid, kAllPlots[i], box});
        }
    }
    return sp;
}

} // namespace islwe::generation::constructed
