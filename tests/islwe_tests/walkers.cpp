#include "test_harness.hpp"

#include "infinite_world.hpp"
#include "infinite_world_internal.hpp"

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/geometry/sparse_volume.hpp"
#include "islwe/navigation/walk_mesh.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

using navigation::WalkArea;
using navigation::WalkFloors;
using navigation::WalkMesh;
using navigation::WalkPlace;
using navigation::WalkQuery;
using navigation::WalkTile;
using runtime::ChunkArchetype;
using runtime::ChunkPlan;
using runtime::InfiniteWorldStreamer;
using runtime::InteractiveKind;
using runtime::WorldInteractiveEntity;

constexpr float kStepS = 0.05f;

Vec3Mm corner_of(ChunkCoord3D c) {
    return {c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
}

ChunkCoord3D chunk_of(Vec3Mm p) {
    return {floor_div(p.x, kChunkExtentMm), floor_div(p.y, kChunkExtentMm), floor_div(p.z, kChunkExtentMm)};
}

std::string text_of(Vec3Mm p) {
    return "(" + std::to_string(p.x) + "," + std::to_string(p.y) + "," + std::to_string(p.z) + ")";
}

std::int64_t aside_mm(Vec3Mm a, Vec3Mm b) {
    return std::llround(std::hypot(static_cast<double>(a.x - b.x), static_cast<double>(a.z - b.z)));
}

Vec3Mm hub_of(const ChunkPlan& p) {
    const Vec3Mm o = corner_of(p.coord);
    const auto mm = [](float m) { return std::llround(static_cast<double>(m) * 1000.0); };
    return {o.x + mm(p.hub_lx), o.y + mm(p.floor_ly), o.z + mm(p.hub_lz)};
}

struct WalkCounts {
    std::size_t creatures{0}; // that had a goal which they could reach
    std::size_t seconds{0};   // in which they had one
    std::size_t still{0};     // Stood for more than ten seconds with one
    std::size_t local{0};     // Seconds in which the local search led them although the tiles had a way
    std::size_t chases{0};    // Runs of the player in front of a predator
    std::size_t bites{0};     // in them
    std::size_t slopes{0};    // Rose or came down by a metre over rock in five seconds
    std::size_t stairs{0};    // Went over the seven risers of a bridge
    std::size_t rubble{0};    // Passed a mound of rubble that lay in the way
    std::size_t pairs{0};     // of places,
    std::size_t flooded{0};   // of which so many are joined for a flood,
    std::size_t found{0};     // and for so many of these there is a way
    std::size_t rebuilt{0};   // Tiles that joined again after a change,
    std::size_t same{0};      // the same as a new one
    std::string wrong;
};

// What one creature did up to now
struct Watched {
    Vec3Mm since{};
    int still_s{0};
    int bridge_side{0};
    std::vector<Vec3Mm> last; // Its place in the last steps
    int mound_side{0};
};

class Hunt {
public:
    Hunt(std::uint64_t seed, WalkCounts& n, bool at_pace = false)
        : seed_(seed), n_(n), at_pace_(at_pace), st_(seed128_from_u64(0ull, seed), 1u, 0u, 256u) {
        st_.set_walk_tiles(true);
        lx_ = lz_ = 16.384f;
        ly_ = 12.4f;
        st_.teleport_to_chunk(0, 0, 0, lx_, ly_, lz_, false);
    }

    void run() {
        settle();
        std::vector<WorldInteractiveEntity> hunters = st_.snapshot_entities();
        std::erase_if(hunters, [](const auto& e) { return !e.active || e.kind != InteractiveKind::HostilePredator; });
        std::sort(hunters.begin(), hunters.end(), [](const auto& a, const auto& b) {
            const auto far = [](const auto& e) {
                return std::llabs(e.home_chunk.x) + std::llabs(e.home_chunk.y) + std::llabs(e.home_chunk.z);
            };
            return std::tuple{far(a), a.id.hi, a.id.lo} < std::tuple{far(b), b.id.hi, b.id.lo};
        });
        std::size_t runs = 0;
        for (const auto& e : hunters) {
            if (runs >= (at_pace_ ? 1u : 3u)) break;
            runs += run_from(e, runs == 0u);
        }
        check_tiles();
        const auto& t = st_.walk_tile_numbers();
        n_.creatures += had_goal_.size();
        std::cout << "[INFO] 4.50 seed " << seed_ << ": " << hunters.size() << " predators, " << runs << " runs, "
                  << t.joined << " tiles, " << t.joined_again << " again, longest build "
                  << std::llround(t.longest_build_ms) << " ms\n";
    }

    [[nodiscard]] const runtime::WalkTileNumbers& tiles() const { return st_.walk_tile_numbers(); }

private:
    // Until the tiles that creatures want have joined
    void settle() {
        std::size_t joined = SIZE_MAX;
        for (int turn = 0; turn < (at_pace_ ? 3 : 40) && joined != st_.walk_tile_numbers().joined; ++turn) {
            joined = st_.walk_tile_numbers().joined;
            for (int i = 0; i < 130; ++i)
                step(0.0f, 0.0f, false);
        }
    }

    [[nodiscard]] Vec3Mm feet() const {
        const auto& p = st_.authoritative_character_body().pos;
        return {p.x_mm, p.y_mm, p.z_mm};
    }

    void put_player(Vec3Mm feet_mm) {
        const ChunkCoord3D c = chunk_of(feet_mm);
        const Vec3Mm o = corner_of(c);
        const auto set = [&] {
            lx_ = static_cast<float>(feet_mm.x - o.x) * 0.001f;
            ly_ = static_cast<float>(feet_mm.y - o.y) * 0.001f + ctrl_.eye_height_m + 0.05f;
            lz_ = static_cast<float>(feet_mm.z - o.z) * 0.001f;
        };
        set();
        st_.teleport_to_chunk(c.x, c.y, c.z, lx_, ly_, lz_, false);
        set();
        ctrl_ = {};
        ctrl_.grounded = true;
        st_.sync_authoritative_body_from_local(lx_, ly_, lz_, ctrl_);
    }

    void step(float wx, float wz, bool sprint) {
        ctrl_.health_hp = ctrl_.max_health_hp;
        ctrl_.is_dead = false;
        st_.step_fps_controller(lx_, ly_, lz_, ctrl_, wx, wz, 0.0f, sprint, false, false, false, kStepS);
        ctrl_.combat_clock_ms += 50;
        if (wx != 0.0f || wz != 0.0f) {
            ctrl_.footstep_this_frame = true;
            ctrl_.footstep_db = std::max(ctrl_.footstep_db, 60);
        }
        runtime::LivingWorldAudioEvents events{};
        st_.step_living_entities(lx_, ly_, lz_, ctrl_, kStepS, nullptr, nullptr, &events);
        n_.bites += events.player_attacked;
        if (at_pace_) {
            next_step_ = std::max(next_step_ + std::chrono::milliseconds(50), std::chrono::steady_clock::now());
            std::this_thread::sleep_until(next_step_);
        }
        watch();
    }

    void watch() {
        ++steps_;
        const Vec3Mm player = feet();
        const ChunkCoord3D here = st_.origin_chunk();
        const std::vector<WorldInteractiveEntity> all = st_.snapshot_entities();
        for (const auto& e : all) {
            if (!e.active || (e.kind != InteractiveKind::HostilePredator && e.kind != InteractiveKind::NpcExplorer))
                continue;
            const ChunkCoord3D h = e.home_chunk;
            if (std::max({std::llabs(h.x - here.x), std::llabs(h.y - here.y), std::llabs(h.z - here.z)}) > 1) continue;
            Watched& w = watched_[{e.id.hi, e.id.lo}];
            count_ground(e, w);
            if (steps_ % 20 != 0) continue;
            // Biting, facing the player, or having a rest
            const bool busy = e.kind == InteractiveKind::NpcExplorer
                                  ? e.idle_pause_s > 0.0f || e.alert_hold_s > 0.0f
                                  : aside_mm(e.pos_mm, player) < 2'600 && std::llabs(e.pos_mm.y - player.y) < 2'600;
            if (busy || aside_mm(e.pos_mm, e.nav_goal_mm) < 1'500 || !way(e.pos_mm, e.nav_goal_mm)) {
                w.since = e.pos_mm;
                w.still_s = 0;
                continue;
            }
            had_goal_.insert({e.id.hi, e.id.lo});
            ++n_.seconds;
            n_.local += !e.nav_on_tiles;
            if (aside_mm(e.pos_mm, w.since) > 500) {
                w.since = e.pos_mm;
                w.still_s = 0;
            } else if (++w.still_s == 11) {
                ++n_.still;
                n_.wrong += "\n  seed " + std::to_string(seed_) + " step " + std::to_string(steps_) + ": " + e.name +
                            " stands at " + text_of(e.pos_mm) + ", goal " + text_of(e.nav_goal_mm) +
                            (e.nav_on_tiles ? " on tiles" : " by the local search") + ", point " +
                            std::to_string(e.nav_wp_idx) + " of " + std::to_string(e.nav_waypoints_mm.size()) +
                            (e.nav_wp_idx < e.nav_waypoints_mm.size() ? " " + text_of(e.nav_waypoints_mm[e.nav_wp_idx])
                                                                      : std::string{}) +
                            ", player " + text_of(player) + beside(all, e);
            }
        }
    }

    // What else is near a creature that stands
    [[nodiscard]] static std::string beside(const std::vector<WorldInteractiveEntity>& all,
                                            const WorldInteractiveEntity& e) {
        std::string out;
        for (const auto& o : all) {
            if (!o.active || o.id == e.id || std::llabs(o.pos_mm.y - e.pos_mm.y) > 3'000) continue;
            if (const std::int64_t mm = aside_mm(o.pos_mm, e.pos_mm); mm < 2'500)
                out += ", " + o.name + " " + std::to_string(mm) + " mm away";
        }
        return out;
    }

    void count_ground(const WorldInteractiveEntity& e, Watched& w) {
        if (w.last.size() >= 100u) w.last.erase(w.last.begin());
        w.last.push_back(e.pos_mm);
        const Vec3Mm from = w.last.front();
        if (std::llabs(e.pos_mm.y - from.y) >= 1'000 && aside_mm(e.pos_mm, from) >= 1'500) {
            ++n_.slopes;
            w.last.clear();
        }
        const ChunkCoord3D c = chunk_of(e.pos_mm);
        const auto plan = st_.ensure_plan(c.x, c.y, c.z);
        const Vec3Mm hub = hub_of(*plan);
        const std::int64_t z = e.pos_mm.z - hub.z;
        if (plan->archetype != ChunkArchetype::SubterraneanSettlement || std::llabs(e.pos_mm.x - hub.x) > 1'620 ||
            std::llabs(e.pos_mm.y - hub.y) > 1'500) {
            w.bridge_side = 0;
        } else if (std::llabs(z) > 3'000) {
            const int side = z > 0 ? 1 : -1;
            n_.stairs += w.bridge_side == -side;
            w.bridge_side = side;
        }
        if (mound_ && aside_mm(e.pos_mm, *mound_) < 4'000 && std::llabs(e.pos_mm.y - mound_->y) < 3'000) {
            const std::int64_t along =
                (e.pos_mm.x - mound_->x) * mound_way_.x + (e.pos_mm.z - mound_->z) * mound_way_.z;
            const int side = along > 1'500 * 1'000 ? 1 : along < -1'500 * 1'000 ? -1 : 0;
            if (side != 0) {
                n_.rubble += w.mound_side == -side;
                w.mound_side = side;
            }
        } else {
            w.mound_side = 0;
        }
    }

    [[nodiscard]] bool way(Vec3Mm from, Vec3Mm to, std::vector<Vec3Mm>* points = nullptr) const {
        WalkQuery q;
        q.start_mm = from;
        q.goal_mm = to;
        q.may_crawl = false;
        auto found = st_.walk_mesh().find_way(q);
        if (points != nullptr) *points = std::move(found.feet_mm);
        return found.found;
    }

    // From near a predator to a room beside its own and back, and once more past a mound of rubble
    std::size_t run_from(const WorldInteractiveEntity& e, bool with_rubble) {
        const ChunkCoord3D h = e.home_chunk;
        std::vector<Vec3Mm> points;
        for (const auto& [dx, dz] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
            const ChunkCoord3D c{h.x + dx, h.y, h.z + dz};
            const auto plan = st_.ensure_plan(c.x, c.y, c.z);
            if (st_.walk_mesh().tile(h) == nullptr) break;
            if (st_.walk_mesh().tile(c) == nullptr) {
                put_player(hub_of(*st_.ensure_plan(h.x, h.y, h.z)));
                st_.want_walk_tile(c);
                settle();
            }
            const auto goal = st_.walk_mesh().find_place(hub_of(*plan), 6'000, 4'000, 4'000);
            if (goal && way(e.pos_mm, goal->feet_mm, &points)) break;
            points.clear();
        }
        if (points.size() < 2u) return 0;
        ++n_.chases;
        run_along(points, 5'000);
        stand(100);
        std::reverse(points.begin(), points.end());
        run_along(points, 0);
        stand(60);
        if (with_rubble) {
            lay_rubble(points);
            std::reverse(points.begin(), points.end());
            run_along(points, 0);
            stand(160);
            mound_.reset();
        }
        return 1;
    }

    void stand(int steps) {
        for (int i = 0; i < steps; ++i)
            step(0.0f, 0.0f, false);
    }

    // Runs along a way, from `skip_mm` behind its first point on
    void run_along(const std::vector<Vec3Mm>& points, std::int64_t skip_mm) {
        std::size_t i = 1;
        Vec3Mm at = points[0];
        while (skip_mm > 0 && i < points.size()) {
            const std::int64_t length = std::max<std::int64_t>(1, aside_mm(at, points[i]));
            if (length > skip_mm) {
                const Vec3Mm to = points[i];
                at = {at.x + (to.x - at.x) * skip_mm / length, at.y + (to.y - at.y) * skip_mm / length,
                      at.z + (to.z - at.z) * skip_mm / length};
                skip_mm = 0;
            } else {
                skip_mm -= length;
                at = points[i++];
            }
        }
        put_player(at);
        for (int steps = 0; steps < 600 && i < points.size(); ++steps) {
            const Vec3Mm f = feet();
            const std::int64_t left = aside_mm(f, points[i]);
            if (left < 500) {
                ++i;
                continue;
            }
            const double len = static_cast<double>(left);
            step(static_cast<float>(static_cast<double>(points[i].x - f.x) / len),
                 static_cast<float>(static_cast<double>(points[i].z - f.z) / len), steps % 80 < 40);
        }
    }

    void lay_rubble(const std::vector<Vec3Mm>& points) {
        std::int64_t length = 0;
        for (std::size_t i = 1; i < points.size(); ++i)
            length += aside_mm(points[i - 1u], points[i]);
        std::int64_t left = length / 2;
        for (std::size_t i = 1; i < points.size(); ++i) {
            const Vec3Mm a = points[i - 1u], b = points[i];
            const std::int64_t part = std::max<std::int64_t>(1, aside_mm(a, b));
            if (left > part) {
                left -= part;
                continue;
            }
            const Vec3Mm at{a.x + (b.x - a.x) * left / part, a.y + (b.y - a.y) * left / part,
                            a.z + (b.z - a.z) * left / part};
            const ChunkCoord3D c = chunk_of(at);
            geometry::SdfEditDelta heap{};
            heap.kind = geometry::SdfEditKind::DepositTalus;
            heap.local_center_mm = {at.x - corner_of(c).x, at.y - corner_of(c).y, at.z - corner_of(c).z};
            heap.radius_mm = 1'000;
            heap.half_extents_mm = {1'000, 1'000, 1'000};
            heap.mat_id = 1u;
            heap.tick = 100LL * kTicksPerMillisecond;
            st_.apply_chunk_edit(c, heap);
            mound_ = at;
            mound_way_ = {(b.x - a.x) * 1'000 / part, 0, (b.z - a.z) * 1'000 / part};
            return;
        }
    }

    // Every tile that joined again is the same as a new one, and there is a way wherever a flood finds one.
    void check_tiles() {
        for (int i = 0; i < 40; ++i)
            step(0.0f, 0.0f, false);
        const auto& mesh = st_.walk_mesh();
        for (const ChunkCoord3D c : mesh.chunks()) {
            if (st_.walk_ground_of(c).edits[13] == nullptr) continue;
            ++n_.rebuilt;
            if (st_.build_walk_tile(st_.walk_ground_of(c))->hash() == mesh.tile(c)->hash())
                ++n_.same;
            else
                n_.wrong += "\n  seed " + std::to_string(seed_) + ": the tile of " + text_of(corner_of(c)) +
                            " differs from a new one";
        }
    }

    std::uint64_t seed_{0};
    WalkCounts& n_;
    bool at_pace_{false};
    std::chrono::steady_clock::time_point next_step_{std::chrono::steady_clock::now()};
    InfiniteWorldStreamer st_;
    runtime::FpsControllerState ctrl_{};
    float lx_{0.0f}, ly_{0.0f}, lz_{0.0f};
    int steps_{0};
    std::map<std::pair<std::uint64_t, std::uint64_t>, Watched> watched_;
    std::set<std::pair<std::uint64_t, std::uint64_t>> had_goal_;
    std::optional<Vec3Mm> mound_;
    Vec3Mm mound_way_{};
};

// S02: over the floors of 2 x 2 x 2 chunks, a way is found wherever a flood through the same cells gets.
void compare_with_flood(std::uint64_t seed, int pairs, WalkCounts& n) {
    struct Cell {
        int chunk{0}, x{0}, z{0}, floor{0};
        auto operator<=>(const Cell&) const = default;
    };
    constexpr int kCells = WalkTile::kCells;
    InfiniteWorldStreamer st(seed128_from_u64(0ull, seed), 1u, 0u, 256u);
    std::vector<ChunkCoord3D> chunks;
    for (std::int64_t y = -1; y <= 0; ++y)
        for (std::int64_t z = 0; z < 2; ++z)
            for (std::int64_t x = 0; x < 2; ++x)
                chunks.push_back(ChunkCoord3D{x, y, z});
    std::vector<WalkFloors> floors(chunks.size());
    WalkMesh mesh;
    for (std::size_t i = 0; i < chunks.size(); ++i) {
        runtime::WalkTileBuild how;
        how.floors_out = &floors[i];
        mesh.set_tile(st.build_walk_tile(st.walk_ground_of(chunks[i]), how));
    }
    const auto column = [&](const Cell& c) -> const std::vector<navigation::WalkFloor>& {
        return floors[static_cast<std::size_t>(c.chunk)][static_cast<std::size_t>(c.z * kCells + c.x)];
    };
    const auto at = [&](const Cell& c) -> const navigation::WalkFloor& {
        return column(c)[static_cast<std::size_t>(c.floor)];
    };
    std::map<Cell, int> area;
    std::vector<Cell> places;
    int areas = 0;
    for (int chunk = 0; chunk < static_cast<int>(chunks.size()); ++chunk) {
        for (int i = 0; i < kCells * kCells; ++i) {
            const Cell first{chunk, i % kCells, i / kCells, 0};
            for (int f = 0; f < static_cast<int>(column(first).size()); ++f) {
                Cell start = first;
                start.floor = f;
                if (at(start).area == WalkArea::None || area.contains(start)) continue;
                std::vector<Cell> reached{start};
                area[start] = areas;
                for (std::size_t k = 0; k < reached.size(); ++k) {
                    const Cell here = reached[k];
                    const auto& me = at(here);
                    for (const auto& [dx, dz] :
                         {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                        Cell next{here.chunk, here.x + dx, here.z + dz, 0};
                        const std::int64_t cx =
                            chunks[static_cast<std::size_t>(here.chunk)].x + floor_div(next.x, kCells);
                        const std::int64_t cz =
                            chunks[static_cast<std::size_t>(here.chunk)].z + floor_div(next.z, kCells);
                        if (cx < 0 || cx > 1 || cz < 0 || cz > 1) continue;
                        next.x = (next.x + kCells) % kCells;
                        next.z = (next.z + kCells) % kCells;
                        next.chunk = here.chunk / 4 * 4 + static_cast<int>(cz * 2 + cx);
                        for (next.floor = 0; next.floor < static_cast<int>(column(next).size()); ++next.floor) {
                            const auto& other = at(next);
                            // Gates are shut.
                            if (other.area == WalkArea::None || std::abs(other.y - me.y) > 3 || other.gate != me.gate ||
                                std::min(other.y + other.clear, me.y + me.clear) - std::max(other.y, me.y) < 6) {
                                continue;
                            }
                            if (area.emplace(next, areas).second) reached.push_back(next);
                        }
                    }
                }
                // The profile leaves out small regions.
                if (reached.size() >= 30u && !at(start).gate)
                    places.insert(places.end(), reached.begin(), reached.end());
                ++areas;
            }
        }
    }
    const auto feet = [&](const Cell& c) {
        const Vec3Mm o = corner_of(chunks[static_cast<std::size_t>(c.chunk)]);
        return Vec3Mm{o.x + c.x * 256 + 128, o.y + at(c).y * 128, o.z + c.z * 256 + 128};
    };
    std::uint32_t r = static_cast<std::uint32_t>(seed);
    const auto random = [&] {
        r = r * 1'664'525u + 1'013'904'223u;
        return static_cast<std::size_t>(r >> 8u);
    };
    for (int i = 0; i < pairs && !places.empty(); ++i) {
        const Cell a = places[random() % places.size()], b = places[random() % places.size()];
        ++n.pairs;
        if (area[a] != area[b]) continue;
        ++n.flooded;
        WalkQuery q;
        q.start_mm = feet(a);
        q.goal_mm = feet(b);
        if (const auto found = mesh.find_way(q); found.found)
            ++n.found;
        else
            n.wrong += "\n  seed " + std::to_string(seed) + ": no way from " + text_of(q.start_mm) + " to " +
                       text_of(q.goal_mm) + ", " + std::to_string(found.nodes) + " polygons" +
                       (found.feet_mm.empty() ? std::string{} : ", at " + text_of(found.feet_mm.back()));
    }
}

} // namespace

void walkers(std::uint64_t first_seed, std::uint64_t last_seed) {
    WalkCounts n{};
    for (std::uint64_t s = first_seed; s <= last_seed; ++s) {
        Hunt(s, n).run();
        compare_with_flood(s, 200, n);
    }
    const std::string summary = std::to_string(n.creatures) + " creatures had a goal that they could reach, for " +
                                std::to_string(n.seconds) + " s, " + std::to_string(n.still) +
                                " stood for more than 10 s; crossed slopes=" + std::to_string(n.slopes) +
                                " stairs=" + std::to_string(n.stairs) + " rubble=" + std::to_string(n.rubble) + "; " +
                                std::to_string(n.chases) + " chases, " + std::to_string(n.bites) + " bites, " +
                                std::to_string(n.local) + " s by the local search; " + std::to_string(n.found) + "/" +
                                std::to_string(n.flooded) + " of " + std::to_string(n.pairs) + " pairs as the flood; " +
                                std::to_string(n.same) + "/" + std::to_string(n.rebuilt) + " changed tiles as new ones";
    std::cout << "[INFO] 4.50 seeds " << first_seed << " to " << last_seed << ": " << summary << "\n";
    CHECK_MSG(n.creatures > 0u && n.still == 0u, "4.50 walkers: " + summary + n.wrong);
    CHECK_MSG(n.flooded > 0u && n.found == n.flooded, "4.51 flood: " + summary + n.wrong);
    CHECK_MSG(n.rebuilt > 0u && n.same == n.rebuilt, "4.52 changed tiles: " + summary + n.wrong);
}

// At the pace of the game no step waits for a tile.
void walk_tiles_come_in_time() {
    WalkCounts n{};
    Hunt hunt(1ull, n, true);
    hunt.run();
    const auto& t = hunt.tiles();
    const std::string summary = std::to_string(t.joined) + " tiles and " + std::to_string(t.joined_again) +
                                " again, longest build " + std::to_string(t.longest_build_ms) + " ms, longest wait " +
                                std::to_string(t.longest_wait_ms) + " ms";
    std::cout << "[INFO] 4.53 " << summary << "\n";
    CHECK_MSG(t.joined >= 4u && t.joined_again > 0u && t.longest_wait_ms <= 5.0, "4.53 tiles in time: " + summary);
}

} // namespace islwe::tests
