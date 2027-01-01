import pathlib, sys
p = pathlib.Path(sys.argv[1]) / 'apps/islwe_game/main.cpp'
t = p.read_text(encoding='utf-8')
i = t.index('int run_play_loop_bench(')
a = 'config::resolve_rule_stack(preset, seed)'
j = t.index(a, i)
t = t[:j] + 'config::resolve_rule_stack(preset, seed, config::WorldGenerator::V300)' + t[j + len(a):]
p.write_text(t, encoding='utf-8')
