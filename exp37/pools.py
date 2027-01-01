# pools.py: the test of a pool beside a pillar looks at many places for the pool, and says at which the way is wrong
import pathlib

p = pathlib.Path('tests/islwe_tests/walk_tiles.cpp')
t = p.read_bytes().decode('utf-8')
start = t.index('void a_pool_beside_a_pillar() {')
end = t.index('\n}\n', start) + 3
NL = chr(92) + 'n'
t = t[:start] + '''void a_pool_beside_a_pillar() {
    for (const std::int64_t at : {53, 64})
        for (const std::int64_t wide : {1, 2, 3}) {
            const AabbMm post{{at * 256, 0, at * 256}, {(at + wide) * 256, 20'000, (at + wide) * 256}};
            const std::int64_t mid = at * 256 + wide * 128, off = wide * 128 + 900;
            for (std::int64_t px = at - 15; px <= at + 15; px += 5)
                for (std::int64_t pz = at - 15; pz <= at + 15; pz += 5)
                    for (const auto& [dx, dz] :
                         std::array<std::array<std::int64_t, 2>, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
                        if (px == at && pz == at) continue;
                        WalkGround g = room_with({post});
                        g.water_y_mm = [=, dx = dx, dz = dz](Vec3Mm p) -> std::int64_t {
                            const std::int64_t x = p.x / 256 - px, z = p.z / 256 - pz;
                            for (std::int64_t i = 0; i < 3; ++i)
                                if (x == i * dx && z == i * dz) return p.y + (i == 0 ? 2'000 : 300);
                            return p.y - 1;
                        };
                        const WalkMesh m = mesh_of(g);
                        const WalkWay past = way(m, {4'000, 1'024, mid}, {28'000, 1'024, mid + 1'500});
                        const bool around = way(m, {mid, 1'024, mid - off}, {mid, 1'024, mid + off}).found;
                        const bool through = m.find_place({mid, 1'024, mid}, 200, 500, 500).has_value();
                        std::cout << "POOL post " << at << " wide " << wide << ", at " << px << "," << pz << " towards "
                                  << dx << "," << dz << ": past " << past.found << " around " << around << " through "
                                  << through << (past.found && around && !through ? "" : " WRONG") << "NL_";
                    }
        }
}
'''.replace('NL_', NL) + t[end:]
if '#include <iostream>' not in t:
    t = t.replace('#include <array>', '#include <array>\n#include <iostream>', 1)
p.write_bytes(t.encode('utf-8'))
