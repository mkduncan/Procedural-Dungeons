# pools.py: the test of a pool beside a pillar looks at many places for the pool, and says at which the way is wrong
import pathlib

p = pathlib.Path('tests/islwe_tests/walk_tiles.cpp')
t = p.read_bytes().decode('utf-8')
start = t.index('void a_pool_beside_a_pillar() {')
end = t.index('\n}\n', start) + 3
NL = chr(92) + 'n'
t = t[:start] + '''void a_pool_beside_a_pillar() {
    constexpr AabbMm kPillar{{13'000, 0, 13'000}, {14'000, 20'000, 14'000}};
    for (std::int64_t px = 38; px <= 92; px += 6)
        for (std::int64_t pz = 38; pz <= 92; pz += 6)
            for (const auto& [dx, dz] :
                 std::array<std::array<std::int64_t, 2>, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
                if (std::llabs(px - 53) < 9 && std::llabs(pz - 53) < 9) continue;
                WalkGround g = room_with({kPillar});
                g.water_y_mm = [=, dx = dx, dz = dz](Vec3Mm p) -> std::int64_t {
                    const std::int64_t x = p.x / 256 - px, z = p.z / 256 - pz;
                    for (std::int64_t i = 0; i < 3; ++i)
                        if (x == i * dx && z == i * dz) return p.y + (i == 0 ? 2'000 : 300);
                    return p.y - 1;
                };
                const WalkMesh m = mesh_of(g);
                const WalkWay past = way(m, {4'000, 1'024, 13'500}, {15'500, 1'024, 15'000});
                const bool around = way(m, {13'500, 1'024, 11'500}, {13'500, 1'024, 15'500}).found;
                const bool through = m.find_place({13'500, 1'024, 13'500}, 200, 500, 500).has_value();
                std::cout << "POOL at " << px << "," << pz << " towards " << dx << "," << dz << ": past " << past.found
                          << " around " << around << " through " << through
                          << (past.found && around && !through ? "" : " WRONG") << "NL_";
            }
}
'''.replace('NL_', NL) + t[end:]
if '#include <iostream>' not in t:
    t = t.replace('#include <array>', '#include <array>\n#include <iostream>', 1)
p.write_bytes(t.encode('utf-8'))
