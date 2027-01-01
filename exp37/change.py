import pathlib
import sys
p = pathlib.Path(sys.argv[1]) / 'libs/L8_runtime/include/infinite_world_internal.hpp'
t = p.read_bytes().decode('utf-8')
a = 'constexpr std::int64_t kPropReachMm = 600LL;'
assert t.count(a) == 1
p.write_bytes(t.replace(a, 'constexpr std::int64_t kPropReachMm = 200LL;').encode('utf-8'))
