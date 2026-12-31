# Experiment, never merged: the repair of the edge of low places beside what was before, on the ways that creatures
# asked for. Usage: e3_low.py <root>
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
    bool low_edges_as_before{false};
};
''')])
edit('libs/L8_runtime/include/infinite_world.hpp',[
('''    navigation::WalkFloors* floors_out{nullptr};
    std::function<bool()> stop;
''','''    navigation::WalkFloors* floors_out{nullptr};
    std::function<bool()> stop;
    bool low_edges_as_before{false};
''')])
edit('libs/L8_runtime/src/infinite_world_walk.cpp',[
('''    build.floors_out = how.floors_out;
''','''    build.floors_out = how.floors_out;
    build.low_edges_as_before = how.low_edges_as_before;
''')])
edit('libs/L4_navigation/src/recast_tiles.cpp',[
('bool give_away_tiny_regions(rcCompactHeightfield& chf, const rcContourSet& contours) {','bool give_away_tiny_regions(rcCompactHeightfield& chf, const rcContourSet& contours, bool as_before) {'),
('if (!same_height) {','if (!as_before && !same_height) {'),
('while (give_away_tiny_regions(*chf, *contours)) {','while (give_away_tiny_regions(*chf, *contours, how.low_edges_as_before)) {'),
('    keep_small_regions(*chf);','    if (!how.low_edges_as_before) keep_small_regions(*chf);'),
('    split_beside_low_places(*chf);','    if (!how.low_edges_as_before) split_beside_low_places(*chf);'),
('bool match_common_edges(rcContourSet& contours) {','bool match_common_edges(rcContourSet& contours, bool as_before) {'),
('other != low.end() && other->second','!as_before && other != low.end() && other->second'),
('if (!add_single_cells(*chf, *contours) || !match_common_edges(*contours) ||','if ((!how.low_edges_as_before && !add_single_cells(*chf, *contours)) || !match_common_edges(*contours, how.low_edges_as_before) ||'),
])
edit('tests/islwe_tests/walkers.cpp',[
('''            had_goal_.insert({e.id.hi, e.id.lo});
''','''            had_goal_.insert({e.id.hi, e.id.lo});
            asked_.push_back({e.pos_mm, e.nav_goal_mm});
'''),
('''        check_tiles();
        check_low_places();
        const auto& t = st_''','''        check_tiles();
        check_low_places();
        measure_low_places();
        const auto& t = st_'''),
('''    std::uint64_t seed_{0};
    WalkCounts& n_;
''','''    void measure_low_places() {
        std::array<WalkMesh, 2> meshes;
        std::array<std::size_t, 2> polygons{}, on_higher{}, on_any{}, missing{}, only{}, shown{};
        std::size_t low = 0;
        for (const ChunkCoord3D c : st_.walk_mesh().chunks()) {
            WalkFloors floors;
            std::shared_ptr<const runtime::WalkTileBase> base;
            for (std::size_t v = 0; v < 2; ++v) {
                runtime::WalkTileBuild how;
                if (v == 0u) {
                    how.floors_out = &floors;
                    how.base_out = &base;
                } else {
                    how.before = base;
                }
                how.low_edges_as_before = v == 0u;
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
                        bool any = false, higher = false, as_low = false;
                        for (const auto& p : t->polygons) {
                            if (p.area == navigation::WalkArea::None) continue;
                            const Vec3Mm q = t->nearest_on(p, at);
                            if (q.x != at.x || q.z != at.z || std::llabs(q.y - f.y * 128) > 512) continue;
                            any = true;
                            higher = higher || rank(p.area) < rank(f.area);
                            as_low = as_low || rank(p.area) >= rank(f.area);
                        }
                        on_any[v] += any;
                        on_higher[v] += higher;
                        only[v] += higher && !as_low;
                        if (higher && v > 0u && ++shown[v] <= 5u)
                            std::cout << "[LEFT] seed " << seed_ << " way " << v << " chunk " << c.x << ' ' << c.y << ' ' << c.z
                                      << " cell " << i % 128u << ' ' << i / 128u << " height " << f.y << " area "
                                      << static_cast<int>(f.area) << " also low " << as_low << std::endl;
                    }
                }
            }
        }
        std::array<std::size_t, 2> found{};
        for (const auto& [from, to] : asked_) {
            std::array<bool, 2> way{};
            for (std::size_t v = 0; v < 2; ++v) {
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
        for (std::size_t v = 0; v < 2; ++v)
            std::cout << " | " << v << ": polygons " << polygons[v] << " on any " << on_any[v] << " on higher "
                      << on_higher[v] << " only " << only[v] << " ways " << found[v] << " lost " << missing[v];
        std::cout << std::endl;
    }

    std::vector<std::pair<Vec3Mm, Vec3Mm>> asked_;
    std::uint64_t seed_{0};
    WalkCounts& n_;
'''),
])
print('low3-ok')
