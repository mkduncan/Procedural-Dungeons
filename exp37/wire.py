import io
p='tests/islwe_tests/drawn_is_solid.cpp'
s=io.open(p,encoding='utf-8',newline='').read().replace('\r\n','\n')
def sub(a,b):
    global s
    assert s.count(a)==1,(s.count(a),a); s=s.replace(a,b)
sub('''// What is drawn in settlements, mines and dungeons is what stops a body''','''namespace {
void noted() {
    struct Note { std::uint64_t seed; double x, y, z; float reach; const char* what; };
    const std::vector<Note> notes = {
        {2026, 12.15, 11.15, -51.30, 1.0f, "walked through"}, {2026, 75.74, 11.55, -11.08, 1.0f, "walked through"},
        {42, -108.44, 76.96, -54.45, 1.0f, "walked through"}, {42, -117.97, 109.68, -79.89, 1.0f, "walked through"},
        {42, -143.79, 109.80, -51.21, 1.0f, "walked through"}, {777, -22.49, -21.21, -11.02, 1.0f, "walked through"},
        {42, -179.18, 110.35, -95.64, 2.0f, "stopped by nothing"}, {42, -178.64, 109.18, -95.24, 2.0f, "solid at 0.4"},
        {2026, -58.60, 11.87, -53.13, 2.0f, "solid at 1.3"}, {42, -139.92, 109.66, -80.31, 2.5f, "solid at 1.6"},
        {777, -55.89, -21.13, -15.94, 2.0f, "solid at 1.2"}, {777, -56.45, 11.30, -12.71, 2.0f, "solid at 1.5"},
        {777, -19.08, -21.91, 3.04, 3.0f, "solid at 2.2"}, {777, 19.49, 10.98, 35.80, 3.0f, "solid at 2.0"},
        {2026, 17.78, 11.79, -52.15, 3.0f, "solid at 2.5"}, {2026, 11.54, 10.90, -50.97, 1.5f, "drawn at 0.6"},
        {777, 8.86, 11.41, -5.18, 1.5f, "drawn at 0.5"}, {777, -57.89, 11.30, -10.97, 1.5f, "drawn at 0.8"},
        {42, -118.52, 109.30, -79.96, 1.5f, "drawn at 0.8"}, {42, 14.57, 10.79, 13.18, 1.5f, "drawn at 1.0"}};
    for (const Note& note : notes) {
        const Seed128 seed = seed128_from_u64(0x1517E2026ull, note.seed);
        InfiniteWorldStreamer st(seed, 1u, 64u, 1'024u);
        const auto cell = [](double v) { return static_cast<std::int64_t>(std::floor(v / 32.768)); };
        const ChunkCoord3D c{cell(note.x), cell(note.y), cell(note.z)};
        Room room(st, c);
        const Point p{static_cast<float>(note.x - 32.768 * static_cast<double>(c.x)), static_cast<float>(note.y - 32.768 * static_cast<double>(c.y)),
                      static_cast<float>(note.z - 32.768 * static_cast<double>(c.z))};
        std::cout << "[NOTE] seed " << note.seed << " " << note.what << " chunk " << c.x << " " << c.y << " " << c.z << " kind "
                  << static_cast<int>(room.plan->archetype) << " role " << static_cast<int>(room.plan->settlement_district_role) << " local " << at(p)
                  << " floor " << room.plan->floor_ly << " solid " << room.solid(p[0], p[1], p[2]) << " rock " << room.rock(p[0], p[1], p[2]) << std::endl;
        const auto tell = [&](const std::vector<DrawnPart>& parts, const char* from) {
            for (const DrawnPart& part : parts) {
                bool far = false;
                for (std::size_t a = 0; a < 3u; ++a) far = far || p[a] < part.low[a] - note.reach || p[a] > part.high[a] + note.reach;
                if (far) continue;
                const Point mid{0.5f * (part.low[0] + part.high[0]), 0.5f * (part.low[1] + part.high[1]), 0.5f * (part.low[2] + part.high[2])};
                std::cout << "[NOTE]   " << from << " material " << part.material << " built " << is_built(room, part) << " " << at(part.low) << " to " << at(part.high)
                          << " triangles " << part.triangles.size() << " solid in its middle " << room.solid(mid[0], mid[1], mid[2]) << std::endl;
            }
        };
        tell(room.parts, "mesh");
        tell(room.moments[0], "scene");
        for (const auto& b : room.plan->prop_colliders) {
            const Point mid{static_cast<float>(b.local_mm.x) * 0.001f, static_cast<float>(b.local_mm.y) * 0.001f, static_cast<float>(b.local_mm.z) * 0.001f};
            const Point half{static_cast<float>(b.half_extents_mm.x) * 0.001f, static_cast<float>(b.half_extents_mm.y) * 0.001f, static_cast<float>(b.half_extents_mm.z) * 0.001f};
            bool far = false;
            for (std::size_t a = 0; a < 3u; ++a) far = far || std::fabs(p[a] - mid[a]) > half[a] + note.reach;
            if (!far) std::cout << "[NOTE]   body " << at(mid) << " half " << at(half) << " shape " << static_cast<int>(b.shape) << std::endl;
        }
        for (const auto& e : st.snapshot_entities()) {
            const Point feet = room.local(e.pos_mm);
            if (std::hypot(p[0] - feet[0], p[1] - feet[1], p[2] - feet[2]) < note.reach + 1.5f) std::cout << "[NOTE]   " << e.name << " kind " << static_cast<int>(e.kind) << " " << at(feet) << std::endl;
        }
    }
}
} // namespace

// What is drawn in settlements, mines and dungeons is what stops a body''')
sub('void drawn_is_solid(std::uint64_t first_seed, std::uint64_t last_seed, bool every_part) {\n','void drawn_is_solid(std::uint64_t first_seed, std::uint64_t last_seed, bool every_part) {\n    if (first_seed == 1000u) return noted();\n')
io.open(p,'w',encoding='utf-8',newline='').write(s)
