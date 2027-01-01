# trace.py: lets the scripted plays say every ten steps where the player is
import pathlib
p = pathlib.Path('apps/islwe_game/main.cpp')
t = p.read_bytes().decode('utf-8')


def sub(a, b):
    global t
    assert t.count(a) == 1, (t.count(a), a)
    t = t.replace(a, b)


sub("    std::int64_t nearest_mm{std::numeric_limits<std::int64_t>::max()}; // To the next waypoint",
    "    std::int64_t target_mm{-1};\n"
    "    std::int64_t nearest_mm{std::numeric_limits<std::int64_t>::max()}; // To the next waypoint")
sub("        const bool in_reach = target_d2 >= 0",
    "        target_mm = target_d2 < 0 ? -1 : static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(target_d2)));\n"
    "        const bool in_reach = target_d2 >= 0")
NAMES = [('step', 'f'), ('chunk', 'streamer.origin_chunk().x'), ('', 'streamer.origin_chunk().y'), ('', 'streamer.origin_chunk().z'),
         ('at', 'st.lx * 1000'), ('', 'st.ly * 1000'), ('', 'st.lz * 1000'), ('yaw', 'st.yaw * 100'), ('pitch', 'st.pitch * 100'),
         ('side', 'fight.exit_side'), ('middle', 'fight.passed_middle'), ('nearest', 'fight.nearest_mm'),
         ('no progress', 'fight.without_progress'), ('digs', 'fight.digs'), ('creature', 'fight.target_mm'),
         ('hits', 'st.fps_ctrl.melee_hits_total'), ('health', 'st.fps_ctrl.health_hp')]
out = "        if (f % 10 == 0) std::cerr" + ''.join(f' << "{n} " << static_cast<long long>({v}) << " "' if n else f' << static_cast<long long>({v}) << " "' for n, v in NAMES) + ' << "\\n";\n'
a = "        if (streamer.origin_chunk() != frame_oc_before) ++chunk_border_crossings;\n"
sub(a, a + out)
p.write_bytes(t.encode('utf-8'))
