import pathlib
import sys

p = pathlib.Path(sys.argv[1]) / "apps/islwe_game/main.cpp"
s = p.read_text(encoding="utf-8")
a = "        step_us_samples.push_back(step_us);\n"
assert s.count(a) == 1
s = s.replace(
    a,
    a
    + """        if (std::getenv("ISLWE_PACE") != nullptr) {
            static auto next = std::chrono::steady_clock::now();
            next += std::chrono::milliseconds(50);
            std::this_thread::sleep_until(next);
        }
""",
)
b = "    const std::uint64_t step_p50_us = game::nearest_rank_percentile_u64(step_us_samples, 50.0);\n"
assert s.count(b) == 1
wait = (
    """std::cerr << " longest_wait_ms=" << streamer.walk_tile_numbers().longest_wait_ms
                  << " longest_build_ms=" << streamer.walk_tile_numbers().longest_build_ms;
"""
    if "head" in sys.argv[2:]
    else ""
)
s = s.replace(
    b,
    b
    + """    {
        auto sorted = step_us_samples;
        std::sort(sorted.begin(), sorted.end(), std::greater<>());
        std::cerr << "STEPS p50=" << step_p50_us
                  << " p99=" << game::nearest_rank_percentile_u64(step_us_samples, 99.0) << " slowest:";
        for (std::size_t i = 0; i < 10 && i < sorted.size(); ++i)
            std::cerr << " " << sorted[i];
        """
    + wait
    + """
        std::cerr << std::endl;
    }
""",
)
includes = "".join(f"#include <{h}>\n" for h in ("algorithm", "chrono", "cstdlib", "functional", "iostream", "thread"))
p.write_text(includes + s, encoding="utf-8")

# The benchmark takes the hash of the world after every step of a fight, which the game does not.
s = p.read_text(encoding="utf-8")
c = '                if (script == "fight") {\n                    step_hashes'
assert s.count(c) == 1
p.write_text(s.replace(c, c.replace('"fight")', '"fight" && std::getenv("ISLWE_HASHES") != nullptr)')), encoding="utf-8")
