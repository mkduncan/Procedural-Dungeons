# trace.py: writes each step of the walk of seed 134 and of the room with firedamp of seed 153
import pathlib

NL = '"' + chr(92) + 'n"'


def sub(path, pairs):
    p = pathlib.Path(path)
    t = p.read_bytes().decode('utf-8')
    for a, b in pairs:
        assert t.count(a) == 1, (path, t.count(a), a[:80])
        t = t.replace(a, b.replace('NL_', NL))
    p.write_bytes(t.encode('utf-8'))


sub('tests/islwe_tests/drawn_is_solid.cpp', [
    ("            bool went_through = false;\n            for (int step", """            bool went_through = false;
            const bool look = part.triangles.size() == 288u && dx == 0.0f;
            if (look) std::cout << "walk from " << x << "," << *feet << "," << z << " way " << -dz << " against " << at(part.low) << at(part.high) << NL_;
            for (int step"""),
    ("                went_through = inside_m(part, bx, bz, by + 0.5f, by + 1.6f) > 0.05f;\n", """                went_through = inside_m(part, bx, bz, by + 0.5f, by + 1.6f) > 0.05f;
                const auto& whole = room.st.authoritative_character_body();
                if (look) std::cout << "  " << step << ": " << bx << "," << by << "," << bz << " mode " << static_cast<int>(whole.mode) << " high " << whole.height_mm
                                    << " ground " << whole.grounded << " free at 350/mid/head " << room.solid(bx, by + 0.35f, bz) << "/"
                                    << room.solid(bx, by + 0.0005f * static_cast<float>(whole.height_mm), bz) << "/" << room.solid(bx, by + 0.001f * static_cast<float>(whole.height_mm) - 0.12f, bz)
                                    << " inside " << inside_m(part, bx, bz, by + 0.5f, by + 1.6f) << NL_;
"""),
])
sub('tests/islwe_tests/air_and_flame.cpp', [
    ("    g.step(40);\n    const auto plan = g.st->ensure_plan(room->x, room->y, room->z);\n", """    for (int i = 0; i < 40; ++i) {
        const auto& b = g.st->authoritative_character_body();
        const auto o = g.st->origin_chunk();
        std::cerr << "step " << i << " in " << name_of(o) << " of " << name_of(*room) << " at " << g.p.lx << "," << g.p.ly << "," << g.p.lz << " feet "
                  << static_cast<double>(b.pos.y_mm - o.y * kChunkExtentMm) * 0.001 << " mode " << static_cast<int>(b.mode) << " ground " << b.grounded
                  << " health " << g.p.fps_ctrl.health_hp << " push " << b.push_mm_s.x << "," << b.push_mm_s.z << " grids " << g.w.Hcal.gas_grids.size() << " blasts " << g.blasts() << NL_;
        if (i == 0)
            for (const auto& e : g.st->snapshot_entities()) {
                const double away = apart_m(e.pos_mm, {b.pos.x_mm, b.pos.y_mm, b.pos.z_mm});
                if (away < 8.0) std::cerr << "   " << e.name << " " << away << NL_;
            }
        g.step(1);
    }
    std::cerr << "then in " << name_of(g.st->origin_chunk()) << NL_;
    const auto plan = g.st->ensure_plan(room->x, room->y, room->z);
    std::cerr << "shaft down " << plan->portal_down << " " << plan->down_shaft_lx << "," << plan->down_shaft_lz << " r " << plan->down_shaft_r << " hub "
              << plan->hub_lx << "," << plan->hub_lz << " water " << plan->has_water << NL_;
"""),
])
