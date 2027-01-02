import os, pathlib
d = os.environ["RUNNER_TEMP"] + "/exp/"
p = pathlib.Path("apps/islwe_game/scripted_walk_figures.cpp")
t = p.read_text(encoding="utf-8")
head = "#include \"infinite_world_geom_helpers.hpp\"\n"
assert t.startswith(head)
t = ("#include <any>\n#include <array>\n#include <atomic>\n#include <condition_variable>\n#include <deque>\n#include <functional>\n"
     "#include <future>\n#include <map>\n#include <memory>\n#include <mutex>\n#include <queue>\n#include <set>\n#include <span>\n#include <sstream>\n#include <string>\n"
     "#include <thread>\n#include <unordered_map>\n#include <vector>\n#define private public\n#include \"infinite_world.hpp\"\n#undef private\n"
     "#pragma GCC diagnostic ignored \"-Wconversion\"\n#pragma GCC diagnostic ignored \"-Wdouble-promotion\"\n#pragma GCC diagnostic ignored \"-Wfloat-conversion\"\n") + t
mark = "// A body that is in the air for more than a second and does not move hangs."
assert t.count(mark) == 1
t = t.replace(mark, pathlib.Path(d + "held_look.inc").read_text(encoding="utf-8") + mark)
call = '    note("held by its side", feet, "stands for a second with no floor below it");\n'
assert t.count(call) == 1
t = t.replace(call, call + "    if (held_by_its_side_ == std::atoi(std::getenv(\"HELD_AT\"))) look_around_held(streamer, feet);\n")
p.write_text(t, encoding="utf-8", newline="\n")
