# mesh.py: writes what Recast made round the place of seed 42 that no way leaves
import pathlib
p = pathlib.Path('libs/L4_navigation/src/recast_tiles.cpp')
t = p.read_bytes().decode('utf-8')


def sub(a, b):
    global t
    assert t.count(a) == 1, (t.count(a), a)
    t = t.replace(a, b)


NL = '"' + chr(92) + 'n"'
sub('} // namespace\n\nstd::shared_ptr<const WalkTile> build_walk_tile(', """
constexpr int kX0 = 74, kX1 = 118, kZ0 = 22, kZ1 = 66;
void show_contours(const char* when, const rcContourSet& set) {
    for (int c = 0; c < set.nconts; ++c) {
        const rcContour& k = set.conts[c];
        bool near = false;
        for (int i = 0; i < k.nverts; ++i)
            near |= k.verts[i * 4] >= kX0 && k.verts[i * 4] <= kX1 && k.verts[i * 4 + 2] >= kZ0 && k.verts[i * 4 + 2] <= kZ1;
        for (int i = 0; i < k.nrverts; ++i)
            near |= k.rverts[i * 4] >= kX0 && k.rverts[i * 4] <= kX1 && k.rverts[i * 4 + 2] >= kZ0 && k.rverts[i * 4 + 2] <= kZ1;
        if (!near) continue;
        std::cout << when << " contour " << c << " region " << k.reg << " area " << static_cast<int>(k.area) << " raw " << k.nrverts << ":";
        for (int i = 0; i < k.nverts; ++i)
            std::cout << " (" << k.verts[i * 4] << "," << k.verts[i * 4 + 1] << "," << k.verts[i * 4 + 2] << "|" << (k.verts[i * 4 + 3] & RC_CONTOUR_REG_MASK)
                      << ((k.verts[i * 4 + 3] & RC_BORDER_VERTEX) ? "b" : "") << ((k.verts[i * 4 + 3] & RC_AREA_BORDER) ? "a" : "") << ")";
        std::cout << NL_;
    }
}
void show_regions(const rcCompactHeightfield& chf, int level) {
    for (int z = kZ0; z < kZ1; ++z) {
        std::cout << "z" << z << " ";
        for (int x = kX0; x < kX1; ++x) {
            const rcCompactCell& c = chf.cells[column_of(x + kBorder, z + kBorder)];
            std::string said = ".";
            for (unsigned i = c.index; i < c.index + static_cast<unsigned>(c.count); ++i)
                if (std::abs(chf.spans[i].y - level) < 8) said = std::to_string(chf.spans[i].reg) + (chf.areas[i] == RC_NULL_AREA ? "x" : "");
            said.resize(4, ' ');
            std::cout << said;
        }
        std::cout << NL_;
    }
}
void show_polygons(const rcPolyMesh& mesh) {
    for (int i = 0; i < mesh.npolys; ++i) {
        const unsigned short* p = &mesh.polys[i * 2 * mesh.nvp];
        bool near = false;
        for (int j = 0; j < mesh.nvp && p[j] != RC_MESH_NULL_IDX; ++j)
            near |= mesh.verts[p[j] * 3] >= kX0 && mesh.verts[p[j] * 3] <= kX1 && mesh.verts[p[j] * 3 + 2] >= kZ0 && mesh.verts[p[j] * 3 + 2] <= kZ1;
        if (!near) continue;
        std::cout << "polygon " << i << " region " << mesh.regs[i] << " area " << static_cast<int>(mesh.areas[i]) << ":";
        for (int j = 0; j < mesh.nvp && p[j] != RC_MESH_NULL_IDX; ++j)
            std::cout << " " << p[j] << "(" << mesh.verts[p[j] * 3] << "," << mesh.verts[p[j] * 3 + 1] << "," << mesh.verts[p[j] * 3 + 2] << ")->" << p[mesh.nvp + j];
        std::cout << NL_;
    }
}

} // namespace

std::shared_ptr<const WalkTile> build_walk_tile(""".replace('NL_', NL))
sub('    if (!match_common_edges(*contours) || !rcBuildPolyMesh(', """    const bool look = chunk == ChunkCoord3D{1, -1, 1};
    if (look) {
        std::cout << "== the tile (1,-1,1)" << NL_;
        show_regions(*chf, 82 + kBelow);
        show_contours("before", *contours);
    }
    if (!match_common_edges(*contours)) return nullptr;
    if (look) show_contours("after", *contours);
    if (!rcBuildPolyMesh(""".replace('NL_', NL))
sub('    take_over(field, *chf, *mesh, *detail, *tile);\n', '    if (look) show_polygons(*mesh);\n    take_over(field, *chf, *mesh, *detail, *tile);\n')
sub('#include "islwe/navigation/walk_mesh.hpp"\n', '#include "islwe/navigation/walk_mesh.hpp"\n\n#include <iostream>\n#include <string>\n')
p.write_bytes(t.encode('utf-8'))
