#pragma once

#include "islwe/core/checked_math.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <span>
#include <string_view>

namespace islwe {

// Warning-clean CRC-32C (Castagnoli) (§3.4.1)
[[nodiscard]] constexpr std::uint32_t crc32c(std::span<const std::uint8_t> data) noexcept {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::uint8_t byte : data) {
        crc ^= static_cast<std::uint32_t>(byte);
        for (int bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = 0u - (crc & 1u);
            crc = (crc >> 1) ^ (0x82F63B78u & mask);
        }
    }
    return ~crc;
}

[[nodiscard]] inline std::uint32_t crc32c_str(std::string_view s) noexcept {
    return crc32c(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()));
}

// Complete BLAKE3-256 (§3.4.2)
[[nodiscard]] Blake3Hash blake3_hash(std::span<const std::uint8_t> data) noexcept;
[[nodiscard]] Blake3Hash blake3_hash(std::string_view text) noexcept;
[[nodiscard]] Blake3Hash blake3_keyed_hash(const std::array<std::uint8_t, 32>& key32,
                                           std::span<const std::uint8_t> data) noexcept;
[[nodiscard]] Blake3Hash blake3_derive_key(std::string_view context_ascii,
                                           std::span<const std::uint8_t> key_material) noexcept;

// Master seed & Philox-4x32-10 (§3.4.3)
using PhiloxKey = std::array<std::uint32_t, 2>;
using PhiloxCounter = std::array<std::uint32_t, 4>;

[[nodiscard]] WorldKey derive_world_key(const Seed128& master_seed) noexcept;

struct PhiloxStream {
    PhiloxKey key{};
    PhiloxCounter counter{};
};

// Domain-separated Philox stream & StableId derivation (§3.1, §3.4.3).
// V3 uses 64-bit sample_ordinal; *_v2 preserves the pinned 32-bit V2 generator/save ordinal encoding.
[[nodiscard]] PhiloxStream derive_philox_stream(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                                std::span<const std::uint8_t> scope_bytes,
                                                std::uint64_t sample_ordinal = 0) noexcept;

[[nodiscard]] PhiloxStream derive_philox_stream_v2(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                                   std::span<const std::uint8_t> scope_bytes,
                                                   std::uint32_t sample_ordinal = 0) noexcept;

[[nodiscard]] StableId derive_stable_id(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                        std::span<const std::uint8_t> scope_bytes, std::uint64_t ordinal = 0) noexcept;

[[nodiscard]] StableId derive_stable_id_v2(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                           std::span<const std::uint8_t> scope_bytes,
                                           std::uint32_t ordinal = 0) noexcept;

class StableIdRegistry {
public:
    void clear() noexcept { digests_.clear(); }
    [[nodiscard]] std::size_t size() const noexcept { return digests_.size(); }
    [[nodiscard]] const Blake3Hash* find_digest(StableId id) const noexcept;
    [[nodiscard]] StableId derive_and_register(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                               std::uint16_t kind_u16, std::span<const std::uint8_t, 16> scope_16b,
                                               std::uint64_t ordinal = 0);
    bool insert_known_digest_for_test(StableId id, const Blake3Hash& digest);

private:
    std::map<StableId, Blake3Hash> digests_;
};

[[nodiscard]] StableId derive_stable_id_v3(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                           std::uint16_t kind_u16, std::span<const std::uint8_t, 16> scope_16b,
                                           std::uint64_t ordinal = 0, StableIdRegistry* registry = nullptr);

[[nodiscard]] constexpr std::array<std::uint32_t, 4> philox4x32_10(PhiloxCounter c, PhiloxKey k) noexcept {
    for (int r = 0; r < 10; ++r) {
        if (r > 0) {
            k[0] += 0x9E3779B9u;
            k[1] += 0xBB67AE85u;
        }
        const std::uint64_t p0 = static_cast<std::uint64_t>(c[0]) * 0xD2511F53ull;
        const std::uint64_t p1 = static_cast<std::uint64_t>(c[2]) * 0xCD9E8D57ull;
        const auto hi0 = static_cast<std::uint32_t>(p0 >> 32);
        const auto lo0 = static_cast<std::uint32_t>(p0);
        const auto hi1 = static_cast<std::uint32_t>(p1 >> 32);
        const auto lo1 = static_cast<std::uint32_t>(p1);
        c = {hi1 ^ c[1] ^ k[0], lo1, hi0 ^ c[3] ^ k[1], lo0};
    }
    return c;
}

constexpr void increment_philox_counter(PhiloxCounter& c) noexcept {
    if (++c[0] == 0u) {
        if (++c[1] == 0u) {
            if (++c[2] == 0u) {
                ++c[3];
            }
        }
    }
}

[[nodiscard]] constexpr std::uint32_t uniform_int(std::uint32_t bound, PhiloxCounter& c, PhiloxKey k) noexcept {
    auto w = philox4x32_10(c, k);
    increment_philox_counter(c);
    if (bound <= 1u) return 0u;
    const std::uint64_t b = static_cast<std::uint64_t>(bound);
    const std::uint64_t threshold = (0ull - b) % b;
    for (;;) {
        const std::uint64_t x = static_cast<std::uint64_t>(w[0]) | (static_cast<std::uint64_t>(w[1]) << 32);
        const WideInt128 prod = wide_mul_u64(x, b);
        if (prod.lo >= threshold) {
            return static_cast<std::uint32_t>(prod.hi);
        }
        w = philox4x32_10(c, k);
        increment_philox_counter(c);
    }
}

[[nodiscard]] constexpr bool bernoulli_raw(std::uint16_t p_raw, const std::array<std::uint32_t, 4>& block) noexcept {
    if (p_raw == 0u) return false;
    if (p_raw == 65535u) return true;
    return ((static_cast<std::uint64_t>(block[0]) * 65535ull) >> 32) < static_cast<std::uint64_t>(p_raw);
}

[[nodiscard]] constexpr bool bernoulli(UnitRatioU16 p, const std::array<std::uint32_t, 4>& block) noexcept {
    return bernoulli_raw(p.raw, block);
}

} // namespace islwe
