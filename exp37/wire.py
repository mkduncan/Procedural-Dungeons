import io, sys
p = 'libs/L8_runtime/src/infinite_world_spawning.cpp'
s = io.open(p, encoding='utf-8', newline='').read()
a = """    if (rooms_come_when_asked_ && in_async_frame_loop_.load(std::memory_order_relaxed)) return;
"""
assert s.count(a) == 1
s = s.replace(a, a + """    if (in_async_frame_loop_.load(std::memory_order_relaxed) && !detail::g_in_async_job_dispatch &&
        !spawned_entity_chunks_.contains(room) && !pending_spawn_chunks_.contains(room) && belongs_here_locked(room)) {
        std::fprintf(stderr, "LOOK %lld %lld %lld%c", static_cast<long long>(room.x), static_cast<long long>(room.y), static_cast<long long>(room.z), 10);
        void* at[14];
        backtrace_symbols_fd(at, backtrace(at, 14), 2);
    }
""")
s = s.replace('#include <algorithm>', '#include <execinfo.h>' + chr(10) + '#include <algorithm>', 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
if sys.argv[1] == '1':
    p = 'libs/L8_runtime/include/infinite_world.hpp'
    s = io.open(p, encoding='utf-8', newline='').read()
    a = 'void run_in_frames(bool on) noexcept { in_async_frame_loop_.store(on, std::memory_order_relaxed); }'
    assert s.count(a) == 1
    s = s.replace(a, a.replace(' }', ' rooms_come_when_asked_ = rooms_come_when_asked_ || on; }'))
    io.open(p, 'w', encoding='utf-8', newline='').write(s)
