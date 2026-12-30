#include "test_harness.hpp"

#include "infinite_world.hpp"
#include "infinite_world_internal.hpp"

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

namespace islwe::runtime {

// What no player can do: set a creature under a gate, and read how far the gate is
struct GateTestAccess {
    static std::int64_t way_us(InfiniteWorldStreamer& st, ChunkCoord3D c) {
        std::lock_guard<std::mutex> lk(st.cache_mtx_);
        return st.gate_way_us_locked(c);
    }
    static bool lets_routes_through(InfiniteWorldStreamer& st, ChunkCoord3D c) {
        return st.planned_portal_mask(c, 2, -1) != 0u;
    }
    static void set_creature(InfiniteWorldStreamer& st, const WorldInteractiveEntity& creature) {
        std::lock_guard<std::mutex> lk(st.cache_mtx_);
        std::erase_if(st.entities_, [&](const auto& e) { return e.id == creature.id; });
        st.entities_.push_back(creature);
    }
    // Every chunk with a plan gets its things now, not over the next steps
    static void spawn_everywhere(InfiniteWorldStreamer& st) {
        std::lock_guard<std::mutex> lk(st.cache_mtx_);
        st.reconcile_spawn_window_locked();
    }
    static void send_creatures_away(InfiniteWorldStreamer& st) {
        std::lock_guard<std::mutex> lk(st.cache_mtx_);
        std::erase_if(st.entities_, [](const auto& e) {
            return e.kind == InteractiveKind::HostilePredator || e.kind == InteractiveKind::NpcExplorer ||
                   e.kind == InteractiveKind::FaunaCreature;
        });
    }
};

} // namespace islwe::runtime

namespace islwe::tests {

namespace {

using runtime::ChunkPlan;
using runtime::GateTestAccess;
using runtime::InfiniteWorldStreamer;
using runtime::InteractiveKind;
using runtime::SdfCapsule3f;
using runtime::SolidColliderMm;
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

// What a thing is, without its number in the chunk
std::uint64_t kind_id(const WorldInteractiveEntity& e) {
    return e.id.hi & 0xFFFFull;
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

// Sets the player down in the passage, `apart_m` metres from the gate.
Player stand_at(InfiniteWorldStreamer& st, const GatedRoom& room, int toward, float apart_m) {
    Player p{};
    const auto start = room.on_the_way(toward, apart_m);
    if (!start) return p;
    const ChunkCoord3D c = room.room_on(toward);
    p.lx = (*start)[0], p.ly = (*start)[1] + 1.9f, p.lz = (*start)[2];
    st.teleport_to_chunk(c.x, c.y, c.z, p.lx, p.ly, p.lz, false);
    p.lx = (*start)[0], p.ly = (*start)[1] + 1.9f, p.lz = (*start)[2];
    p.ctrl.grounded = true;
    st.sync_authoritative_body_from_local(p.lx, p.ly, p.lz, p.ctrl);
    return p;
}

// Walks towards the gate as a player would: straight ahead, over what is in the way, or round it. True once the player
// is `until_mm` from the plane of the gate; past it that is less than nothing.
bool walk_to(InfiniteWorldStreamer& st, const GatedRoom& room, int toward, Player& p, std::int64_t until_mm) {
    const auto at_gate = room.on_the_way(toward, 0.0f);
    if (!at_gate) return false;
    std::int64_t nearest_mm = apart_mm(st, room, toward);
    std::int64_t climbed_to_mm = 0;
    int stuck = 0;
    for (int step = 0; step < 1'500; ++step) {
        const std::int64_t here_mm = apart_mm(st, room, toward);
        if (here_mm <= until_mm) return true;
        const std::int64_t feet_mm = st.authoritative_character_body().pos.y_mm;
        ++stuck;
        if (here_mm < nearest_mm - 20) {
            nearest_mm = here_mm;
            stuck = 0;
        }
        if (!p.ctrl.climbing) {
            climbed_to_mm = feet_mm;
        } else if (feet_mm > climbed_to_mm + 20) {
            climbed_to_mm = feet_mm;
            stuck = 0;
        }
        // One second straight ahead, then to one side, to the other, and further out each time
        const int turn = stuck / 60;
        const int steps_out = (turn + 1) / 2;
        const float aside_m = ((turn % 2 == 0) ? 0.9f : -0.9f) * static_cast<float>(steps_out);
        const float dx = (*at_gate)[0] + aside_m - p.lx;
        float wx = std::clamp(dx, -1.0f, 1.0f);
        float wz = -static_cast<float>(toward) * ((turn > 0 && std::fabs(dx) > 0.2f) ? 0.2f : 1.0f);
        const float len = std::hypot(wx, wz);
        st.step_fps_controller(p.lx, p.ly, p.lz, p.ctrl, wx / len, wz / len, 0.0f, false, stuck > 10 || p.ctrl.climbing,
                               false, false, 1.0f / 60.0f);
    }
    return false;
}

// Walks up to the gate from four and a half metres away.
Player walk_up(InfiniteWorldStreamer& st, const GatedRoom& room, int toward) {
    Player p = stand_at(st, room, toward, 4.5f);
    (void)walk_to(st, room, toward, p, 640);
    return p;
}

// One step of the world in which the player stands still. True when a gate came to rest in it.
bool let_time_pass(InfiniteWorldStreamer& st, Player& p, float dt) {
    st.step_fps_controller(p.lx, p.ly, p.lz, p.ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, dt);
    runtime::LivingWorldAudioEvents events{};
    st.step_living_entities(p.lx, p.ly, p.lz, p.ctrl, dt, nullptr, nullptr, &events);
    return events.gate_came_to_rest;
}

// The way of a gate takes 1.5 s, and longer while something stands under it.
bool wait_for_gate(InfiniteWorldStreamer& st, Player p) {
    for (int step = 0; step < 200; ++step)
        if (let_time_pass(st, p, 0.05f)) return true;
    return false;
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
Use look_and_use(InfiniteWorldStreamer& st, Player& p, const WorldInteractiveEntity& thing, bool only_look = false) {
    const Vec3Mm o = origin_of(st.origin_chunk());
    const float dx = static_cast<float>(thing.pos_mm.x - o.x) * 0.001f - p.lx;
    const float dy = static_cast<float>(thing.pos_mm.y + thing.half_h_mm - o.y) * 0.001f - p.ly;
    const float dz = static_cast<float>(thing.pos_mm.z - o.z) * 0.001f - p.lz;
    const float len = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 1e-3f);
    Use use{};
    use.prompt = st.peek_interaction_prompt(p.lx, p.ly, p.lz, dx / len, dy / len, dz / len);
    if (!only_look) use.result = st.try_interact(p.lx, p.ly, p.lz, dx / len, dy / len, dz / len, &p.ctrl);
    return use;
}

// The lever that the player can see on this side of the gate, or else the nearest one
std::optional<WorldInteractiveEntity> lever_for(const InfiniteWorldStreamer& st, const GatedRoom& room, int toward) {
    std::optional<WorldInteractiveEntity> best;
    std::int64_t best_apart = 0;
    for (const auto& e : levers_of(st, room.chunk)) {
        if (kind_id(e) == 0xC0C0ull) continue; // The levers of the lock plan stand in its rooms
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
    InfiniteWorldStreamer st(seed, 1u, 0u, 256u);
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
    std::size_t things{0}, own_ids{0}, usable{0}, own_places{0}, over_shafts{0}, lock_things{0}, free_lock_things{0};
    std::array<std::size_t, 2> reached{}, opened{}, walked{}, shut_again{};
    std::size_t loads{0}, kept{0}, emblems{0}, emblem_opened{0};
    std::size_t watched{0}, rose{0}, spared_player{0}, spared_creature{0}, held_loads{0}, held{0};
    std::string wrong;
};

bool is_used_in_place(const WorldInteractiveEntity& e) {
    switch (e.kind) {
    case InteractiveKind::PortcullisLever:
    case InteractiveKind::SluiceWheel:
    case InteractiveKind::PressureTrap:
    case InteractiveKind::HoistLift:
    case InteractiveKind::CollectibleArtifact:
    case InteractiveKind::CollectibleMap:
    case InteractiveKind::CollectibleOre:
    case InteractiveKind::CollectibleOil:
    case InteractiveKind::HarvestableFlora:
        return true;
    default:
        return false;
    }
}

std::string named(const WorldInteractiveEntity& e) {
    return " " + e.name + " in (" + std::to_string(e.home_chunk.x) + "," + std::to_string(e.home_chunk.y) + "," +
           std::to_string(e.home_chunk.z) + ")";
}

// 4.46 Every thing in a room and in the rooms around it, in all three directions, has an id of its own, and every
// thing that is used where it stands a place of its own, on the floor and not over a shaft.
void check_things(std::uint64_t seed, GateCounts& n) {
    InfiniteWorldStreamer st(seed128_from_u64(seed, 0ull), 1u, 0u, 256u);
    for (std::int64_t x = -1; x <= 1; ++x)
        for (std::int64_t y = -1; y <= 1; ++y)
            for (std::int64_t z = -1; z <= 2; ++z)
                (void)st.ensure_plan(x, y, z);
    GateTestAccess::spawn_everywhere(st);
    const auto things = st.snapshot_entities();
    const std::string who = " [seed=" + std::to_string(seed) + "]";
    for (auto e = things.begin(); e != things.end(); ++e) {
        ++n.things;
        const auto twin = std::find_if(things.begin(), e, [&](const auto& o) { return o.id == e->id; });
        if (twin == e)
            ++n.own_ids;
        else
            n.wrong += who + " one id:" + named(*twin) + " and" + named(*e);
        if (!is_used_in_place(*e)) continue;
        ++n.usable;
        const auto plan = st.ensure_plan(e->home_chunk.x, e->home_chunk.y, e->home_chunk.z);
        const Vec3Mm o = origin_of(e->home_chunk);
        if (plan->portal_down && e->kind != InteractiveKind::HoistLift &&
            std::hypot(static_cast<float>(e->pos_mm.x - o.x) * 0.001f - plan->down_shaft_lx,
                       static_cast<float>(e->pos_mm.z - o.z) * 0.001f - plan->down_shaft_lz) < plan->down_shaft_r) {
            ++n.over_shafts;
            n.wrong += who + " over an open shaft:" + named(*e);
        }
        const auto near = std::find_if(things.begin(), e, [&](const auto& o) {
            const std::int64_t dx = o.pos_mm.x - e->pos_mm.x, dz = o.pos_mm.z - e->pos_mm.z;
            return is_used_in_place(o) && dx * dx + dz * dz < 1'500LL * 1'500LL &&
                   std::llabs(o.pos_mm.y - e->pos_mm.y) < 2'000LL;
        });
        if (near == e)
            ++n.own_places;
        else
            n.wrong += who + " one place:" + named(*near) + " and" + named(*e);
    }
}

// For looking into a failure: floors and ceilings (cm above the way) from the player to the gate
std::string ground_ahead(InfiniteWorldStreamer& st, const GatedRoom& room, int toward, const Player& p) {
    const auto body = st.authoritative_character_body().pos;
    const Vec3Mm o = origin_of(room.chunk);
    std::string text = " body x=" + std::to_string(body.x_mm - o.x) + " y=" + std::to_string(body.y_mm - o.y) +
                       " z=" + std::to_string(body.z_mm - o.z) + (p.ctrl.climbing ? " climbing" : "") +
                       (p.ctrl.grounded ? " grounded" : "") + " hub_y=" + std::to_string(room.plan->floor_ly) +
                       " hub_x=" + std::to_string(room.plan->hub_lx) + " hub_z=" + std::to_string(room.plan->hub_lz);
    for (const std::int64_t aside : {-1'500LL, -900LL, 0LL, 900LL, 1'500LL}) {
        text += " | x" + std::to_string(aside);
        for (std::int64_t apart = 4'600LL; apart >= -400LL; apart -= 250LL) {
            const auto way = room.on_the_way(toward, static_cast<float>(apart) * 0.001f);
            if (!way) continue;
            const std::int64_t wy = std::llround(static_cast<double>((*way)[1]) * 1000.0);
            const std::int64_t wx = std::llround(static_cast<double>((*way)[0]) * 1000.0);
            text += " " + std::to_string(apart / 10) + ":";
            bool in_air = false;
            for (std::int64_t up = -2'500LL; up <= 3'600LL; up += 50LL) {
                const bool air = st.eval_collision_sdf_mm(
                                     Vec3Mm{o.x + wx + aside, o.y + wy + up, o.z + kGateZMm + toward * apart}) >
                                 0;
                if (air != in_air) text += (air ? "f" : "c") + std::to_string(up / 10);
                in_air = air;
            }
        }
    }
    return text;
}

// The things of a lock plan stand on the floor, not in the rock and not in the air.
void check_lock_things(InfiniteWorldStreamer& st, ChunkCoord3D c, const std::string& who, GateCounts& n) {
    GateTestAccess::send_creatures_away(st);
    for (const auto& e : st.snapshot_entities()) {
        const std::uint64_t kind = kind_id(e);
        if (!(e.home_chunk == c) || (kind != 0xC0C0ull && kind != 0xC0D0ull && kind != 0xD0C0ull)) continue;
        ++n.lock_things;
        const std::int64_t floor_y = e.pos_mm.y - ((kind == 0xD0C0ull) ? 420LL : 0LL);
        const auto clear_mm = [&](std::int64_t up_mm) {
            return st.eval_collision_sdf_mm(Vec3Mm{e.pos_mm.x, floor_y + up_mm, e.pos_mm.z}, nullptr, nullptr, e.id);
        };
        if (clear_mm(-60LL) < 0 && clear_mm(60LL) > 0 && std::min(clear_mm(450LL), clear_mm(900LL)) >= 250LL)
            ++n.free_lock_things;
        else
        {
            n.wrong += who + " in the rock or in the air:" + named(e);
            const Vec3Mm o = origin_of(c);
            n.wrong += " at " + std::to_string(e.pos_mm.x - o.x) + "," + std::to_string(floor_y - o.y) + "," +
                       std::to_string(e.pos_mm.z - o.z);
            for (const std::int64_t up : {-400LL, -200LL, -60LL, 60LL, 200LL, 450LL, 900LL, 1'400LL})
                n.wrong += " " + std::to_string(clear_mm(up));
        }
    }
}

// 4.43 A player who walks up to a shut gate opens it with one use of the key, from either side (§10.2).
void use_levers(const GatedRoom& room, bool every_load, GateCounts& n) {
    const Seed128 seed = seed128_from_u64(room.seed, 0ull);
    auto rules = config::resolve_rule_stack("default", seed);
    CHECK(rules.has_value());
    if (!rules) return;
    world::World w = world::World::create(seed, *rules);
    InfiniteWorldStreamer st(seed, 1u, 0u, 256u);
    st.set_attached_world(&w);
    const std::string who = " " + name_of(room.seed, room.chunk);
    auto check_loaded = [&](bool open, const char* what) {
        for (int in_place = 0; in_place < (every_load ? 2 : 1); ++in_place) {
            ++n.loads;
            const std::string wrong = wrong_after_loading(w, room, open, in_place != 0);
            if (wrong.empty())
                ++n.kept;
            else
                n.wrong.append(who).append(" loaded ").append(what).append(":").append(wrong);
        }
    };

    for (const int toward : {1, -1}) {
        const std::size_t side = (toward > 0) ? 0u : 1u;
        const std::string from = (toward > 0) ? " from the south" : " from the north";
        Player p = walk_up(st, room, toward);
        const std::int64_t apart = apart_mm(st, room, toward);
        if (apart > 220LL && apart < 1'200LL) {
            ++n.reached[side];
        } else {
            n.wrong += who + from + " stopped " + std::to_string(apart) + " mm away";
            n.wrong += ground_ahead(st, room, toward, p);
        }
        if (side == 0u) {
            check_lock_things(st, room.chunk, who, n);
            for (const auto& e : levers_of(st, room.chunk)) {
                if (kind_id(e) == 0xC0C0ull) continue; // The levers of the lock plan stand in its rooms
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
        const bool pulled = promised && pull.result.gate_toggled && all_levers_say(st, room.chunk, true);
        if (side == 0u) check_loaded(true, "open"); // The save knows where the gate is going, not that it moves
        if (wait_for_gate(st, p) && pulled && gets_through(st, room.chunk, *room.plan, *room.north)) {
            ++n.opened[side];
        } else {
            n.wrong += who + from + " prompt \"" + pull.prompt + "\"";
        }
        Player walker = p;
        if (walk_to(st, room, toward, walker, -700))
            ++n.walked[side];
        else
            n.wrong += who + from + " could not walk through";
        // The same lever shuts it, for the other side too
        st.sync_authoritative_body_from_local(p.lx, p.ly, p.lz, p.ctrl);
        const Use back = look_and_use(st, p, *lever);
        if (back.prompt.find("(Close Gate)") != std::string::npos && back.result.gate_toggled &&
            all_levers_say(st, room.chunk, false) && wait_for_gate(st, p) &&
            !gets_through(st, room.chunk, *room.plan, *room.north)) {
            ++n.shut_again[side];
        }
        if (side == 1u) check_loaded(false, "shut");
    }

    for (const auto& e : st.snapshot_entities()) {
        if (!e.active || !(e.home_chunk == room.chunk) || kind_id(e) != 0xD0C0ull) continue;
        ++n.emblems;
        Player p{};
        const Vec3Mm o = origin_of(st.origin_chunk());
        // Standing or crouching: a wheel in the same place is nearer to the eyes of one who stands
        for (const auto& [dy, dz] :
             std::array<std::pair<float, float>, 3>{{{0.8f, -0.8f}, {0.8f, 0.8f}, {0.3f, 0.8f}}}) {
            p.lx = static_cast<float>(e.pos_mm.x - o.x) * 0.001f;
            p.ly = static_cast<float>(e.pos_mm.y - o.y) * 0.001f + dy;
            p.lz = static_cast<float>(e.pos_mm.z - o.z) * 0.001f + dz;
            if (look_and_use(st, p, e, true).prompt.find(e.name) != std::string::npos) break;
        }
        const Use take = look_and_use(st, p, e);
        if (take.result.item_collected && take.result.gate_toggled && all_levers_say(st, room.chunk, true) &&
            wait_for_gate(st, p) && gets_through(st, room.chunk, *room.plan, *room.north)) {
            ++n.emblem_opened;
        } else {
            n.wrong += who + " emblem: " + take.result.prompt_or_status;
        }
        check_loaded(true, "after an emblem");
        break;
    }
}

// The lower edge of the gate, in millimetres above the floor of its chunk
std::int64_t lower_edge_mm(const SolidColliderMm& shut, std::int64_t way_us) {
    return shut.local_mm.y - shut.half_extents_mm.y + runtime::detail::gate_lift_mm(shut, way_us);
}

// 4.45 A gate rises over 1.5 s and counts as shut until it is fully open. Whoever stands under a falling gate stops
// it, and it goes on when they have gone.
void watch_gate_move(const GatedRoom& room, bool with_load, GateCounts& n) {
    const Seed128 seed = seed128_from_u64(room.seed, 0ull);
    auto rules = config::resolve_rule_stack("default", seed);
    const SolidColliderMm* shut = runtime::detail::shut_gate_of(*room.plan);
    CHECK(rules.has_value() && shut != nullptr);
    if (!rules || shut == nullptr) return;
    world::World w = world::World::create(seed, *rules);
    InfiniteWorldStreamer st(seed, 1u, 0u, 256u);
    st.set_attached_world(&w);
    const ChunkCoord3D c = room.chunk;
    const std::string who = " " + name_of(room.seed, c);
    const auto way = [&] { return GateTestAccess::way_us(st, c); };
    const auto pull = [&](Player& p) {
        GateTestAccess::send_creatures_away(st);
        const auto lever = lever_for(st, room, 1);
        return lever && look_and_use(st, p, *lever).result.gate_toggled;
    };
    constexpr float kDt = 1.0f / 60.0f;

    // Up: one step after the other
    {
        Player p = stand_at(st, room, 1, 0.7f);
        const auto behind = room.on_the_way(-1, 2.0f), at_gate = room.on_the_way(1, 0.0f);
        const Vec3Mm o = origin_of(room.room_on(-1));
        const Vec3Mm source{o.x + std::llround((*behind)[0] * 1000.0f),
                            o.y + std::llround((*behind)[1] * 1000.0f) + 1'500,
                            o.z + std::llround((*behind)[2] * 1000.0f)};
        const auto doors = [&] {
            return st.estimate_portal_acoustic_path(p.lx, p.ly, p.lz, 0.0f, source).closed_doors;
        };
        const auto doors_shut = doors();
        bool good = pull(p) && doors_shut > 0;
        int steps = 0;
        std::int64_t last_us = way();
        for (bool rests = false; !rests && steps < 200; ++steps) {
            good = good && !GateTestAccess::lets_routes_through(st, c);
            if (steps % 10 == 0) {
                good = good && doors() == doors_shut;
                // One metre above the floor there are bars until their lower edge has passed
                const std::int64_t y_mm = std::llround((*at_gate)[1] * 1000.0f) + 1'000;
                const std::int64_t room_mm =
                    st.eval_collision_sdf_mm(Vec3Mm{origin_of(c).x + std::llround((*at_gate)[0] * 1000.0f),
                                                    origin_of(c).y + y_mm, origin_of(c).z + kGateZMm});
                const std::int64_t edge_mm = lower_edge_mm(*shut, way());
                if (edge_mm < y_mm) good = good && room_mm <= 0;
                if (edge_mm > y_mm) good = good && room_mm > 0;
            }
            rests = let_time_pass(st, p, kDt);
            good = good && way() > last_us;
            last_us = way();
        }
        good = good && steps == 90 && last_us == runtime::detail::kGateWayUs &&
               GateTestAccess::lets_routes_through(st, c) && doors() < doors_shut;
        if (good)
            ++n.rose;
        else
            n.wrong += who + " rose in " + std::to_string(steps) + " steps to " + std::to_string(last_us) + " us, " +
                       std::to_string(doors_shut) + " and " + std::to_string(doors()) + " doors";
    }

    // Down, and the player runs under it
    {
        Player p = stand_at(st, room, 1, 0.7f);
        const float health = p.ctrl.health_hp;
        bool good = pull(p);
        for (int step = 0; step < 60 && apart_mm(st, room, 1) > 0; ++step) {
            walk_on(st, room, 1, p, 1);
            st.step_living_entities(p.lx, p.ly, p.lz, p.ctrl, kDt);
        }
        p.ctrl.vx = p.ctrl.vz = 0.0f; // It stands still there, on ice too
        st.sync_authoritative_body_from_local(p.lx, p.ly, p.lz, p.ctrl);
        (void)let_time_pass(st, p, kDt);
        const std::int64_t held_us = way();
        good = good && held_us > 0 && held_us < runtime::detail::kGateWayUs;
        for (int step = 0; step < 60; ++step)
            good = !let_time_pass(st, p, kDt) && good && way() == held_us;
        if (with_load) {
            // Somebody stands under it when the game is loaded: it hangs above them, and falls when they have gone
            ++n.held_loads;
            auto loaded = save_and_load(
                w, seed, "under_" + std::to_string(room.seed) + "_" + std::to_string(c.x) + "_" + std::to_string(c.z));
            InfiniteWorldStreamer again(seed, 1u, 0u, 256u);
            if (loaded) {
                again.set_attached_world(&*loaded);
                float lx = p.lx, ly = p.ly, lz = p.lz;
                const ChunkCoord3D here = st.origin_chunk();
                again.teleport_to_chunk(here.x, here.y, here.z, lx, ly, lz, false);
                const auto& body = st.authoritative_character_body();
                again.restore_authoritative_character_body(body.pos, Vec3Mm{}, 0u, 60'000, 60'000, body.eye_offset_mm,
                                                           true);
                again.sync_world_edits_from_dcal(*loaded, true);
                Player q = p;
                const bool held =
                    GateTestAccess::way_us(again, c) == runtime::detail::kGateWayUs && !let_time_pass(again, q, kDt);
                q = stand_at(again, room, -1, 2.0f);
                if (held && all_levers_say(again, c, false) && wait_for_gate(again, q) &&
                    GateTestAccess::way_us(again, c) == 0) {
                    ++n.held;
                } else {
                    n.wrong += who + " loaded under the gate: held " + std::to_string(held);
                }
            }
        }
        const std::int64_t stood_mm = apart_mm(st, room, 1);
        for (int step = 0; step < 300 && apart_mm(st, room, 1) > -1'500; ++step) { // Slowly, on ice
            walk_on(st, room, 1, p, 1);
            st.step_living_entities(p.lx, p.ly, p.lz, p.ctrl, kDt);
        }
        good = good && apart_mm(st, room, 1) < -900 && wait_for_gate(st, p) && way() == 0;
        if (good && p.ctrl.health_hp > health - 0.5f)
            ++n.spared_player;
        else
            n.wrong += who + " player under the gate: stood at " + std::to_string(stood_mm) + ", held at " +
                       std::to_string(held_us) + " us, now at " + std::to_string(apart_mm(st, room, 1)) + ", " +
                       std::to_string(way()) + " us, health " + std::to_string(p.ctrl.health_hp);
    }

    // Down, on a creature
    {
        st.set_portcullis_open_state(c, true);
        Player p = stand_at(st, room, 1, 0.7f);
        const auto at_gate = room.on_the_way(1, 0.0f);
        WorldInteractiveEntity one{};
        one.id = StableId{0x7E57ull, 1ull};
        one.home_chunk = c;
        one.kind = InteractiveKind::NpcExplorer;
        one.pos_mm = one.base_mm =
            Vec3Mm{origin_of(c).x + std::llround((*at_gate)[0] * 1000.0f),
                   origin_of(c).y + std::llround((*at_gate)[1] * 1000.0f), origin_of(c).z + kGateZMm};
        bool good = pull(p);
        for (int step = 0; step < 15; ++step)
            (void)let_time_pass(st, p, kDt);
        GateTestAccess::set_creature(st, one);
        const auto it = [&]() -> WorldInteractiveEntity {
            for (const auto& e : st.snapshot_entities())
                if (e.id == one.id) return e;
            return {};
        };
        const auto under = [&](const WorldInteractiveEntity& e) {
            return runtime::detail::stands_in_gate(
                *shut, Vec3Mm{e.pos_mm.x - origin_of(c).x, e.pos_mm.y - origin_of(c).y, e.pos_mm.z - origin_of(c).z},
                e.radius_mm, 2 * e.half_h_mm);
        };
        int stood = 0;
        for (int step = 0; step < 60; ++step) {
            const bool was_under = under(it());
            const std::int64_t before_us = way();
            (void)let_time_pass(st, p, kDt);
            const WorldInteractiveEntity now = it();
            good = good && now.active && now.hp >= one.hp && (!was_under || way() == before_us);
            if (under(now))
                good = good && lower_edge_mm(*shut, way()) >= now.pos_mm.y - origin_of(c).y + 2 * now.half_h_mm;
            stood += was_under ? 1 : 0;
        }
        const std::int64_t held_us = way();
        one = it();
        one.pos_mm.z = origin_of(c).z + kGateZMm - 2'500;
        GateTestAccess::set_creature(st, one);
        good = good && stood > 0 && wait_for_gate(st, p) && way() == 0;
        if (good)
            ++n.spared_creature;
        else
            n.wrong += who + " creature under the gate: stood " + std::to_string(stood) + " steps, held at " +
                       std::to_string(held_us) + " us, now " + std::to_string(way()) + " us";
    }
}

} // namespace

// 4.40 A shut portcullis blocks every movement of the player, and 4.43 its levers open it from both sides.
std::size_t gates_and_levers(std::uint64_t first_seed, std::uint64_t last_seed, bool whole) {
    constexpr std::array<ChunkCoord3D, 4> kRooms = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, ChunkCoord3D{0, 0, 1},
                                                    ChunkCoord3D{0, 0, 2}};
    GateCounts n{};
    for (std::uint64_t s = first_seed; s <= last_seed; ++s) {
        if (whole || s <= 5u) check_things(s, n);
        InfiniteWorldStreamer st(seed128_from_u64(s, 0ull), 1u, 0u, 256u);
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
            use_levers(room, whole, n);
            if (whole || n.rooms <= 4u) { // Slow under a sanitizer, so the CI job over 200 seeds has all of them
                ++n.watched;
                watch_gate_move(room, whole || n.rooms == 1u, n);
            }
        }
    }
    const auto both = [](const std::array<std::size_t, 2>& a) {
        return std::to_string(a[0]) + " + " + std::to_string(a[1]);
    };
    const std::string summary =
        "gates=" + std::to_string(n.rooms) + ": " + std::to_string(n.shut) + " tight while shut, " +
        std::to_string(n.passable) + " passable when open; " + std::to_string(n.free_levers) + "/" +
        std::to_string(n.levers) + " levers stand free; from the south + north: reached on foot " + both(n.reached) +
        ", opened with one pull " + both(n.opened) + ", walked through " + both(n.walked) + ", shut again " +
        both(n.shut_again) + "; " + std::to_string(n.kept) + "/" + std::to_string(n.loads) + " kept by a save; " +
        std::to_string(n.emblem_opened) + "/" + std::to_string(n.emblems) + " opened by an emblem; " +
        std::to_string(n.rose) + "/" + std::to_string(n.watched) + " rose in 1.5 s, " +
        std::to_string(n.spared_player) + " spared the player, " + std::to_string(n.spared_creature) + " a creature, " +
        std::to_string(n.held) + "/" + std::to_string(n.held_loads) + " hung above a loaded player; " +
        std::to_string(n.own_ids) + "/" + std::to_string(n.things) + " things with an id of their own, " +
        std::to_string(n.own_places) + "/" + std::to_string(n.usable) + " with a place of their own, " +
        std::to_string(n.over_shafts) + " over an open shaft, " + std::to_string(n.free_lock_things) + "/" +
        std::to_string(n.lock_things) + " of the lock plans on free floor";
    std::cout << "[INFO] 4.40/4.43/4.45 seeds " << first_seed << " to " << last_seed << ": " << summary << "\n";
    const auto everywhere = [&](const std::array<std::size_t, 2>& a) { return a[0] == n.rooms && a[1] == n.rooms; };
    CHECK_MSG(n.rooms > 0u && n.shut == n.rooms && n.passable == n.rooms, "4.40: " + summary + n.wrong);
    CHECK_MSG(n.levers == 2u * n.rooms && n.free_levers == n.levers, "4.43 places: " + summary + n.wrong);
    CHECK_MSG(everywhere(n.reached) && everywhere(n.opened) && everywhere(n.shut_again),
              "4.43 pulls: " + summary + n.wrong);
    CHECK_MSG(n.things > 0u && n.own_ids == n.things && n.own_places == n.usable && n.over_shafts == 0u,
              "4.46 ids: " + summary + n.wrong);
    CHECK_MSG(n.lock_things > 0u && n.free_lock_things == n.lock_things, "4.46 places: " + summary + n.wrong);
    CHECK_MSG(everywhere(n.walked), "4.43 walks: " + summary + n.wrong);
    CHECK_MSG(n.kept == n.loads && n.emblems > 0u && n.emblem_opened == n.emblems, "4.43 saves: " + summary + n.wrong);
    CHECK_MSG(n.rose == n.watched, "4.45 way up: " + summary + n.wrong);
    CHECK_MSG(n.spared_player == n.watched && n.spared_creature == n.watched && n.held == n.held_loads,
              "4.45 under a falling gate: " + summary + n.wrong);
    return n.rooms;
}

// 4.45 A gate in the middle of its way is at the same height for every number of threads.
void moving_gate_is_the_same_everywhere() {
    for (std::uint64_t s = 1ull; s <= 20ull; ++s) {
        const Seed128 seed = seed128_from_u64(s, 0ull);
        std::vector<std::string> seen;
        for (const std::uint32_t threads : {1u, 2u, 4u}) {
            InfiniteWorldStreamer st(seed, threads, 0u, 256u);
            const ChunkCoord3D cc{0, 0, 2};
            const GatedRoom room{s, cc, st.ensure_plan(cc.x, cc.y, cc.z), st.ensure_plan(cc.x, cc.y, cc.z - 1)};
            if (!room.plan->has_portcullis_gate) break;
            auto rules = config::resolve_rule_stack("default", seed);
            CHECK(rules.has_value());
            world::World w = world::World::create(seed, *rules);
            st.set_attached_world(&w);
            Player p = stand_at(st, room, 1, 0.7f);
            const auto lever = lever_for(st, room, 1);
            CHECK(lever && look_and_use(st, p, *lever).result.gate_toggled);
            for (int step = 0; step < 45; ++step)
                (void)let_time_pass(st, p, 1.0f / 60.0f);
            const auto hashes = st.live_state_hashes();
            seen.push_back(std::to_string(GateTestAccess::way_us(st, cc)) + " us, creatures " +
                           std::to_string(hashes.creatures) + ", props " + std::to_string(hashes.props));
        }
        if (seen.empty()) continue;
        const std::string expected = "750015 us, creatures 3815163301, props 1903576917";
        CHECK_MSG(seen.size() == 3u && seen[0] == expected && seen[1] == expected && seen[2] == expected,
                  "4.45: a gate halfway up in seed " + std::to_string(s) + " differs with 1, 2 or 4 threads from " +
                      expected + ": " + seen[0] + "; " + seen[1] + "; " + seen[2]);
        return;
    }
    CHECK_MSG(false, "4.45: no gate in chunk (0,0,2) of seeds 1 to 20");
}

// 4.44 In a save from before 3.4.2 every lever and emblem has an entry of its own. The gate is open if one of them
// says so, and the next pull settles it. Before 3.5 the ids had no number above the kind: what was wedged or taken then
// still is.
void gates_of_older_saves() {
    std::size_t tried = 0u, open_when_loaded = 0u, shut_for_good = 0u, wedged = 0u, taken = 0u;
    for (std::uint64_t s = 1ull; s <= 40ull && tried < 2u; ++s) {
        const Seed128 seed = seed128_from_u64(s, 0ull);
        InfiniteWorldStreamer st(seed, 1u, 0u, 256u);
        constexpr ChunkCoord3D cc{0, 0, 2};
        const auto plan = st.ensure_plan(cc.x, cc.y, cc.z);
        if (!plan || !plan->has_portcullis_gate) continue;
        auto rules = config::resolve_rule_stack("default", seed);
        CHECK(rules.has_value());
        world::World w = world::World::create(seed, *rules);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        st.teleport_to_chunk(cc.x, cc.y, cc.z, lx, ly, lz, false);
        auto old_entry = [&](std::uint64_t ids, std::int64_t open, const char* what = "door") -> bool {
            for (const auto& e : st.snapshot_entities()) {
                if (!(e.home_chunk == cc) || kind_id(e) != ids) continue;
                simulation::apply_recorded_command(
                    w,
                    simulation::RecordedCommand{
                        {}, what, static_cast<std::int64_t>(ids), static_cast<std::int64_t>(e.id.lo), open, 0, cc, {}});
                return true;
            }
            return false;
        };
        if (!old_entry(0xD0C0ull, 1) || !old_entry(0xC000ull, 0) || !old_entry(0xC300ull, 1)) continue;
        if (!old_entry(0xD000ull, 0, "entity_state")) continue;
        ++tried;
        st.set_attached_world(&w);
        st.sync_world_edits_from_dcal(w, true);
        if (all_levers_say(st, cc, true)) ++open_when_loaded;
        const auto things = st.snapshot_entities();
        const auto found = [&](std::uint64_t ids) {
            return std::find_if(things.begin(), things.end(),
                                [&](const auto& e) { return e.home_chunk == cc && kind_id(e) == ids; });
        };
        if (const auto trap = found(0xC300ull); trap != things.end() && trap->toggled) ++wedged;
        if (const auto relief = found(0xD000ull); relief == things.end() || !relief->active) ++taken;
        const GatedRoom room{s, cc, plan, st.ensure_plan(cc.x, cc.y, cc.z - 1)};
        Player p = walk_up(st, room, 1);
        const auto lever = lever_for(st, room, 1);
        if (!lever || !look_and_use(st, p, *lever).result.gate_toggled) continue;
        if (wrong_after_loading(w, room, false, true).empty() && wrong_after_loading(w, room, false, false).empty())
            ++shut_for_good;
    }
    CHECK_MSG(tried == 2u && open_when_loaded == tried && shut_for_good == tried && wedged == tried && taken == tried,
              "4.44: of " + std::to_string(tried) + " older saves " + std::to_string(open_when_loaded) +
                  " loaded with the gate open, " + std::to_string(shut_for_good) + " kept it shut after a pull, " +
                  std::to_string(wedged) + " with the trap wedged and " + std::to_string(taken) +
                  " without the relief");
}

} // namespace islwe::tests
