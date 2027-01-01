# pools.py: the test of a pool beside a pillar cuts the ground of world 42 down while its map stays wrong
import pathlib

p = pathlib.Path('tests/islwe_tests/walk_tiles.cpp')
t = p.read_bytes().decode('utf-8')
start = t.index('void a_pool_beside_a_pillar() {')
end = t.index(chr(10) + '}' + chr(10), start) + 3
NL = chr(92) + 'n'
t = t[:start] + r"""void a_pool_beside_a_pillar() {
    using Map = std::vector<std::string>;
    const auto faults = [](const Map& map, int* asked) {
        WalkGround g;
        g.rock_mm = [](Vec3Mm p) { return std::min(p.y - 1'024, 12'000 - p.y); };
        g.block = [](const AabbMm& b) {
            return b.min.y < 12'000 && b.max.y > 1'000 ? WalkGround::Block::Mixed : WalkGround::Block::Solid;
        };
        g.water_y_mm = [&](Vec3Mm p) -> std::int64_t {
            const std::int64_t x = floor_div(p.x, 256), z = floor_div(p.z, 256);
            const char c = x < 0 || z < 0 || x >= 128 || z >= 128
                               ? '.'
                               : map[static_cast<std::size_t>(z)][static_cast<std::size_t>(x)];
            return p.y + (c == '.' ? 2'000 : (c == 's' ? 300 : -1));
        };
        const WalkMesh m = mesh_of(g);
        const auto cell = [](std::int64_t x, std::int64_t z) { return Vec3Mm{x * 256 + 128, 1'024, z * 256 + 128}; };
        int lost = 0, count = 0;
        for (std::int64_t x = 82; x < 103; ++x)
            for (std::int64_t z = 30; z < 62; ++z) {
                bool plain = true;
                for (std::int64_t i = 0; i < 9; ++i)
                    plain = plain && map[static_cast<std::size_t>(z + i / 3 - 1)][static_cast<std::size_t>(x + i % 3 - 1)] == '#';
                if (!plain) continue;
                ++count;
                lost += !way(m, cell(80, 50), cell(x, z)).found;
            }
        if (asked != nullptr) *asked = count;
        return lost;
    };
    Map map;
    std::ifstream file(std::getenv("TILE_MAP") != nullptr ? std::getenv("TILE_MAP") : "/tmp/tile.txt");
    for (std::string line; std::getline(file, line);)
        map.push_back(line);
    int asked = 0;
    const int first = faults(map, &asked);
    std::cout << "CUT lines " << map.size() << ", lost " << first << " of " << asked << "NL_";
    for (const auto& line : map)
        std::cout << "MAP0 " << line << "NL_";
    if (map.size() != 128u || first == 0 || std::getenv("ONLY_ASK") != nullptr) return;
    int tried = 0;
    for (std::size_t size = 32; size >= 2; size /= 2) {
        for (std::size_t z = 0; z < 128; z += size)
            for (std::size_t x = 0; x < 128; x += size) {
                std::size_t dry = 0, wet = 0;
                for (std::size_t i = 0; i < size * size; ++i) {
                    dry += map[z + i / size][x + i % size] == '#';
                    wet += map[z + i / size][x + i % size] == '.';
                }
                for (const char fill : {dry >= wet ? '#' : '.', dry >= wet ? '.' : '#'}) {
                    if ((fill == '#' ? dry : wet) == size * size) break;
                    Map next = map;
                    for (std::size_t i = 0; i < size * size; ++i)
                        next[z + i / size][x + i % size] = fill;
                    ++tried;
                    int n = 0;
                    if (faults(next, &n) == 0 || n < 100) continue;
                    map = next;
                    break;
                }
            }
        std::cout << "CUT after blocks of " << size << ": " << tried << " tried, lost " << faults(map, &asked) << " of " << asked << std::endl;
    }
    std::ofstream out("/tmp/cut.txt");
    for (const auto& line : map) {
        std::cout << "MAP1 " << line << "NL_";
        out << line << "NL_";
    }
}
""".replace('NL_', NL) + t[end:]
for h in ('<iostream>', '<vector>', '<string>', '<algorithm>', '<cstdlib>', '<fstream>'):
    if '#include ' + h not in t:
        t = t.replace('#include <array>', '#include <array>' + chr(10) + '#include ' + h, 1)
p.write_bytes(t.encode('utf-8'))
