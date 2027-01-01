# trace.py: lets the scripted plays say every ten steps where the player is
import pathlib
p = pathlib.Path('apps/islwe_game/main.cpp'); t = p.read_bytes().decode('utf-8')
a = "        if (streamer.origin_chunk() != frame_oc_before) ++chunk_border_crossings;"
assert t.count(a) == 1
t = t.replace(a, a + """
        if (f % 10 == 0) {
            std::fprintf(stderr, "%lld chunk %lld %lld %lld at %.2f %.2f %.2f yaw %.2f side %d middle %d nearest %lld stands still %lld digs %lld\\n",
                         static_cast<long long>(f), static_cast<long long>(streamer.origin_chunk().x), static_cast<long long>(streamer.origin_chunk().y),
                         static_cast<long long>(streamer.origin_chunk().z), static_cast<double>(st.lx), static_cast<double>(st.ly), static_cast<double>(st.lz),
                         static_cast<double>(st.yaw), fight.exit_side, fight.passed_middle ? 1 : 0, static_cast<long long>(fight.nearest_mm),
                         static_cast<long long>(fight.without_progress), static_cast<long long>(fight.digs));
        }""")
p.write_bytes(t.encode('utf-8'))
