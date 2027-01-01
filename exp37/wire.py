import io
p='tests/islwe_tests/drawn_is_solid.cpp'
s=io.open(p,encoding='utf-8',newline='').read().replace('\r\n','\n')
def sub(a,b):
    global s
    assert s.count(a)==1,(s.count(a),a); s=s.replace(a,b)
sub('using Ways = std::array','std::string last_map;\nusing Ways = std::array')
sub('''    return ways;
}
''','''    const ChunkPlan& plan = *room.plan;
    std::ostringstream m;
    m << "[MAP] hub " << plan.hub_lx << " " << plan.hub_lz << " floor " << plan.floor_ly << " water " << plan.has_water << " " << plan.water_ly << " shift " << plan.hold_shift_m[0][0] << " pieces " << plan.place_pieces << " role " << static_cast<int>(plan.settlement_district_role) << std::endl;
    for (std::size_t o = 0; o < openings.size(); ++o) {
        m << "[MAP] " << openings[o].name << " open " << openings[o].open << " u " << openings[o].u << " to";
        if (o < 4) for (std::size_t t = 0; t < 6; ++t) m << " " << ways[o][t];
        if (o < 4) for (const std::size_t f : first[o]) { m << " | " << static_cast<float>(places[f].ix) * 0.25f << " " << static_cast<float>(places[f].iz) * 0.25f << " " << places[f].y - plan.floor_ly; if (f != first[o][0]) break; }
        m << std::endl;
    }
    for (const auto& b : plan.prop_colliders) m << "[MAP] body " << b.local_mm.x << " " << b.local_mm.y << " " << b.local_mm.z << " half " << b.half_extents_mm.x << " " << b.half_extents_mm.y << " " << b.half_extents_mm.z << std::endl;
    if (!middle.empty()) m << "[MAP] middle " << static_cast<float>(places[middle[0]].ix) * 0.25f << " " << static_cast<float>(places[middle[0]].iz) * 0.25f << " " << places[middle[0]].y - plan.floor_ly << std::endl;
    std::array<std::vector<bool>, 5> by;
    for (std::size_t side = 0; side < 5; ++side) {
        by[side].assign(places.size(), false);
        std::vector<std::size_t> queue(side == 4 ? middle : first[side]);
        for (const std::size_t f : queue) by[side][f] = true;
        for (std::size_t q = 0; q < queue.size(); ++q)
            for (const std::size_t f : places[queue[q]].next) { if (!by[side][f]) queue.push_back(f); by[side][f] = true; }
    }
    for (int iz = 2; iz < 130; iz += 2) {
        m << "[MAP] z " << iz / 4.0 << " ";
        for (int ix = 2; ix < 130; ix += 2) {
            const auto y = floor_under(room, static_cast<float>(ix) * 0.25f, plan.floor_ly + 2.4f, static_cast<float>(iz) * 0.25f, 5.0f);
            int sides = 0;
            for (std::size_t f = 0; y && f < places.size(); ++f)
                if (places[f].ix == ix && places[f].iz == iz && std::fabs(places[f].y - *y) < 0.3f)
                    for (int side = 0; side < 5; ++side) if (by[static_cast<std::size_t>(side)][f]) sides |= 1 << side;
            char text[16];
            if (!y) std::snprintf(text, sizeof text, "  ## "); else std::snprintf(text, sizeof text, "%3d%c%c", static_cast<int>(std::lround((*y - plan.floor_ly) * 10.0f)), (sides & 15) ? "0123456789abcdef"[sides & 15] : ' ', (sides & 16) ? '*' : ' ');
            m << text;
        }
        m << std::endl;
    }
    last_map = m.str();
    return ways;
}
''')
sub('''    for (std::size_t q = 0; q < places.size(); ++q) {
        const int ix''','''    std::vector<std::size_t> middle;
    for (int ring = 0; ring < 24 && middle.empty(); ++ring)
        for (int i = -ring; i <= ring && middle.empty(); ++i)
            for (int k = -ring; k <= ring && middle.empty(); ++k) {
                if (std::max(std::abs(i), std::abs(k)) != ring) continue;
                const int ix = static_cast<int>(room.plan->hub_lx / kCell) + i, iz = static_cast<int>(room.plan->hub_lz / kCell) + k;
                const auto y = floor_under(room, static_cast<float>(ix) * kCell, room.plan->floor_ly + 1.2f, static_cast<float>(iz) * kCell, 2.4f);
                if (y && std::fabs(*y - room.plan->floor_ly) <= 0.3f) middle.push_back(enter(ix, iz, *y));
            }
    for (std::size_t q = 0; q < places.size(); ++q) {
        const int ix''')
sub('    const auto now = ways_on_foot(room, openings);','    const auto now = ways_on_foot(room, openings);\n    const std::string map_now = last_map; const std::size_t lost_before = n.lost;')
i=s.index('    const auto then = ways_on_foot(old, openings);'); j=s.index('} // namespace\n',i); k=s.rindex('}\n',i,j)
s=s[:k]+'''    (void)lost_before; if (room.plan->archetype == ChunkArchetype::SubterraneanSettlement && room.plan->settlement_district_role == 1u) std::cout << "[MAP] NOW " << who << std::endl << map_now << "[MAP] THEN" << std::endl << last_map;
'''+s[k:]
sub('            compare_drawn_and_solid(room, who, every_part ? 0.2f : 0.5f, n[kind]);\n            walk_against_parts(room, who, every_part ? 1u : 4u, n[kind]);\n','')
s='#include <cstdio>\n#include <sstream>\n'+s
# what is then not used
s=s.replace('void walk_against_parts(','[[maybe_unused]] void walk_against_parts(').replace('void compare_drawn_and_solid(','[[maybe_unused]] void compare_drawn_and_solid(')
io.open(p,'w',encoding='utf-8',newline='').write(s)
