"""Experiment for 3.6.0: say when each check site is reached for the first time."""
import pathlib

P = pathlib.Path("tests/islwe_tests/test_harness.hpp")
s = P.read_text(encoding="utf-8")
old = "    g_gate_check_sites.insert(site);\n"
assert s.count(old) == 1
s = s.replace(old, '''    static auto last = std::chrono::steady_clock::now();
    static const auto begun = last;
    if (g_gate_check_sites.insert(site).second) {
        const auto now = std::chrono::steady_clock::now();
        const std::string_view f = site.first;
        std::printf("[AT] %7.2f s to %.*s:%d, %8.2f s in all\\n", std::chrono::duration<double>(now - last).count(),
                    static_cast<int>(f.size() - std::min(f.size(), f.rfind('/') + 1)), f.data() + std::min(f.size(), f.rfind('/') + 1), line,
                    std::chrono::duration<double>(now - begun).count());
        last = now;
    }
''')
i = s.index("#include")
s = s[:i] + "#include <algorithm>\n#include <chrono>\n#include <cstdio>\n" + s[i:]
P.write_text(s, encoding="utf-8", newline="\n")
