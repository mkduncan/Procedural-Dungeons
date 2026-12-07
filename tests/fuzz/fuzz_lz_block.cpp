#include "islwe/persistence/lz_block.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size < 4u) return 0;
    const std::size_t claimed_raw = static_cast<std::size_t>(islwe::decode_u32_le(data));
    const std::span<const std::uint8_t> payload(data + 4u, size - 4u);

    islwe::ParserLimits limits{};
    limits.max_record_raw_bytes = 4u * 1024u * 1024u;

    (void)islwe::persistence::lz_block_decompress(payload, claimed_raw, limits);
    (void)islwe::persistence::framed_lz_block_decompress(payload, claimed_raw, limits);

    // Also verify round-trip invariance on arbitrary small inputs
    if (payload.size() <= 65536u) {
        const auto comp = islwe::persistence::lz_block_compress(payload);
        const auto dec = islwe::persistence::lz_block_decompress(comp, payload.size(), limits);
        if (!dec || *dec != std::vector<std::uint8_t>(payload.begin(), payload.end())) {
            __builtin_trap();
        }
    }
    return 0;
}
