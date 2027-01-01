import io
T='tests/islwe_tests/roofs_hold.cpp'
s=io.open(T,encoding='utf-8',newline='').read()
def sub(a,b):
    global s
    assert s.count(a)==1,(s.count(a),a)
    s=s.replace(a,b)
NL='"'+chr(92)+'n"'
sub('#include "test_harness.hpp"\n','#include "test_harness.hpp"\n#include "infinite_world_internal.hpp"\n#include "infinite_world_roofs.hpp"\n')
sub('''        ++n.bare;
        return;
''','''        ++n.bare;
        float best = -99.0f, widest = -99.0f;
        int level = 0, roofed = 0, tried = 0;
        for (int i = 0; i < 24 * 14; ++i) {
            const float a = static_cast<float>(i % 24) * 0.2618f, out = 1.0f + 0.5f * static_cast<float>(i / 24);
            if (out > plan.hub_rx) continue;
            const float px = plan.hub_lx + std::cos(a) * out, pz = plan.hub_lz + std::sin(a) * out;
            const float room = runtime::detail::room_for_care_m(plan, px, pz);
            widest = std::max(widest, room);
            if (room < 0.5f) continue;
            ++tried;
            const float bed = runtime::detail::eval_chamber_floor_ly(plan, px, pz);
            if (!r.rock(in_world(c, px, bed - 0.5f, pz)) || r.rock(in_world(c, px, bed + 0.5f, pz))) continue;
            ++level;
            float y = plan.floor_ly + 1.0f;
            while (y < 28.7f && !r.rock(in_world(c, px, y, pz))) y += 0.2f;
            if (y >= 28.7f || y - plan.floor_ly <= 2.6f) continue;
            ++roofed;
            best = std::max(best, room);
        }
        std::cout << "[BARE] seed " << s << " " << name_of(c) << " kind " << static_cast<int>(plan.archetype) << " water " << plan.has_water << " mega " << plan.mega_vault.active << " r " << plan.hub_rx << " hub " << plan.hub_lx << " " << plan.hub_lz << " lobes " << plan.secondary_lobes.size() << " ways " << plan.horiz_capsules.size() << " ramps " << plan.spiral_ramps.size() << " shafts " << plan.vertical_shafts.size() << " widest " << widest << " tried " << tried << " level " << level << " roofed " << roofed << " best " << best << std::endl;
        return;
''')
sub('''    if (!open) say("has no dome above its heap");
''','''    if (!open) {
        say("has no dome above its heap");
        std::cout << "[DOME] seed " << s << " " << name_of(c) << " roof " << roof - fl << " lobes " << plan.secondary_lobes.size() << " water " << plan.has_water;
        for (float y = fl + 2.2f; y < roof + 1.4f; y += 0.2f)
            std::cout << " " << r.st->eval_world_sdf_global_mm(in_world(c, x, y, z)) << "/" << r.st->eval_world_sdf_global_mm(in_world(c, x, y, z), nullptr, false);
        std::cout << std::endl;
    }
''')
sub('''            !r.rock(in_world(c, bx, thing.ly - 0.20f, bz)))
            say("has a block that lies on nothing");
''','''            !r.rock(in_world(c, bx, thing.ly - 0.20f, bz))) {
            say("has a block that lies on nothing");
            std::cout << "[BLOCK] seed " << s << " " << name_of(c) << " at " << bx << " " << thing.ly - fl << " " << bz << " hub " << plan.hub_lx << " " << plan.hub_lz << " care " << x << " " << z << " r " << plan.roof_care_r;
            for (float y = thing.ly + 0.5f; y > thing.ly - 3.0f; y -= 0.25f)
                std::cout << " " << r.st->eval_world_sdf_global_mm(in_world(c, bx, y, bz));
            if (const auto it = r.w.Dcal.sdf_edits.find(c); it != r.w.Dcal.sdf_edits.end())
                for (const auto& e : it->second)
                    std::cout << " edit " << static_cast<int>(e.kind) << " " << e.local_center_mm.x << " " << e.local_center_mm.y << " " << e.local_center_mm.z << " r " << e.radius_mm;
            std::cout << std::endl;
        }
''')
sub('''        simulation::step_world_tick(r.w, kEnvStepTicks20Hz);
    }
    r.st->sync_world_edits_from_dcal(r.w, false);
    const auto& edits''','''        simulation::step_world_tick(r.w, kEnvStepTicks20Hz);
        if (under && f.came_down && r.st->active_fracture_shard_count() > 0u && n % 2u == 0u)
            std::cout << "[BELOW] seed " << s << " step " << n << " player " << p.lx << " " << p.ly << " " << p.lz << " hole " << (f.hole.x - c.x * kChunkExtentMm) << " " << (f.hole.y - c.y * kChunkExtentMm) << " " << (f.hole.z - c.z * kChunkExtentMm) << " dead " << p.fps_ctrl.is_dead << " hp " << p.fps_ctrl.health_hp << " swims " << p.fps_ctrl.swimming << " eye " << p.fps_ctrl.eye_height_m << " hits " << f.hits << std::endl;
    }
    r.st->sync_world_edits_from_dcal(r.w, false);
    const auto& edits''')
io.open(T,'w',encoding='utf-8',newline='').write(s)
