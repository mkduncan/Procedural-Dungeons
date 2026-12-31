#include "islwe/world/population.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> bytes(data, size);
    if (const auto population = islwe::world::deserialize_population(bytes)) {
        // There is one way to write each population, so what is accepted is written back the same.
        if (!std::ranges::equal(islwe::world::serialize_population(*population), bytes)) std::abort();
    }
    return 0;
}
