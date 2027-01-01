// Experiment, never merged: how long the save container takes for a world, and the world for its hash. The same file is
// built with the libraries of both versions. save_cost <name> <save>...
#include "islwe/persistence/container_v2.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <vector>

using namespace islwe;

template <typename F> static double median_ms(int runs, F&& f) {
    std::vector<double> ms;
    for (int i = 0; i < runs; ++i) {
        const auto t = std::chrono::steady_clock::now();
        f();
        ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
    }
    std::ranges::sort(ms);
    return ms[ms.size() / 2];
}

// 3.7.0 also says in the file which generator made the world.
template <typename W> static auto new_save(const std::filesystem::path& to, const W& w) {
    if constexpr (requires { persistence::SaveContainer::create_new(to, w); })
        return persistence::SaveContainer::create_new(to, w);
    else
        return persistence::SaveContainer::create_new(to, w.Omega.world_id, w.Omega.master_seed);
}

int main(int n, char** v) {
    for (int i = 2; i < n; ++i) {
        auto sc = persistence::SaveContainer::open_existing(v[i]);
        if (!sc) { std::printf("%s: cannot open %s\n", v[1], v[i]); return 1; }
        auto w = sc->load_world_snapshot();
        auto ps = sc->load_player_state();
        if (!w || !ps) { std::printf("%s: cannot read %s\n", v[1], v[i]); return 1; }
        const std::filesystem::path to = std::filesystem::temp_directory_path() / "save_cost.islwe";
        unsigned sum = 0;
        const double hash = median_ms(101, [&] { sum += w->compute_authoritative_hash()[0]; });
        const double save = median_ms(101, [&] {
            std::filesystem::remove(to);
            auto out = new_save(to, *w);
            if (!out || !out->save_world_snapshot(*w, true, &*ps)) std::printf("not saved\n");
        });
        const double load = median_ms(41, [&] {
            auto in = persistence::SaveContainer::open_existing(to);
            if (!in || !in->load_world_snapshot() || !in->load_player_state()) std::printf("not loaded\n");
        });
        std::printf("COST %s of %s: %ju bytes, hash %.2f ms, save %.2f ms, load %.2f ms (%u)\n", v[1], v[i],
                    static_cast<std::uintmax_t>(std::filesystem::file_size(to)), hash, save, load, sum);
    }
}
