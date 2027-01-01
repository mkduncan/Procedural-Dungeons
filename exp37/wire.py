import io
p='tests/islwe_tests/drawn_is_solid.cpp'
s=io.open(p,encoding='utf-8',newline='').read().replace('\r\n','\n')
a='''    return reached;
}

std::array<Opening, 6> openings_of('''
assert s.count(a)==1
s=s.replace(a,'''    if (plan.settlement_district_role == 1u && plan.archetype == ChunkArchetype::SubterraneanSettlement) {
        std::cout << "[MAP] hub " << plan.hub_lx << " " << plan.hub_lz << " floor " << plan.floor_ly << " water " << plan.has_water << " " << plan.water_ly << " shift " << plan.hold_shift_m[0][0] << " pieces " << plan.place_pieces << " bridge planned " << plan.city_plan_v3.hydraulics.has_arched_bridge << "" << std::endl << "[MAP] shafts down " << plan.portal_down << " " << plan.down_shaft_lx << " " << plan.down_shaft_lz << " r " << plan.down_shaft_r << " up " << plan.portal_up << " " << plan.up_shaft_lx << " " << plan.up_shaft_lz << " r " << plan.up_shaft_r << "" << std::endl << "[MAP] start " << static_cast<float>(std::get<0>(queue.front())) * 0.25f << " " << static_cast<float>(std::get<1>(queue.front())) * 0.25f << " y " << std::get<2>(queue.front()) << " of " << queue.size() << std::endl;
        for (std::size_t o = 0; o < openings.size(); ++o) std::cout << "[MAP] " << openings[o].name << " open " << openings[o].open << " u " << openings[o].u << " reached " << reached[o] << std::endl;
        for (const auto& b : plan.prop_colliders) std::cout << "[MAP] body " << b.local_mm.x << " " << b.local_mm.y << " " << b.local_mm.z << " half " << b.half_extents_mm.x << " " << b.half_extents_mm.y << " " << b.half_extents_mm.z << std::endl;
        for (int iz = 2; iz < 130; iz += 2) {
            std::string line;
            for (int ix = 2; ix < 130; ix += 2) {
                const auto y = floor_under(room, static_cast<float>(ix) * 0.25f, plan.floor_ly + 2.4f, static_cast<float>(iz) * 0.25f, 5.0f);
                bool in = false;
                for (const auto& [qx, qz, qy] : queue) in = in || (qx == ix && qz == iz && std::fabs(qy - y.value_or(-99.0f)) < 0.3f);
                char text[8];
                if (!y) std::snprintf(text, sizeof text, "  ##"); else std::snprintf(text, sizeof text, "%3d%c", static_cast<int>(std::lround((*y - plan.floor_ly) * 10.0f)), in ? '*' : ' ');
                line += text;
            }
            std::cout << "[MAP] z " << iz / 4.0 << " " << line << std::endl;
        }
    }
    return reached;
}

std::array<Opening, 6> openings_of(''')
s='#include <cstdio>\n'+s
io.open(p,'w',encoding='utf-8',newline='').write(s)
