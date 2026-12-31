#pragma once

#include "islwe/core/types.hpp"
#include "islwe/navigation/walk_mesh.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace islwe::tests {

struct FloodCounts {
    std::size_t pairs{0};   // of places,
    std::size_t flooded{0}; // of which so many are joined for a flood,
    std::size_t found{0};   // and for so many of these there is a way.
    std::size_t beyond{0};  // Ways to places that the flood does not get to
    std::size_t layers{0};  // Of those flooded: from a chunk to one above or below,
    std::size_t climbed{0}; // and with a way
    std::string wrong;
};

// S02: between places on the floors of some chunks, a way is found wherever a flood through the same cells gets.
void compare_with_flood(const std::string& world, const std::map<ChunkCoord3D, navigation::WalkFloors>& floors,
                        const navigation::WalkMesh& mesh, std::uint32_t seed, int pairs, FloodCounts& n);

} // namespace islwe::tests
