#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"

#include <cstdint>

namespace islwe::tools {

// What a part of a world is like, by its rock as the game evaluates it, for `islwe_worldtool census`
struct CensusPart {
    ChunkCoord3D middle{};
    std::int64_t across{9}; // Chunks to the east and to the south
    std::int64_t up{3};
    bool caverns{true}; // Look for the nearest great cavern in the region and in those around it
};

[[nodiscard]] JsonValue take_census(const Seed128& seed, const CensusPart& part);

} // namespace islwe::tools
