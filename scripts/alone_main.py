#!/usr/bin/env python3
"""Experiment, never merged: alone_main.py '<call>; <call>': the test program runs these tests alone and tells their time."""
import sys
calls = [c.strip() for c in sys.argv[1].split(";") if c.strip()]
body = "".join(f'''    {{
        const auto t = std::chrono::steady_clock::now();
        const int a = g_assertions, f = g_failures;
        {c};
        std::cout << "RESULT {c.split("(")[0]}: " << g_assertions - a << " assertions, " << g_failures - f << " failed, "
                  << std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count() << " s" << std::endl;
    }}
''' for c in calls)
open("tests/islwe_tests/main.cpp", "w").write('''#include "test_harness.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
namespace islwe::tests {
int g_assertions = 0;
int g_failures = 0;
std::set<std::pair<std::string_view, int>> g_check_sites;
std::set<std::pair<std::string_view, int>> g_gate_check_sites;
}
int main() {
    using namespace islwe::tests;
    const auto dir = std::filesystem::temp_directory_path() / "islwe_alone";
    std::filesystem::create_directories(dir);
''' + body + '''    return g_failures == 0 ? 0 : 1;
}
''')
