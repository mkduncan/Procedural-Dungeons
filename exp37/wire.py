import io
T='tests/islwe_tests/gate_3_sdf_surfacenets.cpp'
s=io.open(T,encoding='utf-8',newline='').read()
def sub(a,b):
    global s
    assert s.count(a)==1,(s.count(a),a)
    s=s.replace(a,b)
sub('''            const auto ir = live_stream.try_interact(cx_l, cy_l, cz_l + 1.8f, 0.0f, 0.0f, -1.0f, &ictrl);
''','''            const auto ir = live_stream.try_interact(cx_l, cy_l, cz_l + 1.8f, 0.0f, 0.0f, -1.0f, &ictrl);
            std::cout << "[PROBE] cart at " << cx_l << " " << cy_l << " " << cz_l << " triggered " << ir.triggered << " kind " << static_cast<int>(ir.kind) << " " << ir.prompt_or_status << std::endl;
            for (const auto& e : live_stream.snapshot_entities())
                if (e.active && e.home_chunk == c_mine0)
                    std::cout << "[PROBE]   " << e.name << " kind " << static_cast<int>(e.kind) << " at " << e.pos_mm.x - c_mine0.x * kChunkExtentMm << " " << e.pos_mm.y - c_mine0.y * kChunkExtentMm << " " << e.pos_mm.z - c_mine0.z * kChunkExtentMm << std::endl;
''')
sub('''            peak_eye_y = std::max(peak_eye_y, br_y);
''','''            peak_eye_y = std::max(peak_eye_y, br_y);
            if (s % 4 == 0) std::cout << "[PROBE] bridge " << s << " z " << br_z - p_settle->hub_lz << " y " << br_y - p_settle->floor_ly << " v " << br_ctrl.vz << std::endl;
''')
sub('''        CHECK_MSG(stayed_dry && br_z > p_settle->hub_lz + 3.6f''','''        {
            const auto old_w = world::World::create(seed, *config::resolve_rule_stack("default", seed, config::WorldGenerator::V300));
            runtime::InfiniteWorldStreamer o(old_w, 1u, 32u, 320u);
            float x = 16.384f, y = 12.4f, z = 16.384f;
            o.teleport_to_chunk(c_settle0.x, c_settle0.y, c_settle0.z, x, y, z, true);
            x = p_settle->hub_lx, z = p_settle->hub_lz - 4.4f, y = p_settle->floor_ly + 1.68f;
            runtime::FpsControllerState c{};
            for (int s = 0; s < 115; ++s) {
                o.step_fps_controller(x, y, z, c, 0.0f, 1.0f, 0.0f, false, false, false, false, 0.025f);
                if (s % 4 == 0) std::cout << "[PROBE] old bridge " << s << " z " << z - p_settle->hub_lz << " y " << y - p_settle->floor_ly << " v " << c.vz << std::endl;
            }
        }
        CHECK_MSG(stayed_dry && br_z > p_settle->hub_lz + 3.6f''')
sub('''                                (d <= Tree::kSolidMm) != (t <= Tree::kSolidMm)) {
                                ++wrong;
''','''                                (d <= Tree::kSolidMm) != (t <= Tree::kSolidMm)) {
                                ++wrong;
                                std::cout << "[PROBE] 3.32k chunk " << kc.x << " " << kc.y << " " << kc.z << " at " << (x + (y / 2) % 2) * 512 + 256 << " " << (y + (z / 2) % 2) * 512 + 256 << " " << (z + (x / 2) % 2) * 512 + 256 << " world " << d << " tree " << t << std::endl;
''')
io.open(T,'w',encoding='utf-8',newline='').write(s)
