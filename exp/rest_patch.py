import os, pathlib, shutil
shutil.copy(os.environ["RUNNER_TEMP"] + "/exp/rest_main.cpp", "apps/islwe_worldtool/main.cpp")
p = pathlib.Path("libs/L5_simulation/src/hydro_gas_fire.cpp")
t = p.read_text(encoding="utf-8")
def sub(a, b):
    global t
    assert t.count(a) == 1, (t.count(a), a)
    t = t.replace(a, b)
sub("namespace islwe::simulation {\n", "#include <atomic>\nnamespace islwe::simulation {\nextern std::atomic<std::uint64_t> g_moves[64], g_flows[64], g_sub[4];\nstd::atomic<std::uint64_t> g_moves[64], g_flows[64], g_sub[4];\n")
sub("                            flow[n] = flow_of(now[begin + n], now[begin + n + step]);\n",
    "                            flow[n] = flow_of(now[begin + n], now[begin + n + step]);\n                            flows = flows || flow[n] != 0;\n")
sub("                const int first = std::max(0, -dx), cells = kDX - std::abs(dx);\n",
    "                const int first = std::max(0, -dx), cells = kDX - std::abs(dx);\n                bool flows = false;\n")
sub("                            delta[begin + n + step] += flow[n];\n                    }\n",
    "                            delta[begin + n + step] += flow[n];\n                    }\n                ++g_moves[si * 6 + side];\n                if (flows) ++g_flows[si * 6 + side];\n")
sub("    const std::int64_t dt_base = static_cast<std::int64_t>(dt_ticks) / substeps;\n",
    "    ++g_sub[0];\n    g_sub[1] += static_cast<std::uint64_t>(substeps);\n    const std::int64_t dt_base = static_cast<std::int64_t>(dt_ticks) / substeps;\n")
p.write_text(t, encoding="utf-8", newline="\n")
