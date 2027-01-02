static void look_around_held(runtime::InfiniteWorldStreamer& s, Vec3Mm feet) {
    const auto& b = s.authoritative_character_body();
    std::printf("LOOK body at %lld %lld %lld mode %d height %d radius %d vel %lld %lld %lld ground %d\n", (long long)feet.x, (long long)feet.y,
                (long long)feet.z, (int)b.mode, (int)b.height_mm, (int)b.radius_mm, (long long)b.vel_mm_s.x, (long long)b.vel_mm_s.y,
                (long long)b.vel_mm_s.z, (int)b.grounded);
    const ChunkCoord3D c{floor_div(feet.x, kChunkExtentMm), floor_div(feet.y, kChunkExtentMm), floor_div(feet.z, kChunkExtentMm)};
    for (const std::int64_t up : {-400LL, -200LL, -50LL, 0LL, 100LL, 350LL, 600LL, 900LL, 1300LL, 1680LL, 1720LL, 2100LL}) {
        for (const double far : {0.0, 160.0, 350.0}) {
            std::printf("LOOK %5lld at %3.0f:", (long long)up, far);
            for (int k = 0; k < (far == 0.0 ? 1 : 8); ++k) {
                const double a = k * 0.785398;
                const Vec3Mm r{feet.x + std::llround(far * std::sin(a)), feet.y + up, feet.z - std::llround(far * std::cos(a))};
                std::uint16_t m = 0;
                const auto e = s.eval_collision_sdf_mm(r, &m);
                std::printf(" %lld/%.0f/%u", (long long)e, (double)s.eval_world_sdf_global_mm(r) * 1000.0, (unsigned)m);
            }
            std::printf("\n");
        }
    }
    const auto near = [&](Vec3Mm p, double m) { return std::hypot(std::hypot((double)(p.x - feet.x), (double)(p.y - feet.y)), (double)(p.z - feet.z)) < m * 1000.0; };
    for (const auto& t : s.population().things)
        if (near(t.body.pos_mm, 4.0))
            std::printf("LOOK thing kind %d active %d fall %d at %lld %lld %lld shard %u home %lld %lld %lld\n", (int)t.kind, (int)t.active, (int)t.jolt_driven,
                        (long long)t.body.pos_mm.x, (long long)t.body.pos_mm.y, (long long)t.body.pos_mm.z, t.fracture_shard_index, (long long)t.home_chunk.x,
                        (long long)t.home_chunk.y, (long long)t.home_chunk.z);
    for (const auto& h : s.population().heaps)
        if (near(h.pos_mm, 6.0))
            std::printf("LOOK heap at %lld %lld %lld radius %lld\n", (long long)h.pos_mm.x, (long long)h.pos_mm.y, (long long)h.pos_mm.z, (long long)h.radius_mm);
    for (const auto& e : s.population().inhabitants)
        if (near(e.pos_mm, 4.0))
            std::printf("LOOK inhabitant kind %d active %d at %lld %lld %lld\n", (int)e.kind, (int)e.active, (long long)e.pos_mm.x, (long long)e.pos_mm.y, (long long)e.pos_mm.z);
    for (int i = 0; i < 27; ++i) {
        const ChunkCoord3D n{c.x + i % 3 - 1, c.y + i / 9 - 1, c.z + i / 3 % 3 - 1};
        if (s.sparse_edits_.contains(n) || s.packed_edits_.contains(n)) std::printf("LOOK edits in %lld %lld %lld\n", (long long)n.x, (long long)n.y, (long long)n.z);
        if (s.attached_world_ != nullptr)
            if (const auto it = s.attached_world_->Dcal.sdf_edits.find(n); it != s.attached_world_->Dcal.sdf_edits.end())
                for (const auto& d : it->second) {
                    const Vec3Mm at{n.x * kChunkExtentMm + d.local_center_mm.x, n.y * kChunkExtentMm + d.local_center_mm.y, n.z * kChunkExtentMm + d.local_center_mm.z};
                    if (near(at, 6.0))
                        std::printf("LOOK edit kind %d at %lld %lld %lld radius %lld half %lld %lld %lld tick %lld\n", (int)d.kind, (long long)at.x, (long long)at.y,
                                    (long long)at.z, (long long)d.radius_mm, (long long)d.half_extents_mm.x, (long long)d.half_extents_mm.y,
                                    (long long)d.half_extents_mm.z, (long long)d.tick);
                }
    }
    // What eight ways of walking, jumping, crouching and crawling come to from here
    for (int way = 0; way < 40; ++way) {
        runtime::FpsControllerState ctrl{};
        ctrl.eye_height_m = 1.72f;
        const ChunkCoord3D o = s.origin_chunk();
        float lx = (float)(feet.x - o.x * kChunkExtentMm) * 0.001f, ly = (float)(feet.y + 1720 - o.y * kChunkExtentMm) * 0.001f, lz = (float)(feet.z - o.z * kChunkExtentMm) * 0.001f;
        s.sync_authoritative_body_from_local(lx, ly, lz, ctrl);
        const double a = (way % 8) * 0.785398;
        const int kind = way / 8; // walks, jumps, crouches, crawls, stands
        int out = -1;
        for (int i = 0; i < 180; ++i) {
            s.step_fps_controller(lx, ly, lz, ctrl, kind == 4 ? 0.0f : (float)std::sin(a), kind == 4 ? 0.0f : -(float)std::cos(a), 0.0f, false, kind == 1 && i % 20 < 10, kind == 2, kind == 3, 1.0f / 60.0f);
            const auto& bb = s.authoritative_character_body();
            if (out < 0 && (std::hypot((double)(bb.pos.x_mm - feet.x), (double)(bb.pos.z_mm - feet.z)) > 1000.0 || bb.pos.y_mm < feet.y - 1000)) out = i;
        }
        const auto& bb = s.authoritative_character_body();
        std::printf("LOOK way %d kind %d: moved %lld %lld %lld ground %d mode %d out at %d\n", way % 8 * 45, kind, (long long)(bb.pos.x_mm - feet.x), (long long)(bb.pos.y_mm - feet.y),
                    (long long)(bb.pos.z_mm - feet.z), (int)bb.grounded, (int)bb.mode, out);
    }
    std::fflush(stdout);
    std::_Exit(0);
}

