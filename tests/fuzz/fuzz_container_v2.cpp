#include "islwe/persistence/container_v2.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    islwe::ParserLimits limits{};
    limits.max_record_raw_bytes = 4u * 1024u * 1024u;
    limits.max_record_payload_bytes = 4u * 1024u * 1024u;
    limits.max_directory_entries = 4096u;

    islwe::persistence::RecoveryReport rep{};
    auto sc =
        islwe::persistence::SaveContainer::open_from_bytes(std::span<const std::uint8_t>(data, size), limits, &rep);
    if (sc) {
        (void)sc->read_all_live_segments();
        (void)sc->load_world_snapshot();
        (void)sc->load_player_state();
    }
    return 0;
}
