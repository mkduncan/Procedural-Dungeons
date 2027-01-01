"""One long game is saved every seven steps, and in the step after each change of room, death, return to life and move of
a gate. Each save is loaded and must hold the same moment and take the same 21 steps."""
p = "tests/islwe_tests/fights_go_on.cpp"
s = open(p, encoding="utf-8").read()
def put(a, b):
    global s
    assert s.count(a) == 1, (s.count(a), a)
    s = s.replace(a, b)
put("""void save_and_go_on(std::uint64_t seed, const std::filesystem::path& dir, ResumeCounts& n) {
""", """void save_often(std::uint64_t seed, const std::filesystem::path& dir) {
    constexpr int kSteps = 2'000, kEvery = 7, kOn = 21;
    Game a(seed, 1u, 0u);
    if (!meet_a_predator(a)) return;
    struct Kept {
        std::filesystem::path file;
        std::vector<std::uint8_t> moment;
        int at;
        std::string why;
    };
    struct Went {
        Blake3Hash all, rest;
        Vec3Mm feet;
        world::Population population;
    };
    std::map<int, Kept> kept;
    std::map<int, Went> went;
    std::map<std::string, std::size_t> reasons;
    std::set<int> saved;
    std::size_t saves = 0, taken = 0, same = 0, alike = 0;
    std::size_t deaths = a.p.fps_ctrl.death_count, shown = 0;
    ChunkCoord3D room = a.st->origin_chunk();
    bool dead = false, gates = false;
    const auto second = dir / ("often_second_" + std::to_string(seed) + ".islwe");
    std::string wrong;
    for (int i = 0; i < kSteps; ++i) {
        std::string why;
        if (a.st->origin_chunk() != room) why += " room";
        if (a.p.fps_ctrl.is_dead != dead) why += dead ? " back" : " died";
        const bool moving = a.st->any_gate_moves();
        if (moving != gates) why += " gate";
        room = a.st->origin_chunk();
        dead = a.p.fps_ctrl.is_dead;
        gates = moving;
        if (i % kEvery == 0) why += " time";
        if (!why.empty() && i + kOn <= kSteps) {
            Kept k{dir / ("often_" + std::to_string(seed) + "_" + std::to_string(i) + ".islwe"), {}, i, why};
            k.moment = a.save(k.file);
            kept.emplace(i, std::move(k));
            saved.insert(i);
            ++saves;
            ++reasons[why];
        }
        play_step(a, i);
        went[i] = {a.w.compute_authoritative_hash(), a.hash_for_replay(), a.feet(), a.w.E.population};
        std::erase_if(went, [&](const auto& e) { return e.first < i - kOn - 2; });
        const auto it = kept.find(i + 1 - kOn);
        if (it == kept.end()) continue;
        const Kept k = std::move(it->second);
        kept.erase(it);
        const std::string who = "[OFTEN] seed " + std::to_string(seed) + " saved before step " + std::to_string(k.at) + " (" + k.why + " ): ";
        Game b(k.file, 2u, 0u);
        std::filesystem::remove(k.file);
        if (!b.resumed) {
            const auto m = runtime::deserialize_moment(a.w.Omega.world_key, k.moment);
            wrong += who + "not taken up, " + (m ? "room " + std::to_string(m->origin.x) + " " + std::to_string(m->origin.y) + " " + std::to_string(m->origin.z) : m.error().message) + "\\n";
            continue;
        }
        ++taken;
        const auto again = b.save(second);
        std::filesystem::remove(second);
        if (again == k.moment) ++same;
        else if (shown++ < 30u) wrong += who + "another moment:" + differ(a, b, k.moment, again).substr(0, 600) + "\\n";
        int j = k.at;
        for (; j < k.at + kOn; ++j) {
            if (j > k.at && saved.contains(j)) {
                (void)b.save(second);
                std::filesystem::remove(second);
            }
            play_step(b, j);
            const Went& w = went.at(j);
            if (b.w.compute_authoritative_hash() == w.all) continue;
            std::string what = "step " + std::to_string(j - k.at) + " differs: feet (" + std::to_string(w.feet.x) + "," + std::to_string(w.feet.y) + "," + std::to_string(w.feet.z) + ")/(" + std::to_string(b.feet().x) + "," + std::to_string(b.feet().y) + "," + std::to_string(b.feet().z) + ")";
            if (b.hash_for_replay() != w.rest) what += " not only creatures";
            const auto &pa = w.population.inhabitants, &pb = b.w.E.population.inhabitants;
            what += " " + std::to_string(pa.size()) + "/" + std::to_string(pb.size()) + " creatures, " + std::to_string(w.population.things.size()) + "/" + std::to_string(b.w.E.population.things.size()) + " things";
            for (std::size_t q = 0; q < std::min(pa.size(), pb.size()) && what.size() < 700u; ++q) {
                const world::InhabitantState &x = pa[q], &y = pb[q];
                if (x == y) continue;
                what += " " + pa[q].name + " (" + std::to_string(x.pos_mm.x) + "," + std::to_string(x.pos_mm.y) + "," + std::to_string(x.pos_mm.z) + ")/(" + std::to_string(y.pos_mm.x) + "," + std::to_string(y.pos_mm.y) + "," + std::to_string(y.pos_mm.z) + ")";
            }
            if (shown++ < 30u) wrong += who + what + "\\n";
            break;
        }
        alike += j == k.at + kOn;
    }
    std::string why;
    for (const auto& [name, count] : reasons) why += ", " + std::to_string(count) + " for" + name;
    std::cout << wrong << "[OFTEN] seed " << seed << ": " << saves << " saves" << why << "; " << taken << " taken up, " << same << " the same moment, " << alike << " took the same " << kOn << " steps; " << a.p.fps_ctrl.death_count - deaths << " deaths, " << a.p.fps_ctrl.melee_hits_total << " blows" << std::endl;
    CHECK(taken + kept.size() == saves && same == taken && alike == taken);
}

void save_and_go_on(std::uint64_t seed, const std::filesystem::path& dir, ResumeCounts& n) {
    if (std::getenv("OFTEN") != nullptr) {
        save_often(seed, dir);
        return;
    }
""")
put("""        save_and_go_on(s, dir, n);
""", """        save_and_go_on(s, dir, n);
    if (std::getenv("OFTEN") != nullptr) return;
""")
for h in ("map", "set"):
    if f"#include <{h}>" not in s:
        s = s.replace("#include <optional>\n", f"#include <optional>\n#include <{h}>\n", 1)
open(p, "w", encoding="utf-8").write(s)
h = "libs/L8_runtime/include/infinite_world.hpp"
s = open(h, encoding="utf-8").read()
put("""    std::map<ChunkCoord3D, bool> gate_open_states_;
""", """public:
    [[nodiscard]] bool any_gate_moves() const {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        return !gates_moving_.empty();
    }

private:
    std::map<ChunkCoord3D, bool> gate_open_states_;
""")
open(h, "w", encoding="utf-8").write(s)
