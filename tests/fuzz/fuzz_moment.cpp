#include "play_moment.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace islwe;
    const std::span<const std::uint8_t> bytes(data, size);
    const auto moment = runtime::deserialize_moment({}, bytes);
    if (!moment) return 0;
    // There is one way to write each moment, so what is accepted is written back the same.
    if (!std::ranges::equal(runtime::serialize_moment(*moment), bytes)) std::abort();

    // The game takes the ground up as it is, so creatures must be able to look for ways over whatever is accepted.
    navigation::WalkMesh mesh;
    for (const auto& g : moment->ground) {
        mesh.set_tile(g.tile);
        for (const AabbMm& box : g.changed_mm)
            mesh.close(g.tile->chunk, box);
    }
    for (const auto& g : moment->ground) {
        const auto& corners = g.tile->vertices;
        if (corners.empty()) continue;
        const ChunkCoord3D c = g.tile->chunk;
        const auto at = [&](const navigation::WalkTile::Vertex& v) {
            return Vec3Mm{c.x * kChunkExtentMm + v.x * 256, c.y * kChunkExtentMm + v.y_mm,
                          c.z * kChunkExtentMm + v.z * 256};
        };
        navigation::WalkQuery q;
        q.start_mm = at(corners.front());
        q.goal_mm = at(corners.back());
        (void)mesh.find_way(q);
        q.goal_mm.x += kChunkExtentMm; // Into the next room
        q.gate_open = [](ChunkCoord3D, Vec3Mm) { return true; };
        (void)mesh.find_way(q);
    }
    return 0;
}
