#include "islwe/persistence/zstd_codec.hpp"

#include <limits>
#include <memory>
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>

namespace islwe::persistence {

namespace {

bool ratio_exceeds(std::size_t raw_bytes, std::size_t stored_bytes, std::uint32_t max_ratio) noexcept {
    if (raw_bytes == 0u || max_ratio == 0u) return false;
    if (stored_bytes == 0u) return true;
    const std::size_t ratio = static_cast<std::size_t>(max_ratio);
    const std::size_t max_allowed = (stored_bytes > std::numeric_limits<std::size_t>::max() / ratio)
                                        ? std::numeric_limits<std::size_t>::max()
                                        : (stored_bytes * ratio);
    return raw_bytes > max_allowed;
}

} // namespace

Result<std::vector<std::uint8_t>> zstd_compress(std::span<const std::uint8_t> raw, int level) {
    std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> cctx(ZSTD_createCCtx(), &ZSTD_freeCCtx);
    if (!cctx) {
        return std::unexpected(Error{FailureKind::ResourceExhausted, "zstd_codec", "ZSTD_createCCtx failed"});
    }
    if (ZSTD_isError(ZSTD_CCtx_setParameter(cctx.get(), ZSTD_c_compressionLevel, level)) ||
        ZSTD_isError(ZSTD_CCtx_setParameter(cctx.get(), ZSTD_c_windowLog, static_cast<int>(kZstdMaxWindowLog))) ||
        ZSTD_isError(ZSTD_CCtx_setParameter(cctx.get(), ZSTD_c_contentSizeFlag, 1)) ||
        ZSTD_isError(ZSTD_CCtx_setParameter(cctx.get(), ZSTD_c_checksumFlag, 1)) ||
        ZSTD_isError(ZSTD_CCtx_setParameter(cctx.get(), ZSTD_c_nbWorkers, 0))) {
        return std::unexpected(Error{FailureKind::InternalInvariant, "zstd_codec", "ZSTD_CCtx_setParameter failed"});
    }

    const std::size_t bound = ZSTD_compressBound(raw.size());
    std::vector<std::uint8_t> out(bound);
    const std::size_t rc =
        ZSTD_compress2(cctx.get(), out.data(), out.size(), raw.empty() ? nullptr : raw.data(), raw.size());
    if (ZSTD_isError(rc)) {
        return std::unexpected(Error{FailureKind::InternalInvariant, "zstd_codec",
                                     std::string("ZSTD_compress2: ") + ZSTD_getErrorName(rc)});
    }
    out.resize(rc);
    return out;
}

Result<std::vector<std::uint8_t>> zstd_decompress(std::span<const std::uint8_t> stored, std::size_t expected_raw_bytes,
                                                  const ParserLimits& limits) {
    if (expected_raw_bytes > limits.max_record_raw_bytes || stored.size() > limits.max_record_payload_bytes) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "zstd_codec", "zstd record exceeds ParserLimits size bound"});
    }
    if (ratio_exceeds(expected_raw_bytes, stored.size(), limits.max_decompression_ratio)) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "zstd_codec", "zstd frame exceeds max_decompression_ratio bomb guard"});
    }
    if (stored.empty()) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "zstd_codec", "empty zstd frame"});
    }

    const std::size_t frame_sz = ZSTD_findFrameCompressedSize(stored.data(), stored.size());
    if (ZSTD_isError(frame_sz) || frame_sz != stored.size()) {
        return std::unexpected(
            Error{FailureKind::ChecksumMismatch, "zstd_codec", "truncated or trailing-garbage zstd frame"});
    }

    ZSTD_frameHeader fh{};
    const std::size_t hdr_rc = ZSTD_getFrameHeader(&fh, stored.data(), stored.size());
    if (ZSTD_isError(hdr_rc)) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "zstd_codec", "corrupt zstd frame header"});
    }
    if (hdr_rc == 0u && fh.frameType == ZSTD_frame && fh.windowSize > (1ull << kZstdMaxWindowLog)) {
        return std::unexpected(Error{FailureKind::ParserBound, "zstd_codec",
                                     "zstd frame windowSize exceeds kZstdMaxWindowLog (8 MiB) cap"});
    }

    const unsigned long long fcs = ZSTD_getFrameContentSize(stored.data(), stored.size());
    if (fcs == ZSTD_CONTENTSIZE_ERROR || fcs == ZSTD_CONTENTSIZE_UNKNOWN) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "zstd_codec",
                                     "corrupt or missing zstd frame content size (ZSTD_CONTENTSIZE_UNKNOWN rejected)"});
    }
    if (fcs != static_cast<unsigned long long>(expected_raw_bytes)) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "zstd_codec",
                                     "zstd frame content size mismatches expected raw_bytes"});
    }

    std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> dctx(ZSTD_createDCtx(), &ZSTD_freeDCtx);
    if (!dctx) {
        return std::unexpected(Error{FailureKind::ResourceExhausted, "zstd_codec", "ZSTD_createDCtx failed"});
    }
    if (ZSTD_isError(ZSTD_DCtx_setParameter(dctx.get(), ZSTD_d_windowLogMax, static_cast<int>(kZstdMaxWindowLog)))) {
        return std::unexpected(Error{FailureKind::InternalInvariant, "zstd_codec", "ZSTD_d_windowLogMax failed"});
    }

    std::vector<std::uint8_t> out(expected_raw_bytes);
    const std::size_t rc =
        ZSTD_decompressDCtx(dctx.get(), out.empty() ? nullptr : out.data(), out.size(), stored.data(), stored.size());
    if (ZSTD_isError(rc) || rc != expected_raw_bytes) {
        return std::unexpected(
            Error{FailureKind::ChecksumMismatch, "zstd_codec", "zstd decompression checksum or size failure"});
    }
    return out;
}

} // namespace islwe::persistence
