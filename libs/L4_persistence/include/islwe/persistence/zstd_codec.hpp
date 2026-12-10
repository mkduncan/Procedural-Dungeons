#pragma once

#include "islwe/core/types.hpp"
#include "islwe/persistence/lz_block.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace islwe::persistence {

inline constexpr int kZstdDefaultLevel = 3;
inline constexpr std::uint32_t kZstdMaxWindowLog = 22u; // 4 MiB bounded window (§1.4 #8)

[[nodiscard]] Result<std::vector<std::uint8_t>> zstd_compress(std::span<const std::uint8_t> raw,
                                                              int level = kZstdDefaultLevel);

[[nodiscard]] Result<std::vector<std::uint8_t>>
zstd_decompress(std::span<const std::uint8_t> stored, std::size_t expected_raw_bytes, const ParserLimits& limits = {});

} // namespace islwe::persistence
