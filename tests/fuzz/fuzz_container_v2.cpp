#include "islwe/persistence/container_v2.hpp"
#include "islwe/persistence/zstd_codec.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/flux_ledger.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    islwe::ParserLimits limits{};
    limits.max_record_raw_bytes = 4u * 1024u * 1024u;
    limits.max_record_payload_bytes = 4u * 1024u * 1024u;
    limits.max_directory_entries = 4096u;

    const std::span<const std::uint8_t> raw_span(data, size);

    islwe::persistence::RecoveryReport rep{};
    auto sc = islwe::persistence::SaveContainer::open_from_bytes(raw_span, limits, &rep);
    if (sc) {
        (void)sc->read_all_live_segments();
        (void)sc->load_world_snapshot();
        (void)sc->load_player_state();
    }

    (void)islwe::tx::deserialize_upgx_batch(raw_span, limits.max_record_raw_bytes);
    (void)islwe::world::deserialize_event_stub_batch(raw_span);
    if (size >= 4u) {
        const std::uint32_t raw_hint =
            static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8u) |
            (static_cast<std::uint32_t>(data[2]) << 16u) | (static_cast<std::uint32_t>(data[3]) << 24u);
        const std::size_t expected_raw = std::min<std::size_t>(raw_hint, 262144u);
        (void)islwe::persistence::zstd_decompress(raw_span.subspan(4u), expected_raw, limits);
    }
    return 0;
}
