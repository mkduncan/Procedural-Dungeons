// Experiment, never merged: what this program says to each save of a folder
#include "islwe/core/checked_math.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/world/channels.hpp"
#include <filesystem>
#include <iostream>
int main(int argc, char** argv) {
    using namespace islwe;
    std::vector<std::filesystem::path> files;
    for (const auto& f : std::filesystem::directory_iterator(argv[argc - 1]))
        if (f.path().extension() == ".islwe") files.push_back(f.path());
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        const auto copy = std::filesystem::temp_directory_path() / f.filename();
        std::filesystem::copy_file(f, copy, std::filesystem::copy_options::overwrite_existing);
        std::cout << "SAVE " << f.filename().string() << ": ";
        const auto sc = persistence::open_or_migrate_world_container(copy);
        if (!sc) { std::cout << "open: " << sc.error().code << " " << sc.error().message << "\n"; continue; }
        const auto w = sc->load_world_snapshot();
        const auto p = sc->load_player_state();
        if (!w) std::cout << "world: " << w.error().code << " " << w.error().message << "; ";
        if (!p) std::cout << "player: " << p.error().code << " " << p.error().message << "; ";
        if (w && p) std::cout << "opens, tick " << w->Omega.now.ticks << ", " << w->Dcal.sdf_edits.size() << " edits";
        std::cout << std::endl;
    }
}
