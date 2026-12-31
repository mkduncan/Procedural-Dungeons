"""findfall.py: makes test 6.AN say, for many worlds, what the blows of its player do. For looking only."""
import pathlib

p = pathlib.Path("tests/islwe_tests/fights_go_on.cpp")
t = p.read_bytes().decode("utf-8")
old = "    for (const int later : {0, 10}) {" + chr(10) + "        Game a(42ull, 1u, 0u);" + chr(10)
assert t.count(old) == 1
new = r'''    for (std::uint64_t seed = 40; seed < 100; ++seed) {
        Game a(seed, 1u, 0u);
        std::string roofs;
        for (const auto& roof : a.w.Rho.spans)
            if (roof.chunk == a.st->origin_chunk())
                roofs += " " + std::to_string(roof.safety_factor_q16) + (roof.collapsed ? "x" : "");
        int blows = 0, dug = 0;
        std::string last;
        bool broke = false;
        for (; blows < 12 && !broke; ++blows) {
            const float turn = static_cast<float>(blows) * 0.785f;
            const auto hit = a.st->strike_survey_hammer(a.p.lx, a.p.ly, a.p.lz, 0.55f * std::cos(turn), -0.82f,
                                                        0.55f * std::sin(turn), true, a.p.fps_ctrl);
            broke = hit.triggered_collapse;
            dug += hit.carved_voxel ? 1 : 0;
            if (blows < 3) last += " | " + std::to_string(hit.distance_m) + " " + std::to_string(hit.post_strike_sf) + " " + hit.report.substr(0, 60);
        }
        const std::size_t there = pieces(a).size(), heaps = a.w.E.population.heaps.size();
        int steps = 0;
        for (; steps < 240 && a.w.E.population.heaps.size() == heaps; ++steps) a.step({});
        const bool good = broke && there >= 2u && steps > 15 && steps < 200 && pieces(a).empty() && a.w.E.population.heaps.size() == heaps + 1u;
        std::printf("[FALL] %s seed %llu roofs%s blows %d dug %d broke %d pieces %zu heaps %zu steps %d then %zu pieces %zu heaps%s\n",
                    good ? "GOOD" : "no", static_cast<unsigned long long>(seed), roofs.c_str(), blows, dug, broke, there,
                    heaps, steps, pieces(a).size(), a.w.E.population.heaps.size(), last.c_str());
        std::fflush(stdout);
    }
    std::exit(0);
'''
p.write_bytes(t.replace(old, new + old).encode("utf-8"))
