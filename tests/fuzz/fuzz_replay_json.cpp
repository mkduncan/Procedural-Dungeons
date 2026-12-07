#include "islwe/simulation/living_world.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view sv(reinterpret_cast<const char*>(data), size);
    auto sess = islwe::simulation::ReplaySession::from_json_verified(sv);
    if (sess) {
        (void)sess->to_canonical_json_checksummed();
    }
    return 0;
}
