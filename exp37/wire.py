# Puts a clock into the functions that a start goes through.
import io, os, re
N = chr(10)
def rd(p): return io.open(p, encoding='utf-8', newline='').read()
def wr(p, s): io.open(p, 'w', encoding='utf-8', newline='').write(s)
wr('libs/L0_core/include/islwe/core/start_clock.hpp', '''#pragma once
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>
#include <thread>
#include <functional>
#include <time.h>
struct StartClock {
    struct Line { const char* what; long long x, y, z; double at, took, cpu; std::size_t who; };
    struct Book { std::mutex m; std::vector<Line> lines; double t0{wall()};
        ~Book() { for (const auto& l : lines) std::fprintf(stderr, "CLOCK %s %lld %lld %lld %.3f %.3f %.3f %zu%c", l.what, l.x, l.y, l.z, l.at, l.took, l.cpu, l.who % 1000u, 10); } };
    static double wall() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    static double mine() { timespec t{}; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return static_cast<double>(t.tv_sec) * 1e3 + static_cast<double>(t.tv_nsec) * 1e-6; }
    static Book& book() { static Book b; return b; }
    const char* what; long long x, y, z; double a{wall()}, c{mine()};
    StartClock(const char* w, long long cx, long long cy, long long cz) : what(w), x(cx), y(cy), z(cz) { (void)book(); }
    ~StartClock() { const double b = wall(), d = mine(); auto& k = book(); std::lock_guard<std::mutex> lk(k.m);
        if (a - k.t0 < 1500.0) k.lines.push_back({what, x, y, z, a - k.t0, b - a, d - c, std::hash<std::thread::id>{}(std::this_thread::get_id())}); }
};
''')
def into(path, head, line):
    s = rd(path); i = s.index(head); b = s.index('{' + N, i) + 2
    s = s[:b] + '    ' + line + N + s[b:]
    if 'start_clock.hpp' not in s: s = '#include "islwe/core/start_clock.hpp"' + N + s
    wr(path, s)
P = 'libs/L8_runtime/src/infinite_world_'
S = 'InfiniteWorldStreamer::'
into(P + 'planning.cpp', S + 'build_plan_core(', 'const StartClock clock_("plan", cx, cy, cz);')
into(P + 'planning.cpp', S + 'populate_plan_speleothems(', 'const StartClock clock_("dripstones", plan_ref.coord.x, plan_ref.coord.y, plan_ref.coord.z);')
into(P + 'planning.cpp', 'void ' + S + 'sync_chunk_to_world(', 'const StartClock clock_("join", c.x, c.y, c.z);')
into(P + 'meshing.cpp', S + 'build_chunk_mesh(', 'const StartClock clock_(lod == 0 ? "mesh0" : "mesh1+", cx, cy, cz);')
into(P + 'meshing.cpp', 'void ' + S + 'teleport_to_chunk(', 'const StartClock clock_("teleport", cx, cy, cz);')
into(P + 'meshing.cpp', 'void ' + S + 'sync_world_edits_from_dcal(', 'const StartClock clock_("edits", 0, 0, 0);')
into(P + 'meshing.cpp', 'bool ' + S + 'update_player(', 'const StartClock clock_("player", 0, 0, 0);')
into(P + 'scene.cpp', 'void ' + S + 'build_render_scene(', 'const StartClock clock_("gather", 0, 0, 0);')
into(P + 'entities.cpp', 'void ' + S + 'step_living_entities(', 'const StartClock clock_("bodies", 0, 0, 0);')
into(P + 'physics.cpp', 'void ' + S + 'step_fps_controller(', 'const StartClock clock_("me", 0, 0, 0);')
s = rd(P + 'entities.cpp'); a = 'auto route = navigation::NavigationRuntime::find_local_path_3d('; assert s.count(a) == 1
wr(P + 'entities.cpp', s.replace(a, 'const StartClock route_("route", e.home_chunk.x, e.home_chunk.y, e.home_chunk.z); ' + a))
s = rd('apps/islwe_game/play_core.cpp'); i = s.index('void step_play_rooms('); b = s.index('{' + N, i) + 2
wr('apps/islwe_game/play_core.cpp', '#include "islwe/core/start_clock.hpp"' + N + s[:b] + '    const StartClock clock_("rooms", 0, 0, 0);' + N + s[b:])
into('apps/islwe_game/game_hud.cpp', 'void build_play_hud(', 'const StartClock clock_("hud", 0, 0, 0);')
into('apps/islwe_game/scripted_walk_figures.cpp', 'void ScriptedWalk::after_step(', 'const StartClock clock_("walk counts", 0, 0, 0);'.replace('walk counts', 'walkcounts'))
into('apps/islwe_game/scripted_walk_figures.cpp', 'void ScriptedWalk::count_things_in_air(', 'const StartClock clock_("inair", 0, 0, 0);')
s = rd('libs/L5_simulation/src/living_world.cpp'); i = s.index('void step_world_tick(world::World& w, std::int64_t dt_ticks, JobSystem* jobs, TickStageTimings* stage_timings) {'); b = s.index('{' + N, i) + 2
wr('libs/L5_simulation/src/living_world.cpp', '#include "islwe/core/start_clock.hpp"' + N + s[:b] + '    const StartClock clock_("tick", 0, 0, 0);' + N + s[b:])
if os.path.exists(P + 'roofs.cpp'):
    into(P + 'roofs.cpp', S + 'plan_roof_care(ChunkPlan& plan) const ', 'const StartClock clock_("roof", plan.coord.x, plan.coord.y, plan.coord.z);')
    s = rd(P + 'planning.cpp'); a = '        build_places(*plan, rock_mm);' + N; assert s.count(a) == 1
    s = s.replace(a, '        { const StartClock places_("places", cx, cy, cz); build_places(*plan, rock_mm); }' + N); wr(P + 'planning.cpp', s)
    s = rd(P + 'meshing.cpp'); n = s.count('build_place(parts, *self_plan, lod);'); assert n >= 1, n
    wr(P + 'meshing.cpp', s.replace('build_place(parts, *self_plan, lod);', '{ const StartClock drawn_("drawn", cx, cy, cz); build_place(parts, *self_plan, lod); }'))
print('clocks are in')
