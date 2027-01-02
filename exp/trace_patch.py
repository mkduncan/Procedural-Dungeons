import re
p = "libs/L8_runtime/include/infinite_world_internal.hpp"
s = open(p, encoding="utf-8").read()
a = s.index("[[nodiscard]] static double eval_plans_mm_d("); b = s.index("[[nodiscard]] static float eval_plans_mm(", a)
body = s[a:b]
n = [0]
def after(m):
    n[0] += 1
    return m.group(0) + f'\n if (g_trace) std::printf("      %2d in (%d %d %d): world %8.3f damp %.2f of1 %.2f of7 %.2f stone %u\\n", {n[0]}, nb ? (int)nb->coord.x : 0, nb ? (int)nb->coord.y : 0, nb ? (int)nb->coord.z : 0, d_world, rough.damp, rough.of_1, rough.of_7, (unsigned)rough.stone);'
body = re.sub(r"d_world = (?:smax_d|std::min|std::max)\([^;]*;", after, body)
body = re.sub(r"grown_stone\(rough, sp\.mat_id, d_sp, d_world\);", after, body)
body = body.replace("if (mat_id_out) *mat_id_out = rough.stone;", 'if (g_trace) std::printf("      relief %.3f damp %.2f\\n", rock_geological_relief_m_d(wk, macro, p_mm, rough), rough.damp);\n if (mat_id_out) *mat_id_out = rough.stone;')
s = s[:a] + body + s[b:]
s = s.replace("struct Unevenness {", "inline thread_local bool g_trace = false;\nstruct Unevenness {", 1)
if "#include <cstdio>" not in s: s = s.replace("#include <cmath>", "#include <cmath>\n#include <cstdio>", 1)
open(p, "w", encoding="utf-8").write(s)
print(n)
import os, shutil
shutil.copy(os.environ.get("RUNNER_TEMP", "/tmp") + "/exp/why_main.cpp", "apps/islwe_worldtool/main.cpp")
