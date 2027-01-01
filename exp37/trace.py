# trace.py: writes each second of the long wait in the room with firedamp of seed 153
import pathlib

NL = '"' + chr(92) + 'n"'


def sub(path, pairs):
    p = pathlib.Path(path)
    t = p.read_bytes().decode('utf-8')
    for a, b in pairs:
        assert t.count(a) == 1, (path, t.count(a), a[:80])
        t = t.replace(a, b.replace('NL_', NL))
    p.write_bytes(t.encode('utf-8'))


sub('tests/islwe_tests/air_and_flame.cpp', [
    ("    for (int i = 0; i < wait_steps; i += 200) {\n", """    for (int i = 0; i < wait_steps; i += 1) {
        const auto& b = g.st->authoritative_character_body();
        const auto o = g.st->origin_chunk();
        if (i % 20 == 0 || o != *room || g.p.fps_ctrl.health_hp < 99.0f) {
            std::cerr << "step " << i << " in " << name_of(o) << " of " << name_of(*room) << " at " << g.p.lx << "," << g.p.ly << "," << g.p.lz << " health "
                      << g.p.fps_ctrl.health_hp << " dead " << g.p.fps_ctrl.is_dead << " of " << g.p.fps_ctrl.last_death_cause << " push " << b.push_mm_s.x << "," << b.push_mm_s.z
                      << " has cells " << g.w.Hcal.gas_grids.contains(*room) << NL_;
            for (const auto& e : g.st->snapshot_entities()) {
                const double away = apart_m(e.pos_mm, {b.pos.x_mm, b.pos.y_mm, b.pos.z_mm});
                if (away < 3.0) std::cerr << "   " << e.name << " " << away << NL_;
            }
        }
        if (!g.w.Hcal.gas_grids.contains(*room)) std::exit(7);
        g.step(1);
    }
    for (int i = 0; i < wait_steps; i += 200) {
"""),
])
