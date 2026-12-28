#include "islwe/navigation/navigation.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <queue>
#include <vector>

namespace islwe::navigation {

namespace {

template <typename V> class FlatCellMap {
    struct Slot {
        GridCell key{};
        V val{};
        bool used{false};
    };
    std::vector<Slot> slots_;
    std::size_t mask_{0};
    std::size_t size_{0};

    static std::size_t hash_cell(const GridCell& c) noexcept {
        const std::uint64_t ux = static_cast<std::uint64_t>(c.x) * 0x9E3779B97F4A7C15ull;
        const std::uint64_t uy = static_cast<std::uint64_t>(c.y) * 0xBF58476D1CE4E5B9ull;
        const std::uint64_t uz = static_cast<std::uint64_t>(c.z) * 0x94D049BB133111EBull;
        std::uint64_t h = ux ^ (uy >> 1) ^ (uz << 1);
        h ^= h >> 33;
        h *= 0xFF51AFD7ED558CCDull;
        h ^= h >> 33;
        return static_cast<std::size_t>(h);
    }

    void grow(std::size_t new_cap) {
        std::vector<Slot> next(new_cap);
        const std::size_t next_mask = new_cap - 1u;
        for (const auto& s : slots_) {
            if (!s.used) continue;
            std::size_t idx = hash_cell(s.key) & next_mask;
            while (next[idx].used)
                idx = (idx + 1u) & next_mask;
            next[idx] = s;
        }
        slots_ = std::move(next);
        mask_ = next_mask;
    }

public:
    void reserve(std::size_t expected_items) {
        std::size_t need = (expected_items * 10u) / 7u + 8u;
        std::size_t cap = 64u;
        while (cap < need)
            cap <<= 1u;
        if (cap > slots_.size()) grow(cap);
    }

    [[nodiscard]] V* find(const GridCell& key) noexcept {
        if (slots_.empty()) return nullptr;
        std::size_t idx = hash_cell(key) & mask_;
        while (slots_[idx].used) {
            if (slots_[idx].key == key) return &slots_[idx].val;
            idx = (idx + 1u) & mask_;
        }
        return nullptr;
    }

    std::pair<V*, bool> try_emplace(const GridCell& key, const V& val) {
        if (slots_.empty()) {
            grow(64u);
        } else if ((size_ + 1u) * 10u >= slots_.size() * 7u) {
            grow(slots_.size() << 1u);
        }
        std::size_t idx = hash_cell(key) & mask_;
        while (slots_[idx].used) {
            if (slots_[idx].key == key) return {&slots_[idx].val, false};
            idx = (idx + 1u) & mask_;
        }
        slots_[idx] = Slot{key, val, true};
        ++size_;
        return {&slots_[idx].val, true};
    }
};

} // namespace

LocalPathResult NavigationRuntime::find_local_path_3d(
    Vec3Mm start_mm, Vec3Mm goal_mm, std::uint16_t agent_capability_mask, const LocalSdfMmFn& sdf_mm_fn,
    std::int64_t water_y_mm, std::size_t max_expansions, const ResidentChunkFn& is_chunk_resident,
    const std::vector<ChunkCoord3D>* macro_corridor, std::int64_t sdf_steepness, const LocalSdfMmFn& sign_sdf_mm_fn) {
    LocalPathResult res{};
    if (!sdf_mm_fn || agent_capability_mask == 0u) return res;
    constexpr std::int64_t kCellMm = SparseVolumeTree::kCellMm;
    constexpr std::int64_t kCrawlHeightMm = 680LL; // §12.3.1
    constexpr int kMaxDropCells = 4;               // <= 2.048 m safe drop without Fly/Climb/Swim

    auto to_cell = [](Vec3Mm p) -> GridCell {
        return GridCell{floor_div(p.x, kCellMm), floor_div(p.y, kCellMm), floor_div(p.z, kCellMm)};
    };
    auto to_mm = [](GridCell g) -> Vec3Mm {
        return Vec3Mm{g.x * kCellMm + kCellMm / 2, g.y * kCellMm + kCellMm / 2, g.z * kCellMm + kCellMm / 2};
    };
    auto to_chunk = [](Vec3Mm p) -> ChunkCoord3D {
        return ChunkCoord3D{floor_div(p.x, kChunkExtentMm), floor_div(p.y, kChunkExtentMm),
                            floor_div(p.z, kChunkExtentMm)};
    };
    bool has_last_chunk = false;
    ChunkCoord3D last_chunk{};
    bool last_chunk_ok = false;
    auto chunk_allowed = [&](Vec3Mm p) -> bool {
        const ChunkCoord3D cc = to_chunk(p);
        if (has_last_chunk && cc == last_chunk) return last_chunk_ok;
        bool ok = true;
        if (is_chunk_resident && !is_chunk_resident(cc)) {
            ok = false;
        } else if (macro_corridor && !macro_corridor->empty()) {
            if (std::find(macro_corridor->begin(), macro_corridor->end(), cc) == macro_corridor->end()) {
                ok = false;
            }
        }
        has_last_chunk = true;
        last_chunk = cc;
        last_chunk_ok = ok;
        return ok;
    };

    if (!chunk_allowed(start_mm) || !chunk_allowed(goal_mm)) return res;

    const GridCell s = to_cell(start_mm);
    const GridCell g = to_cell(goal_mm);
    if (s == g) {
        res.found = true;
        res.waypoints_mm.push_back(goal_mm);
        return res;
    }

    const bool can_walk = (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Walk)) != 0u;
    const bool can_crawl =
        (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Crawl)) != 0u;
    const bool can_climb =
        (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Climb)) != 0u;
    const bool can_swim = (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Swim)) != 0u;
    const bool can_dive = (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Dive)) != 0u;
    const bool can_fly = (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Fly)) != 0u;

    const bool use_tree = (sdf_steepness > 0);
    SparseVolumeTree tree(sdf_mm_fn, sdf_steepness);
    FlatCellMap<std::int64_t> flat_cell_sdf;
    if (!use_tree) flat_cell_sdf.reserve(std::min<std::size_t>(max_expansions * 6u, 8192u));
    std::size_t flat_samples = 0;
    const LocalSdfMmFn& sign_fn = sign_sdf_mm_fn ? sign_sdf_mm_fn : sdf_mm_fn;
    std::size_t extra_samples = 0; // Between the middles of cells
    auto sample_cell_sdf = [&](GridCell cell) -> std::int64_t {
        if (use_tree) return tree.sample(cell);
        if (const auto* hit = flat_cell_sdf.find(cell)) return *hit;
        ++flat_samples;
        const std::int64_t d = sdf_mm_fn(to_mm(cell));
        flat_cell_sdf.try_emplace(cell, d);
        return d;
    };
    auto sample_at = [&](Vec3Mm p) -> std::int64_t {
        ++extra_samples;
        return sign_fn(p);
    };

    // Infer whether caller passes foot-level (floor 1 cell down) or waist-level (floor 2 cells down) reference height
    const int support_reach = (sample_cell_sdf(GridCell{s.x, s.y - 1, s.z}) <= 100LL) ? 1 : 2;

    auto floor_depth_cells = [&](GridCell cell, int max_check) -> int {
        for (int k = 1; k <= max_check; ++k) {
            if (sample_cell_sdf(GridCell{cell.x, cell.y - k, cell.z}) <= 100LL) {
                return k;
            }
        }
        return -1;
    };

    const bool uses_volume = can_fly || can_swim || can_dive;

    // Exact SDF floor elevation (mm) to enforce PhysicsWorld::move_character's 450 mm max step-up (§12.1, 2.13)
    constexpr std::int64_t kMaxWalkStepUpMm = 450LL;
    FlatCellMap<std::int64_t> floor_y_cache;
    if (!uses_volume) floor_y_cache.reserve(std::min<std::size_t>(max_expansions * 2u, 2048u));
    auto find_floor_y_mm = [&](GridCell cell, int floor_k) -> std::int64_t {
        if (const auto* hit = floor_y_cache.find(cell)) return *hit;
        const Vec3Mm c_mm = to_mm(cell);
        std::int64_t lo = c_mm.y - static_cast<std::int64_t>(std::max(1, floor_k)) * kCellMm - (kCellMm / 2LL);
        std::int64_t hi = c_mm.y;
        std::int64_t ans = lo;
        if (sample_at(Vec3Mm{c_mm.x, lo, c_mm.z}) <= 0LL) {
            while (hi - lo > 1LL) { // Ends with the last millimetre of rock under the first one of air
                const std::int64_t mid = lo + (hi - lo) / 2LL;
                if (sample_at(Vec3Mm{c_mm.x, mid, c_mm.z}) <= 0LL) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            ans = lo;
        }
        floor_y_cache.try_emplace(cell, ans);
        return ans;
    };

    auto has_walk_clearance = [&](GridCell cell, int floor_k) -> bool {
        // Standing clearance ~1,800 mm above floor: verify open headroom 2 & 3 cells above floor cell
        const std::int64_t floor_y_cell = (floor_k > 0) ? (cell.y - floor_k) : (cell.y - 1);
        return sample_cell_sdf(GridCell{cell.x, floor_y_cell + 2, cell.z}) > 100LL &&
               sample_cell_sdf(GridCell{cell.x, floor_y_cell + 3, cell.z}) > 100LL;
    };

    // Room to crawl: nothing between the floor and 680 mm above it (cached per cell, testing ceiling first).
    FlatCellMap<bool> crawl_ok_cache;
    if (!uses_volume) crawl_ok_cache.reserve(std::min<std::size_t>(max_expansions * 2u, 2048u));
    auto has_crawl_clearance = [&](GridCell cell, int floor_k) -> bool {
        if (const auto* hit = crawl_ok_cache.find(cell)) return *hit;
        const Vec3Mm c_mm = to_mm(cell);
        const std::int64_t top = find_floor_y_mm(cell, floor_k) + kCrawlHeightMm - 1LL;
        bool ok = (sample_at(Vec3Mm{c_mm.x, top, c_mm.z}) > 0LL);
        if (ok && c_mm.y < top) {
            const std::int64_t steps = (top - 1LL - c_mm.y) / 64LL;
            for (std::int64_t y = c_mm.y + steps * 64LL; y >= c_mm.y; y -= 64LL) {
                if (sample_at(Vec3Mm{c_mm.x, y, c_mm.z}) <= 0LL) {
                    ok = false;
                    break;
                }
            }
        }
        crawl_ok_cache.try_emplace(cell, ok);
        return ok;
    };

    auto heuristic = [uses_volume](GridCell a, GridCell b) noexcept -> std::int64_t {
        const std::int64_t dx = std::llabs(a.x - b.x), dy = std::llabs(a.y - b.y), dz = std::llabs(a.z - b.z);
        if (!uses_volume) return std::max(dx + dz, dy) * 10LL;
        const std::int64_t most = std::max({dx, dy, dz}), least = std::min({dx, dy, dz});
        const std::int64_t middle = dx + dy + dz - most - least;
        return least * 17LL + (middle - least) * 14LL + (most - middle) * 10LL;
    };

    struct OpenItem {
        std::int64_t f{};
        std::int64_t g{};
        GridCell c{};
        bool operator>(const OpenItem& o) const noexcept {
            if (f != o.f) return f > o.f;
            if (g != o.g) return g > o.g;
            return c > o.c;
        }
    };

    struct NodeState {
        std::int64_t g{};
        GridCell parent{};
    };
    const std::size_t reserve_n = std::min<std::size_t>(max_expansions * 4u, 8192u);
    std::vector<OpenItem> open_buf;
    open_buf.reserve(std::min<std::size_t>(max_expansions * 3u, 8192u));
    std::priority_queue<OpenItem, std::vector<OpenItem>, std::greater<OpenItem>> open(std::greater<OpenItem>{},
                                                                                      std::move(open_buf));
    FlatCellMap<NodeState> nodes;
    nodes.reserve(reserve_n);
    FlatCellMap<bool> half_open_cache;
    if (uses_volume) half_open_cache.reserve(reserve_n);

    nodes.try_emplace(s, NodeState{0, s});
    open.push(OpenItem{heuristic(s, g), 0, s});

    // 6 cardinal moves + 4 diagonal 1-cell step-ups + 4 diagonal 1-cell step-downs for stairs, ramps & ledges
    static constexpr int kMoves[14][3] = {
        {1, 0, 0},  {-1, 0, 0},  {0, 0, 1},  {0, 0, -1}, // Horizontal
        {0, 1, 0},  {0, -1, 0},                          // Pure vertical (climb/swim/fly/drop)
        {1, 1, 0},  {-1, 1, 0},  {0, 1, 1},  {0, 1, -1}, // 1-cell step-up (stairs / ledges)
        {1, -1, 0}, {-1, -1, 0}, {0, -1, 1}, {0, -1, -1} // 1-cell step-down (stairs / safe ledges)
    };

    auto relax = [&](GridCell from, std::int64_t from_g, GridCell to, std::int64_t step_cost) {
        const std::int64_t ng = from_g + step_cost;
        const auto [ptr, inserted] = nodes.try_emplace(to, NodeState{ng, from});
        if (!inserted) {
            if (ng >= ptr->g) return;
            ptr->g = ng;
            ptr->parent = from;
        }
        open.push(OpenItem{ng + heuristic(to, g), ng, to});
    };
    auto way_to = [&](GridCell end) {
        for (GridCell p = end; !(p == s); p = nodes.find(p)->parent)
            res.waypoints_mm.push_back(to_mm(p));
        res.waypoints_mm.push_back(start_mm);
        std::reverse(res.waypoints_mm.begin(), res.waypoints_mm.end());
        res.distance_samples = (use_tree ? tree.distance_samples() : flat_samples) + extra_samples;
    };
    OpenItem nearest{heuristic(s, g), 0, s}; // Smallest estimate to the goal, then (g, cell)

    while (!open.empty() && res.expansions < max_expansions) {
        const OpenItem cur = open.top();
        open.pop();
        ++res.expansions;

        if (cur.c == g) {
            res.found = true;
            res.total_cost = cur.g;
            way_to(g);
            return res;
        }
        if (const auto* git = nodes.find(cur.c); git != nullptr && cur.g > git->g) continue;
        if (const OpenItem here{cur.f - cur.g, cur.g, cur.c}; nearest > here) nearest = here;

        const Vec3Mm cur_mm = to_mm(cur.c);
        const bool cur_swimming = (cur_mm.y < water_y_mm);

        if (cur_swimming ? (can_swim || can_dive) : can_fly) {
            std::array<std::int8_t, 27> nb_open{};
            nb_open.fill(-1);
            auto is_nb_open = [&](int odx, int ody, int odz) -> bool {
                const std::size_t slot = static_cast<std::size_t>(odz + 1) * 9u +
                                         static_cast<std::size_t>(ody + 1) * 3u + static_cast<std::size_t>(odx + 1);
                std::int8_t& cached = nb_open[slot];
                if (cached < 0) {
                    cached = (sample_cell_sdf(GridCell{cur.c.x + odx, cur.c.y + ody, cur.c.z + odz}) >
                              SparseVolumeTree::kOpenMm)
                                 ? 1
                                 : 0;
                }
                return cached != 0;
            };
            auto cuts_corner_cached = [&](int dx, int dy, int dz) -> bool {
                for (int part = 1; part < 7; ++part) {
                    const int sdx = (part & 1) ? dx : 0;
                    const int sdy = (part & 2) ? dy : 0;
                    const int sdz = (part & 4) ? dz : 0;
                    if ((sdx == 0 && sdy == 0 && sdz == 0) || (sdx == dx && sdy == dy && sdz == dz)) continue;
                    if (!is_nb_open(sdx, sdy, sdz)) return true;
                }
                return false;
            };
            for (int move = 0; move < 27; ++move) {
                const int dx = move % 3 - 1, dy = (move / 3) % 3 - 1, dz = move / 9 - 1;
                const int axes = std::abs(dx) + std::abs(dy) + std::abs(dz);
                if (axes == 0) continue;
                const GridCell nb{cur.c.x + dx, cur.c.y + dy, cur.c.z + dz};
                const std::int64_t step_cost = (axes == 1) ? 10LL : ((axes == 2) ? 14LL : 17LL);
                if (const auto* it = nodes.find(nb); it != nullptr && cur.g + step_cost >= it->g) continue;
                const Vec3Mm p_mm = to_mm(nb);
                if (!chunk_allowed(p_mm)) continue;
                const bool swimming = p_mm.y < water_y_mm;
                if (swimming && !can_swim && !can_dive) continue;
                if (p_mm.y < water_y_mm - 500LL && !can_dive) continue;
                if (!swimming && !can_fly && !can_walk && !can_crawl && !can_climb)
                    continue; // A fish stays in the water
                if (!is_nb_open(dx, dy, dz)) continue;
                if (axes > 1 && cuts_corner_cached(dx, dy, dz)) continue;
                const GridCell half_key{cur.c.x + nb.x, cur.c.y + nb.y, cur.c.z + nb.z};
                bool half_ok = false;
                if (const auto* hit = half_open_cache.find(half_key)) {
                    half_ok = *hit;
                } else {
                    const Vec3Mm half{(cur_mm.x + p_mm.x) / 2, (cur_mm.y + p_mm.y) / 2, (cur_mm.z + p_mm.z) / 2};
                    half_ok = (sample_at(half) > SparseVolumeTree::kSolidMm);
                    half_open_cache.try_emplace(half_key, half_ok);
                }
                if (!half_ok) continue;
                relax(cur.c, cur.g, nb, step_cost);
            }
            continue;
        }

        int cached_cur_fd = -2;
        auto get_cur_fd = [&]() -> int {
            if (cached_cur_fd == -2) cached_cur_fd = floor_depth_cells(cur.c, support_reach);
            return cached_cur_fd;
        };
        std::int8_t cached_cur_headroom = -1;
        auto cur_headroom_open = [&]() -> bool {
            if (cached_cur_headroom < 0) {
                cached_cur_headroom = (sample_cell_sdf(GridCell{cur.c.x, cur.c.y + 1, cur.c.z}) > 100LL) ? 1 : 0;
            }
            return cached_cur_headroom != 0;
        };

        for (const auto& d : kMoves) {
            const GridCell nb{cur.c.x + d[0], cur.c.y + d[1], cur.c.z + d[2]};
            const std::int64_t min_step_cost = (d[1] != 0) ? 14LL : 10LL;
            if (const auto* it = nodes.find(nb); it != nullptr && cur.g + min_step_cost >= it->g) continue;
            const Vec3Mm p_mm = to_mm(nb);

            // Cheap capability / water / resident checks BEFORE expensive SDF evaluation
            const bool underwater = (p_mm.y < water_y_mm - 500LL);
            if (underwater && !can_dive) continue;
            const bool swimming = (p_mm.y < water_y_mm);
            if (swimming && !can_swim && !can_dive) continue;

            const bool horiz = (d[0] != 0 || d[2] != 0);
            const bool free_3d = swimming;
            if (!free_3d) {
                if (horiz) {
                    if (!can_walk && !can_crawl && !can_climb) continue;
                } else if (d[1] > 0) {
                    if (!can_climb) continue;
                } else {
                    if (!can_climb && !can_walk && !can_crawl) continue;
                }
            }

            // Resident chunk & Tier 1 macro corridor constraint (AP5-B10, AP5-D4)
            if (!chunk_allowed(p_mm)) continue;

            // Must be inside open void (sdf > +200 mm)
            if (sample_cell_sdf(nb) <= 200LL) continue;

            int fdepth = -1;

            if (!free_3d) {
                if (horiz && d[1] == 0) {
                    // Horizontal ground/crawl move: must have solid floor support (no mid-air bridge!)
                    fdepth = floor_depth_cells(nb, support_reach);
                    if (fdepth < 0) continue;
                    if (!can_climb) {
                        const int cur_fd = get_cur_fd();
                        if (cur_fd >= 0) {
                            const std::int64_t rise_mm = find_floor_y_mm(nb, fdepth) - find_floor_y_mm(cur.c, cur_fd);
                            if (rise_mm > kMaxWalkStepUpMm) continue;
                        }
                    }
                } else if (horiz && d[1] > 0) {
                    // 1-cell step-up (stairs/ramp/ledge): requires supported upper tread, headroom
                    // AND actual floor rise <= 450 mm when non-climbing (matches PhysicsWorld::move_character, 2.13)
                    if (!cur_headroom_open()) continue;
                    fdepth = floor_depth_cells(nb, support_reach);
                    if (fdepth < 0) continue;
                    if (!can_climb) {
                        const int cur_fd = get_cur_fd();
                        if (cur_fd < 0) continue;
                        const std::int64_t rise_mm = find_floor_y_mm(nb, fdepth) - find_floor_y_mm(cur.c, cur_fd);
                        if (rise_mm > kMaxWalkStepUpMm) continue;
                    }
                } else if (horiz && d[1] < 0) {
                    // 1-cell step-down (stairs/safe drop): requires clear horizontal entry & landing within drop limit
                    if (sample_cell_sdf(GridCell{nb.x, cur.c.y, nb.z}) <= 100LL) continue;
                    if (!can_climb) {
                        fdepth = floor_depth_cells(nb, kMaxDropCells);
                        if (fdepth < 0) continue;
                    }
                } else if (!horiz && d[1] < 0) {
                    // Pure vertical descent: Climb or safe bounded drop onto solid floor within kMaxDropCells
                    if (!can_climb) {
                        fdepth = floor_depth_cells(nb, kMaxDropCells);
                        if (fdepth < 0) continue;
                    }
                }
            } else if (horiz && d[1] != 0) {
                // Prevent clipping through corner blocks on diagonal 3D moves
                if (sample_cell_sdf(GridCell{nb.x, cur.c.y, nb.z}) <= 100LL &&
                    sample_cell_sdf(GridCell{cur.c.x, nb.y, cur.c.z}) <= 100LL) {
                    continue;
                }
            }

            // Standing needs about 1.8 m of height, crawling 680 mm (§12.3.1)
            std::int64_t clearance_penalty = 0;
            if (!swimming) {
                if (fdepth < 0) fdepth = floor_depth_cells(nb, support_reach);
                if (!has_walk_clearance(nb, fdepth)) {
                    if (!can_crawl || !has_crawl_clearance(nb, fdepth)) continue;
                    clearance_penalty = 8LL; // Crawling is slower than walking
                }
            }
            relax(cur.c, cur.g, nb, ((d[1] != 0) ? 14LL : 10LL) + clearance_penalty);
        }
    }
    way_to(nearest.c);
    return res;
}

} // namespace islwe::navigation
