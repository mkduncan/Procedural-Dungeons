"""Experiment for 3.6.0: ask a version of the program about places on its map. Run in a checkout of that version."""
import pathlib
import re

R = pathlib.Path("libs/L4_navigation/src/recast_tiles.cpp")
W = pathlib.Path("tests/islwe_tests/walkers.cpp")

s = R.read_text(encoding="utf-8")
ask_tile = r'''
class Loud : public rcContext {
public:
    explicit Loud(ChunkCoord3D c) : rcContext(true), chunk_(c) {}

protected:
    void doLog(const rcLogCategory category, const char* msg, const int) override {
        if (category == RC_LOG_PROGRESS || std::getenv("ASK_LOG") == nullptr) return;
        std::fprintf(stderr, "[RECAST] %lld,%lld,%lld: %s\n", static_cast<long long>(chunk_.x),
                     static_cast<long long>(chunk_.y), static_cast<long long>(chunk_.z), msg);
    }

private:
    ChunkCoord3D chunk_;
};

void ask_about(const rcCompactHeightfield& chf, const rcContourSet& contours, const rcPolyMesh& mesh, int cx, int cz,
               int level) {
    std::printf("== cells around %d,%d at level %d: region of the floor nearest to it, and its level\n", cx, cz, level);
    std::map<int, int> seen;
    for (int z = std::max(0, cz - 11); z <= std::min(kInner - 1, cz + 11); ++z) {
        std::printf("z%3d ", z);
        for (int x = std::max(0, cx - 11); x <= std::min(kInner - 1, cx + 11); ++x) {
            const rcCompactCell& c = chf.cells[column_of(x + kBorder, z + kBorder)];
            const rcCompactSpan* best = nullptr;
            int area = 0;
            for (unsigned i = c.index; i < c.index + static_cast<unsigned>(c.count); ++i) {
                const rcCompactSpan& f = chf.spans[i];
                if (std::abs(f.y - kBelow - level) > 14) continue;
                if (best == nullptr || std::abs(f.y - kBelow - level) < std::abs(best->y - kBelow - level)) {
                    best = &f;
                    area = chf.areas[i];
                }
            }
            if (best == nullptr) {
                std::printf("       . ");
                continue;
            }
            ++seen[best->reg];
            std::printf(" %3d%c/%3d", best->reg, area == RC_NULL_AREA ? '-' : static_cast<char>('a' + area % 26),
                        best->y - kBelow);
        }
        std::printf("\n");
    }
    for (const auto& [region, here] : seen) {
        int cells = 0, low = 100000, high = -100000, null = 0;
        for (int i = 0; i < chf.spanCount; ++i) {
            if (chf.spans[i].reg != region) continue;
            ++cells;
            null += chf.areas[i] == RC_NULL_AREA;
            low = std::min<int>(low, chf.spans[i].y - kBelow);
            high = std::max<int>(high, chf.spans[i].y - kBelow);
        }
        int polys = 0;
        for (int i = 0; i < mesh.npolys; ++i)
            polys += mesh.regs[i] == region;
        std::printf("region %d: %d cells here, %d in all (%d without area), levels %d to %d, %d polygons", region, here,
                    cells, null, low, high, polys);
        for (int i = 0; i < contours.nconts; ++i)
            if (contours.conts[i].reg == region)
                std::printf(", contour of %d corners (%d before)", contours.conts[i].nverts, contours.conts[i].nrverts);
        std::printf("\n");
    }
    std::printf("regions %d, polygons %d, of several regions %d\n", chf.maxRegions, mesh.npolys,
                static_cast<int>(std::count(mesh.regs, mesh.regs + mesh.npolys, RC_MULTIPLE_REGS)));
}

} // namespace

std::shared_ptr<const WalkTile> build_walk_tile('''
head = "} // namespace\n\nstd::shared_ptr<const WalkTile> build_walk_tile("
assert s.count(head) == 1
s = s.replace(head, ask_tile.lstrip("\n"))
assert s.count("    rcContext ctx(false);\n") == 1
s = s.replace("    rcContext ctx(false);\n", "    Loud ctx(chunk);\n")
calls = re.findall(r"\n    take_over\([^\n]*\n", s)
assert len(calls) == 1, calls
s = s.replace(calls[0], '''
    if (std::getenv("ASK_TILE") != nullptr && chunk == ChunkCoord3D{0, -1, 0}) {
        ask_about(*chf, *contours, *mesh, 65, 21, 73);
        ask_about(*chf, *contours, *mesh, 24, 85, 244);
    }
''' + calls[0].lstrip("\n"))
s = "#include <cstdio>\n#include <cstdlib>\n" + s
R.write_text(s, encoding="utf-8", newline="\n")

t = W.read_text(encoding="utf-8")
ask = r'''
struct Asked {
    std::size_t places{0}, lost{0}, patches{0};
};

// Every cell that a flood of at least 30 gets to must have a polygon that a way can begin on.
void ask_for_places(std::uint64_t seed, const std::map<ChunkCoord3D, WalkFloors>& floors, const WalkMesh& mesh,
                    Asked& n) {
    struct Cell {
        ChunkCoord3D chunk{};
        int x{0}, z{0}, floor{0};
        auto operator<=>(const Cell&) const = default;
    };
    constexpr int kCells = WalkTile::kCells;
    const auto column = [&](const Cell& c) -> const std::vector<navigation::WalkFloor>& {
        return floors.at(c.chunk)[static_cast<std::size_t>(c.z) * kCells + static_cast<std::size_t>(c.x)];
    };
    const auto at = [&](const Cell& c) -> const navigation::WalkFloor& {
        return column(c)[static_cast<std::size_t>(c.floor)];
    };
    const auto steps = [&](const Cell& here, auto&& to) {
        const navigation::WalkFloor& me = at(here);
        for (const auto& [dx, dz] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
            Cell next{here.chunk, here.x + dx, here.z + dz, 0};
            next.chunk.x += floor_div(next.x, kCells);
            next.chunk.z += floor_div(next.z, kCells);
            next.x = (next.x + kCells) % kCells;
            next.z = (next.z + kCells) % kCells;
            for (const int up : {0, -1, 1}) {
                if ((up < 0 && me.y >= 3) || (up > 0 && me.y < 253)) continue;
                next.chunk.y = here.chunk.y + up;
                if (!floors.contains(next.chunk)) continue;
                for (next.floor = 0; next.floor < static_cast<int>(column(next).size()); ++next.floor) {
                    const navigation::WalkFloor& other = at(next);
                    const int y = other.y + 256 * up;
                    if (other.area == WalkArea::None || std::abs(y - me.y) > 3 || other.gate != me.gate ||
                        std::min(y + other.clear, me.y + me.clear) - std::max(y, int{me.y}) < 6) {
                        continue;
                    }
                    to(next);
                }
            }
        }
    };
    const auto feet = [&](const Cell& c) {
        return Vec3Mm{c.chunk.x * kChunkExtentMm + c.x * 256 + 128, c.chunk.y * kChunkExtentMm + at(c).y * 128,
                      c.chunk.z * kChunkExtentMm + c.z * 256 + 128};
    };
    std::set<Cell> seen, lost;
    std::map<Cell, std::size_t> size_of;
    for (const auto& [chunk, columns] : floors) {
        for (int i = 0; i < kCells * kCells; ++i) {
            Cell start{chunk, i % kCells, i / kCells, 0};
            for (; start.floor < static_cast<int>(column(start).size()); ++start.floor) {
                if (at(start).area == WalkArea::None || !seen.insert(start).second) continue;
                std::vector<Cell> reached{start};
                for (std::size_t k = 0; k < reached.size(); ++k) {
                    const Cell here = reached[k];
                    steps(here, [&](const Cell& next) {
                        if (seen.insert(next).second) reached.push_back(next);
                    });
                }
                if (reached.size() < 30u || at(start).gate) continue;
                for (const Cell& c : reached) {
                    ++n.places;
                    if (!mesh.find_places(feet(c), 1'280, 768, 1'536).empty()) continue;
                    lost.insert(c);
                    if (std::getenv("ASK_NEAR") != nullptr) {
                        const Vec3Mm f = feet(c);
                        std::cout << "[NEAR] seed " << seed << " chunk " << c.chunk.x << "," << c.chunk.y << "," << c.chunk.z << " cell " << c.x
                                  << "," << c.z << " level " << at(c).y << " clear " << at(c).clear << ":";
                        for (const WalkPlace& q : mesh.find_places(f, 1'280, 3'000, 6'000))
                            std::cout << " polygon " << q.polygon << " beside " << q.feet_mm.x - f.x << "," << q.feet_mm.z - f.z << " higher by "
                                      << q.feet_mm.y - f.y;
                        std::cout << char(10);
                    }
                    size_of[c] = reached.size();
                }
            }
        }
    }
    n.lost += lost.size();
    std::set<Cell> told;
    for (const Cell& first : lost) {
        if (!told.insert(first).second) continue;
        ++n.patches;
        std::vector<Cell> patch{first};
        std::size_t kept = 0, across = 0, beside = 0;
        int low = 1'000, high = -1'000;
        std::map<int, int> areas;
        for (std::size_t k = 0; k < patch.size(); ++k) {
            const Cell here = patch[k];
            low = std::min<int>(low, at(here).y);
            high = std::max<int>(high, at(here).y);
            ++areas[static_cast<int>(at(here).area)];
            steps(here, [&](const Cell& next) {
                if (next.chunk.y != here.chunk.y) ++across;
                else if (next.chunk != here.chunk) ++beside;
                if (!lost.contains(next)) {
                    ++kept;
                } else if (next.chunk == here.chunk && told.insert(next).second) {
                    patch.push_back(next);
                }
            });
        }
        const Vec3Mm p = feet(first);
        std::cout << "[LOST] seed " << seed << " chunk " << first.chunk.x << "," << first.chunk.y << "," << first.chunk.z
                  << " cell " << first.x << "," << first.z << " at (" << p.x << "," << p.y << "," << p.z << "): "
                  << patch.size() << " cells, levels " << low << " to " << high << ", flood of " << size_of[first] << ", "
                  << kept << " steps to cells that are kept, " << across << " over the face above or below, " << beside
                  << " over a side, areas";
        for (const auto& [a, count] : areas)
            std::cout << " " << a << ":" << count;
        std::cout << "\n";
    }
}

void ask_for_two_places(const WalkMesh& mesh, Vec3Mm a, Vec3Mm b) {
    const auto text = [](Vec3Mm p) {
        return "(" + std::to_string(p.x) + "," + std::to_string(p.y) + "," + std::to_string(p.z) + ")";
    };
    for (const Vec3Mm p : {a, b}) {
        std::cout << "== place " << text(p) << "\n";
        for (const auto& [who, side, up, down] :
             {std::tuple{"start", 1'280, 768, 1'536}, std::tuple{"goal", 1'536, 3'072, 6'144},
              std::tuple{"wide", 6'000, 6'000, 6'000}}) {
            const auto places = mesh.find_places(p, side, up, down);
            std::cout << "  as " << who << ": " << places.size() << " polygons";
            for (const WalkPlace& q : places)
                std::cout << ", " << q.chunk.x << "," << q.chunk.y << "," << q.chunk.z << " number " << q.polygon << " at "
                          << text(q.feet_mm);
            std::cout << "\n";
        }
    }
    for (const auto& [from, to] : {std::pair{a, b}, std::pair{b, a}}) {
        WalkQuery q;
        q.start_mm = from;
        q.goal_mm = to;
        const auto w = mesh.find_way(q);
        std::cout << "way from " << text(from) << " to " << text(to) << ": " << (w.found ? "found" : "NOT FOUND") << ", "
                  << w.nodes << " polygons, " << w.feet_mm.size() << " corners"
                  << (w.feet_mm.empty() ? std::string{} : ", ends at " + text(w.feet_mm.back())) << "\n";
    }
}

} // namespace

void walkers('''
head = "} // namespace\n\nvoid walkers("
assert t.count(head) == 1
t = t.replace(head, ask.lstrip("\n"))
old = '    compare_with_flood("seed "'
assert t.count(old) == 1
t = t.replace(old, '''    static Asked asked;
    if (std::getenv("ASK_TILE") != nullptr)
        ask_for_two_places(mesh, {16'768, -23'424, 5'504}, {6'272, -1'536, 21'888});
    ask_for_places(seed, floors, mesh, asked);
    std::cout << "[ASKED] up to seed " << seed << ": " << asked.places << " places, " << asked.lost << " without a polygon, in "
              << asked.patches << " patches" << std::endl;
''' + old)
# The two functions that the answer needs stand before the one that calls them.
start = t.index("struct Asked {")
end = t.index("} // namespace\n\nvoid walkers(")
block = t[start:end]
t = t[:start] + t[end:]
at = t.index("void flood_of_the_world(")
t = t[:at] + block + t[at:]
t = t.replace("        Hunt(s, n).run();\n", '        if (std::getenv("ASK") == nullptr) Hunt(s, n).run();\n')
t = "#include <cstdlib>\n#include <tuple>\n" + t
W.write_text(t, encoding="utf-8", newline="\n")
H = pathlib.Path("libs/L4_navigation/include/islwe/navigation/walk_mesh.hpp")
h = H.read_text(encoding="utf-8")
old = "    [[nodiscard]] std::vector<WalkPlace> find_places("
assert h.count(old) == 1
H.write_text(h.replace(old, "public:\n" + old), encoding="utf-8", newline="\n")
print("patched")
