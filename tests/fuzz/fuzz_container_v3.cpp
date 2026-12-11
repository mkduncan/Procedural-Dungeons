#include "islwe/persistence/container_v2.hpp"
#include "islwe/persistence/zstd_codec.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    islwe::ParserLimits limits{};
    limits.max_record_raw_bytes = 4u * 1024u * 1024u;
    limits.max_record_payload_bytes = 4u * 1024u * 1024u;
    limits.max_tx_raw_bytes = 8u * 1024u * 1024u;
    limits.max_file_bytes = 16u * 1024u * 1024u;
    limits.max_directory_entries = 4096u;

    const std::span<const std::uint8_t> raw_span(data, size);

    islwe::persistence::RecoveryReport rep{};
    if (auto sc = islwe::persistence::SaveContainer::open_from_bytes(raw_span, limits, &rep)) {
        const auto live = sc->read_all_live_segments();
        const auto world = sc->load_world_snapshot();
        const auto player = sc->load_player_state();
        if (!live.has_value() && !world.has_value() && !player.has_value()) {
            return 0;
        }
    }

    if (size >= 4u) {
        const std::uint32_t raw_hint =
            static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8u) |
            (static_cast<std::uint32_t>(data[2]) << 16u) | (static_cast<std::uint32_t>(data[3]) << 24u);
        const std::size_t expected_raw = std::min<std::size_t>(raw_hint, 262144u);
        const auto zres = islwe::persistence::zstd_decompress(raw_span.subspan(4u), expected_raw, limits);
        if (!zres.has_value()) {
            return 0;
        }
    }

    if (size >= 2u) {
        const std::size_t n = std::min<std::size_t>(size / 2u, 256u);
        std::vector<std::int16_t> samples(n);
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint16_t u = static_cast<std::uint16_t>(static_cast<unsigned>(data[2u * i]) |
                                                               (static_cast<unsigned>(data[2u * i + 1u]) << 8u));
            samples[i] = static_cast<std::int16_t>(u);
        }
        islwe::persistence::migrate_v2_brick_samples_to_v3(samples);
    }
    return 0;
}
