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
    int low_edges{0}; // Experiment. 1: outline exact, thin ones wider. 2: all wider by two cells where the rest stays in one piece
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
        if (how.low_edges == 2) widen_low_places();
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
            for (std::size_t i = 0; i < floors_.size(); ++i) {
                if (floors_[i].area != WalkArea::Walk && floors_[i].area != WalkArea::Crouch) continue;
                if (want[i] <= rank(floors_[i])) continue;
                const auto higher = [&](int f) {
                    return f >= 0 && floors_[static_cast<std::size_t>(f)].area != WalkArea::None &&
                           rank(floors_[static_cast<std::size_t>(f)]) < want[i];
                };
                std::array<bool, 4> to_next{};
                for (std::size_t d = 0; d < 4; ++d) {
                    const int one = floors_[i].beside[d], two = floors_[i].beside[(d + 1u) & 3u];
                    if (!higher(one) || !higher(two)) continue;
                    const int corner = floors_[static_cast<std::size_t>(one)].beside[(d + 1u) & 3u];
                    to_next[d] = higher(corner) && corner == floors_[static_cast<std::size_t>(two)].beside[d];
                }
                int pieces = 0;
                for (std::size_t d = 0; d < 4; ++d)
                    pieces += higher(floors_[i].beside[d]) && !to_next[(d + 3u) & 3u] ? 1 : 0;
                if (pieces <= 1) floors_[i].area = want[i] == 2 ? WalkArea::Crawl : WalkArea::Crouch;
            }
        }
    }

    const WalkGround& ground_;
    Vec3Mm origin_{};
'''),
('''constexpr std::uint8_t area_number(const Floor& f) noexcept {
    return f.area == WalkArea::None
               ? std::uint8_t{RC_NULL_AREA}
               : static_cast<std::uint8_t>(static_cast<std::uint8_t>(f.area) | (f.gate ? kGateBit : std::uint8_t{0}));
}
''','''constexpr std::uint8_t area_number(const Floor& f) noexcept {
    return f.area == WalkArea::None
               ? std::uint8_t{RC_NULL_AREA}
               : static_cast<std::uint8_t>(static_cast<std::uint8_t>(f.area) | (f.gate ? kGateBit : std::uint8_t{0}));
}

// How low a creature must be there: 0 upright, 1 crouched, 2 crawling
constexpr int lowness(std::uint8_t area) noexcept {
    const auto a = static_cast<WalkArea>(area & (kGateBit - 1u));
    return a == WalkArea::Crawl ? 2 : a == WalkArea::Crouch ? 1 : 0;
}

struct RegionCell {
    int column{0};
    unsigned span{0};
};

// A low place one cell wide has no contour, and as a part of the higher ground beside it creatures would walk upright
// where they do not fit. It takes the cells beside it, as long as the higher ground around each stays in one piece.
bool widen_low_region(rcCompactHeightfield& chf, std::uint16_t region, const std::vector<RegionCell>& cells) {
    const std::uint8_t area = chf.areas[cells.front().span];
    const auto beside = [&](const RegionCell& c, std::size_t d) -> std::optional<RegionCell> {
        const int con = rcGetCon(chf.spans[c.span], static_cast<int>(d));
        if (con == RC_NOT_CONNECTED) return std::nullopt;
        const int to = c.column + kStepX[d] + kStepZ[d] * kWidth;
        return RegionCell{to, chf.cells[to].index + static_cast<unsigned>(con)};
    };
    const auto higher = [&](const std::optional<RegionCell>& c) {
        return c && chf.spans[c->span].reg != 0u && (chf.spans[c->span].reg & RC_BORDER_REG) == 0u &&
               lowness(chf.areas[c->span]) < lowness(area);
    };
    bool any = false;
    for (const RegionCell& cell : cells) {
        for (std::size_t d = 0; d < 4; ++d) {
            const std::optional<RegionCell> taken = beside(cell, d);
            if (!higher(taken) || ((chf.areas[taken->span] ^ area) & kGateBit) != 0u) continue;
            const rcCompactCell& c = chf.cells[taken->column];
            if (std::any_of(&chf.spans[c.index], &chf.spans[c.index] + c.count,
                            [&](const rcCompactSpan& s) { return s.reg == region; }))
                continue;
            std::array<bool, 4> is_higher{}, to_next{};
            for (std::size_t k = 0; k < 4; ++k) {
                const std::optional<RegionCell> one = beside(*taken, k), two = beside(*taken, (k + 1u) & 3u);
                is_higher[k] = higher(one);
                if (!is_higher[k] || !higher(two)) continue;
                const std::optional<RegionCell> corner = beside(*one, (k + 1u) & 3u), same = beside(*two, k);
                to_next[k] = higher(corner) && same && same->span == corner->span;
            }
            int pieces = 0;
            for (std::size_t k = 0; k < 4; ++k)
                pieces += is_higher[k] && !to_next[(k + 3u) & 3u] ? 1 : 0;
            if (pieces > 1) continue;
            chf.spans[taken->span].reg = region;
            chf.areas[taken->span] = area;
            any = true;
        }
    }
    return any;
}
'''),
('''bool give_away_tiny_regions(rcCompactHeightfield& chf, const rcContourSet& contours) {
''','''bool give_away_tiny_regions(rcCompactHeightfield& chf, const rcContourSet& contours, bool keep_low) {
'''),
('''    struct Cell {
        int column{0};
        unsigned span{0};
    };
    std::map<std::uint16_t''','''    using Cell = RegionCell;
    std::map<std::uint16_t'''),
('''        std::uint16_t best = 0;
        for (const auto& [r, b] : beside) {
''','''        std::uint16_t best = 0;
        const int low = lowness(chf.areas[cells.front().span]);
        if (keep_low && low > 0 &&
            std::none_of(beside.begin(), beside.end(), [&](const auto& b) { return lowness(b.second.area) >= low; }) &&
            widen_low_region(chf, region, cells)) {
            any = true;
            continue;
        }
        for (const auto& [r, b] : beside) {
            if (keep_low && lowness(b.area) < low &&
                std::any_of(beside.begin(), beside.end(), [&](const auto& o) { return lowness(o.second.area) >= low; }))
                continue;
'''),
('''    while (give_away_tiny_regions(*chf, *contours)) {
''','''    while (give_away_tiny_regions(*chf, *contours, how.low_edges == 1)) {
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
('''    if (!match_common_edges(*contours) ||''','''    if (!match_common_edges(*contours, how.low_edges == 1) ||'''),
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
        std::array<std::size_t, 3> polygons{}, on_higher{}, on_any{}, missing{}, only{}, shown{};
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
                                      << static_cast<int>(f.area) << " also low " << as_low << '
';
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
                      << on_higher[v] << " only " << only[v] << " ways " << found[v] << " lost " << missing[v];
        std::cout << std::endl;
    }

    std::vector<std::pair<Vec3Mm, Vec3Mm>> asked_;
    std::uint64_t seed_{0};
    WalkCounts& n_;
'''),
])
print('low2-ok')
