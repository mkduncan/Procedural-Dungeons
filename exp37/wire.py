import io,shutil,sys
d=sys.argv[1]
shutil.copy(d+'/drawn_is_solid.cpp.txt','tests/islwe_tests/drawn_is_solid.cpp')
def sub(p,a,b):
    t=io.open(p,encoding='utf-8').read(); assert t.count(a)==1,(p,a); io.open(p,'w',encoding='utf-8').write(t.replace(a,b))
sub('tests/islwe_tests/CMakeLists.txt','    gates_and_levers.cpp\n','    gates_and_levers.cpp\n    drawn_is_solid.cpp\n')
sub('tests/islwe_tests/test_harness.hpp','std::size_t gates_and_levers(','void drawn_is_solid(std::uint64_t first_seed, std::uint64_t last_seed);\nstd::size_t gates_and_levers(')
sub('tests/islwe_tests/main.cpp','        } else if (arg == "--walkers-in-time") {','        } else if (arg == "--drawn" && i + 2 < argc) {\n            const auto a = std::strtoull(argv[i + 1], nullptr, 10), b = std::strtoull(argv[i + 2], nullptr, 10);\n            drawn_is_solid(a, b);\n            return g_failures == 0 ? 0 : 1;\n        } else if (arg == "--walkers-in-time") {')
