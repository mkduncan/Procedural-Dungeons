# pools.py: the test of a pool beside a pillar looks at many grounds, and says on which the map is wrong
import pathlib

p = pathlib.Path('tests/islwe_tests/walk_tiles.cpp')
t = p.read_bytes().decode('utf-8')
start = t.index('void a_pool_beside_a_pillar() {')
end = t.index(chr(10) + '}' + chr(10), start) + 3
NL = chr(92) + 'n'
t = t[:start] + r"""void a_pool_beside_a_pillar() {
    const auto look = [](const std::string& name, std::int64_t px, std::int64_t pz, auto&& kind) {
        WalkGround g = room_with({});
        g.water_y_mm = [&](Vec3Mm p) -> std::int64_t {
            const char c = kind(p.x / 256, p.z / 256);
            return p.y + (c == '.' ? 2'000 : (c == 's' ? 300 : -1));
        };
        const WalkMesh m = mesh_of(g);
        const auto cell = [](std::int64_t x, std::int64_t z) { return Vec3Mm{x * 256 + 128, 1'024, z * 256 + 128}; };
        const bool through = m.find_place(cell(px, pz), 200, 500, 500).has_value();
        int lost = 0, asked = 0;
        for (std::int64_t x = 8; x < 116; x += 7)
            for (std::int64_t z = 8; z < 116; z += 7)
                if (kind(x, z) == '#' && kind(x - 1, z) == '#' && kind(x + 1, z) == '#' && kind(x, z - 1) == '#' &&
                    kind(x, z + 1) == '#') {
                    ++asked;
                    lost += !way(m, cell(80, 50), cell(x, z)).found;
                }
        std::cout << "POOL " << name << ": through " << through << " lost " << lost << " of " << asked
                  << (through || lost > 0 ? " WRONG" : "") << "NL_";
    };
    static const std::vector<std::string> kMap{
        "#########...................................",
        "###########.................................",
        "############................................",
        "############................................",
        "#############...............................",
        "#############...............................",
        "##############..............................",
        "##############..............................",
        "##############..............................",
        "##############..............................",
        "###############.............................",
        "###############.............................",
        "###############.............................",
        "###############.............................",
        "################............................",
        "#################...........................",
        "##################..........................",
        "##############...##s........................",
        "#############.....#ss.......................",
        "#############.....##ss......................",
        "#############.....#####.....................",
        "##############...#######....................",
        "#########################...................",
        "##########################..................",
        "###########################.................",
        "###########################.................",
        "############################................",
        "############################................",
        "############################................",
        "############################................",
        "############################................",
        "############################................",
        "############################................",
        "#######################.ss#.................",
        "###########################.................",
        "#######################...#.................",
        "#######################...#.................",
        "#####################.....#.................",
        "########################..#.................",
        "#########################ss.................",
        "###########################.................",
        "###########################.................",
        "###########################.................",
        "###########################................."};
    for (const auto& [from, to, left] : std::vector<std::array<std::int64_t, 3>>{
             {22, 65, 0}, {22, 65, 20}, {30, 65, 0}, {36, 65, 0}, {22, 60, 0}, {30, 60, 0}, {36, 60, 0}, {30, 58, 20}})
        look("map " + std::to_string(from) + "-" + std::to_string(to) + " from " + std::to_string(left), 89, 41,
             [=](std::int64_t x, std::int64_t z) {
                 if (x < left || x >= 74 + 44) return '.';
                 if (x < 74) return '#';
                 return kMap[static_cast<std::size_t>(std::clamp(z, from, to) - 22)][static_cast<std::size_t>(x - 74)];
             });
    for (const std::int64_t edge : {100, 101, 104, 108, 117})
        for (const std::int64_t top : {0, 22, 30})
            for (const std::int64_t wide : {1, 3, 5})
                look("drawn: edge " + std::to_string(edge) + " top " + std::to_string(top) + " wide " + std::to_string(wide),
                     89, 41, [=](std::int64_t x, std::int64_t z) {
                         if (x >= edge || z < top) return '.';
                         if (std::abs(x - 89) <= wide / 2 && std::abs(z - 41) <= wide / 2) return '.';
                         if (z == 55 && x == 97) return '.';
                         return z == 55 && (x == 98 || x == 99) ? 's' : '#';
                     });
    for (const std::int64_t ax : {20, 32, 44, 89})
        for (const std::int64_t az : {20, 41})
            for (std::int64_t dx = -12; dx <= 12; dx += 8)
                for (std::int64_t dz = -12; dz <= 12; dz += 8)
                    for (const std::int64_t to : {1, -1})
                        look("post " + std::to_string(ax) + "," + std::to_string(az) + " pool " + std::to_string(ax + dx) +
                                 "," + std::to_string(az + dz) + " towards " + std::to_string(to),
                             ax, az, [=](std::int64_t x, std::int64_t z) {
                                 if (std::abs(x - ax) <= 2 && std::abs(z - az) <= 2) return '.';
                                 if (z != az + dz) return '#';
                                 const std::int64_t i = (x - ax - dx) * to;
                                 return i == 0 ? '.' : (i == 1 || i == 2 ? 's' : '#');
                             });
}
""".replace('NL_', NL) + t[end:]
for h in ('<iostream>', '<vector>', '<string>', '<algorithm>', '<cstdlib>'):
    if '#include ' + h not in t:
        t = t.replace('#include <array>', '#include <array>' + chr(10) + '#include ' + h, 1)
p.write_bytes(t.encode('utf-8'))
