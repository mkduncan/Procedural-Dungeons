#!/usr/bin/env python3
"""Never merged. Lets the tests of 3.4.2 compile against the untouched program of 3.4.1 (shim) or 3.4.0 (stub)."""
import re
import subprocess
import sys
from pathlib import Path

kind, head = sys.argv[1], sys.argv[2]


def at_head(path: str) -> str:
    return subprocess.run(["git", "show", f"{head}:{path}"], capture_output=True, text=True, encoding="utf-8", check=True).stdout


def put(path: str, text: str) -> None:
    Path(path).write_bytes(text.encode("utf-8"))


def insert_after(path: str, mark: str, text: str) -> None:
    whole = Path(path).read_text(encoding="utf-8")
    assert whole.count(mark) == 1, (path, mark, whole.count(mark))
    put(path, whole.replace(mark, mark + text))


for name in ("gate_4_geology_hydro_dungeons.cpp", "test_harness.hpp"):
    put(f"tests/islwe_tests/{name}", at_head(f"tests/islwe_tests/{name}"))
insert_after("tests/islwe_tests/CMakeLists.txt", "    gate_7_media_audio_voice_bidi.cpp\n", "    gates_and_levers.cpp\n")

if kind == "stub":
    put("tests/islwe_tests/gates_and_levers.cpp", '''#include "test_harness.hpp"
namespace islwe::tests {
std::size_t gates_and_levers(std::uint64_t, std::uint64_t, bool) { return 1u; }
void gates_of_older_saves() {}
void moving_gate_is_the_same_everywhere() {}
} // namespace islwe::tests
''')
    sys.exit(0)

put("tests/islwe_tests/gates_and_levers.cpp", at_head("tests/islwe_tests/gates_and_levers.cpp"))
put("tests/islwe_tests/main.cpp", at_head("tests/islwe_tests/main.cpp"))

# Names that the tests read; none of them is used by the program of 3.4.1
new = at_head("libs/L8_runtime/include/infinite_world_internal.hpp")
start = new.index("constexpr std::int64_t kGateWayUs")
end = new.index("// All ChunkPlan geometric evaluators operate strictly")
internal = "libs/L8_runtime/include/infinite_world_internal.hpp"
whole = Path(internal).read_text(encoding="utf-8")
mark = "// All ChunkPlan geometric evaluators operate strictly"
assert whole.count(mark) == 1
put(internal, whole.replace(mark, new[start:end] + mark))
public = "libs/L8_runtime/include/infinite_world.hpp"
insert_after(public, "#include <map>\n", "#include <optional>\n")
insert_after(public, "struct LivingWorldAudioEvents {\n", "    bool gate_came_to_rest{true}; // A gate of 3.4.1 jumps\n")
insert_after(public, "    std::map<ChunkCoord3D, bool> gate_open_states_;\n", '''    friend struct GateTestAccess;
    [[nodiscard]] std::int64_t gate_way_us_locked(ChunkCoord3D c) const {
        const auto it = gate_open_states_.find(c);
        return (it != gate_open_states_.end() && it->second) ? 1'500'000 : 0;
    }
''')
