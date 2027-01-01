import io
T='apps/islwe_game/main.cpp'
s=io.open(T,encoding='utf-8',newline='').read()
def sub(a,b):
    global s
    assert s.count(a)==1,(s.count(a),a)
    s=s.replace(a,b)
sub('''    if (args.has("yaw-deg")) st.yaw = static_cast<float>(*yaw_res) * (3.14159265f / 180.0f);
''','''    if (args.has("yaw-deg")) st.yaw = static_cast<float>(*yaw_res) * (3.14159265f / 180.0f);
    if (const char* want = std::getenv("EXP_CARE")) { // Before a pillar (1) or an old fall (2), or in a mine with rails on a bank (3)
        const int kind = want[0] - '0';
        int nth = std::getenv("EXP_NTH") ? std::atoi(std::getenv("EXP_NTH")) : 0;
        for (int i = 0; i < 147; ++i) {
            const ChunkCoord3D c{i % 7 - 3, -(i / 49), (i / 7) % 7 - 3};
            const auto plan = streamer_ptr->ensure_plan(c.x, c.y, c.z);
            const bool mine = plan->archetype == runtime::ChunkArchetype::DelverMine;
            const bool fits = (kind == 3) ? (mine && plan->mine_lanes[0].bank_m > 0.3f) : (static_cast<int>(plan->roof_care) == kind && !plan->has_water);
            if (!fits || nth-- > 0) continue;
            streamer_ptr->teleport_to_chunk(c.x, c.y, c.z, st.lx, st.ly, st.lz, true);
            streamer_ptr->flush_streaming();
            const float to_x = (kind == 3) ? plan->hub_lx : plan->roof_care_lx, to_z = (kind == 3) ? plan->hub_lz : plan->roof_care_lz;
            float best = -1.0f, bx = plan->hub_lx, bz = plan->hub_lz;
            for (int k = 0; k < 72; ++k) {
                const float a = static_cast<float>(k) * 0.0872665f, far = (k % 2 == 0) ? 7.0f : 5.5f;
                const float x = to_x + std::cos(a) * far, z = to_z + std::sin(a) * far;
                float least = 9.0f;
                for (float t = 0.0f; t < 0.7f; t += 0.05f)
                    least = std::min(least, streamer_ptr->eval_local_sdf(x + (to_x - x) * t, plan->floor_ly + 1.6f, z + (to_z - z) * t));
                if (least > best) best = least, bx = x, bz = z;
            }
            st.lx = bx, st.lz = bz, st.ly = plan->floor_ly + 1.9f;
            streamer_ptr->sync_authoritative_body_from_local(st.lx, st.ly, st.lz, st.fps_ctrl);
            st.yaw = std::atan2(to_x - bx, -(to_z - bz));
            std::cout << "[CARE] kind " << kind << " room " << c.x << " " << c.y << " " << c.z << " at " << to_x << " " << to_z << " from " << bx << " " << bz << " free " << best << " r " << plan->roof_care_r << " roof " << plan->roof_care_roof_ly - plan->floor_ly << std::endl;
            break;
        }
    }
''')
sub('''    st.prev_lx = st.lx;
    st.prev_ly = st.ly;
    st.prev_lz = st.lz;
    if (args.has("yaw-deg"))''','''    if (std::getenv("EXP_FALL")) { // On the floor that is there
        float y = streamer_ptr->ensure_plan(streamer_ptr->origin_chunk().x, streamer_ptr->origin_chunk().y, streamer_ptr->origin_chunk().z)->floor_ly + 2.5f;
        while (y > 0.0f && streamer_ptr->eval_local_sdf(st.lx, y, st.lz) > 0.05f) y -= 0.05f;
        st.ly = y + 1.75f;
        streamer_ptr->sync_authoritative_body_from_local(st.lx, st.ly, st.lz, st.fps_ctrl);
        std::cout << "[FALL] stands at " << st.lx << " " << st.ly << " " << st.lz << std::endl;
    }
    st.prev_lx = st.lx;
    st.prev_ly = st.ly;
    st.prev_lz = st.lz;
    if (args.has("yaw-deg"))''')
sub('''            const bool want_capture_now = !pending_qa''','''            static bool falls = false;
            falls = falls || streamer_ptr->active_fracture_shard_count() > 0u;
            if (std::getenv("EXP_FALL") && st.frame_num >= 20u) {
                if (!falls && st.frame_num % 4u == 0u && st.frame_num < 80u) {
                    simulation::RecordedCommand dig{};
                    dig.at_tick = w.Omega.now;
                    dig.command_type = "excavate";
                    dig.chunk = streamer_ptr->origin_chunk();
                    dig.arg0 = 3'000LL, dig.arg1 = 3'000LL, dig.arg2 = 3'000LL, dig.arg3 = 1'500LL;
                    simulation::apply_recorded_command(w, dig);
                }
                if (st.frame_num % 3u == 0u && !last_frame) {
                    std::string n = std::to_string(1000u + st.frame_num).substr(1);
                    pending_qa_screenshot_path = args.get("screenshot") + "-" + n + ".bmp";
                }
                if (falls) std::cout << "[FALL] frame " << st.frame_num << " pieces " << streamer_ptr->active_fracture_shard_count() << " hp " << st.fps_ctrl.health_hp << " at " << st.lx << " " << st.ly << " " << st.lz << std::endl;
            }
            const bool want_capture_now = !pending_qa''')
s='#include <cstdlib>\n'+s
io.open(T,'w',encoding='utf-8',newline='').write(s)
