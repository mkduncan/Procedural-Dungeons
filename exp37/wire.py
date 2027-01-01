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
                std::cout << "\n";
            }
''')
b='''        float peak_eye_y = br_y;
'''
assert s.count(b)==1
s=s.replace(b,b+'''        std::cout << "[BR] hub " << p_settle->hub_lx << " " << p_settle->hub_lz << " floor " << p_settle->floor_ly << " water " << p_settle->has_water << " " << p_settle->water_ly << " shift " << p_settle->hold_shift_m[0][0] << " pieces " << p_settle->place_pieces << "\n";
        for (const auto& c : p_settle->prop_colliders) std::cout << "[BR] body " << c.local_mm.x << " " << c.local_mm.y << " " << c.local_mm.z << " half " << c.half_extents_mm.x << " " << c.half_extents_mm.y << " " << c.half_extents_mm.z << " shape " << static_cast<int>(c.shape) << " mat " << c.mat_id << "\n";
        for (float z = -6.0f; z <= 6.01f; z += 0.5f) {
            std::cout << "[BR] bed z " << z;
            for (float x = -8.0f; x <= 8.01f; x += 1.0f) {
                float y = p_settle->floor_ly + 1.5f;
                while (y > p_settle->floor_ly - 4.0f && br_stream.eval_local_sdf(p_settle->hub_lx + x, y, p_settle->hub_lz + z) > 0.02f) y -= 0.02f;
                std::cout << " " << std::lround((y - p_settle->floor_ly) * 100.0f);
            }
            std::cout << "\n";
        }
''')
if '#include <iostream>' not in s: s='#include <iostream>\n'+s
io.open(p,'w',encoding='utf-8',newline='').write(s)
