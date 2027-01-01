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
        {777, -88.01, 48.25, 8.26, 1.5f, "rock in the air"}, {777, -87.94, 45.18, 11.45, 1.5f, "rock in the air"},
        {777, -78.88, 45.99, 24.58, 1.5f, "rock in the air"}, {2026, 154.51, 12.39, 9.42, 1.5f, "rock in the air"}};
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
        std::cout << "[NOTE]   hub " << room.plan->hub_lx << " " << room.plan->hub_lz << " r " << room.plan->hub_rx << " care " << static_cast<int>(room.plan->roof_care) << " at " << room.plan->roof_care_lx << " " << room.plan->roof_care_lz << " r " << room.plan->roof_care_r << " roof " << room.plan->roof_care_roof_ly << " lobes " << room.plan->secondary_lobes.size() << std::endl;
        for (float dy = -2.0f; dy <= 2.01f; dy += 0.25f) {
            std::string line;
            for (float dx = -2.5f; dx <= 2.51f; dx += 0.25f) line += room.rock(p[0] + dx, p[1] + dy, p[2]) > 0.0f ? "." : "#";
            line += "   ";
            for (float dz = -2.5f; dz <= 2.51f; dz += 0.25f) line += room.rock(p[0], p[1] + dy, p[2] + dz) > 0.0f ? "." : "#";
            std::cout << "[NOTE]   dy " << dy << " " << line << std::endl;
        }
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
