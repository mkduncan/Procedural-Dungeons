# cutmap.py: writes the walkable ground of one tile of seed 42 as letters
import pathlib
p = pathlib.Path('libs/L4_navigation/src/recast_tiles.cpp')
t = p.read_bytes().decode('utf-8')
NL = '"' + chr(92) + 'n"'


def sub(a, b):
    global t
    assert t.count(a) == 1, (t.count(a), a)
    t = t.replace(a, b.replace('NL_', NL))


sub('    if (!match_common_edges(*contours) || !rcBuildPolyMesh(', """    if (chunk == ChunkCoord3D{1, -1, 1} && !std::ifstream("/tmp/tile.txt").good()) {
        std::ofstream file("/tmp/tile.txt");
        for (int z = 0; z < kInner; ++z) {
            for (int x = 0; x < kInner; ++x) {
                const rcCompactCell& c = chf->cells[column_of(x + kBorder, z + kBorder)];
                char said = '.';
                int best = 14;
                for (unsigned i = c.index; i < c.index + static_cast<unsigned>(c.count); ++i) {
                    const int off = std::abs(static_cast<int>(chf->spans[i].y) - (88 + kBelow));
                    if (off >= best || chf->areas[i] == RC_NULL_AREA) continue;
                    best = off;
                    said = (chf->areas[i] & 7) == 1 ? '#' : 's';
                }
                file << said;
            }
            file << NL_;
        }
    }
    if (!match_common_edges(*contours) || !rcBuildPolyMesh(""")
sub('#include "islwe/navigation/walk_mesh.hpp"\n', '#include "islwe/navigation/walk_mesh.hpp"\n\n#include <cstdlib>\n#include <fstream>\n#include <string>\n')
p.write_bytes(t.encode('utf-8'))
