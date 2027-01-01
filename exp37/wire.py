import io
p='tests/islwe_tests/gate_3_sdf_surfacenets.cpp'
s=io.open(p,encoding='utf-8',newline='').read().replace('\r\n','\n')
a='''            if (br_ctrl.swimming || br_ctrl.diving) stayed_dry = false;
'''
assert s.count(a)==1
s=s.replace(a,a+'''            if (s % 5 == 0) {
                std::cout << "[BR] " << s << " at " << br_x << " " << br_y << " " << br_z << " swim " << br_ctrl.swimming << " grounded " << br_ctrl.grounded << " floor";
                for (float dx : {-0.5f, 0.0f, 0.5f}) {
                    float y = p_settle->floor_ly + 2.5f;
                    while (y > p_settle->floor_ly - 4.0f && br_stream.eval_local_sdf(br_x + dx, y, br_z) > 0.02f) y -= 0.02f;
                    std::cout << " " << y - p_settle->floor_ly;
                }
                std::cout << std::endl;
            }
''')
b='''        float peak_eye_y = br_y;
'''
assert s.count(b)==1
s=s.replace(b,b+'''        std::cout << "[BR] hub " << p_settle->hub_lx << " " << p_settle->hub_lz << " floor " << p_settle->floor_ly << " water " << p_settle->has_water << " " << p_settle->water_ly << " shift " << p_settle->hold_shift_m[0][0] << " pieces " << p_settle->place_pieces << std::endl;
        for (const auto& c : p_settle->prop_colliders) std::cout << "[BR] body " << c.local_mm.x << " " << c.local_mm.y << " " << c.local_mm.z << " half " << c.half_extents_mm.x << " " << c.half_extents_mm.y << " " << c.half_extents_mm.z << " shape " << static_cast<int>(c.shape) << " mat " << c.mat_id << std::endl;
        for (float z = -5.6f; z <= 4.8f; z += 0.1f) {
            std::cout << "[BR] line z " << z << " free";
            for (float y = -0.4f; y <= 2.01f; y += 0.2f)
                std::cout << " " << br_stream.eval_collision_sdf_mm(Vec3Mm{c_settle0.x * kChunkExtentMm + std::llround(static_cast<double>(br_x) * 1000.0), c_settle0.y * kChunkExtentMm + std::llround(static_cast<double>(p_settle->floor_ly + y) * 1000.0), c_settle0.z * kChunkExtentMm + std::llround(static_cast<double>(p_settle->hub_lz + z) * 1000.0)});
            std::cout << std::endl;
        }
        for (float z = -6.0f; z <= 6.01f; z += 0.5f) {
            std::cout << "[BR] bed z " << z;
            for (float x = -8.0f; x <= 8.01f; x += 1.0f) {
                float y = p_settle->floor_ly + 1.5f;
                while (y > p_settle->floor_ly - 4.0f && br_stream.eval_local_sdf(p_settle->hub_lx + x, y, p_settle->hub_lz + z) > 0.02f) y -= 0.02f;
                std::cout << " " << std::lround((y - p_settle->floor_ly) * 100.0f);
            }
            std::cout << std::endl;
        }
''')
if '#include <iostream>' not in s: s='#include <iostream>\n'+s
io.open(p,'w',encoding='utf-8',newline='').write(s)

# ways_probe
p='libs/L8_runtime/src/infinite_world_places.cpp'
s=io.open(p,encoding='utf-8',newline='').read().replace('\r\n','\n')
a="""        const auto in_reach = [&](const auto& other) { return gap_m(with_feet, other) < 0.0f; };
"""
assert s.count(a)==1
s=s.replace(a,a+"""        if (p.coord.y == 0 && std::getenv("EXP_WAYS"))
            std::cout << "[WAYS] " << p.coord.x << " " << p.coord.z << " k " << k << " dx " << dx << " way " << on_a_way(ways, g) << " shafts " << std::ranges::any_of(ways.shafts, in_reach) << " stairs " << std::ranges::any_of(ways.stairs, in_reach) << " taken " << std::ranges::any_of(taken, in_reach) << " feet " << ends_on_the_floor(g) << std::endl;
""")
s='#include <iostream>\n#include <cstdlib>\n'+s
io.open(p,'w',encoding='utf-8',newline='').write(s)
