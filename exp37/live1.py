import sys, pathlib
p = pathlib.Path(sys.argv[1])/'apps/islwe_game/main.cpp'
t = p.read_bytes().decode('utf-8'); nl = '\r\n' if '\r\n' in t else '\n'; t = t.replace('\r\n', '\n')
def sub(a, b):
    global t
    assert t.count(a) == 1, (t.count(a), a)
    t = t.replace(a, b)
sub("""        const std::int64_t dx = target.x - eye.x, dy = target.y - eye.y, dz = target.z - eye.z;
        const std::int64_t horiz = isqrt64(static_cast<std::uint64_t>(dx * dx + dz * dz));
        st.yaw = static_cast<float>(math::atan2_q16(dx, -dz)) * (1.0f / 65536.0f);
        st.pitch = std::clamp(static_cast<float>(math::atan2_q16(dy, horiz)) * (1.0f / 65536.0f), -1.2f, 1.2f);
        if (on_the_way) {
            if (horiz + 300LL < nearest_mm) {
                nearest_mm = horiz;
                without_progress = 0;
            } else {
                ++without_progress;
            }
            // Around the obstacle, or a wider hole through it
            constexpr std::array<float, 5> kAside{0.0f, 0.7f, -0.7f, 1.4f, -1.4f};
            st.yaw += kAside[static_cast<std::size_t>(without_progress / 4 % 5)];
        }
""", """        const std::int64_t horiz = turn_to(target, eye, st);
        if (on_the_way) turn_aside(horiz, st);
""")
sub("""    void decide(std::int64_t step, const world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayState& st,
                platform::InputState& in) {
""", """    // Says how far it is on the level
    static std::int64_t turn_to(Vec3Mm target, Vec3Mm eye, PlayState& st) {
        const std::int64_t dx = target.x - eye.x, dy = target.y - eye.y, dz = target.z - eye.z;
        const std::int64_t horiz = isqrt64(static_cast<std::uint64_t>(dx * dx + dz * dz));
        st.yaw = static_cast<float>(math::atan2_q16(dx, -dz)) * (1.0f / 65536.0f);
        st.pitch = std::clamp(static_cast<float>(math::atan2_q16(dy, horiz)) * (1.0f / 65536.0f), -1.2f, 1.2f);
        return horiz;
    }

    // Around the obstacle, or a wider hole through it
    void turn_aside(std::int64_t horiz, PlayState& st) {
        if (horiz + 300LL < nearest_mm) {
            nearest_mm = horiz;
            without_progress = 0;
        } else {
            ++without_progress;
        }
        constexpr std::array<float, 5> kAside{0.0f, 0.7f, -0.7f, 1.4f, -1.4f};
        st.yaw += kAside[static_cast<std::size_t>(without_progress / 4 % 5)];
    }

    void head_for_way_out(runtime::InfiniteWorldStreamer& streamer, PlayState& st) {
        const Vec3Mm eye = eye_of(streamer, st);
        turn_aside(turn_to(next_waypoint(streamer, eye), eye, st), st);
    }

    static Vec3Mm eye_of(const runtime::InfiniteWorldStreamer& streamer, const PlayState& st) {
        const ChunkCoord3D oc = streamer.origin_chunk();
        return Vec3Mm{oc.x * kChunkExtentMm + std::llround(static_cast<double>(st.lx) * 1000.0),
                      oc.y * kChunkExtentMm + std::llround(static_cast<double>(st.ly) * 1000.0),
                      oc.z * kChunkExtentMm + std::llround(static_cast<double>(st.lz) * 1000.0)};
    }

    void decide(std::int64_t step, const world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayState& st,
                platform::InputState& in) {
""")
sub("""        const ChunkCoord3D oc = streamer.origin_chunk();
        const Vec3Mm eye{oc.x * kChunkExtentMm + std::llround(static_cast<double>(st.lx) * 1000.0),
                         oc.y * kChunkExtentMm + std::llround(static_cast<double>(st.ly) * 1000.0),
                         oc.z * kChunkExtentMm + std::llround(static_cast<double>(st.lz) * 1000.0)};
        auto dist2 = [](Vec3Mm a""", """        const Vec3Mm eye = eye_of(streamer, st);
        auto dist2 = [](Vec3Mm a""")
sub("""            const std::int64_t seg = f % 100;
            if (seg < 55) {
""", """            const std::int64_t seg = f % 100;
            if (seg < 55) {
                if (seg % 5 == 0) fight.head_for_way_out(streamer, st);
""")
p.write_bytes(t.replace('\n', nl).encode('utf-8'))
