#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

using runtime::ChunkPlan;
using runtime::InfiniteWorldStreamer;
using runtime::InteractiveKind;
using runtime::SdfCapsule3f;
using runtime::WorldInteractiveEntity;

constexpr std::int64_t kGateZMm = 3'200LL; // The plane of every portcullis, from the north edge of its chunk
constexpr float kChunkM = static_cast<float>(kChunkExtentMm) * 0.001f;

std::string name_of(std::uint64_t seed, ChunkCoord3D c) {
    return "[seed=" + std::to_string(seed) + " chunk=(" + std::to_string(c.x) + "," + std::to_string(c.y) + "," +
           std::to_string(c.z) + ")]";
}

Vec3Mm origin_of(ChunkCoord3D c) {
    return {c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
}

// Whether a crawling body gets from one side of a gate to the other, by any way through a box around it. Every
// movement of the player except flying needs at least the room of a crawling body (h=680 mm, r=320 mm).
bool gets_through(InfiniteWorldStreamer& st, ChunkCoord3D cc, const ChunkPlan& plan, const ChunkPlan& north,
                  std::string* where = nullptr) {
    constexpr std::int64_t kCellMm = 250LL;
    constexpr std::int64_t kZMinMm = 200LL;
    constexpr std::int64_t kZMaxMm = 4'200LL;
    constexpr int kNz = static_cast<int>((kZMaxMm - kZMinMm) / kCellMm) + 1;
    constexpr int kGateIz = static_cast<int>((kGateZMm - kZMinMm) / kCellMm);

    const Vec3Mm orig_mm = origin_of(cc);
    const std::int64_t portal_u_mm = std::llround(static_cast<double>(plan.portal_n_u) * 1000.0);
    std::int64_t gate_lo_x = portal_u_mm - 6'500LL;
    std::int64_t gate_hi_x = portal_u_mm + 6'500LL;
    for (const auto& col : plan.prop_colliders) {
        if (!col.is_gate) continue;
        gate_lo_x = std::min(gate_lo_x, col.local_mm.x - col.half_extents_mm.x);
        gate_hi_x = std::max(gate_hi_x, col.local_mm.x + col.half_extents_mm.x);
        break;
    }
    const std::int64_t x_min_mm = std::max<std::int64_t>(0LL, ((gate_lo_x - 1'500LL) / kCellMm) * kCellMm);
    const std::int64_t x_max_mm =
        std::min<std::int64_t>(kChunkExtentMm - kCellMm, ((gate_hi_x + 1'500LL) / kCellMm + 1LL) * kCellMm);
    const auto floor_mm = [](float ly) { return std::llround(static_cast<double>(ly) * 1000.0); };
    const std::int64_t y_min_mm = std::max<std::int64_t>(
        0LL, ((floor_mm(std::min(plan.floor_ly, north.floor_ly)) - 1'000LL) / kCellMm) * kCellMm);
    const std::int64_t y_max_mm = std::min<std::int64_t>(
        kChunkExtentMm - 600LL,
        ((floor_mm(std::max(plan.floor_ly, north.floor_ly)) + 10'500LL) / kCellMm + 1LL) * kCellMm);
    const int nx_cells = static_cast<int>((x_max_mm - x_min_mm) / kCellMm) + 1;
    const int ny_cells = static_cast<int>((y_max_mm - y_min_mm) / kCellMm) + 1;

    InfiniteWorldStreamer::CollisionSurroundings around{};
    around.may_use_prepared = true;
    around.has_box_domain = true;
    around.box_domain_mm = AabbMm{Vec3Mm{orig_mm.x + x_min_mm, orig_mm.y + y_min_mm, orig_mm.z + kZMinMm},
                                  Vec3Mm{orig_mm.x + x_max_mm, orig_mm.y + y_max_mm + 600LL, orig_mm.z + kZMaxMm}};
    auto has_room = [&](int ix, int iy, int iz) -> bool {
        const std::int64_t gx = orig_mm.x + x_min_mm + static_cast<std::int64_t>(ix) * kCellMm;
        const std::int64_t gy = orig_mm.y + y_min_mm + static_cast<std::int64_t>(iy) * kCellMm;
        const std::int64_t gz = orig_mm.z + kZMinMm + static_cast<std::int64_t>(iz) * kCellMm;
        return st.eval_collision_sdf_mm(Vec3Mm{gx, gy + 350LL, gz}, around) >= 160LL &&
               st.eval_collision_sdf_mm(Vec3Mm{gx, gy + 560LL, gz}, around) >= 160LL &&
               st.eval_collision_sdf_mm(Vec3Mm{gx, gy + 340LL, gz}, around) >= 160LL;
    };

    // Every way from the north end of the box to the south end crosses the plane of the gate, so the search starts
    // there.
    enum : std::uint8_t { kUnknown, kSolid, kFree, kVisited };
    auto lin = [&](int ix, int iy, int iz) -> std::size_t {
        return (static_cast<std::size_t>(iz) * static_cast<std::size_t>(ny_cells) + static_cast<std::size_t>(iy)) *
                   static_cast<std::size_t>(nx_cells) +
               static_cast<std::size_t>(ix);
    };
    std::vector<std::uint8_t> state(lin(0, 0, kNz), kUnknown);
    auto is_free = [&](int ix, int iy, int iz) -> bool {
        auto& cell = state[lin(ix, iy, iz)];
        if (cell == kUnknown) cell = has_room(ix, iy, iz) ? kFree : kSolid;
        return cell != kSolid;
    };
    static constexpr std::array<std::array<int, 3>, 6> kDirs = {
        {{{1, 0, 0}}, {{-1, 0, 0}}, {{0, 1, 0}}, {{0, -1, 0}}, {{0, 0, 1}}, {{0, 0, -1}}}};
    std::vector<std::array<int, 3>> queue;
    for (int py = 0; py < ny_cells; ++py) {
        for (int px = 0; px < nx_cells; ++px) {
            if (!is_free(px, py, kGateIz) || state[lin(px, py, kGateIz)] == kVisited) continue;
            queue.assign(1u, {px, py, kGateIz});
            state[lin(px, py, kGateIz)] = kVisited;
            bool hit_north = false, hit_south = false;
            for (std::size_t qi = 0; qi < queue.size(); ++qi) {
                const auto cur = queue[qi];
                hit_north = hit_north || cur[2] == 0;
                hit_south = hit_south || cur[2] == kNz - 1;
                if (hit_north && hit_south) {
                    if (where != nullptr) {
                        *where = " at (" + std::to_string(x_min_mm + px * kCellMm) + "," +
                                 std::to_string(y_min_mm + py * kCellMm) + ")";
                    }
                    return true;
                }
                for (const auto& d : kDirs) {
                    const int nx = cur[0] + d[0], ny = cur[1] + d[1], nz = cur[2] + d[2];
                    if (nx < 0 || nx >= nx_cells || ny < 0 || ny >= ny_cells || nz < 0 || nz >= kNz) continue;
                    if (state[lin(nx, ny, nz)] == kVisited || !is_free(nx, ny, nz)) continue;
                    state[lin(nx, ny, nz)] = kVisited;
                    queue.push_back({nx, ny, nz});
                }
            }
        }
    }
    return false;
}

// One gated room and the two passages that meet in its gate
struct GatedRoom {
    std::uint64_t seed{0};
    ChunkCoord3D chunk{};
    std::shared_ptr<const ChunkPlan> plan, north;

    [[nodiscard]] ChunkCoord3D room_on(int toward) const { return {chunk.x, chunk.y, chunk.z - (toward < 0 ? 1 : 0)}; }

    // The middle of the passage floor, `apart_m` metres from the gate; `toward` is +1 on its south side, -1 on its
    // north
    [[nodiscard]] std::optional<std::array<float, 3>> on_the_way(int toward, float apart_m) const {
        const auto& ways = (toward > 0) ? plan->horiz_capsules : north->horiz_capsules;
        const float end_z = (toward > 0) ? -3.2f : kChunkM + 3.2f;
        const auto way = std::find_if(ways.begin(), ways.end(),
                                      [&](const SdfCapsule3f& c) { return std::fabs(c.bz - end_z) < 1e-3f; });
        if (way == ways.end()) return std::nullopt;
        const float z = 3.2f + static_cast<float>(toward) * apart_m + ((toward > 0) ? 0.0f : kChunkM);
        const float t = std::clamp((z - way->az) / (way->bz - way->az), 0.0f, 1.0f);
        return std::array<float, 3>{way->ax + (way->bx - way->ax) * t, way->floor_a + (way->floor_b - way->floor_a) * t,
                                    z};
    }
};

struct Player {
    float lx{0.0f}, ly{0.0f}, lz{0.0f};
    runtime::FpsControllerState ctrl{};
};

// How far the player stands from the plane of the gate, on the side `toward`
std::int64_t apart_mm(const InfiniteWorldStreamer& st, const GatedRoom& room, int toward) {
    return (st.authoritative_character_body().pos.z_mm - origin_of(room.chunk).z - kGateZMm) * toward;
}

void walk_on(InfiniteWorldStreamer& st, const GatedRoom& room, int toward, Player& p, int steps) {
    const float ahead_z = 3.2f - static_cast<float>(toward) * 3.0f;
    const auto at_gate = room.on_the_way(toward, 0.0f);
    for (int step = 0; step < steps && at_gate; ++step) {
        const float z_here = p.lz + static_cast<float>(st.origin_chunk().z - room.chunk.z) * kChunkM;
        const float dx = (*at_gate)[0] - p.lx, dz = ahead_z - z_here;
        const float len = std::max(std::hypot(dx, dz), 1e-3f);
        st.step_fps_controller(p.lx, p.ly, p.lz, p.ctrl, dx / len, dz / len, 0.0f, false, false, false, false,
                               1.0f / 60.0f);
    }
}

// Sets the player down four and a half metres from the gate and walks up to it, along the passage.
Player walk_up(InfiniteWorldStreamer& st, const GatedRoom& room, int toward) {
    Player p{};
    const auto start = room.on_the_way(toward, 4.5f);
    if (!start) return p;
    const ChunkCoord3D c = room.room_on(toward);
    p.lx = (*start)[0], p.ly = (*start)[1] + 1.9f, p.lz = (*start)[2];
    st.teleport_to_chunk(c.x, c.y, c.z, p.lx, p.ly, p.lz, false);
    p.lx = (*start)[0], p.ly = (*start)[1] + 1.9f, p.lz = (*start)[2];
    p.ctrl.grounded = true;
    st.sync_authoritative_body_from_local(p.lx, p.ly, p.lz, p.ctrl);
    walk_on(st, room, toward, p, 150);
    return p;
}

std::vector<WorldInteractiveEntity> levers_of(const InfiniteWorldStreamer& st, ChunkCoord3D c) {
    std::vector<WorldInteractiveEntity> found = st.snapshot_entities();
    std::erase_if(found, [&](const WorldInteractiveEntity& e) {
        return !e.active || !(e.home_chunk == c) || e.kind != InteractiveKind::PortcullisLever;
    });
    return found;
}

bool all_levers_say(const InfiniteWorldStreamer& st, ChunkCoord3D c, bool open) {
    const auto levers = levers_of(st, c);
    return !levers.empty() &&
           std::all_of(levers.begin(), levers.end(), [&](const auto& e) { return e.toggled == open; });
}

struct Use {
    std::string prompt;
    runtime::InteractionResult result{};
};

// Looks at a thing from where the player stands, and presses the key once.
Use look_and_use(InfiniteWorldStreamer& st, Player& p, const WorldInteractiveEntity& thing) {
    const Vec3Mm o = origin_of(st.origin_chunk());
    const float dx = static_cast<float>(thing.pos_mm.x - o.x) * 0.001f - p.lx;
    const float dy = static_cast<float>(thing.pos_mm.y + thing.half_h_mm - o.y) * 0.001f - p.ly;
    const float dz = static_cast<float>(thing.pos_mm.z - o.z) * 0.001f - p.lz;
    const float len = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 1e-3f);
    Use use{};
    use.prompt = st.peek_interaction_prompt(p.lx, p.ly, p.lz, dx / len, dy / len, dz / len);
    use.result = st.try_interact(p.lx, p.ly, p.lz, dx / len, dy / len, dz / len, &p.ctrl);
    return use;
}

// The lever that the player can see on this side of the gate, or else the nearest one
std::optional<WorldInteractiveEntity> lever_for(const InfiniteWorldStreamer& st, const GatedRoom& room, int toward) {
    std::optional<WorldInteractiveEntity> best;
    std::int64_t best_apart = 0;
    for (const auto& e : levers_of(st, room.chunk)) {
        const std::int64_t apart = (e.pos_mm.z - origin_of(room.chunk).z - kGateZMm) * toward;
        const std::int64_t rank = (apart > 0) ? apart : 100'000LL - apart;
        if (!best || rank < best_apart) {
            best = e;
            best_apart = rank;
        }
    }
    return best;
}

std::optional<world::World> save_and_load(const world::World& w, const Seed128& seed, const std::string& name) {
    const auto path = std::filesystem::temp_directory_path() / ("islwe_gates_" + name + ".islwe");
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::optional<world::World> loaded;
    if (auto save = persistence::SaveContainer::create_new(path, w.Omega.world_id, seed);
        save.has_value() && save->save_world_snapshot(w, true).has_value()) {
        if (auto again = persistence::SaveContainer::open_existing(path)) {
            if (auto snapshot = again->load_world_snapshot()) loaded.emplace(std::move(*snapshot));
        }
    }
    std::filesystem::remove(path, ec);
    return loaded;
}

// The gate and its levers in a world that was saved and loaded, as the game loads it
std::string wrong_after_loading(const world::World& w, const GatedRoom& room, bool open, bool in_place) {
    const Seed128 seed = seed128_from_u64(room.seed, 0ull);
    auto loaded = save_and_load(w, seed,
                                std::to_string(room.seed) + "_" + std::to_string(room.chunk.x) + "_" +
                                    std::to_string(room.chunk.z) + (in_place ? "a" : "b"));
    if (!loaded) return " not loaded";
    InfiniteWorldStreamer st(seed, 1u, 0u, 32u);
    st.set_attached_world(&*loaded);
    float lx = 16.384f, ly = 12.4f, lz = 16.384f;
    st.teleport_to_chunk(room.chunk.x, room.chunk.y, room.chunk.z, lx, ly, lz, false);
    if (in_place) st.sync_world_edits_from_dcal(*loaded, true);
    std::string wrong;
    if (!all_levers_say(st, room.chunk, open)) wrong += " levers";
    if (gets_through(st, room.chunk, *room.plan, *room.north) != open) wrong += " gate";
    return wrong;
}

struct GateCounts {
    std::size_t rooms{0}, shut{0}, passable{0}, free_levers{0}, levers{0};
    std::array<std::size_t, 2> reached{}, opened{}, walked{}, shut_again{};
    std::size_t loads{0}, kept{0}, emblems{0}, emblem_opened{0};
    std::string wrong;
};

// 4.43 A player who walks up to a shut gate opens it with one use of the key, from either side (§10.2).
void use_levers(const GatedRoom& room, bool every_load, GateCounts& n) {
    const Seed128 seed = seed128_from_u64(room.seed, 0ull);
    auto rules = config::resolve_rule_stack("default", seed);
    CHECK(rules.has_value());
    if (!rules) return;
    world::World w = world::World::create(seed, *rules);
    InfiniteWorldStreamer st(seed, 1u, 0u, 32u);
    st.set_attached_world(&w);
    const std::string who = " " + name_of(room.seed, room.chunk);
    auto check_loaded = [&](bool open, const char* what) {
        for (int in_place = 0; in_place < (every_load ? 2 : 1); ++in_place) {
            ++n.loads;
            const std::string wrong = wrong_after_loading(w, room, open, in_place != 0);
            if (wrong.empty())
                ++n.kept;
            else
                n.wrong += who + " loaded " + what + ":" + wrong;
        }
    };

    for (const int toward : {1, -1}) {
        const std::size_t side = (toward > 0) ? 0u : 1u;
        const std::string from = (toward > 0) ? " from the south" : " from the north";
        Player p = walk_up(st, room, toward);
        const std::int64_t apart = apart_mm(st, room, toward);
        if (apart > 220LL && apart < 1'200LL)
            ++n.reached[side];
        else
            n.wrong += who + from + " stopped " + std::to_string(apart) + " mm away";
        if (side == 0u) {
            for (const auto& e : levers_of(st, room.chunk)) {
                if (e.id.hi == 0xC0C0ull) continue; // The levers of the lock plan stand in its rooms
                ++n.levers;
                auto clear_mm = [&](std::int64_t up_mm) {
                    return st.eval_collision_sdf_mm(Vec3Mm{e.pos_mm.x, e.pos_mm.y + up_mm, e.pos_mm.z}, nullptr,
                                                    nullptr, e.id);
                };
                if (clear_mm(-60LL) < 0 && clear_mm(60LL) > 0 &&
                    std::min({clear_mm(450LL), clear_mm(900LL), clear_mm(1'250LL)}) >= 250LL) {
                    ++n.free_levers;
                } else {
                    n.wrong += who + " lever in the rock or in the air:";
                    for (const std::int64_t up_mm : {-60LL, 60LL, 450LL, 900LL, 1'250LL})
                        n.wrong += " " + std::to_string(clear_mm(up_mm));
                }
            }
        }
        const auto lever = lever_for(st, room, toward);
        if (!lever) continue;
        const Use pull = look_and_use(st, p, *lever);
        const bool promised = pull.prompt.find("(Open Gate)") != std::string::npos;
        if (promised && pull.result.gate_toggled && all_levers_say(st, room.chunk, true) &&
            gets_through(st, room.chunk, *room.plan, *room.north)) {
            ++n.opened[side];
        } else {
            n.wrong += who + from + " prompt \"" + pull.prompt + "\"";
        }
        if (side == 0u) check_loaded(true, "open");
        Player walker = p;
        walk_on(st, room, toward, walker, 150);
        if (apart_mm(st, room, toward) < -600LL)
            ++n.walked[side];
        else
            n.wrong += who + from + " could not walk through";
        // The same lever shuts it, for the other side too
        st.sync_authoritative_body_from_local(p.lx, p.ly, p.lz, p.ctrl);
        const Use back = look_and_use(st, p, *lever);
        if (back.prompt.find("(Close Gate)") != std::string::npos && back.result.gate_toggled &&
            all_levers_say(st, room.chunk, false) && !gets_through(st, room.chunk, *room.plan, *room.north)) {
            ++n.shut_again[side];
        }
        if (side == 1u) check_loaded(false, "shut");
    }

    for (const auto& e : st.snapshot_entities()) {
        if (!e.active || !(e.home_chunk == room.chunk) || e.id.hi != 0xD0C0ull) continue;
        ++n.emblems;
        Player p{};
        const Vec3Mm o = origin_of(st.origin_chunk());
        p.lx = static_cast<float>(e.pos_mm.x - o.x) * 0.001f;
        p.ly = static_cast<float>(e.pos_mm.y - o.y) * 0.001f + 0.8f;
        p.lz = static_cast<float>(e.pos_mm.z - o.z) * 0.001f - 0.8f;
        const Use take = look_and_use(st, p, e);
        if (take.result.item_collected && take.result.gate_toggled && all_levers_say(st, room.chunk, true) &&
            gets_through(st, room.chunk, *room.plan, *room.north)) {
            ++n.emblem_opened;
        } else {
            n.wrong += who + " emblem: " + take.result.prompt_or_status;
        }
        check_loaded(true, "after an emblem");
        break;
    }
}

} // namespace

// 4.40 A shut portcullis blocks every movement of the player, and 4.43 its levers open it from both sides.
std::size_t gates_and_levers(std::uint64_t first_seed, std::uint64_t last_seed, bool every_load) {
    constexpr std::array<ChunkCoord3D, 4> kRooms = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, ChunkCoord3D{0, 0, 1},
                                                    ChunkCoord3D{0, 0, 2}};
    GateCounts n{};
    for (std::uint64_t s = first_seed; s <= last_seed; ++s) {
        InfiniteWorldStreamer st(seed128_from_u64(s, 0ull), 1u, 0u, 32u);
        for (const ChunkCoord3D& cc : kRooms) {
            GatedRoom room{s, cc, st.ensure_plan(cc.x, cc.y, cc.z), nullptr};
            if (!room.plan || !room.plan->has_portcullis_gate) continue;
            room.north = st.ensure_plan(cc.x, cc.y, cc.z - 1);
            ++n.rooms;
            std::string where;
            st.set_portcullis_open_state(cc, false);
            if (!gets_through(st, cc, *room.plan, *room.north, &where))
                ++n.shut;
            else
                n.wrong += " " + name_of(s, cc) + " passable while shut" + where;
            st.set_portcullis_open_state(cc, true);
            if (gets_through(st, cc, *room.plan, *room.north)) ++n.passable;
            use_levers(room, every_load, n);
        }
    }
    const auto both = [](const std::array<std::size_t, 2>& a) {
        return std::to_string(a[0]) + " + " + std::to_string(a[1]);
    };
    const std::string summary =
        "gates=" + std::to_string(n.rooms) + ": " + std::to_string(n.shut) + " tight while shut, " +
        std::to_string(n.passable) + " passable when open; " + std::to_string(n.free_levers) + "/" +
        std::to_string(n.levers) + " levers stand free; from the south + north: reached " + both(n.reached) +
        ", opened with one pull " + both(n.opened) + ", walked through " + both(n.walked) + ", shut again " +
        both(n.shut_again) + "; " + std::to_string(n.kept) + "/" + std::to_string(n.loads) + " kept by a save; " +
        std::to_string(n.emblem_opened) + "/" + std::to_string(n.emblems) + " opened by an emblem";
    std::cout << "[INFO] 4.40/4.43 seeds " << first_seed << " to " << last_seed << ": " << summary << "\n";
    const auto everywhere = [&](const std::array<std::size_t, 2>& a) { return a[0] == n.rooms && a[1] == n.rooms; };
    CHECK_MSG(n.rooms > 0u && n.shut == n.rooms && n.passable == n.rooms, "4.40: " + summary + n.wrong);
    CHECK_MSG(n.levers == 2u * n.rooms && n.free_levers == n.levers, "4.43 places: " + summary + n.wrong);
    CHECK_MSG(everywhere(n.reached) && everywhere(n.opened) && everywhere(n.shut_again),
              "4.43 pulls: " + summary + n.wrong);
    CHECK_MSG(everywhere(n.walked), "4.43 walks: " + summary + n.wrong);
    CHECK_MSG(n.kept == n.loads && n.emblems > 0u && n.emblem_opened == n.emblems, "4.43 saves: " + summary + n.wrong);
    return n.rooms;
}

// 4.44 In a save from before 3.4.2 every lever and emblem has an entry of its own. The gate is open if one of them
// says so, and the next pull settles it for all of them.
void gates_of_older_saves() {
    std::size_t tried = 0u, open_when_loaded = 0u, shut_for_good = 0u;
    for (std::uint64_t s = 1ull; s <= 40ull && tried < 2u; ++s) {
        const Seed128 seed = seed128_from_u64(s, 0ull);
        InfiniteWorldStreamer st(seed, 1u, 0u, 32u);
        constexpr ChunkCoord3D cc{0, 0, 2};
        const auto plan = st.ensure_plan(cc.x, cc.y, cc.z);
        if (!plan || !plan->has_portcullis_gate) continue;
        auto rules = config::resolve_rule_stack("default", seed);
        CHECK(rules.has_value());
        world::World w = world::World::create(seed, *rules);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        st.teleport_to_chunk(cc.x, cc.y, cc.z, lx, ly, lz, false);
        auto old_entry = [&](std::uint64_t ids, std::int64_t open) -> bool {
            for (const auto& e : st.snapshot_entities()) {
                if (!(e.home_chunk == cc) || e.id.hi != ids) continue;
                simulation::apply_recorded_command(w, simulation::RecordedCommand{{},
                                                                                  "door",
                                                                                  static_cast<std::int64_t>(e.id.hi),
                                                                                  static_cast<std::int64_t>(e.id.lo),
                                                                                  open,
                                                                                  0,
                                                                                  cc,
                                                                                  {}});
                return true;
            }
            return false;
        };
        if (!old_entry(0xD0C0ull, 1) || !old_entry(0xC000ull, 0)) continue;
        ++tried;
        st.set_attached_world(&w);
        st.sync_world_edits_from_dcal(w, true);
        if (all_levers_say(st, cc, true)) ++open_when_loaded;
        const GatedRoom room{s, cc, plan, st.ensure_plan(cc.x, cc.y, cc.z - 1)};
        Player p = walk_up(st, room, 1);
        const auto lever = lever_for(st, room, 1);
        if (!lever || !look_and_use(st, p, *lever).result.gate_toggled) continue;
        if (wrong_after_loading(w, room, false, true).empty() && wrong_after_loading(w, room, false, false).empty())
            ++shut_for_good;
    }
    CHECK_MSG(tried == 2u && open_when_loaded == tried && shut_for_good == tried,
              "4.44: of " + std::to_string(tried) + " older saves " + std::to_string(open_when_loaded) +
                  " loaded with the gate open, " + std::to_string(shut_for_good) + " kept it shut after a pull");
}

} // namespace islwe::tests
