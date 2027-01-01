import io, sys
def ed(p, a, b):
    s = io.open(p, encoding='utf-8', newline='').read()
    assert s.count(a) == 1, (p, s.count(a), a)
    io.open(p, 'w', encoding='utf-8', newline='').write(s.replace(a, b))
p = 'libs/L8_runtime/src/infinite_world_spawning.cpp'
ed(p, """    if (!detail::g_in_async_job_dispatch && !spawned_entity_chunks_.contains(room) && belongs_here_locked(room))
        pending_spawn_chunks_.insert(room);
""", """    if (!detail::g_in_async_job_dispatch && !spawned_entity_chunks_.contains(room) && belongs_here_locked(room) &&
        pending_spawn_chunks_.insert(room).second && saved_once_ && !rooms_come_when_asked_) {
        std::fprintf(stderr, "%cAFTER A SAVE %lld %lld %lld%c", 10, static_cast<long long>(room.x), static_cast<long long>(room.y), static_cast<long long>(room.z), 10);
        void* at[14];
        backtrace_symbols_fd(at, backtrace(at, 14), 2);
    }
""")
s = io.open(p, encoding='utf-8', newline='').read()
io.open(p, 'w', encoding='utf-8', newline='').write(s.replace('#include <algorithm>', '#include <execinfo.h>' + chr(10) + '#include <algorithm>', 1))
ed('libs/L8_runtime/include/infinite_world.hpp', '    bool rooms_come_when_asked_{false};', '    bool rooms_come_when_asked_{false}, saved_once_{false};')
a = """    rooms_come_when_asked_ = true;   // nor does one come from now on that would not come then (take_up_rooms()).
    run_in_frames(true);
"""
ed('libs/L8_runtime/src/infinite_world_moment.cpp', a, """    saved_once_ = true;
""" + (a if sys.argv[1] == '1' else ''))
