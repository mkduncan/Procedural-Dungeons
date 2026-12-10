#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

namespace islwe::persistence {

// Maximum match length per emitted LzBlock sequence.
// Capping at 180 bytes (4 output bytes for 180 input bytes => <= 45:1) guarantees every valid
// buffer up to 64 MiB round-trips cleanly under the §16.3.1 ParserLimits::max_decompression_ratio = 64.
inline constexpr std::size_t kLzBlockMaxMatchLen = 180u;

// Self-Contained Deterministic Hash-Table LzBlock Compressor (§16.1.4)
[[nodiscard]] inline std::vector<std::uint8_t> lz_block_compress(std::span<const std::uint8_t> raw) {
    std::vector<std::uint8_t> out;
    if (raw.empty()) return out;
    std::array<std::int32_t, 4096> htab;
    htab.fill(-1);
    auto append_ext = [&](std::size_t rem) {
        while (rem >= 255) {
            out.push_back(255u);
            rem -= 255;
        }
        out.push_back(static_cast<std::uint8_t>(rem));
    };
    std::size_t anchor = 0, pos = 0;
    while (pos + 4 <= raw.size()) {
        const std::uint32_t w = static_cast<std::uint32_t>(raw[pos]) | (static_cast<std::uint32_t>(raw[pos + 1]) << 8) |
                                (static_cast<std::uint32_t>(raw[pos + 2]) << 16) |
                                (static_cast<std::uint32_t>(raw[pos + 3]) << 24);
        const std::uint32_t h = (w * 2654435761u) >> 20;
        const std::int32_t ref = htab[h];
        htab[h] = static_cast<std::int32_t>(pos);
        if (ref >= 0 && (pos - static_cast<std::size_t>(ref)) <= 65535u &&
            std::memcmp(raw.data() + ref, raw.data() + pos, 4) == 0) {
            const std::size_t lit_len = pos - anchor;
            const std::size_t offset = pos - static_cast<std::size_t>(ref);
            std::size_t mlen = 4;
            while (mlen < kLzBlockMaxMatchLen && pos + mlen < raw.size() &&
                   raw[static_cast<std::size_t>(ref) + mlen] == raw[pos + mlen]) {
                ++mlen;
            }
            const std::uint8_t t_lit = static_cast<std::uint8_t>(std::min<std::size_t>(lit_len, 15));
            const std::uint8_t t_mat = static_cast<std::uint8_t>(std::min<std::size_t>(mlen - 4, 15));
            out.push_back(static_cast<std::uint8_t>((t_lit << 4) | t_mat));
            if (lit_len >= 15) append_ext(lit_len - 15);
            out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(anchor),
                       raw.begin() + static_cast<std::ptrdiff_t>(pos));
            out.push_back(static_cast<std::uint8_t>(offset & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((offset >> 8) & 0xFFu));
            if (mlen - 4 >= 15) append_ext((mlen - 4) - 15);
            pos += mlen;
            anchor = pos;
        } else {
            ++pos;
        }
    }
    const std::size_t tail_len = raw.size() - anchor;
    out.push_back(static_cast<std::uint8_t>(std::min<std::size_t>(tail_len, 15) << 4));
    if (tail_len >= 15) append_ext(tail_len - 15);
    out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(anchor), raw.end());
    return out;
}

// Exact Hardened LzBlock Decompressor (§16.1.4, §16.2)
[[nodiscard]] inline Result<std::vector<std::uint8_t>>
lz_block_decompress(std::span<const std::uint8_t> src, std::size_t raw_bytes, const ParserLimits& limits = {}) {
    if (raw_bytes > limits.max_record_raw_bytes) {
        return std::unexpected(Error{FailureKind::ParserBoundFailure, "raw_bytes", "lz"});
    }
    if (raw_bytes == 0) {
        if (!src.empty()) {
            return std::unexpected(Error{FailureKind::ChecksumFailure, "non_empty_zero_raw", "lz"});
        }
        return std::vector<std::uint8_t>{};
    }
    if (src.empty()) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "empty_src", "lz"});
    }
    if (limits.max_decompression_ratio > 0) {
        const std::size_t ratio = static_cast<std::size_t>(limits.max_decompression_ratio);
        const std::size_t max_allowed = (src.size() > std::numeric_limits<std::size_t>::max() / ratio)
                                            ? std::numeric_limits<std::size_t>::max()
                                            : (src.size() * ratio);
        if (raw_bytes > max_allowed) {
            return std::unexpected(Error{FailureKind::ParserBoundFailure, "decompression_ratio", "lz"});
        }
    }

    std::vector<std::uint8_t> out;
    out.reserve(raw_bytes);
    std::size_t pos = 0;
    while (pos < src.size()) {
        const std::uint8_t token = src[pos++];
        std::size_t lit_len = token >> 4;
        if (lit_len == 15) {
            std::uint8_t b = 0;
            do {
                if (pos >= src.size()) return std::unexpected(Error{FailureKind::ChecksumFailure, "eof", "lz"});
                b = src[pos++];
                if (lit_len > raw_bytes - out.size() || b > raw_bytes - out.size() - lit_len) {
                    return std::unexpected(Error{FailureKind::ChecksumFailure, "lit_bounds", "lz"});
                }
                lit_len += b;
            } while (b == 255);
        }
        if (lit_len > src.size() - pos || lit_len > raw_bytes - out.size()) {
            return std::unexpected(Error{FailureKind::ChecksumFailure, "lit_bounds", "lz"});
        }
        out.insert(out.end(), src.begin() + static_cast<std::ptrdiff_t>(pos),
                   src.begin() + static_cast<std::ptrdiff_t>(pos + lit_len));
        pos += lit_len;
        if (pos == src.size()) break;
        if (src.size() - pos < 2u) {
            return std::unexpected(Error{FailureKind::ChecksumFailure, "off_eof", "lz"});
        }
        const std::size_t offset = static_cast<std::size_t>(src[pos]) | (static_cast<std::size_t>(src[pos + 1]) << 8);
        pos += 2;
        if (offset == 0 || offset > out.size()) {
            return std::unexpected(Error{FailureKind::ChecksumFailure, "bad_offset", "lz"});
        }
        std::size_t mlen = 4 + (token & 0x0Fu);
        if ((token & 0x0Fu) == 15) {
            std::uint8_t b = 0;
            do {
                if (pos >= src.size()) return std::unexpected(Error{FailureKind::ChecksumFailure, "mat_eof", "lz"});
                b = src[pos++];
                if (mlen > raw_bytes - out.size() || b > raw_bytes - out.size() - mlen) {
                    return std::unexpected(Error{FailureKind::ChecksumFailure, "mat_bounds", "lz"});
                }
                mlen += b;
            } while (b == 255);
        }
        if (mlen > raw_bytes - out.size()) {
            return std::unexpected(Error{FailureKind::ChecksumFailure, "mat_bounds", "lz"});
        }
        for (std::size_t i = 0; i < mlen; ++i) {
            out.push_back(out[out.size() - offset]);
        }
    }
    if (out.size() != raw_bytes) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "size_mismatch", "lz"});
    }
    return out;
}

// FramedLzBlock (codec_id = 2): lz_block_compress(raw) || encode_u32_le(crc32c(raw)) (§16.1.4)
[[nodiscard]] inline std::vector<std::uint8_t> framed_lz_block_compress(std::span<const std::uint8_t> raw) {
    std::vector<std::uint8_t> out = lz_block_compress(raw);
    const std::uint32_t crc = crc32c(raw);
    append_u32_le(out, crc);
    return out;
}

[[nodiscard]] inline Result<std::vector<std::uint8_t>>
framed_lz_block_decompress(std::span<const std::uint8_t> src, std::size_t raw_bytes, const ParserLimits& limits = {}) {
    if (src.size() < 4u) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "framed_lz_short", "framed_lz"});
    }
    const std::uint32_t expected_crc = decode_u32_le(src.data() + src.size() - 4u);
    auto dec = lz_block_decompress(src.subspan(0, src.size() - 4u), raw_bytes, limits);
    if (!dec) return dec;
    if (crc32c(*dec) != expected_crc) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "framed_lz_crc_mismatch", "framed_lz"});
    }
    return dec;
}

} // namespace islwe::persistence
