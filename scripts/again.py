"""The save is loaded once more, into the game that wrote it and went on (F9), and must go on as it did."""
p = "tests/islwe_tests/fights_go_on.cpp"
s = open(p, encoding="utf-8").read()
def put(a, b):
    global s
    assert s.count(a) == 1, (s.count(a), a)
    s = s.replace(a, b)
put("""    const std::vector<std::uint8_t> again = b.save(file);
    std::filesystem::remove(file);
    if (again == kept)
""", """    const std::vector<std::uint8_t> again = b.save(file);
    const auto was = Clock::now();
    (void)was;
    const int saved_at = i;
    std::vector<Blake3Hash> hashes;
    if (again == kept)
""")
put("""        play_step(a, i);
        play_step(b, i);
        ++n.steps;
""", """        play_step(a, i);
        play_step(b, i);
        ++n.steps;
        hashes.push_back(a.w.compute_authoritative_hash());
""")
put("""        n.wrong += who + "at the end the moment differs:" + differ(a, b, end_a, end_b);
""", """        n.wrong += who + "at the end the moment differs:" + differ(a, b, end_a, end_b);
    {
        auto sc = persistence::open_or_migrate_world_container(file);
        auto loaded = sc->load_world_snapshot();
        const auto ps = sc->load_player_state();
        a.w = std::move(*loaded);
        a.st->set_attached_world(&a.w);
        const bool resumed = game::restore_player_state_snapshot(*ps, a.w, *a.st, a.p);
        const auto third = a.save(dir / "third.islwe");
        std::string what = !resumed ? " not taken up" : third != kept ? " another moment" + which_part(*runtime::deserialize_moment(a.w.Omega.world_key, kept), *runtime::deserialize_moment(a.w.Omega.world_key, third)) + which_rooms(*runtime::deserialize_moment(a.w.Omega.world_key, kept), *runtime::deserialize_moment(a.w.Omega.world_key, third)) : "";
        std::size_t k = 0;
        Game c(file, 1u, 0u);
        for (; k < hashes.size(); ++k) {
            play_step(a, saved_at + static_cast<int>(k));
            play_step(c, saved_at + static_cast<int>(k));
            if (a.w.compute_authoritative_hash() != hashes[k]) { what += " step " + std::to_string(k) + " differs" + what_differs(a, c); break; }
        }
        std::cout << "[F9] seed " << seed << ": " << k << " of " << hashes.size() << " steps alike" << what.substr(0, 900) << std::endl;
        CHECK_MSG(k == hashes.size() && what.empty(), "F9 " + who + what.substr(0, 300));
        std::filesystem::remove(file);
        std::filesystem::remove(dir / "third.islwe");
    }
""")
if "#include <iostream>" not in s:
    s = s.replace("#include <algorithm>\n", "#include <algorithm>\n#include <iostream>\n", 1)
open(p, "w", encoding="utf-8").write(s)
