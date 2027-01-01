import pathlib
import sys


def sub(path, pairs):
    p = pathlib.Path(path)
    t = p.read_bytes().decode('utf-8')
    for a, b in pairs:
        assert t.count(a) == 1, (path, t.count(a), a[:80])
        t = t.replace(a, b)
    p.write_bytes(t.encode('utf-8'))


NL = chr(92) + 'n'
sub('tests/islwe_tests/walk_tiles.cpp', [("        if (!w.found) {\n            n.wrong +=", """        if (!w.found) {
            const Cell& odd = w.nodes < 20u ? a : b;
            std::cout << "the place " << text_of(feet(odd)) << NL_;
            for (int dz = -12; dz <= 12; ++dz) {
                for (int dx = -14; dx <= 14; ++dx) {
                    Cell c{odd.chunk, odd.x + dx, odd.z + dz, 0};
                    c.chunk.x += floor_div(c.x, kCells);
                    c.chunk.z += floor_div(c.z, kCells);
                    c.x = (c.x + kCells) % kCells;
                    c.z = (c.z + kCells) % kCells;
                    std::string said = "    .   ";
                    if (floors.contains(c.chunk)) {
                        for (const WalkFloor& f : column(c)) {
                            if (std::abs(f.y - at(odd).y) > 12) continue;
                            said = std::to_string(f.y - at(odd).y) + "/" + std::to_string(std::min(int{f.clear}, 99)) + (f.area == WalkArea::None ? "x" : (f.gate ? "g" : ""));
                            if (way(mesh, {c.chunk.x * kChunkExtentMm + c.x * 256 + 128, c.chunk.y * kChunkExtentMm + f.y * 128, c.chunk.z * kChunkExtentMm + c.z * 256 + 128}, to).found) said += "+";
                            said.resize(8, ' ');
                        }
                    }
                    std::cout << said;
                }
                std::cout << NL_;
            }
            n.wrong +=""".replace('NL_', '"' + NL + '"'))])
p = pathlib.Path('tests/islwe_tests/walk_tiles.cpp')
t = p.read_bytes().decode('utf-8')
if '#include <iostream>' not in t:
    p.write_bytes(t.replace('#include <array>\n', '#include <array>\n#include <iostream>\n', 1).encode('utf-8'))
if sys.argv[1] != 'look':
    sys.exit()
sub('tests/islwe_tests/drawn_is_solid.cpp', [("            if (went_through) {\n", """            if (went_through) {
                const Vec3Mm zero = room.global({0.0f, 0.0f, 0.0f});
                const auto& body = room.st.authoritative_character_body().pos;
                std::cout << "through: floor " << floor << " feet at the start " << *feet << " way " << dx << "," << dz << " now at "
                          << static_cast<double>(body.x_mm - zero.x) * 0.001 << "," << static_cast<double>(body.y_mm - zero.y) * 0.001 << ","
                          << static_cast<double>(body.z_mm - zero.z) * 0.001 << " triangles " << part.triangles.size() << NL_;
                for (const auto& other : room.parts)
                    if (other.low[0] < part.high[0] + 0.3f && other.high[0] > part.low[0] - 0.3f && other.low[2] < part.high[2] + 0.3f &&
                        other.high[2] > part.low[2] - 0.3f)
                        std::cout << "  part " << at(other.low) << " to " << at(other.high) << " material " << other.material << " triangles " << other.triangles.size() << NL_;
                for (const auto& c : room.plan->prop_colliders) {
                    const float hx = static_cast<float>(c.half_extents_mm.x) * 0.001f, hz = static_cast<float>(c.half_extents_mm.z) * 0.001f;
                    const float bx = static_cast<float>(c.local_mm.x) * 0.001f, bz = static_cast<float>(c.local_mm.z) * 0.001f;
                    if (bx - hx < part.high[0] + 0.3f && bx + hx > part.low[0] - 0.3f && bz - hz < part.high[2] + 0.3f && bz + hz > part.low[2] - 0.3f)
                        std::cout << "  body at " << bx << "," << static_cast<float>(c.local_mm.y) * 0.001f << "," << bz << " half " << hx << ","
                                  << static_cast<float>(c.half_extents_mm.y) * 0.001f << "," << hz << " shape " << static_cast<int>(c.shape) << NL_;
                }
                for (const auto& e : room.st.snapshot_entities())
                    if (std::hypot(room.local(e.pos_mm)[0] - mid[0], room.local(e.pos_mm)[2] - mid[2]) < 2.0f) std::cout << "  " << e.name << " at " << at(room.local(e.pos_mm)) << NL_;
""".replace('NL_', '"' + NL + '"'))])
sub('tests/islwe_tests/air_and_flame.cpp', [
    ("        CHECK(hit.hit_rock);\n", """        {
            const auto& at = g.st->authoritative_character_body().pos;
            std::cout << "hammer in " << name_of(g.room) << ": rock " << hit.hit_rock << " prop " << hit.hit_prop << " enemy " << hit.hit_enemy
                      << " crystal " << hit.hit_crystal << " windup " << hit.pending_windup << " distance " << hit.distance_m << " " << hit.report
                      << " | eye " << g.p.lx << "," << g.p.ly << "," << g.p.lz << " feet " << at.y_mm - g.room.y * kChunkExtentMm
                      << " floor " << g.st->ensure_plan(g.room.x, g.room.y, g.room.z)->floor_ly << " rock under the eye "
                      << g.st->eval_local_sdf(g.p.lx, g.p.ly - 1.7f, g.p.lz) << NL_;
            for (const auto& e : g.st->snapshot_entities())
                if (apart_m(e.pos_mm, {at.x_mm, at.y_mm, at.z_mm}) < 4.0) std::cout << "  " << e.name << " " << apart_m(e.pos_mm, {at.x_mm, at.y_mm, at.z_mm}) << NL_;
        }
        CHECK(hit.hit_rock);
""".replace('NL_', '"' + NL + '"')),
    ("    void fill(std::int64_t o2_permille, std::int64_t ch4_permille, const std::function<bool(int, int, int)>& in) {\n",
     """    void look_for_cells() const {
        if (w.Hcal.gas_grids.contains(room)) return;
        std::cout << "no cells of air in " << name_of(room) << ", player in " << name_of(st->origin_chunk()) << ", chambers "
                  << w.Hcal.chambers.size() << ", grids " << w.Hcal.gas_grids.size() << ", tier "
                  << (w.Rcal.regions.contains(room) ? static_cast<int>(w.Rcal.regions.at(room).tier) : -1) << NL_;
        for (const auto& c : w.Hcal.chambers)
            if (c.chunk == room) std::cout << "  has a chamber" << NL_;
        for (const auto& [c, g] : w.Hcal.gas_grids)
            std::cout << "  cells in " << name_of(c) << NL_;
    }
    void fill(std::int64_t o2_permille, std::int64_t ch4_permille, const std::function<bool(int, int, int)>& in) {
        look_for_cells();
""".replace('NL_', '"' + NL + '"')),
    ("    g.step(40);\n    const auto plan = g.st->ensure_plan(room->x, room->y, room->z);\n",
     "    g.step(40);\n    g.look_for_cells();\n    const auto plan = g.st->ensure_plan(room->x, room->y, room->z);\n"),
])
