"""s_low.py <root>: the edge of low places, for the slopes branch. Exact outlines; places one cell wide grow by a cell."""
import sys
root = sys.argv[1] + '/'
def edit(p, pairs):
    s = open(root + p, encoding='utf-8', newline='').read()
    for a, b in pairs:
        assert s.count(a) == 1, (p, s.count(a), a[:120])
        s = s.replace(a, b)
    open(root + p, 'w', encoding='utf-8', newline='').write(s)
edit('libs/L4_navigation/src/recast_tiles.cpp', [
('#include <algorithm>\n#include <bitset>\n', '#include <algorithm>\n#include <array>\n#include <bitset>\n'),
('#include <map>\n#include <tuple>\n', '#include <map>\n#include <optional>\n#include <set>\n#include <tuple>\n'),
('''// A region of one or two cells can have a contour of fewer than three corners. It gets no polygon then, and ways that
// lead over it would be missing. So it becomes a part of a region beside it. Returns whether there was one.
bool give_away_tiny_regions(rcCompactHeightfield& chf, const rcContourSet& contours) {
    const auto inside = [](std::uint16_t region) { return region != 0u && (region & RC_BORDER_REG) == 0u; };
''', '''// How low a creature must be there: 0 upright, 1 crouched, 2 crawling
constexpr int lowness(std::uint8_t area) noexcept {
    const auto a = static_cast<WalkArea>(area & (kGateBit - 1u));
    return a == WalkArea::Crawl ? 2 : a == WalkArea::Crouch ? 1 : 0;
}

struct RegionCell {
    int column{0};
    unsigned span{0};
};

constexpr bool inside(std::uint16_t region) noexcept {
    return region != 0u && (region & RC_BORDER_REG) == 0u;
}

// A low region takes the higher cells beside it, as long as the higher ground around each stays in one piece.
bool widen_low_region(rcCompactHeightfield& chf, std::uint16_t region, const std::vector<RegionCell>& cells) {
    const std::uint8_t area = chf.areas[cells.front().span];
    const auto beside = [&](const RegionCell& c, std::size_t d) -> std::optional<RegionCell> {
        const int con = rcGetCon(chf.spans[c.span], static_cast<int>(d));
        if (con == RC_NOT_CONNECTED) return std::nullopt;
        const int to = c.column + kStepX[d] + kStepZ[d] * kWidth;
        return RegionCell{to, chf.cells[to].index + static_cast<unsigned>(con)};
    };
    const auto higher = [&](const std::optional<RegionCell>& c) {
        return c && inside(chf.spans[c->span].reg) && lowness(chf.areas[c->span]) < lowness(area);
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
            // Its neighbours in turn, and whether the cell at the corner joins each to the next one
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

// A region one cell wide can have a contour of fewer than three corners. It gets no polygon then, and ways that lead
// over it would be missing. So it becomes a part of a region beside it. A creature could walk upright where it does not
// fit if that one was higher; then the region first gets wider, once. Returns whether there was a region without one.
bool give_away_tiny_regions(rcCompactHeightfield& chf, const rcContourSet& contours, std::set<std::uint16_t>& widened) {
'''),
('''    struct Cell {
        int column{0};
        unsigned span{0};
    };
    std::map<std::uint16_t, std::vector<Cell>> tiny;
''', '''    using Cell = RegionCell;
    std::map<std::uint16_t, std::vector<Cell>> tiny;
'''),
('''        std::uint16_t best = 0;
        for (const auto& [r, b] : beside) {
''', '''        const int low = lowness(chf.areas[cells.front().span]);
        const bool all_higher =
            std::all_of(beside.begin(), beside.end(), [&](const auto& b) { return lowness(b.second.area) < low; });
        if (all_higher && widened.insert(region).second && widen_low_region(chf, region, cells)) {
            any = true;
            continue;
        }
        std::uint16_t best = 0;
        for (const auto& [r, b] : beside) {
            if (!all_higher && lowness(b.area) < low) continue;
'''),
('''// leads from one to the other. So both get the corners of both. False: no memory
''', '''// leads from one to the other. So both get the corners of both. Between higher and lower ground they get all corners of
// the cells, so that nobody walks upright a step into a low place. False: no memory
'''),
('''    for (int c = 0; c < contours.nconts; ++c) {
        rcContour& contour = contours.conts[c];
        std::vector<int> verts;
        for (int i = 0; i < contour.nverts; ++i) {
            const int* v = &contour.verts[i * 4];
            verts.insert(verts.end(), v, v + 4);
            const auto others = corners.find({region_of(v), contour.reg});
''', '''    std::map<int, int> low;
    for (int c = 0; c < contours.nconts; ++c)
        low[contours.conts[c].reg] = lowness(contours.conts[c].area);
    for (int c = 0; c < contours.nconts; ++c) {
        rcContour& contour = contours.conts[c];
        std::vector<int> verts;
        for (int i = 0; i < contour.nverts; ++i) {
            const int* v = &contour.verts[i * 4];
            verts.insert(verts.end(), v, v + 4);
            if (const auto other = low.find(region_of(v)); other != low.end() && other->second != low[contour.reg]) {
                const int* to = &contour.verts[(i + 1) % contour.nverts * 4];
                const std::vector<Corner> points = between(contour.reg, v, to);
                for (std::size_t k = 0; k < points.size(); ++k) {
                    const Corner& at = points[k];
                    const Corner a = k > 0u ? points[k - 1u] : Corner{v[0], v[1], v[2]};
                    const Corner b = k + 1u < points.size() ? points[k + 1u] : Corner{to[0], to[1], to[2]};
                    if ((a.x == at.x && b.x == at.x) || (a.z == at.z && b.z == at.z)) continue; // On a straight edge
                    verts.insert(verts.end(), {at.x, at.y, at.z, v[3] & ~RC_BORDER_VERTEX});
                }
                continue;
            }
            const auto others = corners.find({region_of(v), contour.reg});
'''),
('''    while (give_away_tiny_regions(*chf, *contours)) {
''', '''    std::set<std::uint16_t> widened;
    while (give_away_tiny_regions(*chf, *contours, widened)) {
'''),
])
edit('tests/islwe_tests/walk_tiles.cpp', [
('''// A tile that is built again from the rock it kept is the same as a new one.
void a_change_of_one_tile() {
''', '''// No cell of a low place lies on a polygon of higher ground, and nobody loses a way round it.
void edges_of_low_places() {
    struct Cells { // From one cell to another
        int x0{0}, z0{0}, x1{0}, z1{0};
    };
    std::vector<Cells> stairs, wedge;
    for (int i = 0; i < 12; ++i) {
        stairs.push_back({50 + i, 50 + i, 52 + i, 51 + i});
        wedge.push_back({50 + i, 50, 51 + i, 51 + i * 3 / 4});
    }
    // A ceiling 6 cells (crawl) or 11 cells (crouch) above the floor, over these cells
    std::vector<std::pair<std::string, std::vector<Cells>>> cases{
        {"one cell", {{64, 64, 65, 65}}},          {"a strip along x", {{50, 64, 70, 65}}},
        {"a strip along z", {{64, 50, 65, 70}}},   {"steps", stairs},
        {"a wedge", wedge},                        {"a ring", {{50, 50, 60, 51}, {50, 59, 60, 60}, {50, 50, 51, 60}, {59, 50, 60, 60}}},
        {"two strips", {{50, 64, 70, 65}, {50, 66, 70, 67}}},
    };
    for (int x = 9; x < 13; ++x)
        cases.push_back({"beside a wall to " + std::to_string(x), {{7, 40, x, 70}}});
    std::size_t low_cells = 0;
    for (const auto& [what, cells] : cases) {
        for (const int height : {6, 11}) {
            std::vector<AabbMm> blocks;
            for (const Cells& c : cells)
                blocks.push_back({{c.x0 * 256, 1'024 + height * 128, c.z0 * 256}, {c.x1 * 256, 20'000, c.z1 * 256}});
            WalkFloors floors;
            const auto t = build_walk_tile(kHere, room_with(blocks), {.floors_out = &floors});
            const auto low = [](WalkArea a) { return a == WalkArea::Crawl ? 2 : a == WalkArea::Crouch ? 1 : 0; };
            std::size_t higher = 0, left_out = 0;
            for (int i = 0; i < static_cast<int>(floors.size()); ++i) {
                const Vec3Mm at{i % 128 * 256 + 128, 0, i / 128 * 256 + 128};
                for (const WalkFloor& f : floors[static_cast<std::size_t>(i)]) {
                    if (low(f.area) == 0) continue;
                    ++low_cells;
                    bool there = false;
                    for (const WalkTile::Polygon& p : t->polygons) {
                        const Vec3Mm q = t->nearest_on(p, at);
                        if (p.area == WalkArea::None || q.x != at.x || q.z != at.z) continue;
                        there = true;
                        higher += low(p.area) < low(f.area) ? 1u : 0u;
                    }
                    left_out += there ? 0u : 1u;
                }
            }
            const std::string which = "4.61 " + what + ", " + std::to_string(height) + " cells high: ";
            CHECK_MSG(higher == 0u && left_out == 0u, which + std::to_string(higher) + " low cells on higher ground, " +
                                                          std::to_string(left_out) + " on none");
            WalkMesh m;
            m.set_tile(t);
            WalkQuery q;
            q.start_mm = {5'000, 1'024, 5'000};
            q.may_crouch = q.may_crawl = false;
            for (const Vec3Mm goal : {Vec3Mm{27'000, 1'024, 27'000}, Vec3Mm{27'000, 1'024, 5'000}, Vec3Mm{5'000, 1'024, 27'000}}) {
                q.goal_mm = goal;
                CHECK_MSG(m.find_way(q).found, which + "no way round it to " + text_of(goal));
            }
        }
    }
    CHECK_MSG(low_cells > 400u, "4.61 low cells: " + std::to_string(low_cells));

    // A low cell in the middle of a way three cells wide leaves a way past it on both sides.
    for (const int height : {6, 11}) {
        const WalkMesh m = mesh_of(room_with({{{12'800, 0, 0}, {19'200, 20'000, 15'360}},
                                              {{12'800, 0, 17'152}, {19'200, 20'000, 40'000}},
                                              {{16'128, 1'024 + height * 128, 16'128}, {16'384, 20'000, 16'384}}}));
        WalkQuery q;
        q.start_mm = {4'000, 1'024, 16'256};
        q.goal_mm = {28'000, 1'024, 16'256};
        q.may_crouch = q.may_crawl = false;
        CHECK_MSG(m.find_way(q).found, "4.61 past a low cell in a narrow way, " + std::to_string(height));
    }
}

// A tile that is built again from the rock it kept is the same as a new one.
void a_change_of_one_tile() {
'''),
])
s = open(root + 'tests/islwe_tests/walk_tiles.cpp', encoding='utf-8', newline='').read()
i = s.rindex('    a_change_of_one_tile();\n')
s = s[:i] + '    edges_of_low_places();\n' + s[i:]
open(root + 'tests/islwe_tests/walk_tiles.cpp', 'w', encoding='utf-8', newline='').write(s)
edit('tests/islwe_tests/walkers.cpp', [
('''    std::size_t same{0};      // the same as a new one
''', '''    std::size_t same{0};      // the same as a new one
    std::size_t low{0};       // Cells of low places,
    std::size_t higher{0};    // and those that lie on a polygon of higher ground
'''),
('''        check_tiles();
''', '''        check_tiles();
        check_low_places();
'''),
('''    std::uint64_t seed_{0};
    WalkCounts& n_;
''', '''    // Nobody walks upright where they do not fit: no low cell lies on a polygon of higher ground.
    void check_low_places() {
        const auto low = [](WalkArea a) { return a == WalkArea::Crawl ? 2 : a == WalkArea::Crouch ? 1 : 0; };
        for (const ChunkCoord3D c : st_.walk_mesh().chunks()) {
            WalkFloors floors;
            runtime::WalkTileBuild how;
            how.floors_out = &floors;
            const auto t = st_.build_walk_tile(st_.walk_ground_of(c), how);
            for (std::int64_t i = 0; i < static_cast<std::int64_t>(floors.size()); ++i) {
                const Vec3Mm at{i % 128 * 256 + 128, 0, i / 128 * 256 + 128};
                for (const navigation::WalkFloor& f : floors[static_cast<std::size_t>(i)]) {
                    if (low(f.area) == 0) continue;
                    ++n_.low;
                    const bool on_higher = std::ranges::any_of(t->polygons, [&](const auto& p) {
                        if (p.area == WalkArea::None || low(p.area) >= low(f.area)) return false;
                        const Vec3Mm q = t->nearest_on(p, at);
                        return q.x == at.x && q.z == at.z && std::llabs(q.y - f.y * 128) <= 512;
                    });
                    if (!on_higher) continue;
                    ++n_.higher;
                    if (n_.higher <= 20u)
                        n_.wrong += "\\n  seed " + std::to_string(seed_) + ": low cell " + std::to_string(i % 128) + "," +
                                    std::to_string(i / 128) + " of " + text_of(corner_of(c)) + " on higher ground";
                }
            }
        }
    }

    std::uint64_t seed_{0};
    WalkCounts& n_;
'''),
('''    CHECK_MSG(n.rebuilt > 0u && n.same == n.rebuilt, "4.52 changed tiles: " + summary + n.wrong);
''', '''    CHECK_MSG(n.rebuilt > 0u && n.same == n.rebuilt, "4.52 changed tiles: " + summary + n.wrong);
    CHECK_MSG(n.low > 0u && n.higher == 0u, "4.61 " + std::to_string(n.higher) + " of " + std::to_string(n.low) +
                                                " low cells on higher ground" + n.wrong);
'''),
('''        std::to_string(n.rebuilt) + " changed tiles as new ones";
''', '''        std::to_string(n.rebuilt) + " changed tiles as new ones, " + std::to_string(n.higher) + " of " +
        std::to_string(n.low) + " low cells on higher ground";
'''),
])
print('ok')
