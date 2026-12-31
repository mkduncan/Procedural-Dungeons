# Experiment, never merged: two repairs of the edge of low places, measured. Usage: e1_low.py <root, with PR 4>
import sys
root=sys.argv[1]+'/'
def edit(p,pairs):
    s=open(root+p,encoding='utf-8',newline='').read()
    for a,b,*n in pairs:
        want=n[0] if n else 1
        assert s.count(a)==want,(p,s.count(a),a); s=s.replace(a,b)
    open(root+p,'w',encoding='utf-8',newline='').write(s)
edit('libs/L4_navigation/include/islwe/navigation/walk_mesh.hpp',[
('''    WalkFloors* floors_out{nullptr};
};
''','''    WalkFloors* floors_out{nullptr};
    int low_edges{0}; // Experiment. 1: low places are wider by two cells. 2: their outline is exact
};
'''),
])
edit('libs/L8_runtime/include/infinite_world.hpp',[
('''    navigation::WalkFloors* floors_out{nullptr};
    std::function<bool()> stop;
''','''    navigation::WalkFloors* floors_out{nullptr};
    std::function<bool()> stop;
    int low_edges{0};
'''),
])
edit('libs/L8_runtime/src/infinite_world_walk.cpp',[
('''    build.floors_out = how.floors_out;
''','''    build.floors_out = how.floors_out;
    build.low_edges = how.low_edges;
'''),
])
edit('libs/L4_navigation/src/recast_tiles.cpp',[
('''        set_areas();
    }
''','''        set_areas();
        if (how.low_edges == 1) widen_low_places();
    }
'''),
('''    const WalkGround& ground_;
    Vec3Mm origin_{};
''','''    void widen_low_places() {
        const auto rank = [](const Floor& f) { return f.area == WalkArea::Crawl ? 2 : f.area == WalkArea::Crouch ? 1 : 0; };
        for (int turn = 0; turn < 2; ++turn) {
            std::vector<int> want(floors_.size(), 0);
            for (std::size_t i = 0; i < floors_.size(); ++i) {
                want[i] = rank(floors_[i]);
                for (std::size_t d = 0; d < 4; ++d) {
                    if (floors_[i].beside[d] < 0) continue;
                    const Floor& n = floors_[static_cast<std::size_t>(floors_[i].beside[d])];
                    want[i] = std::max(want[i], rank(n));
                    for (const std::size_t e : {(d + 1u) & 3u, (d + 3u) & 3u})
                        if (n.beside[e] >= 0)
                            want[i] = std::max(want[i], rank(floors_[static_cast<std::size_t>(n.beside[e])]));
                }
            }
            for (std::size_t i = 0; i < floors_.size(); ++i)
                if (floors_[i].area == WalkArea::Walk || floors_[i].area == WalkArea::Crouch)
                    floors_[i].area = want[i] == 2 ? WalkArea::Crawl : want[i] == 1 ? WalkArea::Crouch : WalkArea::Walk;
        }
    }

    const WalkGround& ground_;
    Vec3Mm origin_{};
'''),
('''bool match_common_edges(rcContourSet& contours) {
''','''bool match_common_edges(rcContourSet& contours, bool exact_low_edges) {
'''),
('''    for (int c = 0; c < contours.nconts; ++c) {
        rcContour& contour = contours.conts[c];
        std::vector<int> verts;
''','''    std::map<int, int> rank_of;
    for (int c = 0; c < contours.nconts; ++c) {
        const auto area = static_cast<WalkArea>(contours.conts[c].area & (kGateBit - 1u));
        rank_of[contours.conts[c].reg] = area == WalkArea::Crawl ? 2 : area == WalkArea::Crouch ? 1 : 0;
    }
    for (int c = 0; c < contours.nconts; ++c) {
        rcContour& contour = contours.conts[c];
        std::vector<int> verts;
'''),
('''            const auto others = corners.find({region_of(v), contour.reg});
''','''            if (exact_low_edges && region_of(v) != 0 && rank_of.contains(region_of(v)) &&
                rank_of[region_of(v)] != rank_of[contour.reg]) {
                const int* to = &contour.verts[(i + 1) % contour.nverts * 4];
                const std::vector<Corner> points = between(contour.reg, v, to);
                for (std::size_t k = 0; k < points.size(); ++k) {
                    const Corner a = k > 0u ? points[k - 1u] : Corner{v[0], v[1], v[2]};
                    const Corner b = k + 1u < points.size() ? points[k + 1u] : Corner{to[0], to[1], to[2]};
                    if ((a.x == points[k].x && b.x == points[k].x) || (a.z == points[k].z && b.z == points[k].z)) continue;
                    verts.insert(verts.end(), {points[k].x, points[k].y, points[k].z, v[3] & ~RC_BORDER_VERTEX});
                }
                continue;
            }
            const auto others = corners.find({region_of(v), contour.reg});
'''),
('''    if (!match_common_edges(*contours) ||''','''    if (!match_common_edges(*contours, how.low_edges == 2) ||'''),
])
edit('tests/islwe_tests/walkers.cpp',[
('''            had_goal_.insert({e.id.hi, e.id.lo});
''','''            had_goal_.insert({e.id.hi, e.id.lo});
            asked_.push_back({e.pos_mm, e.nav_goal_mm});
'''),
('''        check_tiles();
        const auto& t = st_''','''        check_tiles();
        measure_low_places();
        const auto& t = st_'''),
('''    std::uint64_t seed_{0};
    WalkCounts& n_;
''','''    void measure_low_places() {
        std::array<WalkMesh, 3> meshes;
        std::array<std::size_t, 3> polygons{}, on_higher{}, on_any{}, missing{};
        std::size_t low = 0;
        for (const ChunkCoord3D c : st_.walk_mesh().chunks()) {
            WalkFloors floors;
            std::shared_ptr<const runtime::WalkTileBase> base;
            for (std::size_t v = 0; v < 3; ++v) {
                runtime::WalkTileBuild how;
                if (v == 0u) {
                    how.floors_out = &floors;
                    how.base_out = &base;
                } else {
                    how.before = base;
                }
                how.low_edges = static_cast<int>(v);
                const auto t = st_.build_walk_tile(st_.walk_ground_of(c), how);
                meshes[v].set_tile(t);
                polygons[v] += t->polygons.size();
                for (std::size_t i = 0; i < floors.size(); ++i) {
                    const Vec3Mm at{static_cast<std::int64_t>(i % 128u) * 256 + 128, 0,
                                    static_cast<std::int64_t>(i / 128u) * 256 + 128};
                    for (const auto& f : floors[i]) {
                        const auto rank = [](navigation::WalkArea a) {
                            return a == navigation::WalkArea::Crawl ? 2 : a == navigation::WalkArea::Crouch ? 1 : 0;
                        };
                        if (rank(f.area) == 0) continue;
                        low += v == 0u;
                        bool any = false, higher = false;
                        for (const auto& p : t->polygons) {
                            if (p.area == navigation::WalkArea::None) continue;
                            const Vec3Mm q = t->nearest_on(p, at);
                            if (q.x != at.x || q.z != at.z || std::llabs(q.y - f.y * 128) > 512) continue;
                            any = true;
                            higher = higher || rank(p.area) < rank(f.area);
                        }
                        on_any[v] += any;
                        on_higher[v] += higher;
                    }
                }
            }
        }
        std::array<std::size_t, 3> found{};
        for (const auto& [from, to] : asked_) {
            std::array<bool, 3> way{};
            for (std::size_t v = 0; v < 3; ++v) {
                navigation::WalkQuery q;
                q.start_mm = from;
                q.goal_mm = to;
                q.may_crawl = false;
                q.gate_open = [](ChunkCoord3D, Vec3Mm) { return true; };
                way[v] = meshes[v].find_way(q).found;
                found[v] += way[v];
                missing[v] += way[0] && !way[v];
            }
        }
        std::cout << "[LOW] seed " << seed_ << " low cells " << low << " goals " << asked_.size();
        for (std::size_t v = 0; v < 3; ++v)
            std::cout << " | " << v << ": polygons " << polygons[v] << " on any " << on_any[v] << " on higher "
                      << on_higher[v] << " ways " << found[v] << " lost " << missing[v];
        std::cout << std::endl;
    }

    std::vector<std::pair<Vec3Mm, Vec3Mm>> asked_;
    std::uint64_t seed_{0};
    WalkCounts& n_;
'''),
])
print('low-ok')
