#include "islwe/persistence/container_v2.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <optional>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace islwe::persistence {

Blake3Hash frozen_v2_content_manifest_hash() noexcept {
    static const Blake3Hash kHash =
        blake3_hash("ISLWE/CONTENT-MANIFEST/v2.3.0|rocks=12|goods=18|species=12|recipes=27|materials=12");
    return kHash;
}

Blake3Hash frozen_v2_generator_bundle_hash() noexcept {
    static const Blake3Hash kHash =
        blake3_hash("ISLWE/GENERATOR-BUNDLE/v2.3.1|geology=6|sdf=v2|surfacenets=qef|checkpoint=WLD4");
    return kHash;
}

Blake3Hash default_content_manifest_hash() noexcept {
    static const Blake3Hash kHash =
        blake3_hash("ISLWE/CONTENT-MANIFEST/v3.0.0|rocks=12|goods=18|species=12|recipes=27|materials=12");
    return kHash;
}

Blake3Hash generator_bundle_hash(config::WorldGenerator generator) noexcept {
    static const Blake3Hash kV300 =
        blake3_hash("ISLWE/GENERATOR-BUNDLE/v3.0.0|geology=6|sdf=v3-solid-neg|ticks=120khz|checkpoint=WLD5");
    static const Blake3Hash kV370 =
        blake3_hash("ISLWE/GENERATOR-BUNDLE/v3.7.0|geology=6|sdf=v3-solid-neg|ticks=120khz|checkpoint=WLD5");
    return generator == config::WorldGenerator::V300 ? kV300 : kV370;
}

Blake3Hash default_generator_bundle_hash() noexcept {
    return generator_bundle_hash(config::kNewestGenerator);
}

namespace {

inline constexpr std::uint32_t kIdentityBlockMagic = 0x44495749u; // ASCII "IWID"
inline constexpr std::uint32_t kWld2Magic = 0x574C4432u;    // ASCII "WLD2" (v2.2.0 legacy — refused by default, 1.3)
inline constexpr std::uint32_t kWld3Magic = 0x574C4433u;    // ASCII "WLD3" (v2.3.0 read)
inline constexpr std::uint32_t kWld4Magic = 0x574C4434u;    // ASCII "WLD4" (v2.3.1-v2.3.3 V2 read)
inline constexpr std::uint32_t kWld5Magic = 0x574C4435u;    // ASCII "WLD5" (v3.0.0+ 23-channel native)
inline constexpr std::uint32_t kWld5ExtMagic = 0x58453557u; // ASCII "W5EX" (optional WLD5 tagged extension tail)
inline constexpr std::uint16_t kW5ExtSurgeMomentum = 1u;
inline constexpr std::uint16_t kW5ExtChamberChemIce = 2u;
inline constexpr std::uint16_t kW5ExtThermalState = 3u;
inline constexpr std::uint16_t kW5ExtPendingCollapses = 4u;
inline constexpr std::uint32_t kPlayerStateMagic = 0x31534C50u; // ASCII "PLS1" (legacy read)
inline constexpr std::uint32_t kPlayerStateV2Magic =
    0x32534C50u; // ASCII "PLS2" (v2.3.0 read: macro_shift + breadcrumb)
inline constexpr std::uint32_t kPlayerStateV3Magic =
    0x33534C50u; // ASCII "PLS3" (v2.3.1-v2.3.3 V2 read: auth_body pos/vel/eye/grounded)
inline constexpr std::uint32_t kPlayerStateV4Magic =
    0x34534C50u; // ASCII "PLS4" (v3.0.0+ native 120 kHz ticks + mK temp)

Blake3Hash compute_v2_rule_gameplay_hash(const config::RuleStack& stack) {
    JsonValue j = JsonValue::object();
    j["identity_hash"] = hex_encode(stack.identity_hash);
    j["fixed_step_ms"] = static_cast<std::int64_t>(stack.gameplay.fixed_step_ticks / kTicksPerMillisecond);
    j["hazard_lethality_u16"] = static_cast<std::int64_t>(stack.gameplay.hazard_lethality_u16);
    j["gas_emission_scale_u16"] = static_cast<std::int64_t>(stack.gameplay.gas_emission_scale_u16);
    j["seismic_rate_u16"] = static_cast<std::int64_t>(stack.gameplay.seismic_rate_u16);
    j["enable_firedamp_deflagration"] = stack.gameplay.enable_firedamp_deflagration;
    j["enable_silt_out"] = stack.gameplay.enable_silt_out;
    j["enable_rescue_expeditions"] = stack.gameplay.enable_rescue_expeditions;
    return blake3_hash(j.to_canonical_json());
}

inline bool v2_ms_to_v3_ticks(std::int64_t v2_ms, std::int64_t& out) noexcept {
    return checked_mul_i64(v2_ms, kTicksPerMillisecond, &out);
}

inline bool v2_mC_to_v3_mK(std::int32_t v2_mC, std::int32_t& out) noexcept {
    std::int64_t sum = 0;
    if (!checked_add_i64(static_cast<std::int64_t>(v2_mC), 273'150LL, &sum)) return false;
    if (sum < static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min()) ||
        sum > static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max())) {
        return false;
    }
    out = static_cast<std::int32_t>(sum);
    return true;
}

inline bool is_all_zero_hash(const std::uint8_t* p) noexcept {
    for (std::size_t i = 0; i < 32u; ++i) {
        if (p[i] != 0u) return false;
    }
    return true;
}

inline bool is_all_zero_hash(const Blake3Hash& h) noexcept {
    return is_all_zero_hash(h.data());
}

// The generators that a save names, if this program has them
std::optional<config::WorldGenerator> generator_named_by(const FileHeaderV2& h) noexcept {
    const auto names = [&h](const Blake3Hash& bundle) {
        return std::memcmp(h.generator_bundle_hash, bundle.data(), 32u) == 0;
    };
    for (const auto g : {config::WorldGenerator::V370, config::WorldGenerator::V300}) {
        if (names(generator_bundle_hash(g))) return g;
    }
    // A save that was converted from V2 names the generators of V2.
    if ((h.flags & kFileFlagMigratedFromV2) != 0u && names(frozen_v2_generator_bundle_hash())) {
        return config::WorldGenerator::V300;
    }
    return std::nullopt;
}

Error unknown_generator() {
    return Error{FailureKind::SchemaMismatch, std::string(kUnknownGenerator),
                 "another version of the game made this world, with generators that this version does not have; the "
                 "file is left as it is"};
}

inline bool is_known_segment(std::uint32_t type) noexcept {
    return type >= static_cast<std::uint32_t>(SegmentTypeV2::EventArchive) &&
           type <= static_cast<std::uint32_t>(SegmentTypeV2::PlayMoment);
}

inline std::uint64_t align8(std::uint64_t v) noexcept {
    return (v + 7ull) & ~7ull;
}

inline std::FILE* open_file_binary(const std::filesystem::path& path, const char* mode) noexcept {
#ifdef _WIN32
    wchar_t wmode[8]{};
    std::size_t i = 0;
    while (mode[i] != '\0' && i + 1u < 8u) {
        wmode[i] = static_cast<wchar_t>(mode[i]);
        ++i;
    }
    return _wfopen(path.c_str(), wmode);
#else
    return std::fopen(path.c_str(), mode);
#endif
}

inline bool file_seek64(std::FILE* fp, std::int64_t offset, int origin) noexcept {
    if (!fp) return false;
#ifdef _WIN32
    return _fseeki64(fp, offset, origin) == 0;
#else
    return fseeko(fp, static_cast<off_t>(offset), origin) == 0;
#endif
}

inline bool file_tell64(std::FILE* fp, std::uint64_t& out) noexcept {
    if (!fp) return false;
#ifdef _WIN32
    const std::int64_t pos = _ftelli64(fp);
#else
    const off_t pos = ftello(fp);
#endif
    if (pos < 0) return false;
    out = static_cast<std::uint64_t>(pos);
    return true;
}

inline bool flush_and_sync(std::FILE* fp) noexcept {
    if (!fp) return false;
    if (std::fflush(fp) != 0) return false;
#ifdef _WIN32
    return _commit(_fileno(fp)) == 0;
#else
    return fsync(fileno(fp)) == 0;
#endif
}

#ifndef _WIN32
inline bool sync_parent_directory(const std::filesystem::path& path) noexcept {
    try {
        const std::filesystem::path dir = path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
        const int fd = open(dir.c_str(), O_RDONLY);
        if (fd < 0) return false;
        const bool ok = (fsync(fd) == 0);
        close(fd);
        return ok;
    } catch (...) {
        return false;
    }
}
#endif

inline bool atomic_replace_file(const std::filesystem::path& tmp_path, const std::filesystem::path& dst_path) noexcept {
#ifdef _WIN32
    return MoveFileExW(tmp_path.c_str(), dst_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    if (std::rename(tmp_path.c_str(), dst_path.c_str()) != 0) return false;
    (void)sync_parent_directory(dst_path);
    return true;
#endif
}

inline std::array<std::uint8_t, 192> serialize_header(const FileHeaderV2& h) noexcept {
    std::array<std::uint8_t, 192> b{};
    std::memcpy(b.data() + 0x000, h.magic, 8);
    encode_u32_le(b.data() + 0x008, h.container_version);
    encode_u32_le(b.data() + 0x00C, h.header_size);
    encode_u32_le(b.data() + 0x010, h.flags);
    encode_u32_le(b.data() + 0x014, h.endian_marker);
    std::memcpy(b.data() + 0x018, h.world_id, 16);
    std::memcpy(b.data() + 0x028, h.master_seed, 16);
    std::memcpy(b.data() + 0x038, h.content_manifest_hash, 32);
    std::memcpy(b.data() + 0x058, h.generator_bundle_hash, 32);
    encode_u64_le(b.data() + 0x078, h.superblock_a_offset);
    encode_u64_le(b.data() + 0x080, h.superblock_a_generation);
    encode_u64_le(b.data() + 0x088, h.superblock_b_offset);
    encode_u64_le(b.data() + 0x090, h.superblock_b_generation);
    std::memset(b.data() + 0x098, 0, 32);
    const std::uint32_t crc = crc32c(std::span<const std::uint8_t>(b.data(), 0x0B8));
    encode_u32_le(b.data() + 0x0B8, crc);
    encode_u32_le(b.data() + 0x0BC, 0u);
    return b;
}

inline Result<FileHeaderV2> deserialize_header(std::span<const std::uint8_t> b, bool* out_unsupported_version = nullptr,
                                               std::uint32_t* out_version = nullptr) {
    if (out_unsupported_version) *out_unsupported_version = false;
    if (out_version) *out_version = 0u;
    if (b.size() < 192u) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "header too short"});
    }
    if (std::memcmp(b.data(), kFileMagicV2.data(), 8) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "bad magic"});
    }
    FileHeaderV2 h{};
    std::memcpy(h.magic, b.data(), 8);
    h.container_version = decode_u32_le(b.data() + 0x008);
    h.header_size = decode_u32_le(b.data() + 0x00C);
    h.flags = decode_u32_le(b.data() + 0x010);
    h.endian_marker = decode_u32_le(b.data() + 0x014);
    std::memcpy(h.world_id, b.data() + 0x018, 16);
    std::memcpy(h.master_seed, b.data() + 0x028, 16);
    std::memcpy(h.content_manifest_hash, b.data() + 0x038, 32);
    std::memcpy(h.generator_bundle_hash, b.data() + 0x058, 32);
    h.superblock_a_offset = decode_u64_le(b.data() + 0x078);
    h.superblock_a_generation = decode_u64_le(b.data() + 0x080);
    h.superblock_b_offset = decode_u64_le(b.data() + 0x088);
    h.superblock_b_generation = decode_u64_le(b.data() + 0x090);
    std::memcpy(h.reserved, b.data() + 0x098, 32);
    h.header_crc32c = decode_u32_le(b.data() + 0x0B8);
    h.reserved_trailer = decode_u32_le(b.data() + 0x0BC);

    const std::uint32_t expected_crc = crc32c(b.subspan(0, 0x0B8));
    if (h.container_version != kContainerVersionV2 && h.container_version != kContainerVersionV3) {
        if (out_version) *out_version = h.container_version;
        if (h.header_crc32c == expected_crc && out_unsupported_version) {
            *out_unsupported_version = true;
        }
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "container_v2",
                  "unsupported container version " + std::to_string(h.container_version) + " (expected 2 or 3)"});
    }
    if (h.header_size != 192u || h.endian_marker != kEndianMarkerV2) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "invalid header fields"});
    }
    for (std::uint8_t z : h.reserved) {
        if (z != 0u) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "non-zero reserved bytes"});
        }
    }
    if (h.reserved_trailer != 0u) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "non-zero reserved trailer"});
    }
    if (h.header_crc32c != expected_crc) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "header crc mismatch"});
    }
    return h;
}

inline std::array<std::uint8_t, 64> serialize_record_header(const RecordHeaderV2& r) noexcept {
    std::array<std::uint8_t, 64> b{};
    encode_u32_le(b.data() + 0x00, r.record_magic);
    encode_u16_le(b.data() + 0x04, r.record_type);
    encode_u16_le(b.data() + 0x06, r.header_bytes);
    encode_u32_le(b.data() + 0x08, r.schema_version);
    encode_u32_le(b.data() + 0x0C, r.flags);
    encode_u64_le(b.data() + 0x10, r.record_sequence);
    encode_u64_le(b.data() + 0x18, r.payload_bytes);
    encode_u64_le(b.data() + 0x20, r.raw_bytes);
    encode_u32_le(b.data() + 0x28, r.codec_id);
    encode_u32_le(b.data() + 0x2C, r.payload_crc32c);
    std::memcpy(b.data() + 0x30, r.payload_hash_prefix, 16);
    return b;
}

inline Result<RecordHeaderV2> deserialize_record_header(std::span<const std::uint8_t> b,
                                                        std::uint32_t expected_magic = 0u) {
    if (b.size() < 64u) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "record header short"});
    }
    RecordHeaderV2 r{};
    r.record_magic = decode_u32_le(b.data() + 0x00);
    r.record_type = decode_u16_le(b.data() + 0x04);
    r.header_bytes = decode_u16_le(b.data() + 0x06);
    r.schema_version = decode_u32_le(b.data() + 0x08);
    r.flags = decode_u32_le(b.data() + 0x0C);
    r.record_sequence = decode_u64_le(b.data() + 0x10);
    r.payload_bytes = decode_u64_le(b.data() + 0x18);
    r.raw_bytes = decode_u64_le(b.data() + 0x20);
    r.codec_id = decode_u32_le(b.data() + 0x28);
    r.payload_crc32c = decode_u32_le(b.data() + 0x2C);
    std::memcpy(r.payload_hash_prefix, b.data() + 0x30, 16);

    if ((r.record_magic != kRecordMagicV2 && r.record_magic != kRecordMagicV3) || r.header_bytes != 64u) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "bad record header magic"});
    }
    if (expected_magic != 0u && r.record_magic != expected_magic) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2",
                                     "record_magic does not match container version (§16.1.2)"});
    }
    const bool safe_to_skip = (r.flags & kRecordFlagSafeToSkip) != 0u;
    if (r.schema_version != 1u && r.schema_version != 3u && !safe_to_skip) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "unsupported record schema_version"});
    }
    if ((r.record_type < 1u || r.record_type > 8u) && !safe_to_skip) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "bad record type"});
    }
    if (r.codec_id > 3u) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "bad record codec"});
    }
    return r;
}

inline std::vector<std::uint8_t> serialize_directory(const std::vector<DirectoryEntryV2>& dir) {
    std::vector<std::uint8_t> out;
    out.resize(4u + dir.size() * 116u);
    encode_u32_le(out.data(), static_cast<std::uint32_t>(dir.size()));
    std::size_t off = 4u;
    for (const auto& e : dir) {
        encode_u32_le(out.data() + off + 0x00, e.segment_type);
        std::memcpy(out.data() + off + 0x04, e.scope_id, 16);
        encode_u64_le(out.data() + off + 0x14, e.logical_sequence);
        encode_u64_le(out.data() + off + 0x1C, e.record_offset);
        encode_u64_le(out.data() + off + 0x24, e.record_length);
        std::memcpy(out.data() + off + 0x2C, e.payload_hash, 32);
        out[off + 0x4C] = e.state_class;
        out[off + 0x4D] = 0u;
        out[off + 0x4E] = 0u;
        out[off + 0x4F] = 0u;
        encode_u32_le(out.data() + off + 0x50, e.flags);
        std::memcpy(out.data() + off + 0x54, e.semantic_hash, 32);
        off += 116u;
    }
    return out;
}

inline Result<std::vector<DirectoryEntryV2>>
deserialize_directory(std::span<const std::uint8_t> raw, std::uint64_t file_size, const ParserLimits& limits) {
    if (raw.size() < 4u) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "directory short"});
    }
    const std::uint32_t count = decode_u32_le(raw.data());
    if (count > limits.max_directory_entries) {
        return std::unexpected(Error{FailureKind::ParserBound, "container_v2", "directory count exceeds limit"});
    }
    const std::size_t body_bytes = raw.size() - 4u;
    if (body_bytes / 116u != static_cast<std::size_t>(count) || (body_bytes % 116u) != 0u) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "directory size mismatch"});
    }
    std::vector<DirectoryEntryV2> dir(count);
    std::size_t off = 4u;
    for (std::uint32_t i = 0; i < count; ++i) {
        auto& e = dir[i];
        e.segment_type = decode_u32_le(raw.data() + off + 0x00);
        std::memcpy(e.scope_id, raw.data() + off + 0x04, 16);
        e.logical_sequence = decode_u64_le(raw.data() + off + 0x14);
        e.record_offset = decode_u64_le(raw.data() + off + 0x1C);
        e.record_length = decode_u64_le(raw.data() + off + 0x24);
        std::memcpy(e.payload_hash, raw.data() + off + 0x2C, 32);
        e.state_class = raw[off + 0x4C];
        e.pad[0] = raw[off + 0x4D];
        e.pad[1] = raw[off + 0x4E];
        e.pad[2] = raw[off + 0x4F];
        if ((e.pad[0] | e.pad[1] | e.pad[2]) != 0u) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "non-zero dir entry pad"});
        }
        e.flags = decode_u32_le(raw.data() + off + 0x50);
        std::memcpy(e.semantic_hash, raw.data() + off + 0x54, 32);
        off += 116u;

        const bool safe_to_skip = (e.flags & kRecordFlagSafeToSkip) != 0u;
        if (!is_known_segment(e.segment_type) && !safe_to_skip) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "invalid dir segment_type"});
        }
        if (e.state_class > static_cast<std::uint8_t>(world::StateClass::Presentation)) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "invalid dir state_class"});
        }
        if (e.record_offset < 192ull || (e.record_offset & 7ull) != 0ull || e.record_length < 64ull ||
            e.record_offset > file_size || e.record_length > file_size - e.record_offset) {
            return std::unexpected(
                Error{FailureKind::ChecksumMismatch, "container_v2", "dir entry record out of bounds"});
        }
    }
    return dir;
}

inline std::array<std::uint8_t, 128> serialize_superblock(const SuperblockPayloadV2& sb) noexcept {
    std::array<std::uint8_t, 128> b{};
    encode_u64_le(b.data() + 0x00, sb.generation);
    encode_u64_le(b.data() + 0x08, sb.committed_tx_seq);
    std::memcpy(b.data() + 0x10, sb.committed_tx_hash, 32);
    encode_u64_le(b.data() + 0x30, sb.directory_record_offset);
    std::memcpy(b.data() + 0x38, sb.directory_hash, 32);
    encode_u64_le(b.data() + 0x58, sb.prev_superblock_offset);
    std::memcpy(b.data() + 0x60, sb.world_checkpoint_hash, 32);
    return b;
}

inline Result<SuperblockPayloadV2> deserialize_superblock(std::span<const std::uint8_t> raw) {
    if (raw.size() != 128u) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "superblock must be 128 bytes"});
    }
    SuperblockPayloadV2 sb{};
    sb.generation = decode_u64_le(raw.data() + 0x00);
    sb.committed_tx_seq = decode_u64_le(raw.data() + 0x08);
    std::memcpy(sb.committed_tx_hash, raw.data() + 0x10, 32);
    sb.directory_record_offset = decode_u64_le(raw.data() + 0x30);
    std::memcpy(sb.directory_hash, raw.data() + 0x38, 32);
    sb.prev_superblock_offset = decode_u64_le(raw.data() + 0x58);
    std::memcpy(sb.world_checkpoint_hash, raw.data() + 0x60, 32);
    return sb;
}

inline Result<std::vector<std::uint8_t>> read_file_bytes(const std::filesystem::path& path,
                                                         std::uint64_t max_bytes = 536'870'912ull) {
    std::FILE* fp = open_file_binary(path, "rb");
    if (!fp) {
        return std::unexpected(Error{FailureKind::InputValidation, "container_v2", "failed to open file"});
    }
    std::uint64_t sz = 0;
    if (!file_seek64(fp, 0, SEEK_END) || !file_tell64(fp, sz) || !file_seek64(fp, 0, SEEK_SET)) {
        std::fclose(fp);
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "seek/tell failed"});
    }
    if (sz > max_bytes || sz > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        std::fclose(fp);
        return std::unexpected(
            Error{FailureKind::ParserBound, "container_v2", "container file exceeds max_file_bytes limit"});
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(sz));
    if (!data.empty() && std::fread(data.data(), 1, data.size(), fp) != data.size()) {
        std::fclose(fp);
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "read failed"});
    }
    std::fclose(fp);
    return data;
}

struct DecodedRecord {
    RecordHeaderV2 header{};
    std::vector<std::uint8_t> raw_payload;
    Blake3Hash stored_hash{};
};

inline Result<DecodedRecord> read_and_verify_record(std::span<const std::uint8_t> file_bytes, std::uint64_t offset,
                                                    const ParserLimits& limits, std::uint32_t expected_magic = 0u) {
    const std::uint64_t fsz = static_cast<std::uint64_t>(file_bytes.size());
    if (offset < 192ull || (offset & 7ull) != 0ull || offset > fsz || fsz - offset < 64ull) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "record offset invalid"});
    }
    auto rh = deserialize_record_header(file_bytes.subspan(static_cast<std::size_t>(offset), 64u), expected_magic);
    if (!rh) return std::unexpected(rh.error());
    if (rh->raw_bytes > limits.max_record_raw_bytes) {
        return std::unexpected(Error{FailureKind::ParserBound, "container_v2", "record raw_bytes limit"});
    }
    if (rh->payload_bytes > limits.max_record_payload_bytes) {
        return std::unexpected(Error{FailureKind::ParserBound, "container_v2", "record payload_bytes limit"});
    }
    if (rh->payload_bytes > fsz - offset - 64ull) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "record payload truncated"});
    }
    const auto stored =
        file_bytes.subspan(static_cast<std::size_t>(offset + 64ull), static_cast<std::size_t>(rh->payload_bytes));
    if (crc32c(stored) != rh->payload_crc32c) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "record payload crc mismatch"});
    }
    const Blake3Hash h = blake3_hash(stored);
    if (std::memcmp(h.data(), rh->payload_hash_prefix, 16u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "record blake3 prefix mismatch"});
    }

    DecodedRecord out{};
    out.header = *rh;
    out.stored_hash = h;
    const auto codec = static_cast<CodecIdV2>(rh->codec_id);
    if (codec == CodecIdV2::None) {
        if (rh->payload_bytes != rh->raw_bytes) {
            return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "uncompressed size mismatch"});
        }
        out.raw_payload.assign(stored.begin(), stored.end());
    } else if (codec == CodecIdV2::LzBlock) {
        auto dec = lz_block_decompress(stored, static_cast<std::size_t>(rh->raw_bytes), limits);
        if (!dec) return std::unexpected(dec.error());
        out.raw_payload = std::move(*dec);
    } else if (codec == CodecIdV2::FramedLzBlock) {
        auto dec = framed_lz_block_decompress(stored, static_cast<std::size_t>(rh->raw_bytes), limits);
        if (!dec) return std::unexpected(dec.error());
        out.raw_payload = std::move(*dec);
    } else if (codec == CodecIdV2::ZstdFrame) {
        auto dec = zstd_decompress(stored, static_cast<std::size_t>(rh->raw_bytes), limits);
        if (!dec) return std::unexpected(dec.error());
        out.raw_payload = std::move(*dec);
    } else {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "unknown codec_id"});
    }
    return out;
}

inline bool ratio_exceeds_limit(std::size_t raw_bytes, std::size_t compressed_core_bytes,
                                std::uint32_t max_ratio) noexcept {
    if (raw_bytes == 0u || max_ratio == 0u) return false;
    if (compressed_core_bytes == 0u) return true;
    const std::size_t ratio = static_cast<std::size_t>(max_ratio);
    const std::size_t max_allowed = (compressed_core_bytes > std::numeric_limits<std::size_t>::max() / ratio)
                                        ? std::numeric_limits<std::size_t>::max()
                                        : (compressed_core_bytes * ratio);
    return raw_bytes > max_allowed;
}

inline Result<std::pair<std::uint64_t, std::uint64_t>>
append_record_to_file(std::FILE* fp, std::uint64_t& cur_offset, std::uint32_t record_magic, RecordTypeV2 type,
                      std::uint64_t record_seq, std::uint32_t flags, CodecIdV2 codec,
                      std::span<const std::uint8_t> raw_payload, const ParserLimits& limits,
                      Blake3Hash* stored_hash_out = nullptr) {
    if (raw_payload.size() > limits.max_record_raw_bytes) {
        return std::unexpected(Error{FailureKind::ParserBound, "container_v2", "raw payload exceeds limit"});
    }
    CodecIdV2 chosen_codec = codec;
    std::vector<std::uint8_t> stored;
    if (chosen_codec == CodecIdV2::None) {
        stored.assign(raw_payload.begin(), raw_payload.end());
    } else if (chosen_codec == CodecIdV2::LzBlock) {
        stored = lz_block_compress(raw_payload);
        if (ratio_exceeds_limit(raw_payload.size(), stored.size(), limits.max_decompression_ratio) ||
            stored.size() > limits.max_record_payload_bytes) {
            chosen_codec = CodecIdV2::None;
            stored.assign(raw_payload.begin(), raw_payload.end());
        }
    } else if (chosen_codec == CodecIdV2::FramedLzBlock) {
        stored = framed_lz_block_compress(raw_payload);
        const std::size_t core_sz = (stored.size() >= 4u) ? (stored.size() - 4u) : 0u;
        if (ratio_exceeds_limit(raw_payload.size(), core_sz, limits.max_decompression_ratio) ||
            stored.size() > limits.max_record_payload_bytes) {
            chosen_codec = CodecIdV2::None;
            stored.assign(raw_payload.begin(), raw_payload.end());
        }
    } else {
        auto zres = zstd_compress(raw_payload);
        if (!zres) {
            chosen_codec = CodecIdV2::None;
            stored.assign(raw_payload.begin(), raw_payload.end());
        } else {
            stored = std::move(*zres);
            if (ratio_exceeds_limit(raw_payload.size(), stored.size(), limits.max_decompression_ratio) ||
                stored.size() > limits.max_record_payload_bytes) {
                chosen_codec = CodecIdV2::None;
                stored.assign(raw_payload.begin(), raw_payload.end());
            }
        }
    }

    const Blake3Hash h = blake3_hash(stored);
    if (stored_hash_out) *stored_hash_out = h;

    RecordHeaderV2 rh{};
    rh.record_magic = record_magic;
    rh.record_type = static_cast<std::uint16_t>(type);
    rh.header_bytes = 64u;
    rh.schema_version = (record_magic == kRecordMagicV3) ? 3u : 1u;
    rh.flags = flags;
    rh.record_sequence = record_seq;
    rh.payload_bytes = static_cast<std::uint64_t>(stored.size());
    rh.raw_bytes = static_cast<std::uint64_t>(raw_payload.size());
    rh.codec_id = static_cast<std::uint32_t>(chosen_codec);
    rh.payload_crc32c = crc32c(stored);
    std::memcpy(rh.payload_hash_prefix, h.data(), 16u);

    const std::uint64_t start_off = align8(cur_offset);
    if (start_off > cur_offset) {
        std::uint8_t zeros[8]{};
        const std::size_t pad = static_cast<std::size_t>(start_off - cur_offset);
        if (std::fwrite(zeros, 1, pad, fp) != pad) {
            return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "pad write failed"});
        }
        cur_offset = start_off;
    }

    const auto hdr_bytes = serialize_record_header(rh);
    if (std::fwrite(hdr_bytes.data(), 1, hdr_bytes.size(), fp) != hdr_bytes.size()) {
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "record header write failed"});
    }
    if (!stored.empty() && std::fwrite(stored.data(), 1, stored.size(), fp) != stored.size()) {
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "record payload write failed"});
    }
    const std::uint64_t unpadded_len = 64ull + static_cast<std::uint64_t>(stored.size());
    cur_offset += unpadded_len;

    const std::uint64_t aligned_end = align8(cur_offset);
    if (aligned_end > cur_offset) {
        std::uint8_t zeros[8]{};
        const std::size_t pad = static_cast<std::size_t>(aligned_end - cur_offset);
        if (std::fwrite(zeros, 1, pad, fp) != pad) {
            return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "tail pad write failed"});
        }
        cur_offset = aligned_end;
    }
    return std::make_pair(start_off, unpadded_len);
}

struct ValidatedSuperblock {
    SuperblockPayloadV2 sb{};
    std::vector<DirectoryEntryV2> dir;
    std::uint64_t max_record_seq{0};
};

inline Result<ValidatedSuperblock> validate_superblock_at(std::span<const std::uint8_t> file_bytes,
                                                          std::uint64_t sb_offset, const ParserLimits& limits,
                                                          std::uint32_t expected_magic = 0u) {
    auto sb_rec = read_and_verify_record(file_bytes, sb_offset, limits, expected_magic);
    if (!sb_rec) return std::unexpected(sb_rec.error());
    if (sb_rec->header.record_type != static_cast<std::uint16_t>(RecordTypeV2::Superblock)) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "not a superblock record"});
    }
    const std::uint32_t chain_magic = (expected_magic != 0u) ? expected_magic : sb_rec->header.record_magic;
    auto sb = deserialize_superblock(sb_rec->raw_payload);
    if (!sb) return std::unexpected(sb.error());

    if (sb->directory_record_offset < 192ull || sb->directory_record_offset >= sb_offset) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "directory offset out of range"});
    }
    if (sb->prev_superblock_offset != 0ull &&
        (sb->prev_superblock_offset < 192ull || (sb->prev_superblock_offset & 7ull) != 0ull ||
         sb->prev_superblock_offset >= sb_offset)) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "prev superblock offset invalid"});
    }

    auto dir_rec = read_and_verify_record(file_bytes, sb->directory_record_offset, limits, chain_magic);
    if (!dir_rec) return std::unexpected(dir_rec.error());
    if (dir_rec->header.record_type != static_cast<std::uint16_t>(RecordTypeV2::Directory)) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "directory pointer invalid"});
    }
    const Blake3Hash dir_hash = blake3_hash(dir_rec->raw_payload);
    if (std::memcmp(dir_hash.data(), sb->directory_hash, 32u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "directory hash mismatch"});
    }
    auto dir = deserialize_directory(dir_rec->raw_payload, static_cast<std::uint64_t>(file_bytes.size()), limits);
    if (!dir) return std::unexpected(dir.error());

    const Blake3Hash chk_hash = SaveContainer::compute_world_checkpoint_hash(*dir);
    if (std::memcmp(chk_hash.data(), sb->world_checkpoint_hash, 32u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "checkpoint hash mismatch"});
    }

    // Validate TxCommit record precedes Directory with matching committed_tx_seq & committed_tx_hash and
    // strictly monotonic sequence numbers (tx_seq_rec < dir_rec < sb_rec, §16.1.4)
    auto verify_tx_commit_at = [&](std::uint64_t txc_off, std::optional<Error>& schema_err) -> bool {
        if (txc_off < 192ull || txc_off + 64ull > sb->directory_record_offset) return false;
        const std::uint32_t rm = decode_u32_le(file_bytes.data() + txc_off);
        const std::uint16_t rt = decode_u16_le(file_bytes.data() + txc_off + 4u);
        if (rt != static_cast<std::uint16_t>(RecordTypeV2::TxCommit)) return false;
        if (rm != kRecordMagicV2 && rm != kRecordMagicV3) return false;
        if (rm != chain_magic) {
            auto probe = read_and_verify_record(file_bytes, txc_off, limits, 0u);
            if (probe && probe->raw_payload.size() == 40u &&
                decode_u64_le(probe->raw_payload.data()) == sb->committed_tx_seq) {
                schema_err = Error{FailureKind::SchemaMismatch, "container_v2",
                                   "TxCommit record_magic mismatches container version"};
            }
            return false;
        }
        auto txc_rec = read_and_verify_record(file_bytes, txc_off, limits, chain_magic);
        if (!txc_rec) {
            if (txc_rec.error().kind == FailureKind::SchemaMismatch) schema_err = txc_rec.error();
            return false;
        }
        if (txc_rec->raw_payload.size() != 40u) return false;
        if (decode_u64_le(txc_rec->raw_payload.data()) != sb->committed_tx_seq) return false;
        if (std::memcmp(txc_rec->raw_payload.data() + 8u, sb->committed_tx_hash, 32u) != 0) return false;
        return txc_rec->header.record_sequence < dir_rec->header.record_sequence &&
               dir_rec->header.record_sequence < sb_rec->header.record_sequence;
    };

    std::optional<Error> txc_schema_err;
    bool valid_tx_commit = false;
    if (sb->directory_record_offset >= 192ull + 104ull) {
        valid_tx_commit = verify_tx_commit_at(sb->directory_record_offset - 104ull, txc_schema_err);
    }
    if (!valid_tx_commit && !txc_schema_err && sb->directory_record_offset >= 192ull + 64ull) {
        const std::uint64_t floor_off = std::max<std::uint64_t>(192ull, sb->prev_superblock_offset);
        const std::uint64_t raw_top = sb->directory_record_offset - 64ull;
        const std::uint64_t top_off = align8(raw_top) - ((align8(raw_top) > raw_top) ? 8ull : 0ull);
        for (std::uint64_t off = top_off; off >= floor_off;) {
            if (verify_tx_commit_at(off, txc_schema_err)) {
                valid_tx_commit = true;
                break;
            }
            if (txc_schema_err || off < floor_off + 8ull) break;
            off -= 8ull;
        }
    }
    if (txc_schema_err) {
        return std::unexpected(*txc_schema_err);
    }
    if (!valid_tx_commit) {
        return std::unexpected(
            Error{FailureKind::ChecksumMismatch, "container_v2", "missing or invalid TxCommit chain record (§16.1.4)"});
    }

    ValidatedSuperblock out{};
    out.sb = *sb;
    out.dir = std::move(*dir);
    out.max_record_seq = std::max(sb_rec->header.record_sequence, dir_rec->header.record_sequence);
    return out;
}

struct RecoveredIdentity {
    std::uint8_t world_id[16]{};
    std::uint8_t master_seed[16]{};
    std::uint8_t content_manifest_hash[32]{};
    std::uint8_t generator_bundle_hash[32]{};
};

inline bool decode_hex_fixed(const std::string& hex, std::uint8_t* dst, std::size_t len) {
    auto b = hex_decode(hex);
    if (!b || b->size() != len) return false;
    std::memcpy(dst, b->data(), len);
    return true;
}

inline Result<DecodedRecord> verify_directory_segment(std::span<const std::uint8_t> file_bytes,
                                                      const DirectoryEntryV2& e, const ParserLimits& limits,
                                                      std::uint32_t expected_magic = 0u) {
    auto rec = read_and_verify_record(file_bytes, e.record_offset, limits, expected_magic);
    if (!rec) return std::unexpected(rec.error());
    const bool valid_seg_rec = (rec->header.record_type == static_cast<std::uint16_t>(RecordTypeV2::Segment)) ||
                               (e.segment_type == static_cast<std::uint32_t>(SegmentTypeV2::EventStubArchive) &&
                                rec->header.record_type == static_cast<std::uint16_t>(RecordTypeV2::EventStubRecord)) ||
                               (e.segment_type == static_cast<std::uint32_t>(SegmentTypeV2::FluxLedgerArchive) &&
                                rec->header.record_type == static_cast<std::uint16_t>(RecordTypeV2::FluxLedgerRecord));
    if (!valid_seg_rec) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "container_v2", "directory entry does not point to segment"});
    }
    if (64ull + rec->header.payload_bytes != e.record_length) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "segment record_length mismatch"});
    }
    if (std::memcmp(rec->stored_hash.data(), e.payload_hash, 32u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "segment stored hash mismatch"});
    }
    const Blake3Hash sem = blake3_hash(rec->raw_payload);
    if (std::memcmp(sem.data(), e.semantic_hash, 32u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "segment semantic hash mismatch"});
    }
    return rec;
}

inline bool try_recover_identity_from_records(std::span<const std::uint8_t> bytes,
                                              const std::vector<DirectoryEntryV2>& dir,
                                              const SuperblockPayloadV2& best_sb, std::uint64_t best_sb_off,
                                              const ParserLimits& limits, std::uint32_t expected_magic,
                                              RecoveredIdentity& out) {
    // 1. Authenticated RuleConfig segment carrying embedded container identity fields
    for (const auto& e : dir) {
        if (e.segment_type != static_cast<std::uint32_t>(SegmentTypeV2::RuleConfig)) continue;
        auto rec = verify_directory_segment(bytes, e, limits, expected_magic);
        if (!rec) continue;
        const std::string_view sv(reinterpret_cast<const char*>(rec->raw_payload.data()), rec->raw_payload.size());
        auto parsed = parse_json(sv, limits);
        if (!parsed || !parsed->is_object()) continue;
        const auto& obj = parsed->as_object();
        auto it_wid = obj.find("container_world_id_hex");
        auto it_seed = obj.find("container_master_seed_hex");
        auto it_cmh = obj.find("container_content_manifest_hash_hex");
        auto it_gbh = obj.find("container_generator_bundle_hash_hex");
        if (it_wid != obj.end() && it_seed != obj.end() && it_cmh != obj.end() && it_gbh != obj.end() &&
            it_wid->second.is_string() && it_seed->second.is_string() && it_cmh->second.is_string() &&
            it_gbh->second.is_string()) {
            if (decode_hex_fixed(it_wid->second.as_string(), out.world_id, 16u) &&
                decode_hex_fixed(it_seed->second.as_string(), out.master_seed, 16u) &&
                decode_hex_fixed(it_cmh->second.as_string(), out.content_manifest_hash, 32u) &&
                decode_hex_fixed(it_gbh->second.as_string(), out.generator_bundle_hash, 32u)) {
                return true;
            }
        }
    }

    // 2. Authenticated WLD3 Checkpoint segment carrying embedded identity header
    for (const auto& e : dir) {
        if (e.segment_type != static_cast<std::uint32_t>(SegmentTypeV2::Checkpoint)) continue;
        auto rec = verify_directory_segment(bytes, e, limits, expected_magic);
        if (!rec || rec->raw_payload.size() < 4u + 16u + 16u + 32u + 32u) continue;
        const std::uint32_t ck_magic = decode_u32_le(rec->raw_payload.data());
        if (ck_magic == kWld3Magic || ck_magic == kWld4Magic || ck_magic == kWld5Magic) {
            std::memcpy(out.world_id, rec->raw_payload.data() + 4u, 16u);
            std::memcpy(out.master_seed, rec->raw_payload.data() + 20u, 16u);
            std::memcpy(out.content_manifest_hash, rec->raw_payload.data() + 36u, 32u);
            std::memcpy(out.generator_bundle_hash, rec->raw_payload.data() + 68u, 32u);
            return true;
        }
    }

    // 3. Authenticated TxBegin record carrying embedded 100-byte "IWID" identity footer
    if (best_sb_off >= 192ull + 64ull) {
        const std::uint64_t start_scan =
            align8(best_sb_off - 64ull) - ((align8(best_sb_off - 64ull) > best_sb_off - 64ull) ? 8ull : 0ull);
        for (std::uint64_t off = start_scan; off >= 192ull;) {
            const std::uint32_t rm = (off + 64ull <= bytes.size()) ? decode_u32_le(bytes.data() + off) : 0u;
            if ((rm == kRecordMagicV2 || rm == kRecordMagicV3) &&
                decode_u16_le(bytes.data() + off + 4u) == static_cast<std::uint16_t>(RecordTypeV2::TxBegin)) {
                auto rec = read_and_verify_record(bytes, off, limits, expected_magic);
                if (rec && rec->raw_payload.size() >= 116u) {
                    const std::uint64_t tx_seq = decode_u64_le(rec->raw_payload.data());
                    const std::uint32_t id_magic = decode_u32_le(rec->raw_payload.data() + 16u);
                    if (tx_seq <= best_sb.committed_tx_seq && id_magic == kIdentityBlockMagic) {
                        std::memcpy(out.world_id, rec->raw_payload.data() + 20u, 16u);
                        std::memcpy(out.master_seed, rec->raw_payload.data() + 36u, 16u);
                        std::memcpy(out.content_manifest_hash, rec->raw_payload.data() + 52u, 32u);
                        std::memcpy(out.generator_bundle_hash, rec->raw_payload.data() + 84u, 32u);
                        return true;
                    }
                }
            }
            if (off < 192ull + 8ull) break;
            off -= 8ull;
        }
    }

    // 4. Legacy v2.2.0 / V3 torn-header salvage (cryptographically cross-checked: derive(master_seed) == world_id)
    if (bytes.size() >= 192u && std::memcmp(bytes.data(), kFileMagicV2.data(), 8u) == 0 &&
        (decode_u32_le(bytes.data() + 0x008) == kContainerVersionV2 ||
         decode_u32_le(bytes.data() + 0x008) == kContainerVersionV3) &&
        decode_u32_le(bytes.data() + 0x00C) == 192u && decode_u32_le(bytes.data() + 0x014) == kEndianMarkerV2) {
        const WorldId cand_wid = decode_stable_id_le(bytes.data() + 0x018);
        Seed128 cand_seed{};
        std::memcpy(cand_seed.data(), bytes.data() + 0x028, 16u);
        const WorldKey wk = derive_world_key(cand_seed);
        const WorldId expected_wid_v3 = derive_stable_id_v3(
            wk, "ISLWE/WORLD-ID/v3", 1u, std::span<const std::uint8_t, 16>(cand_seed.data(), 16u), 0ull, nullptr);
        const WorldId expected_wid_v3_legacy = derive_stable_id(wk, "ISLWE/WORLD-ID/v1", cand_seed, 0u);
        const WorldId expected_wid_v2 = derive_stable_id_v2(wk, "ISLWE/WORLD-ID/v1", cand_seed, 0u);
        if (!cand_wid.is_null() &&
            (cand_wid == expected_wid_v3 || cand_wid == expected_wid_v3_legacy || cand_wid == expected_wid_v2)) {
            bool matches_dir = true;
            for (const auto& e : dir) {
                if (e.segment_type == static_cast<std::uint32_t>(SegmentTypeV2::Checkpoint)) {
                    if (decode_stable_id_le(e.scope_id) != cand_wid) {
                        matches_dir = false;
                        break;
                    }
                }
            }
            if (matches_dir) {
                std::memcpy(out.world_id, bytes.data() + 0x018, 16u);
                std::memcpy(out.master_seed, bytes.data() + 0x028, 16u);
                std::memcpy(out.content_manifest_hash, bytes.data() + 0x038, 32u);
                std::memcpy(out.generator_bundle_hash, bytes.data() + 0x058, 32u);
                return true;
            }
        }
    }

    return false;
}

} // namespace

Blake3Hash SaveContainer::compute_world_checkpoint_hash(const std::vector<DirectoryEntryV2>& dir) {
    std::vector<const DirectoryEntryV2*> canonical;
    canonical.reserve(dir.size());
    for (const auto& e : dir) {
        if (e.state_class == static_cast<std::uint8_t>(world::StateClass::Derivable) ||
            e.state_class == static_cast<std::uint8_t>(world::StateClass::Presentation)) {
            continue;
        }
        canonical.push_back(&e);
    }
    std::sort(canonical.begin(), canonical.end(), [](const DirectoryEntryV2* a, const DirectoryEntryV2* b) {
        if (a->segment_type != b->segment_type) return a->segment_type < b->segment_type;
        const int cmp = std::memcmp(a->scope_id, b->scope_id, 16u);
        if (cmp != 0) return cmp < 0;
        return a->logical_sequence < b->logical_sequence;
    });

    std::vector<std::uint8_t> buf;
    buf.reserve(canonical.size() * 68u + 8u);
    append_u64_le(buf, canonical.size());
    for (const DirectoryEntryV2* e : canonical) {
        append_u32_le(buf, e->segment_type);
        buf.insert(buf.end(), e->scope_id, e->scope_id + 16);
        append_u64_le(buf, e->logical_sequence);
        buf.push_back(e->state_class);
        append_u32_le(buf, e->flags);
        buf.insert(buf.end(), e->semantic_hash, e->semantic_hash + 32);
    }
    return blake3_hash(buf);
}

Blake3Hash SaveContainer::world_checkpoint_hash() const noexcept {
    Blake3Hash out{};
    std::memcpy(out.data(), active_sb_.world_checkpoint_hash, 32u);
    return out;
}

Result<std::vector<std::uint8_t>> SaveContainer::load_backing_bytes() const {
    if (in_memory_) {
        if (static_cast<std::uint64_t>(memory_backing_.size()) > limits_.max_file_bytes) {
            return std::unexpected(
                Error{FailureKind::ParserBound, "container_v2", "in-memory container exceeds max_file_bytes"});
        }
        return memory_backing_;
    }
    return read_file_bytes(path_, limits_.max_file_bytes);
}

Result<SaveContainer> SaveContainer::create_new(const std::filesystem::path& path, WorldId world_id,
                                                const Seed128& master_seed, const Blake3Hash& content_manifest_hash,
                                                const Blake3Hash& generator_bundle_hash) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    const Blake3Hash cmh =
        is_all_zero_hash(content_manifest_hash) ? default_content_manifest_hash() : content_manifest_hash;
    const Blake3Hash gbh =
        is_all_zero_hash(generator_bundle_hash) ? default_generator_bundle_hash() : generator_bundle_hash;

    SaveContainer sc{};
    sc.path_ = path;
    sc.in_memory_ = false;
    sc.identity_valid_ = true;
    std::memcpy(sc.header_.magic, kFileMagicV2.data(), 8u);
    sc.header_.container_version = kContainerVersionV3;
    sc.header_.header_size = 192u;
    sc.header_.flags = 0u;
    sc.header_.endian_marker = kEndianMarkerV2;
    encode_stable_id_le(sc.header_.world_id, world_id);
    std::memcpy(sc.header_.master_seed, master_seed.data(), 16u);
    std::memcpy(sc.header_.content_manifest_hash, cmh.data(), 32u);
    std::memcpy(sc.header_.generator_bundle_hash, gbh.data(), 32u);
    sc.header_.superblock_a_offset = 0ull;
    sc.header_.superblock_a_generation = 0ull;
    sc.header_.superblock_b_offset = 0ull;
    sc.header_.superblock_b_generation = 0ull;
    std::memset(sc.header_.reserved, 0, 32u);
    sc.header_.reserved_trailer = 0u;

    const auto hdr_bytes = serialize_header(sc.header_);
    sc.header_.header_crc32c = decode_u32_le(hdr_bytes.data() + 0x0B8);

    std::FILE* fp = open_file_binary(path, "wb");
    if (!fp) {
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "cannot create save file"});
    }
    const bool write_ok = (std::fwrite(hdr_bytes.data(), 1, hdr_bytes.size(), fp) == hdr_bytes.size());
    const bool sync_ok = write_ok && flush_and_sync(fp);
    const bool close_ok = (std::fclose(fp) == 0);
    if (!write_ok || !sync_ok || !close_ok) {
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "header write or fsync failed"});
    }
    return sc;
}

Result<SaveContainer> SaveContainer::create_new(const std::filesystem::path& path, const world::World& w) {
    return create_new(path, w.Omega.world_id, w.Omega.master_seed, {},
                      persistence::generator_bundle_hash(w.generator()));
}

Result<SaveContainer> SaveContainer::open_from_bytes(std::span<const std::uint8_t> bytes, const ParserLimits& limits,
                                                     RecoveryReport* report_out) {
    if (static_cast<std::uint64_t>(bytes.size()) > limits.max_file_bytes) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "container_v2", "container bytes exceed max_file_bytes"});
    }
    if (bytes.size() < 192u) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "file smaller than 192B header"});
    }

    SaveContainer sc{};
    sc.in_memory_ = true;
    sc.memory_backing_.assign(bytes.begin(), bytes.end());
    sc.limits_ = limits;

    RecoveryReport rep{};
    bool unsupported_ver_exact = false;
    std::uint32_t seen_ver = 0u;
    auto hdr_res = deserialize_header(bytes, &unsupported_ver_exact, &seen_ver);
    if (unsupported_ver_exact) {
        return std::unexpected(hdr_res.error());
    }

    const std::uint32_t hdr_magic =
        hdr_res ? ((hdr_res->container_version == kContainerVersionV3) ? kRecordMagicV3 : kRecordMagicV2) : 0u;

    bool have_valid_sb = false;
    std::uint64_t max_seen_seq = 0ull;
    std::optional<Error> first_schema_err;
    std::optional<Error> first_bound_err;

    if (hdr_res) {
        sc.header_ = *hdr_res;
        struct Candidate {
            std::uint64_t off;
            std::uint64_t gen;
        };
        std::array<Candidate, 2> cands = {{
            {sc.header_.superblock_a_offset, sc.header_.superblock_a_generation},
            {sc.header_.superblock_b_offset, sc.header_.superblock_b_generation},
        }};
        if (cands[1].gen > cands[0].gen) std::swap(cands[0], cands[1]);

        for (const auto& c : cands) {
            if (c.off < 192ull || c.off >= bytes.size()) continue;
            auto val = validate_superblock_at(bytes, c.off, limits, hdr_magic);
            if (!val) {
                if (!first_schema_err && val.error().kind == FailureKind::SchemaMismatch) {
                    first_schema_err = val.error();
                } else if (!first_bound_err && val.error().kind == FailureKind::ParserBound) {
                    first_bound_err = val.error();
                }
                continue;
            }
            if (c.gen == 0ull || val->sb.generation == c.gen) {
                sc.active_sb_ = val->sb;
                sc.directory_ = std::move(val->dir);
                sc.active_sb_offset_ = c.off;
                max_seen_seq = std::max(max_seen_seq, val->max_record_seq);
                have_valid_sb = true;
                break;
            }
        }
    }

    // Reverse scan from EOF on 8-byte boundaries for valid "IWR3" / "IWR2" Superblock records (§16.1.3).
    const bool may_have_newer_tail_sb = (!have_valid_sb && bytes.size() >= 192u + 64u + 128u) ||
                                        (have_valid_sb && sc.active_sb_offset_ <= bytes.size() &&
                                         bytes.size() - sc.active_sb_offset_ >= 64u + 128u + 8u);

    if (may_have_newer_tail_sb && bytes.size() >= 192u + 64u + 128u) {
        std::uint64_t best_gen = have_valid_sb ? sc.active_sb_.generation : 0ull;
        std::uint64_t best_off = have_valid_sb ? sc.active_sb_offset_ : 0ull;
        std::uint32_t best_magic = (hdr_magic != 0u) ? hdr_magic : kRecordMagicV3;
        SuperblockPayloadV2 best_sb{};
        std::vector<DirectoryEntryV2> best_dir;
        std::uint64_t best_max_seq = max_seen_seq;
        bool found_better = false;

        const std::uint64_t stop_off = have_valid_sb ? (sc.active_sb_offset_ + 8ull) : 192ull;
        const std::uint64_t max_off =
            align8(bytes.size() - 64u) - ((align8(bytes.size() - 64u) > bytes.size() - 64u) ? 8ull : 0ull);
        for (std::uint64_t off = max_off; off >= stop_off;) {
            const std::uint32_t rm = decode_u32_le(bytes.data() + off);
            const bool magic_match =
                (hdr_magic != 0u) ? (rm == hdr_magic) : (rm == kRecordMagicV3 || rm == kRecordMagicV2);
            if (magic_match) {
                const std::uint16_t rt = decode_u16_le(bytes.data() + off + 4u);
                if (rt == static_cast<std::uint16_t>(RecordTypeV2::Superblock)) {
                    auto val = validate_superblock_at(bytes, off, limits, rm);
                    if (val) {
                        max_seen_seq = std::max(max_seen_seq, val->max_record_seq);
                        if ((!have_valid_sb && !found_better) || val->sb.generation > best_gen) {
                            best_gen = val->sb.generation;
                            best_off = off;
                            best_magic = rm;
                            best_sb = val->sb;
                            best_dir = std::move(val->dir);
                            best_max_seq = std::max(best_max_seq, val->max_record_seq);
                            found_better = true;
                        }
                    } else if (!first_schema_err && val.error().kind == FailureKind::SchemaMismatch) {
                        first_schema_err = val.error();
                    } else if (!first_bound_err && val.error().kind == FailureKind::ParserBound) {
                        first_bound_err = val.error();
                    }
                }
                // Never absorb record_sequence from unvalidated tail bytes (prevents UINT64_MAX wrap, 2.22).
            }
            if (off < stop_off + 8ull) break;
            off -= 8ull;
        }

        if (found_better) {
            sc.active_sb_ = best_sb;
            sc.directory_ = std::move(best_dir);
            sc.active_sb_offset_ = best_off;
            max_seen_seq = std::max(max_seen_seq, best_max_seq);
            rep.recovered_via_reverse_scan = true;
            have_valid_sb = true;
            if (!hdr_res) {
                const std::uint32_t rec_ver =
                    (best_magic == kRecordMagicV3) ? kContainerVersionV3 : kContainerVersionV2;
                RecoveredIdentity id{};
                if (try_recover_identity_from_records(bytes, sc.directory_, best_sb, best_off, limits, best_magic,
                                                      id)) {
                    std::memcpy(sc.header_.magic, kFileMagicV2.data(), 8u);
                    sc.header_.container_version = rec_ver;
                    sc.header_.header_size = 192u;
                    // Only a migration makes a V3 container with the generators of V2 (§16.1.3 #5)
                    const Blake3Hash v2_gbh = frozen_v2_generator_bundle_hash();
                    const bool migrated = rec_ver == kContainerVersionV3 &&
                                          std::memcmp(id.generator_bundle_hash, v2_gbh.data(), 32u) == 0;
                    sc.header_.flags = migrated ? kFileFlagMigratedFromV2 : 0u;
                    sc.header_.endian_marker = kEndianMarkerV2;
                    std::memcpy(sc.header_.world_id, id.world_id, 16u);
                    std::memcpy(sc.header_.master_seed, id.master_seed, 16u);
                    std::memcpy(sc.header_.content_manifest_hash, id.content_manifest_hash, 32u);
                    std::memcpy(sc.header_.generator_bundle_hash, id.generator_bundle_hash, 32u);
                    sc.header_.superblock_a_offset = best_off;
                    sc.header_.superblock_a_generation = best_gen;
                    sc.header_.superblock_b_offset = 0ull;
                    sc.header_.superblock_b_generation = 0ull;
                    std::memset(sc.header_.reserved, 0, 32u);
                    sc.header_.reserved_trailer = 0u;
                    const auto hb = serialize_header(sc.header_);
                    sc.header_.header_crc32c = decode_u32_le(hb.data() + 0x0B8);
                    sc.identity_valid_ = true;
                    rep.identity_recovered = true;
                } else {
                    std::memcpy(sc.header_.magic, kFileMagicV2.data(), 8u);
                    sc.header_.container_version = rec_ver;
                    sc.header_.header_size = 192u;
                    sc.header_.endian_marker = kEndianMarkerV2;
                    sc.header_.superblock_a_offset = best_off;
                    sc.header_.superblock_a_generation = best_gen;
                    sc.identity_valid_ = false;
                    rep.identity_recovered = false;
                }
            }
        }
    }

    // Empty container (including interrupted first commit with uncommitted trailing records, M1)
    if (!have_valid_sb && hdr_res && sc.header_.superblock_a_offset == 0ull && sc.header_.superblock_b_offset == 0ull) {
        have_valid_sb = true;
        rep.truncated_uncommitted_tail = (bytes.size() > 192u);
    }

    if (!have_valid_sb) {
        if (first_schema_err) {
            return std::unexpected(*first_schema_err);
        }
        if (first_bound_err) {
            return std::unexpected(*first_bound_err);
        }
        if (seen_ver != 0u && seen_ver != kContainerVersionV2 && seen_ver != kContainerVersionV3) {
            return std::unexpected(
                Error{FailureKind::SchemaMismatch, "container_v2",
                      "unsupported container version " + std::to_string(seen_ver) + " (expected 2 or 3)"});
        }
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "no valid superblock found"});
    }

    // Validate header manifest / generator hashes (§16.1.1, §16.1.3 #5, M7)
    if (sc.identity_valid_) {
        const bool cmh_zero = is_all_zero_hash(sc.header_.content_manifest_hash);
        const bool gbh_zero = is_all_zero_hash(sc.header_.generator_bundle_hash);
        rep.legacy_zero_hashes = (cmh_zero && gbh_zero);
        if (!rep.legacy_zero_hashes) {
            const Blake3Hash def_cmh = default_content_manifest_hash();
            const Blake3Hash v2_cmh = frozen_v2_content_manifest_hash();
            const Blake3Hash v2_gbh = frozen_v2_generator_bundle_hash();
            const bool is_v2_baseline = (sc.header_.container_version == kContainerVersionV2) ||
                                        ((sc.header_.flags & kFileFlagMigratedFromV2) != 0u);
            rep.manifest_hash_mismatch =
                (std::memcmp(sc.header_.content_manifest_hash, def_cmh.data(), 32u) != 0) &&
                !(is_v2_baseline && std::memcmp(sc.header_.content_manifest_hash, v2_cmh.data(), 32u) == 0);
            rep.generator_hash_mismatch =
                !generator_named_by(sc.header_) &&
                !(is_v2_baseline && std::memcmp(sc.header_.generator_bundle_hash, v2_gbh.data(), 32u) == 0);
        }
    }

    // Track strictly monotonic next tx & record sequence numbers without uint64_t wrap (2.22)
    if (sc.active_sb_.committed_tx_seq == std::numeric_limits<std::uint64_t>::max() ||
        max_seen_seq == std::numeric_limits<std::uint64_t>::max()) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "container_v2", "container transaction or record sequence overflow"});
    }
    sc.next_tx_seq_ = sc.active_sb_.committed_tx_seq + 1ull;
    sc.next_record_seq_ = std::max<std::uint64_t>(1ull, max_seen_seq + 1ull);

    rep.active_generation = sc.active_sb_.generation;
    rep.active_superblock_offset = sc.active_sb_offset_;
    rep.world_checkpoint_hash = sc.world_checkpoint_hash();
    rep.live_segment_count = sc.directory_.size();
    if (report_out) *report_out = rep;
    return sc;
}

Result<SaveContainer> SaveContainer::open_existing(const std::filesystem::path& path, const ParserLimits& limits,
                                                   RecoveryReport* report_out) {
    std::error_code ec;
    const auto fsz = std::filesystem::file_size(path, ec);
    if (!ec && fsz > limits.max_file_bytes) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "container_v2", "container file exceeds max_file_bytes limit"});
    }
    auto bytes_res = read_file_bytes(path, limits.max_file_bytes);
    if (!bytes_res) return std::unexpected(bytes_res.error());
    auto sc_res = open_from_bytes(*bytes_res, limits, report_out);
    if (!sc_res) return std::unexpected(sc_res.error());
    sc_res->path_ = path;
    sc_res->in_memory_ = false;
    sc_res->memory_backing_.clear();
    sc_res->memory_backing_.shrink_to_fit();
    return sc_res;
}

Result<SuperblockPayloadV2> SaveContainer::commit_transaction(const std::vector<SegmentWriteSpec>& segments,
                                                              int fault_after_phase) {
    return commit_transaction_impl(segments, directory_, {}, fault_after_phase);
}

Result<SuperblockPayloadV2> SaveContainer::tombstone_segment(SegmentTypeV2 type, StableId scope_id) {
    return commit_transaction_impl({}, directory_, {{type, scope_id}}, 0);
}

Result<SuperblockPayloadV2> SaveContainer::commit_transaction_impl(
    const std::vector<SegmentWriteSpec>& segments, const std::vector<DirectoryEntryV2>& base_dir,
    const std::vector<std::pair<SegmentTypeV2, StableId>>& tombstones, int fault_after_phase) {
    if (in_memory_) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "container_v2", "cannot commit to in-memory container"});
    }
    if (!identity_valid_) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2",
                                     "world identity unrecoverable from torn header; refusing commit"});
    }

    // Enforce ParserLimits::max_tx_raw_bytes (§16.1.2) before touching disk
    {
        std::uint64_t tx_raw_bytes = 116ull + 40ull + 128ull + static_cast<std::uint64_t>(tombstones.size()) * 28ull;
        if (tx_raw_bytes > limits_.max_tx_raw_bytes) {
            return std::unexpected(
                Error{FailureKind::ParserBound, "container_v2", "transaction metadata exceeds max_tx_raw_bytes"});
        }
        for (const auto& seg : segments) {
            const std::uint64_t plen = static_cast<std::uint64_t>(seg.raw_payload.size());
            if (plen > limits_.max_tx_raw_bytes || tx_raw_bytes > limits_.max_tx_raw_bytes - plen) {
                return std::unexpected(
                    Error{FailureKind::ParserBound, "container_v2", "transaction payload exceeds max_tx_raw_bytes"});
            }
            tx_raw_bytes += plen;
        }
    }

    std::FILE* fp = open_file_binary(path_, "r+b");
    if (!fp) {
        return std::unexpected(
            Error{FailureKind::InternalInvariant, "container_v2", "cannot open container for write"});
    }
    std::uint64_t cur_off = 0;
    if (!file_seek64(fp, 0, SEEK_END) || !file_tell64(fp, cur_off)) {
        std::fclose(fp);
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "seek/tell end failed"});
    }
    if (cur_off < 192ull) cur_off = 192ull;

    // Work on local copies so failed commits never corrupt in-memory state (M9)
    const std::uint64_t tx_seq = next_tx_seq_;
    std::uint64_t local_rec_seq = next_record_seq_;
    const std::uint32_t rec_magic =
        (header_.container_version == kContainerVersionV3) ? kRecordMagicV3 : kRecordMagicV2;

    // Phase 1: TxBegin (16B tx header + 100B "IWID" authenticated identity block for torn-header survival)
    std::vector<std::uint8_t> tx_begin_raw;
    tx_begin_raw.reserve(116u);
    append_u64_le(tx_begin_raw, tx_seq);
    append_u64_le(tx_begin_raw, static_cast<std::uint64_t>(segments.size() + tombstones.size()));
    append_u32_le(tx_begin_raw, kIdentityBlockMagic);
    tx_begin_raw.insert(tx_begin_raw.end(), header_.world_id, header_.world_id + 16u);
    tx_begin_raw.insert(tx_begin_raw.end(), header_.master_seed, header_.master_seed + 16u);
    tx_begin_raw.insert(tx_begin_raw.end(), header_.content_manifest_hash, header_.content_manifest_hash + 32u);
    tx_begin_raw.insert(tx_begin_raw.end(), header_.generator_bundle_hash, header_.generator_bundle_hash + 32u);

    auto r_begin = append_record_to_file(fp, cur_off, rec_magic, RecordTypeV2::TxBegin, local_rec_seq++, 0u,
                                         CodecIdV2::None, tx_begin_raw, limits_);
    if (!r_begin) {
        std::fclose(fp);
        return std::unexpected(r_begin.error());
    }
    if (fault_after_phase == 1) {
        (void)std::fflush(fp);
        std::fclose(fp);
        return active_sb_;
    }

    // Phase 2: Segments & Tombstones
    std::vector<DirectoryEntryV2> next_dir = base_dir;
    std::vector<std::uint8_t> tx_hash_accum;
    append_u64_le(tx_hash_accum, tx_seq);

    for (const auto& [ttype, tscope] : tombstones) {
        std::vector<std::uint8_t> tomb_raw;
        tomb_raw.reserve(28u);
        append_u32_le(tomb_raw, static_cast<std::uint32_t>(ttype));
        append_stable_id_le(tomb_raw, tscope);
        append_u64_le(tomb_raw, tx_seq);
        auto r_tomb = append_record_to_file(fp, cur_off, rec_magic, RecordTypeV2::Tombstone, local_rec_seq++, 0u,
                                            CodecIdV2::None, tomb_raw, limits_);
        if (!r_tomb) {
            std::fclose(fp);
            return std::unexpected(r_tomb.error());
        }
        const Blake3Hash th = blake3_hash(tomb_raw);
        tx_hash_accum.insert(tx_hash_accum.end(), th.begin(), th.end());

        std::uint8_t sid_bytes[16];
        encode_stable_id_le(sid_bytes, tscope);
        next_dir.erase(std::remove_if(next_dir.begin(), next_dir.end(),
                                      [&](const DirectoryEntryV2& existing) {
                                          return existing.segment_type == static_cast<std::uint32_t>(ttype) &&
                                                 std::memcmp(existing.scope_id, sid_bytes, 16u) == 0;
                                      }),
                       next_dir.end());
    }

    for (const auto& seg : segments) {
        Blake3Hash stored_hash{};
        // Only propagate SafeToSkip flag bit to record header if explicitly requested by seg.flags
        const std::uint32_t rec_flags = seg.flags & kRecordFlagSafeToSkip;
        RecordTypeV2 seg_rec_type = RecordTypeV2::Segment;
        if (seg.segment_type == SegmentTypeV2::EventStubArchive) {
            seg_rec_type = RecordTypeV2::EventStubRecord;
        } else if (seg.segment_type == SegmentTypeV2::FluxLedgerArchive) {
            seg_rec_type = RecordTypeV2::FluxLedgerRecord;
        }
        auto r_seg = append_record_to_file(fp, cur_off, rec_magic, seg_rec_type, local_rec_seq++, rec_flags, seg.codec,
                                           seg.raw_payload, limits_, &stored_hash);
        if (!r_seg) {
            std::fclose(fp);
            return std::unexpected(r_seg.error());
        }

        DirectoryEntryV2 de{};
        de.segment_type = static_cast<std::uint32_t>(seg.segment_type);
        encode_stable_id_le(de.scope_id, seg.scope_id);
        de.logical_sequence = seg.logical_sequence;
        de.record_offset = r_seg->first;
        de.record_length = r_seg->second;
        std::memcpy(de.payload_hash, stored_hash.data(), 32u);
        de.state_class = static_cast<std::uint8_t>(seg.state_class);
        de.pad[0] = de.pad[1] = de.pad[2] = 0u;
        de.flags = seg.flags;
        const Blake3Hash sem_hash = blake3_hash(seg.raw_payload);
        std::memcpy(de.semantic_hash, sem_hash.data(), 32u);

        tx_hash_accum.insert(tx_hash_accum.end(), sem_hash.begin(), sem_hash.end());

        bool replaced = false;
        for (auto& existing : next_dir) {
            if (existing.segment_type == de.segment_type && std::memcmp(existing.scope_id, de.scope_id, 16u) == 0) {
                existing = de;
                replaced = true;
                break;
            }
        }
        if (!replaced) next_dir.push_back(de);
    }
    if (fault_after_phase == 2) {
        (void)std::fflush(fp);
        std::fclose(fp);
        return active_sb_;
    }

    // Phase 3: TxCommit
    const Blake3Hash tx_hash = blake3_hash(tx_hash_accum);
    std::vector<std::uint8_t> tx_commit_raw(40u, 0u);
    encode_u64_le(tx_commit_raw.data(), tx_seq);
    std::memcpy(tx_commit_raw.data() + 8, tx_hash.data(), 32u);
    auto r_commit = append_record_to_file(fp, cur_off, rec_magic, RecordTypeV2::TxCommit, local_rec_seq++, 0u,
                                          CodecIdV2::None, tx_commit_raw, limits_);
    if (!r_commit) {
        std::fclose(fp);
        return std::unexpected(r_commit.error());
    }
    if (fault_after_phase == 3) {
        (void)std::fflush(fp);
        std::fclose(fp);
        return active_sb_;
    }

    // Phase 4: Directory
    const std::vector<std::uint8_t> dir_raw = serialize_directory(next_dir);
    const Blake3Hash dir_hash = blake3_hash(dir_raw);
    auto r_dir = append_record_to_file(fp, cur_off, rec_magic, RecordTypeV2::Directory, local_rec_seq++, 0u,
                                       (header_.container_version == kContainerVersionV3) ? CodecIdV2::ZstdFrame
                                                                                          : CodecIdV2::FramedLzBlock,
                                       dir_raw, limits_);
    if (!r_dir) {
        std::fclose(fp);
        return std::unexpected(r_dir.error());
    }
    if (fault_after_phase == 4) {
        (void)std::fflush(fp);
        std::fclose(fp);
        return active_sb_;
    }

    // Phase 5: Superblock (128B) + fsync
    SuperblockPayloadV2 sb{};
    sb.generation = active_sb_.generation + 1ull;
    sb.committed_tx_seq = tx_seq;
    std::memcpy(sb.committed_tx_hash, tx_hash.data(), 32u);
    sb.directory_record_offset = r_dir->first;
    std::memcpy(sb.directory_hash, dir_hash.data(), 32u);
    sb.prev_superblock_offset = active_sb_offset_;
    const Blake3Hash chk_hash = compute_world_checkpoint_hash(next_dir);
    std::memcpy(sb.world_checkpoint_hash, chk_hash.data(), 32u);

    const auto sb_raw = serialize_superblock(sb);
    auto r_sb = append_record_to_file(fp, cur_off, rec_magic, RecordTypeV2::Superblock, local_rec_seq++, 0u,
                                      CodecIdV2::None, sb_raw, limits_);
    if (!r_sb) {
        std::fclose(fp);
        return std::unexpected(r_sb.error());
    }
    if (!flush_and_sync(fp)) {
        std::fclose(fp);
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "superblock fsync failed"});
    }

    if (fault_after_phase == 5) {
        // Superblock durable on disk, header NOT yet updated -> reverse scan recovers new generation.
        std::fclose(fp);
        return sb;
    }

    // Phase 6 & 7: Alternate Header slot A/B + header_crc32c + fsync
    FileHeaderV2 next_hdr = header_;
    if (next_hdr.superblock_a_generation <= next_hdr.superblock_b_generation) {
        next_hdr.superblock_a_offset = r_sb->first;
        next_hdr.superblock_a_generation = sb.generation;
    } else {
        next_hdr.superblock_b_offset = r_sb->first;
        next_hdr.superblock_b_generation = sb.generation;
    }
    auto hdr_bytes = serialize_header(next_hdr);
    next_hdr.header_crc32c = decode_u32_le(hdr_bytes.data() + 0x0B8);

    if (fault_after_phase == 6) {
        // Simulate torn header overwrite (corrupts CRC while Superblock on disk is intact)
        hdr_bytes[0x0B8] ^= 0xFFu;
        if (!file_seek64(fp, 0, SEEK_SET)) {
            std::fclose(fp);
            return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "seek header failed"});
        }
        (void)std::fwrite(hdr_bytes.data(), 1, hdr_bytes.size(), fp);
        (void)flush_and_sync(fp);
        std::fclose(fp);
        return sb;
    }

    if (fault_after_phase == 7) {
        // Simulate total header sector wipe (all 192 bytes overwritten with 0xFF)
        hdr_bytes.fill(0xFFu);
        if (!file_seek64(fp, 0, SEEK_SET)) {
            std::fclose(fp);
            return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "seek header failed"});
        }
        (void)std::fwrite(hdr_bytes.data(), 1, hdr_bytes.size(), fp);
        (void)flush_and_sync(fp);
        std::fclose(fp);
        return sb;
    }

    if (!file_seek64(fp, 0, SEEK_SET)) {
        std::fclose(fp);
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "seek header failed"});
    }
    const bool hdr_ok = (std::fwrite(hdr_bytes.data(), 1, hdr_bytes.size(), fp) == hdr_bytes.size());
    const bool sync_ok = hdr_ok && flush_and_sync(fp);
    const bool close_ok = (std::fclose(fp) == 0);
    if (!hdr_ok || !sync_ok || !close_ok) {
        return std::unexpected(
            Error{FailureKind::InternalInvariant, "container_v2", "header update write or fsync failed"});
    }

    header_ = next_hdr;
    active_sb_ = sb;
    active_sb_offset_ = r_sb->first;
    directory_ = std::move(next_dir);
    next_tx_seq_ = tx_seq + 1ull;
    next_record_seq_ = local_rec_seq;
    return sb;
}

Result<void> SaveContainer::set_header_flags_and_generator(std::uint32_t flags,
                                                           const Blake3Hash& generator_bundle_hash) {
    if (in_memory_) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "container_v2", "cannot update header on in-memory container"});
    }
    FileHeaderV2 next_hdr = header_;
    next_hdr.flags = flags;
    std::memcpy(next_hdr.generator_bundle_hash, generator_bundle_hash.data(), 32u);
    const auto hdr_bytes = serialize_header(next_hdr);
    next_hdr.header_crc32c = decode_u32_le(hdr_bytes.data() + 0x0B8);
    std::FILE* fp = open_file_binary(path_, "r+b");
    if (!fp) {
        return std::unexpected(
            Error{FailureKind::InternalInvariant, "container_v2", "cannot reopen container to update header"});
    }
    const bool ok = file_seek64(fp, 0, SEEK_SET) &&
                    (std::fwrite(hdr_bytes.data(), 1, hdr_bytes.size(), fp) == hdr_bytes.size()) && flush_and_sync(fp);
    const bool cls = (std::fclose(fp) == 0);
    if (!ok || !cls) {
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "failed updating V3 header"});
    }
    header_ = next_hdr;
    return {};
}

Result<SuperblockPayloadV2> SaveContainer::drop_derivable_caches() {
    std::vector<DirectoryEntryV2> filtered;
    filtered.reserve(directory_.size());
    for (const auto& e : directory_) {
        if (e.state_class == static_cast<std::uint8_t>(world::StateClass::Derivable) ||
            e.state_class == static_cast<std::uint8_t>(world::StateClass::Presentation)) {
            continue;
        }
        filtered.push_back(e);
    }
    // Pass filtered directory without mutating directory_ until commit succeeds (M9)
    return commit_transaction_impl({}, filtered, {}, 0);
}

Result<SuperblockPayloadV2> SaveContainer::compact() {
    if (in_memory_) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "container_v2", "cannot compact in-memory container"});
    }
    if (!identity_valid_) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2",
                                     "world identity unrecoverable from torn header; refusing compact"});
    }
    // Preserve unknown SafeToSkip extension segments verbatim during compaction so world_checkpoint_hash stays exact
    // (2.23)
    auto all_live = read_all_live_segments_internal(true);
    if (!all_live) return std::unexpected(all_live.error());

    std::filesystem::path tmp_path = path_;
    tmp_path += ".tmp";

    const WorldId wid = decode_stable_id_le(header_.world_id);
    Seed128 seed{};
    std::memcpy(seed.data(), header_.master_seed, 16u);
    Blake3Hash cmh{}, gbh{};
    std::memcpy(cmh.data(), header_.content_manifest_hash, 32u);
    std::memcpy(gbh.data(), header_.generator_bundle_hash, 32u);

    auto fresh = SaveContainer::create_new(tmp_path, wid, seed, cmh, gbh);
    if (!fresh) return std::unexpected(fresh.error());
    fresh->header_.container_version = header_.container_version;
    if (header_.flags != 0u || header_.container_version != kContainerVersionV3) {
        fresh->header_.flags = header_.flags;
        const auto hb = serialize_header(fresh->header_);
        fresh->header_.header_crc32c = decode_u32_le(hb.data() + 0x0B8);
        std::FILE* hfp = open_file_binary(tmp_path, "r+b");
        if (!hfp || !file_seek64(hfp, 0, SEEK_SET) || std::fwrite(hb.data(), 1, hb.size(), hfp) != hb.size() ||
            !flush_and_sync(hfp) || std::fclose(hfp) != 0) {
            if (hfp) (void)std::fclose(hfp);
            std::error_code ec;
            std::filesystem::remove(tmp_path, ec);
            return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "compact header sync failed"});
        }
    }
    fresh->limits_ = limits_;
    fresh->active_sb_.generation = active_sb_.generation;
    fresh->next_tx_seq_ = next_tx_seq_;
    fresh->next_record_seq_ = next_record_seq_;

    std::vector<SegmentWriteSpec> specs;
    specs.reserve(all_live->size());
    for (auto& ls : *all_live) {
        SegmentWriteSpec sp{};
        sp.segment_type = static_cast<SegmentTypeV2>(ls.entry.segment_type);
        sp.scope_id = decode_stable_id_le(ls.entry.scope_id);
        sp.logical_sequence = ls.entry.logical_sequence;
        sp.state_class = static_cast<world::StateClass>(ls.entry.state_class);
        sp.flags = ls.entry.flags;
        sp.codec =
            (fresh->header_.container_version == kContainerVersionV3) ? CodecIdV2::ZstdFrame : CodecIdV2::FramedLzBlock;
        sp.raw_payload = std::move(ls.raw_payload);
        specs.push_back(std::move(sp));
    }

    auto sb_res = fresh->commit_transaction(specs);
    if (!sb_res) {
        std::error_code ec;
        std::filesystem::remove(tmp_path, ec);
        return std::unexpected(sb_res.error());
    }

    // Single atomic file replacement (MoveFileExW on Win32, rename + dir fsync on POSIX — never remove original first)
    if (!atomic_replace_file(tmp_path, path_)) {
        std::error_code ec;
        std::filesystem::remove(tmp_path, ec);
        return std::unexpected(Error{FailureKind::InternalInvariant, "container_v2", "atomic compact replace failed"});
    }

    header_ = fresh->header_;
    active_sb_ = fresh->active_sb_;
    active_sb_offset_ = fresh->active_sb_offset_;
    directory_ = std::move(fresh->directory_);
    next_tx_seq_ = fresh->next_tx_seq_;
    next_record_seq_ = fresh->next_record_seq_;
    return active_sb_;
}

const DirectoryEntryV2* SaveContainer::entry_of(SegmentTypeV2 type, StableId scope_id) const {
    std::uint8_t sid_bytes[16];
    encode_stable_id_le(sid_bytes, scope_id);
    const auto it = std::find_if(directory_.begin(), directory_.end(), [&](const DirectoryEntryV2& e) {
        return e.segment_type == static_cast<std::uint32_t>(type) && std::memcmp(e.scope_id, sid_bytes, 16u) == 0;
    });
    return it == directory_.end() ? nullptr : &*it;
}

Result<std::vector<std::uint8_t>> SaveContainer::read_segment(SegmentTypeV2 type, StableId scope_id) const {
    const DirectoryEntryV2* target = entry_of(type, scope_id);
    if (!target) {
        return std::unexpected(Error{FailureKind::InputValidation, "container_v2", "segment not found"});
    }
    auto bytes_res = load_backing_bytes();
    if (!bytes_res) return std::unexpected(bytes_res.error());
    const std::uint32_t rec_magic =
        (header_.container_version == kContainerVersionV3) ? kRecordMagicV3 : kRecordMagicV2;
    auto rec = verify_directory_segment(*bytes_res, *target, limits_, rec_magic);
    if (!rec) return std::unexpected(rec.error());
    return rec->raw_payload;
}

Result<std::vector<LoadedSegment>>
SaveContainer::read_all_live_segments_internal(bool preserve_unknown_safe_to_skip) const {
    auto bytes_res = load_backing_bytes();
    if (!bytes_res) return std::unexpected(bytes_res.error());
    const std::uint32_t rec_magic =
        (header_.container_version == kContainerVersionV3) ? kRecordMagicV3 : kRecordMagicV2;
    std::vector<LoadedSegment> out;
    out.reserve(directory_.size());
    std::uint64_t total_raw_bytes = 0ull;
    for (const auto& e : directory_) {
        if (!preserve_unknown_safe_to_skip && !is_known_segment(e.segment_type) &&
            (e.flags & kRecordFlagSafeToSkip) != 0u) {
            continue;
        }
        auto rec = verify_directory_segment(*bytes_res, e, limits_, rec_magic);
        if (!rec) return std::unexpected(rec.error());
        const std::uint64_t plen = static_cast<std::uint64_t>(rec->raw_payload.size());
        if (plen > limits_.max_tx_raw_bytes || total_raw_bytes > limits_.max_tx_raw_bytes - plen) {
            return std::unexpected(
                Error{FailureKind::ParserBound, "container_v2", "live segments exceed max_tx_raw_bytes"});
        }
        total_raw_bytes += plen;
        out.push_back(LoadedSegment{e, std::move(rec->raw_payload)});
    }
    return out;
}

Result<std::vector<LoadedSegment>> SaveContainer::read_all_live_segments() const {
    return read_all_live_segments_internal(false);
}

namespace {

void append_str_le(std::vector<std::uint8_t>& out, const std::string& s) {
    append_u32_le(out, static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

struct BinReader {
    std::span<const std::uint8_t> buf;
    std::size_t pos{0};

    [[nodiscard]] std::size_t remaining() const noexcept { return (pos <= buf.size()) ? (buf.size() - pos) : 0u; }

    [[nodiscard]] bool check_count(std::uint64_t n, std::size_t min_elem_bytes,
                                   std::uint64_t hard_cap = 1'000'000ull) const noexcept {
        if (n > hard_cap) return false;
        if (min_elem_bytes > 0u && n > static_cast<std::uint64_t>(remaining() / min_elem_bytes)) return false;
        return true;
    }

    bool read_bytes(std::uint8_t* dst, std::size_t len) noexcept {
        if (len > remaining()) return false;
        std::memcpy(dst, buf.data() + pos, len);
        pos += len;
        return true;
    }
    bool read_u8(std::uint8_t& v) noexcept {
        if (remaining() < 1u) return false;
        v = buf[pos++];
        return true;
    }
    bool read_u16(std::uint16_t& v) noexcept {
        if (remaining() < 2u) return false;
        v = decode_u16_le(buf.data() + pos);
        pos += 2u;
        return true;
    }
    bool read_u32(std::uint32_t& v) noexcept {
        if (remaining() < 4u) return false;
        v = decode_u32_le(buf.data() + pos);
        pos += 4u;
        return true;
    }
    bool read_i32(std::int32_t& v) noexcept {
        if (remaining() < 4u) return false;
        v = decode_i32_le(buf.data() + pos);
        pos += 4u;
        return true;
    }
    bool read_u64(std::uint64_t& v) noexcept {
        if (remaining() < 8u) return false;
        v = decode_u64_le(buf.data() + pos);
        pos += 8u;
        return true;
    }
    bool read_i64(std::int64_t& v) noexcept {
        if (remaining() < 8u) return false;
        v = decode_i64_le(buf.data() + pos);
        pos += 8u;
        return true;
    }
    bool read_id(StableId& id) noexcept {
        if (remaining() < 16u) return false;
        id = decode_stable_id_le(buf.data() + pos);
        pos += 16u;
        return true;
    }
    bool read_str(std::string& s, std::size_t max_len = 65536u) {
        std::uint32_t len = 0;
        if (!read_u32(len) || len > max_len || len > remaining()) return false;
        s.assign(reinterpret_cast<const char*>(buf.data() + pos), len);
        pos += len;
        return true;
    }
};

std::vector<std::uint8_t> serialize_player_state(const PlayerStateSnapshot& ps) {
    std::vector<std::uint8_t> b;
    b.reserve(416u + ps.visited_chunks.size() * 24u);
    append_u32_le(b, kPlayerStateV4Magic);
    append_i64_le(b, ps.pos.x_mm);
    append_i64_le(b, ps.pos.y_mm);
    append_i64_le(b, ps.pos.z_mm);
    append_i32_le(b, ps.yaw_mdeg);
    append_i32_le(b, ps.pitch_mdeg);
    b.push_back(ps.posture);
    append_i32_le(b, ps.health_hp);
    append_i32_le(b, ps.stamina_ticks);
    append_i32_le(b, ps.pulmonary_o2_ticks);
    append_i32_le(b, ps.body_temp_mK);
    append_i32_le(b, ps.wetness_u16);
    append_i32_le(b, ps.lamp_oil_mL);
    b.push_back(static_cast<std::uint8_t>((ps.lantern_lit ? 1u : 0u) | (ps.safety_lamp_intact ? 2u : 0u) |
                                          (ps.free_fly ? 4u : 0u) | (ps.has_breadcrumb ? 8u : 0u)));
    append_i32_le(b, ps.flares);
    append_i32_le(b, ps.pitons);
    append_i32_le(b, ps.chalk_charges);
    append_i32_le(b, ps.shoring_timbers);
    append_i32_le(b, ps.ore_collected);
    append_i32_le(b, ps.flora_collected);
    append_i32_le(b, ps.artifacts_collected);
    append_i32_le(b, ps.maps_collected);
    for (std::int64_t u : ps.inventory_units)
        append_i64_le(b, u);
    append_u64_le(b, ps.visited_chunks.size());
    for (const auto& cc : ps.visited_chunks) {
        append_i64_le(b, cc.x);
        append_i64_le(b, cc.y);
        append_i64_le(b, cc.z);
    }
    // PLS2 extension: MacroCoord province shift, combat/death counters, and checkpoint breadcrumb
    append_i64_le(b, ps.macro_shift.x);
    append_i64_le(b, ps.macro_shift.y);
    append_i64_le(b, ps.macro_shift.z);
    append_u32_le(b, ps.defeated_predators);
    append_u32_le(b, ps.death_count);
    append_i64_le(b, ps.breadcrumb_chunk.x);
    append_i64_le(b, ps.breadcrumb_chunk.y);
    append_i64_le(b, ps.breadcrumb_chunk.z);
    append_i64_le(b, ps.breadcrumb_mm.x);
    append_i64_le(b, ps.breadcrumb_mm.y);
    append_i64_le(b, ps.breadcrumb_mm.z);
    // PLS3 extension (1.4): exact authoritative CharacterBody integer-mm feet pos, velocity, eye offset & grounded
    append_i64_le(b, ps.auth_body_pos.x_mm);
    append_i64_le(b, ps.auth_body_pos.y_mm);
    append_i64_le(b, ps.auth_body_pos.z_mm);
    append_i64_le(b, ps.auth_body_vel_mm_s.x);
    append_i64_le(b, ps.auth_body_vel_mm_s.y);
    append_i64_le(b, ps.auth_body_vel_mm_s.z);
    append_i32_le(b, ps.auth_eye_offset_mm);
    b.push_back(ps.auth_grounded ? 1u : 0u);
    return b;
}

Result<PlayerStateSnapshot> deserialize_player_state(std::span<const std::uint8_t> raw) {
    BinReader rd{raw, 0};
    std::uint32_t magic = 0;
    if (!rd.read_u32(magic) || (magic != kPlayerStateMagic && magic != kPlayerStateV2Magic &&
                                magic != kPlayerStateV3Magic && magic != kPlayerStateV4Magic)) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "container_v2", "invalid PLS1/PLS2/PLS3/PLS4 player state magic"});
    }
    const bool is_v2 = (magic == kPlayerStateV2Magic || magic == kPlayerStateV3Magic || magic == kPlayerStateV4Magic);
    const bool is_v3 = (magic == kPlayerStateV3Magic || magic == kPlayerStateV4Magic);
    const bool is_v4 = (magic == kPlayerStateV4Magic);
    PlayerStateSnapshot ps{};
    std::uint8_t fl = 0;
    std::int32_t ps_stamina_raw = 0, ps_o2_raw = 0, ps_temp_raw = 0;
    if (!rd.read_i64(ps.pos.x_mm) || !rd.read_i64(ps.pos.y_mm) || !rd.read_i64(ps.pos.z_mm) ||
        !rd.read_i32(ps.yaw_mdeg) || !rd.read_i32(ps.pitch_mdeg) || !rd.read_u8(ps.posture) || ps.posture > 6u ||
        !rd.read_i32(ps.health_hp) || !rd.read_i32(ps_stamina_raw) || !rd.read_i32(ps_o2_raw) ||
        !rd.read_i32(ps_temp_raw) || !rd.read_i32(ps.wetness_u16) || !rd.read_i32(ps.lamp_oil_mL) || !rd.read_u8(fl) ||
        !rd.read_i32(ps.flares) || !rd.read_i32(ps.pitons) || !rd.read_i32(ps.chalk_charges) ||
        !rd.read_i32(ps.shoring_timbers) || !rd.read_i32(ps.ore_collected) || !rd.read_i32(ps.flora_collected) ||
        !rd.read_i32(ps.artifacts_collected) || !rd.read_i32(ps.maps_collected)) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "truncated PLS payload"});
    }
    if (is_v4) {
        ps.stamina_ticks = ps_stamina_raw;
        ps.pulmonary_o2_ticks = ps_o2_raw;
        ps.body_temp_mK = ps_temp_raw;
    } else {
        std::int64_t st_v3 = 0, o2_v3 = 0;
        if (!v2_ms_to_v3_ticks(ps_stamina_raw, st_v3) || !v2_ms_to_v3_ticks(ps_o2_raw, o2_v3) ||
            st_v3 < static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min()) ||
            st_v3 > static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max()) ||
            o2_v3 < static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min()) ||
            o2_v3 > static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max()) ||
            !v2_mC_to_v3_mK(ps_temp_raw, ps.body_temp_mK)) {
            return std::unexpected(
                Error{FailureKind::Overflow, "container_v2", "V2->V3 overflow in player state conversion"});
        }
        ps.stamina_ticks = static_cast<std::int32_t>(st_v3);
        ps.pulmonary_o2_ticks = static_cast<std::int32_t>(o2_v3);
    }
    ps.lantern_lit = (fl & 1u) != 0u;
    ps.safety_lamp_intact = (fl & 2u) != 0u;
    ps.free_fly = (fl & 4u) != 0u;
    ps.has_breadcrumb = (fl & 8u) != 0u;
    for (auto& u : ps.inventory_units) {
        if (!rd.read_i64(u)) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "truncated PLS inventory"});
        }
    }
    std::uint64_t nv = 0;
    if (!rd.read_u64(nv) || !rd.check_count(nv, 24u, 262'144ull)) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "invalid PLS visited count"});
    }
    ps.visited_chunks.resize(static_cast<std::size_t>(nv));
    for (auto& cc : ps.visited_chunks) {
        if (!rd.read_i64(cc.x) || !rd.read_i64(cc.y) || !rd.read_i64(cc.z)) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "truncated PLS visited chunk"});
        }
    }
    if (is_v2) {
        if (!rd.read_i64(ps.macro_shift.x) || !rd.read_i64(ps.macro_shift.y) || !rd.read_i64(ps.macro_shift.z) ||
            !rd.read_u32(ps.defeated_predators) || !rd.read_u32(ps.death_count) ||
            !rd.read_i64(ps.breadcrumb_chunk.x) || !rd.read_i64(ps.breadcrumb_chunk.y) ||
            !rd.read_i64(ps.breadcrumb_chunk.z) || !rd.read_i64(ps.breadcrumb_mm.x) ||
            !rd.read_i64(ps.breadcrumb_mm.y) || !rd.read_i64(ps.breadcrumb_mm.z)) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "truncated PLS2 extension"});
        }
    }
    if (is_v3) {
        std::uint8_t grd = 0;
        if (!rd.read_i64(ps.auth_body_pos.x_mm) || !rd.read_i64(ps.auth_body_pos.y_mm) ||
            !rd.read_i64(ps.auth_body_pos.z_mm) || !rd.read_i64(ps.auth_body_vel_mm_s.x) ||
            !rd.read_i64(ps.auth_body_vel_mm_s.y) || !rd.read_i64(ps.auth_body_vel_mm_s.z) ||
            !rd.read_i32(ps.auth_eye_offset_mm) || !rd.read_u8(grd)) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "truncated PLS3 extension"});
        }
        ps.auth_grounded = (grd != 0u);
    } else {
        ps.auth_eye_offset_mm = 1720;
        ps.auth_body_pos = QuantizedWorldPoint{ps.pos.x_mm, ps.pos.y_mm - 1720LL, ps.pos.z_mm};
        ps.auth_body_vel_mm_s = Vec3Mm{};
        ps.auth_grounded = true;
    }
    if (rd.pos != rd.buf.size()) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "trailing bytes in PLS payload"});
    }
    return ps;
}

std::vector<std::uint8_t> serialize_authoritative_channels(const world::World& w, const FileHeaderV2& hdr) {
    std::vector<std::uint8_t> b;
    b.reserve(16384u);
    append_u32_le(b, kWld5Magic); // "WLD5" complete V3 23-channel authoritative binary LE world state
    // Embedded identity header (16 + 16 + 32 + 32 = 96 bytes) + BranchId (16 bytes)
    b.insert(b.end(), hdr.world_id, hdr.world_id + 16u);
    b.insert(b.end(), hdr.master_seed, hdr.master_seed + 16u);
    b.insert(b.end(), hdr.content_manifest_hash, hdr.content_manifest_hash + 32u);
    b.insert(b.end(), hdr.generator_bundle_hash, hdr.generator_bundle_hash + 32u);
    append_stable_id_le(b, w.Omega.branch_id);

    append_str_le(b, w.Omega.rules.identity.preset_id);
    append_u32_le(b, w.Omega.rules.identity.generator_epoch);
    append_u32_le(b, w.Omega.rules.identity.history_years);
    append_i32_le(b, w.Omega.rules.identity.geothermal_bias_mK_per_m);
    append_u16_le(b, w.Omega.rules.identity.karst_solubility_scale_u16);
    append_u16_le(b, w.Omega.rules.identity.ore_richness_u16);
    append_u32_le(b, std::max<std::uint32_t>(1u, w.Omega.rules.gameplay.fixed_step_ticks));
    append_u16_le(b, w.Omega.rules.gameplay.hazard_lethality_u16);
    append_u16_le(b, w.Omega.rules.gameplay.gas_emission_scale_u16);
    append_u16_le(b, w.Omega.rules.gameplay.seismic_rate_u16);
    b.push_back(w.Omega.rules.gameplay.enable_firedamp_deflagration ? 1u : 0u);
    b.push_back(w.Omega.rules.gameplay.enable_silt_out ? 1u : 0u);
    b.push_back(w.Omega.rules.gameplay.enable_rescue_expeditions ? 1u : 0u);
    append_i64_le(b, w.Omega.now.ticks);

    // Hcal (chambers, conduits, surge_grids, gas_grids, scalars)
    append_u64_le(b, w.Hcal.chambers.size());
    for (const auto& ch : w.Hcal.chambers) {
        append_stable_id_le(b, ch.id);
        append_i64_le(b, ch.chunk.x);
        append_i64_le(b, ch.chunk.y);
        append_i64_le(b, ch.chunk.z);
        append_i64_le(b, ch.floor_y_mm);
        append_i64_le(b, ch.ceil_y_mm);
        append_i64_le(b, ch.capacity_mL);
        append_i64_le(b, ch.water_mL);
        append_i32_le(b, ch.pH_q8);
        append_i32_le(b, ch.temperature_mK);
        append_i32_le(b, ch.pressure_Pa);
        append_i32_le(b, ch.silt_turbidity_q16);
        append_i32_le(b, ch.scent_intensity_q16);
        append_i64_le(b, ch.scent_source_chunk.x);
        append_i64_le(b, ch.scent_source_chunk.y);
        append_i64_le(b, ch.scent_source_chunk.z);
        b.push_back(static_cast<std::uint8_t>((ch.sealed ? 1u : 0u) | (ch.vented ? 2u : 0u) |
                                              (ch.exposes_sulfide ? 4u : 0u) | (ch.exposes_coal ? 8u : 0u)));
        for (std::size_t z = 0; z < 3u; ++z)
            for (std::size_t s = 0; s < 8u; ++s)
                append_i64_le(b, ch.gas_umol[z][s]);
    }
    append_u64_le(b, w.Hcal.conduits.size());
    for (const auto& cd : w.Hcal.conduits) {
        append_u32_le(b, cd.node_a);
        append_u32_le(b, cd.node_b);
        b.push_back(static_cast<std::uint8_t>(cd.model));
        append_i64_le(b, cd.crest_y_mm);
        append_i64_le(b, cd.conductance);
        append_u16_le(b, cd.aperture_u16);
        append_i64_le(b, cd.air_conductance);
        append_i64_le(b, cd.last_water_flux_mL);
        append_i64_le(b, cd.last_air_flux_mL);
    }
    append_u64_le(b, w.Hcal.surge_grids.size());
    for (const auto& [cc, sg] : w.Hcal.surge_grids) {
        append_i64_le(b, cc.x);
        append_i64_le(b, cc.y);
        append_i64_le(b, cc.z);
        append_u32_le(b, sg.target_sump_node);
        b.push_back(sg.active ? 1u : 0u);
        for (std::size_t i = 0; i < sg.floor_mm.size(); ++i) {
            append_i32_le(b, sg.floor_mm[i]);
            append_i64_le(b, sg.water_mL[i]);
            append_i32_le(b, sg.flux_n_mL[i]);
            append_i32_le(b, sg.flux_s_mL[i]);
            append_i32_le(b, sg.flux_e_mL[i]);
            append_i32_le(b, sg.flux_w_mL[i]);
        }
    }
    append_u64_le(b, w.Hcal.gas_grids.size());
    for (const auto& [cc, gg] : w.Hcal.gas_grids) {
        append_i64_le(b, cc.x);
        append_i64_le(b, cc.y);
        append_i64_le(b, cc.z);
        append_u32_le(b, gg.parent_chamber_idx);
        append_i32_le(b, gg.draft_vx_mm_s);
        append_i32_le(b, gg.draft_vz_mm_s);
        b.push_back(gg.active ? 1u : 0u);
        for (const auto& cell : gg.gas_umol)
            for (std::int64_t m : cell)
                append_i64_le(b, m);
    }
    append_i64_le(b, w.Hcal.barometric_phase_ticks);
    append_i64_le(b, w.Hcal.conserved_vapor_sink_mL);
    append_i64_le(b, w.Hcal.conserved_co2_sink_g);

    // Dcal
    append_u64_le(b, w.Dcal.sdf_edits.size());
    for (const auto& [cc, edits] : w.Dcal.sdf_edits) {
        append_i64_le(b, cc.x);
        append_i64_le(b, cc.y);
        append_i64_le(b, cc.z);
        append_u64_le(b, edits.size());
        for (const auto& e : edits) {
            b.push_back(static_cast<std::uint8_t>(e.kind));
            append_i64_le(b, e.local_center_mm.x);
            append_i64_le(b, e.local_center_mm.y);
            append_i64_le(b, e.local_center_mm.z);
            append_i64_le(b, e.half_extents_mm.x);
            append_i64_le(b, e.half_extents_mm.y);
            append_i64_le(b, e.half_extents_mm.z);
            append_i32_le(b, e.radius_mm);
            append_u16_le(b, e.mat_id);
            append_u32_le(b, e.flags);
            append_i64_le(b, e.tick);
        }
    }
    append_u64_le(b, w.Dcal.sluice_apertures.size());
    for (const auto& [sid, ap] : w.Dcal.sluice_apertures) {
        append_stable_id_le(b, sid);
        append_u16_le(b, ap);
    }
    append_u64_le(b, w.Dcal.door_states.size());
    for (const auto& [sid, open] : w.Dcal.door_states) {
        append_stable_id_le(b, sid);
        b.push_back(open ? 1u : 0u);
    }
    append_u64_le(b, w.Dcal.chalk_blazes.size());
    for (const auto& cb : w.Dcal.chalk_blazes) {
        append_stable_id_le(b, cb.id);
        append_i64_le(b, cb.chunk.x);
        append_i64_le(b, cb.chunk.y);
        append_i64_le(b, cb.chunk.z);
        append_i64_le(b, cb.local_mm.x);
        append_i64_le(b, cb.local_mm.y);
        append_i64_le(b, cb.local_mm.z);
        append_str_le(b, cb.symbol);
        append_i64_le(b, cb.tick);
    }
    append_u64_le(b, w.Dcal.guidelines.size());
    for (const auto& gl : w.Dcal.guidelines) {
        append_stable_id_le(b, gl.id);
        append_i64_le(b, gl.start_mm.x);
        append_i64_le(b, gl.start_mm.y);
        append_i64_le(b, gl.start_mm.z);
        append_i64_le(b, gl.end_mm.x);
        append_i64_le(b, gl.end_mm.y);
        append_i64_le(b, gl.end_mm.z);
        append_i32_le(b, gl.length_mm);
    }
    append_u64_le(b, w.Dcal.stelae.size());
    for (const auto& st : w.Dcal.stelae) {
        append_stable_id_le(b, st.id);
        append_i64_le(b, st.chunk.x);
        append_i64_le(b, st.chunk.y);
        append_i64_le(b, st.chunk.z);
        append_i64_le(b, st.local_mm.x);
        append_i64_le(b, st.local_mm.y);
        append_i64_le(b, st.local_mm.z);
        append_u64_le(b, st.event_seq);
        append_str_le(b, st.inscription);
    }
    append_u64_le(b, w.Dcal.shoring_posts.size());
    for (const auto& sp : w.Dcal.shoring_posts) {
        append_stable_id_le(b, sp.id);
        append_i64_le(b, sp.chunk.x);
        append_i64_le(b, sp.chunk.y);
        append_i64_le(b, sp.chunk.z);
        append_i64_le(b, sp.base_mm.x);
        append_i64_le(b, sp.base_mm.y);
        append_i64_le(b, sp.base_mm.z);
        append_i64_le(b, sp.ceil_y_mm);
    }

    // A (Anchors)
    append_u64_le(b, w.A.anchors.size());
    for (const auto& a : w.A.anchors) {
        append_stable_id_le(b, a.id);
        append_str_le(b, a.kind);
        append_i64_le(b, a.bounds.min.x);
        append_i64_le(b, a.bounds.min.y);
        append_i64_le(b, a.bounds.min.z);
        append_i64_le(b, a.bounds.max.x);
        append_i64_le(b, a.bounds.max.y);
        append_i64_le(b, a.bounds.max.z);
        append_u32_le(b, a.priority);
    }

    // E (Entities — complete fields including velocity, orientation, lamp, inventory)
    append_u64_le(b, w.E.entities.size());
    for (const auto& e : w.E.entities) {
        append_stable_id_le(b, e.id);
        b.push_back(static_cast<std::uint8_t>(e.kind));
        append_str_le(b, e.tag);
        append_i64_le(b, e.pos.x_mm);
        append_i64_le(b, e.pos.y_mm);
        append_i64_le(b, e.pos.z_mm);
        append_i64_le(b, e.vel_mm_s.x);
        append_i64_le(b, e.vel_mm_s.y);
        append_i64_le(b, e.vel_mm_s.z);
        append_i32_le(b, e.yaw_mdeg);
        append_i32_le(b, e.pitch_mdeg);
        b.push_back(e.posture);
        append_i32_le(b, e.health_hp);
        append_i32_le(b, e.stamina_ticks);
        append_i32_le(b, e.pulmonary_o2_ticks);
        b.push_back(static_cast<std::uint8_t>((e.lantern_lit ? 1u : 0u) | (e.safety_lamp_intact ? 2u : 0u)));
        append_stable_id_le(b, e.faction_id);
        for (std::int64_t u : e.inventory_units)
            append_i64_le(b, u);
        append_i64_le(b, e.credits);
    }

    // Theta (History + Artifacts including event_chain)
    append_u64_le(b, w.Theta.next_seq);
    append_u64_le(b, w.Theta.events.size());
    for (const auto& ev : w.Theta.events) {
        append_u64_le(b, ev.sequence);
        append_i64_le(b, ev.timestamp.ticks);
        b.push_back(static_cast<std::uint8_t>(ev.type));
        append_stable_id_le(b, ev.actor_id);
        append_stable_id_le(b, ev.target_id);
        append_i64_le(b, ev.location_chunk.x);
        append_i64_le(b, ev.location_chunk.y);
        append_i64_le(b, ev.location_chunk.z);
        append_i64_le(b, ev.location_mm.x);
        append_i64_le(b, ev.location_mm.y);
        append_i64_le(b, ev.location_mm.z);
        append_str_le(b, ev.summary);
    }
    append_u64_le(b, w.Theta.artifacts.size());
    for (const auto& art : w.Theta.artifacts) {
        append_stable_id_le(b, art.artifact_id);
        append_str_le(b, art.name);
        append_i64_le(b, art.forged_at.ticks);
        append_stable_id_le(b, art.current_custodian);
        append_i64_le(b, art.current_chunk.x);
        append_i64_le(b, art.current_chunk.y);
        append_i64_le(b, art.current_chunk.z);
        append_i64_le(b, art.current_pos_mm.x);
        append_i64_le(b, art.current_pos_mm.y);
        append_i64_le(b, art.current_pos_mm.z);
        append_u64_le(b, art.event_chain.size());
        for (std::uint64_t seq : art.event_chain)
            append_u64_le(b, seq);
    }
    append_u64_le(b, w.Theta.event_stubs.size());
    for (const auto& stub : w.Theta.event_stubs) {
        const auto wire = world::serialize_event_stub(stub);
        append_u32_le(b, static_cast<std::uint32_t>(wire.size()));
        b.insert(b.end(), wire.begin(), wire.end());
    }
    append_u64_le(b, w.Theta.frontier_contracts.size());
    for (const auto& fc : w.Theta.frontier_contracts) {
        append_stable_id_le(b, fc.contract_id);
        append_i64_le(b, fc.source_region.x);
        append_i64_le(b, fc.source_region.y);
        append_i64_le(b, fc.source_region.z);
        append_i64_le(b, fc.target_region.x);
        append_i64_le(b, fc.target_region.y);
        append_i64_le(b, fc.target_region.z);
        append_i64_le(b, fc.committed_at.ticks);
        append_u16_le(b, static_cast<std::uint16_t>(fc.kind));
        append_stable_id_le(b, fc.subject_id);
        b.insert(b.end(), fc.constraint_hash.begin(), fc.constraint_hash.end());
        b.push_back(fc.fulfilled ? 1u : 0u);
    }

    // Kappa (beliefs, complete parchment maps, visited_chunks, in_flight_rumors)
    append_u64_le(b, w.Kappa.agent_knowledge.size());
    for (const auto& [aid, ak] : w.Kappa.agent_knowledge) {
        append_stable_id_le(b, aid);
        append_u64_le(b, ak.beliefs.size());
        for (const auto& bl : ak.beliefs) {
            append_stable_id_le(b, bl.subject_id);
            append_i64_le(b, bl.believed_chunk.x);
            append_i64_le(b, bl.believed_chunk.y);
            append_i64_le(b, bl.believed_chunk.z);
            append_str_le(b, bl.claim);
            append_i32_le(b, bl.confidence_q16);
            append_i64_le(b, bl.last_updated.ticks);
            b.push_back(bl.stale_or_distorted ? 1u : 0u);
        }
        append_u64_le(b, ak.maps.size());
        for (const auto& mp : ak.maps) {
            append_stable_id_le(b, mp.map_id);
            append_stable_id_le(b, mp.author_id);
            append_i64_le(b, mp.authored_at.ticks);
            append_u64_le(b, mp.known_chunks.size());
            for (const auto& kc : mp.known_chunks) {
                append_i64_le(b, kc.x);
                append_i64_le(b, kc.y);
                append_i64_le(b, kc.z);
            }
            append_u64_le(b, mp.annotations.size());
            for (const auto& ann : mp.annotations)
                append_str_le(b, ann);
            b.push_back(mp.contains_outdated_drift ? 1u : 0u);
        }
        append_u64_le(b, ak.visited_chunks.size());
        for (const auto& vc : ak.visited_chunks) {
            append_i64_le(b, vc.x);
            append_i64_le(b, vc.y);
            append_i64_le(b, vc.z);
        }
    }
    append_u64_le(b, w.Kappa.faction_knowledge.size());
    for (const auto& [fid, fk] : w.Kappa.faction_knowledge) {
        append_stable_id_le(b, fid);
        append_u64_le(b, fk.beliefs.size());
        for (const auto& bl : fk.beliefs) {
            append_stable_id_le(b, bl.subject_id);
            append_i64_le(b, bl.believed_chunk.x);
            append_i64_le(b, bl.believed_chunk.y);
            append_i64_le(b, bl.believed_chunk.z);
            append_str_le(b, bl.claim);
            append_i32_le(b, bl.confidence_q16);
            append_i64_le(b, bl.last_updated.ticks);
            b.push_back(bl.stale_or_distorted ? 1u : 0u);
        }
        append_u64_le(b, fk.visited_chunks.size());
        for (const auto& vc : fk.visited_chunks) {
            append_i64_le(b, vc.x);
            append_i64_le(b, vc.y);
            append_i64_le(b, vc.z);
        }
    }
    append_u64_le(b, w.Kappa.in_flight_rumors.size());
    for (const auto& rm : w.Kappa.in_flight_rumors) {
        append_stable_id_le(b, rm.origin_agent);
        append_stable_id_le(b, rm.origin_faction);
        append_stable_id_le(b, rm.target_faction);
        append_str_le(b, rm.claim);
        append_i64_le(b, rm.chunk.x);
        append_i64_le(b, rm.chunk.y);
        append_i64_le(b, rm.chunk.z);
        append_i64_le(b, rm.target_chunk.x);
        append_i64_le(b, rm.target_chunk.y);
        append_i64_le(b, rm.target_chunk.z);
        append_i32_le(b, rm.hops);
        append_i64_le(b, rm.transit_ticks_remaining);
        append_i32_le(b, rm.confidence_q16);
        append_i64_le(b, rm.emitted_at.ticks);
    }

    // Lambda
    append_u64_le(b, w.Lambda.regions.size());
    for (const auto& [cc, reg] : w.Lambda.regions) {
        append_i64_le(b, cc.x);
        append_i64_le(b, cc.y);
        append_i64_le(b, cc.z);
        append_i64_le(b, reg.e_sulfide_iron);
        append_i64_le(b, reg.e_serpentinization_h2);
        append_i64_le(b, reg.e_radiolysis);
        append_i64_le(b, reg.e_detritus);
        for (std::int64_t bm : reg.biomass_mg)
            append_i64_le(b, bm);
        append_i64_le(b, reg.cumulative_geochem_input_mg);
        append_i64_le(b, reg.detritus_respiration_sink_mg);
        append_i64_le(b, reg.mycelial_vibration_tick);
        append_i64_le(b, reg.mycelial_vibration_src.x);
        append_i64_le(b, reg.mycelial_vibration_src.y);
        append_i64_le(b, reg.mycelial_vibration_src.z);
    }

    // Xi
    append_u64_le(b, w.Xi.holds.size());
    for (const auto& h : w.Xi.holds) {
        append_stable_id_le(b, h.hold_id);
        append_i64_le(b, h.chunk.x);
        append_i64_le(b, h.chunk.y);
        append_i64_le(b, h.chunk.z);
        append_str_le(b, h.name);
        append_i64_le(b, h.credits);
        for (std::int64_t u : h.goods_units)
            append_i64_le(b, u);
    }
    append_u64_le(b, w.Xi.caravans.size());
    for (const auto& cv : w.Xi.caravans) {
        append_stable_id_le(b, cv.caravan_id);
        append_stable_id_le(b, cv.from_hold);
        append_stable_id_le(b, cv.to_hold);
        b.push_back(cv.good_id);
        append_i64_le(b, cv.units);
        append_i64_le(b, cv.remaining_ticks);
        append_i64_le(b, cv.current_chunk.x);
        append_i64_le(b, cv.current_chunk.y);
        append_i64_le(b, cv.current_chunk.z);
        append_u64_le(b, cv.route.size());
        for (const auto& rc : cv.route) {
            append_i64_le(b, rc.x);
            append_i64_le(b, rc.y);
            append_i64_le(b, rc.z);
        }
        append_u64_le(b, cv.route_index);
        b.push_back(cv.returning ? 1u : 0u);
    }
    append_u64_le(b, w.Xi.active_jobs.size());
    for (const auto& jb : w.Xi.active_jobs) {
        append_stable_id_le(b, jb.job_id);
        append_u64_le(b, jb.hold_index);
        b.push_back(jb.recipe_id);
        append_i64_le(b, jb.remaining_ticks);
        append_i64_le(b, jb.committed_input_mass_g);
    }
    append_i64_le(b, w.Xi.total_crafted_recipes);

    // Sigma (factions + complete expeditions with members & filed_route)
    append_u64_le(b, w.Sigma.factions.size());
    for (const auto& f : w.Sigma.factions) {
        append_stable_id_le(b, f.id);
        append_str_le(b, f.name);
        b.push_back(static_cast<std::uint8_t>(f.culture));
        append_stable_id_le(b, f.home_hold);
        append_i32_le(b, f.relation_to_player);
    }
    append_u64_le(b, w.Sigma.expeditions.size());
    for (const auto& ex : w.Sigma.expeditions) {
        append_stable_id_le(b, ex.charter_id);
        append_stable_id_le(b, ex.hold_id);
        append_u64_le(b, ex.members.size());
        for (const auto& mem : ex.members)
            append_stable_id_le(b, mem);
        append_u64_le(b, ex.filed_route.size());
        for (const auto& rc : ex.filed_route) {
            append_i64_le(b, rc.x);
            append_i64_le(b, rc.y);
            append_i64_le(b, rc.z);
        }
        append_i64_le(b, ex.departed_at.ticks);
        append_i64_le(b, ex.expected_return.ticks);
        append_i64_le(b, ex.grace_ticks);
        b.push_back(static_cast<std::uint8_t>((ex.trapped ? 1u : 0u) | (ex.returned ? 2u : 0u) |
                                              (ex.rescue_dispatched ? 4u : 0u)));
        append_stable_id_le(b, ex.rescue_charter_id);
    }

    // Rho (all StructuralSpan rock-mechanics inputs + all ActiveFires)
    append_u64_le(b, w.Rho.spans.size());
    for (const auto& sp : w.Rho.spans) {
        append_stable_id_le(b, sp.id);
        append_i64_le(b, sp.chunk.x);
        append_i64_le(b, sp.chunk.y);
        append_i64_le(b, sp.chunk.z);
        append_i64_le(b, sp.center_mm.x);
        append_i64_le(b, sp.center_mm.y);
        append_i64_le(b, sp.center_mm.z);
        b.push_back(sp.rock_unit_id);
        append_i32_le(b, sp.gsi);
        append_i32_le(b, sp.sigma_ci_mpa);
        append_i32_le(b, sp.density_kg_m3);
        append_i32_le(b, sp.span_mm);
        append_i32_le(b, sp.arch_thickness_mm);
        append_i32_le(b, sp.shoring_support_mm);
        append_i32_le(b, sp.depth_m);
        append_i64_le(b, sp.safety_factor_q16);
        b.push_back(static_cast<std::uint8_t>((sp.collapsed ? 1u : 0u) | (sp.precursor_pop_emitted ? 2u : 0u) |
                                              (sp.rockburst_triggered ? 4u : 0u) |
                                              (sp.pore_water_saturated ? 8u : 0u)));
        append_i32_le(b, sp.iron_corrosion_u16);
        append_i32_le(b, sp.principal_stress_s1_q16);
        append_i32_le(b, sp.principal_stress_s2_q16);
        append_i32_le(b, sp.principal_stress_s3_q16);
        append_i32_le(b, sp.principal_stress_azimuth_q16);
        append_i32_le(b, sp.span_azimuth_q16);
        append_i32_le(b, sp.column_support_mm);
    }
    append_u64_le(b, w.Rho.fires.size());
    for (const auto& fi : w.Rho.fires) {
        append_stable_id_le(b, fi.id);
        append_u32_le(b, fi.chamber_index);
        b.push_back(fi.gas_zone);
        append_i64_le(b, fi.fuel_g);
        append_i32_le(b, fi.temperature_mK);
        b.push_back(static_cast<std::uint8_t>((fi.shielded_safety_lamp ? 1u : 0u) | (fi.active ? 2u : 0u)));
    }
    append_u64_le(b, w.Rho.fault_strains.size());
    for (const auto& fs : w.Rho.fault_strains) {
        append_stable_id_le(b, fs.fault_id);
        append_i64_le(b, fs.chunk.x);
        append_i64_le(b, fs.chunk.y);
        append_i64_le(b, fs.chunk.z);
        append_i64_le(b, fs.accumulated_strain_q16);
        append_i64_le(b, fs.threshold_q16);
        append_i64_le(b, fs.last_tremor_tick);
    }
    append_u64_le(b, w.Rho.last_tick_accepted_proposals);
    append_u64_le(b, w.Rho.last_tick_rejected_proposals);

    // Rcal
    append_u64_le(b, w.Rcal.regions.size());
    for (const auto& [cc, rr] : w.Rcal.regions) {
        append_i64_le(b, cc.x);
        append_i64_le(b, cc.y);
        append_i64_le(b, cc.z);
        b.push_back(static_cast<std::uint8_t>(rr.tier));
        append_i64_le(b, rr.stock_water_mL);
        append_i64_le(b, rr.stock_biomass_mg);
        append_i64_le(b, rr.stock_goods_g);
        append_i64_le(b, rr.stock_credits);
        append_u32_le(b, rr.artifact_count);
    }

    // H (Authoritative Locks)
    append_u64_le(b, w.H.locks.size());
    for (const auto& lk : w.H.locks) {
        append_stable_id_le(b, lk.lock_id);
        append_stable_id_le(b, lk.scope_id);
        b.push_back(static_cast<std::uint8_t>(lk.strength));
        append_str_le(b, lk.fact_key);
        append_str_le(b, lk.canonical_value_json);
        append_i64_le(b, lk.created_at.ticks);
    }

    // T (Authoritative Scheduled Event Queue)
    append_u64_le(b, w.T.next_seq);
    append_u64_le(b, w.T.queue.size());
    for (const auto& ev : w.T.queue) {
        append_i64_le(b, ev.due_tick.ticks);
        append_u16_le(b, ev.phase);
        append_u16_le(b, ev.priority);
        append_stable_id_le(b, ev.owner_id);
        append_u32_le(b, ev.action_id);
        append_u64_le(b, ev.ordinal);
        append_u64_le(b, ev.seq);
        append_u32_le(b, static_cast<std::uint32_t>(ev.payload.size()));
        b.insert(b.end(), ev.payload.begin(), ev.payload.end());
    }

    // V3 Snapshot Epochs & Flux Ordinal (§4.2)
    append_u64_le(b, w.Omega.snapshot.world_rev);
    append_u64_le(b, w.Omega.snapshot.geom_rev);
    append_u64_le(b, w.Omega.snapshot.phys_epoch);
    append_u64_le(b, w.Omega.snapshot.env_epoch);
    append_u64_le(b, w.next_flux_tx_ordinal);

    // Optional tagged WLD5 extension block ("W5EX"): backward-compatible with pre-5B/5C WLD5 saves
    const bool has_surge_ext = !w.Hcal.surge_grids.empty();
    bool has_chem_ice_ext = false;
    for (const auto& ch : w.Hcal.chambers) {
        if (ch.dissolved_mass_mg != 0LL || ch.ice_mass_mg != 0LL || ch.freeze_thaw_cycles != 0 ||
            ch.freeze_thaw_was_frozen) {
            has_chem_ice_ext = true;
            break;
        }
    }
    bool has_thermal_ext = false;
    for (const auto& ch : w.Hcal.chambers) {
        if (ch.wall_temperature_mK != ch.temperature_mK || ch.gas_heat_rem_mJ != 0LL || ch.wall_heat_rem_mJ != 0LL) {
            has_thermal_ext = true;
            break;
        }
    }
    std::vector<ChunkCoord3D> thermal_grid_keys;
    for (const auto& [cc, gg] : w.Hcal.gas_grids) {
        bool any_q = false;
        for (std::int64_t q : gg.thermal_mJ) {
            if (q != 0LL) {
                any_q = true;
                break;
            }
        }
        if (any_q) {
            has_thermal_ext = true;
            thermal_grid_keys.push_back(cc);
        }
    }
    const bool has_pending_collapses_ext = !w.Rho.pending_collapses.empty();
    const std::uint32_t ext_count = (has_surge_ext ? 1u : 0u) + (has_chem_ice_ext ? 1u : 0u) +
                                    (has_thermal_ext ? 1u : 0u) + (has_pending_collapses_ext ? 1u : 0u);
    if (ext_count > 0u) {
        append_u32_le(b, kWld5ExtMagic);
        append_u32_le(b, ext_count); // section_count
        if (has_surge_ext) {
            const std::uint32_t sec_bytes =
                static_cast<std::uint32_t>(8u + w.Hcal.surge_grids.size() * (24u + 1024u * 16u));
            append_u16_le(b, kW5ExtSurgeMomentum);
            append_u32_le(b, sec_bytes);
            append_u64_le(b, w.Hcal.surge_grids.size());
            for (const auto& [cc, sg] : w.Hcal.surge_grids) {
                append_i64_le(b, cc.x);
                append_i64_le(b, cc.y);
                append_i64_le(b, cc.z);
                for (std::size_t i = 0u; i < 32u * 32u; ++i) {
                    append_i64_le(b, sg.hu_mm2_s[i]);
                    append_i64_le(b, sg.hv_mm2_s[i]);
                }
            }
        }
        if (has_chem_ice_ext) {
            const std::uint32_t sec_bytes = static_cast<std::uint32_t>(8u + w.Hcal.chambers.size() * 21u);
            append_u16_le(b, kW5ExtChamberChemIce);
            append_u32_le(b, sec_bytes);
            append_u64_le(b, w.Hcal.chambers.size());
            for (const auto& ch : w.Hcal.chambers) {
                append_i64_le(b, ch.dissolved_mass_mg);
                append_i64_le(b, ch.ice_mass_mg);
                append_i32_le(b, ch.freeze_thaw_cycles);
                b.push_back(ch.freeze_thaw_was_frozen ? 1u : 0u);
            }
        }
        if (has_thermal_ext) {
            const std::uint32_t sec_bytes =
                static_cast<std::uint32_t>(8u + w.Hcal.chambers.size() * 20u + 8u +
                                           thermal_grid_keys.size() * (24u + world::SpatialGasGrid::kCellCount * 8u));
            append_u16_le(b, kW5ExtThermalState);
            append_u32_le(b, sec_bytes);
            append_u64_le(b, w.Hcal.chambers.size());
            for (const auto& ch : w.Hcal.chambers) {
                append_i32_le(b, ch.wall_temperature_mK);
                append_i64_le(b, ch.gas_heat_rem_mJ);
                append_i64_le(b, ch.wall_heat_rem_mJ);
            }
            append_u64_le(b, thermal_grid_keys.size());
            for (const auto& cc : thermal_grid_keys) {
                append_i64_le(b, cc.x);
                append_i64_le(b, cc.y);
                append_i64_le(b, cc.z);
                const auto& gg = w.Hcal.gas_grids.at(cc);
                for (std::int64_t q : gg.thermal_mJ) {
                    append_i64_le(b, q);
                }
            }
        }
        if (has_pending_collapses_ext) {
            const std::uint32_t sec_bytes = static_cast<std::uint32_t>(8u + w.Rho.pending_collapses.size() * 157u);
            append_u16_le(b, kW5ExtPendingCollapses);
            append_u32_le(b, sec_bytes);
            append_u64_le(b, w.Rho.pending_collapses.size());
            for (const auto& pc : w.Rho.pending_collapses) {
                append_stable_id_le(b, pc.collapse_id);
                append_i64_le(b, pc.chunk.x);
                append_i64_le(b, pc.chunk.y);
                append_i64_le(b, pc.chunk.z);
                append_i64_le(b, pc.detached_slab_mm.min.x);
                append_i64_le(b, pc.detached_slab_mm.min.y);
                append_i64_le(b, pc.detached_slab_mm.min.z);
                append_i64_le(b, pc.detached_slab_mm.max.x);
                append_i64_le(b, pc.detached_slab_mm.max.y);
                append_i64_le(b, pc.detached_slab_mm.max.z);
                append_i64_le(b, pc.floor_target_mm.x);
                append_i64_le(b, pc.floor_target_mm.y);
                append_i64_le(b, pc.floor_target_mm.z);
                append_i64_le(b, pc.breakout_local_mm.x);
                append_i64_le(b, pc.breakout_local_mm.y);
                append_i64_le(b, pc.breakout_local_mm.z);
                append_i32_le(b, pc.breakout_radius_mm);
                append_i32_le(b, pc.density_kg_m3);
                append_u32_le(b, pc.requested_shards);
                append_i64_le(b, pc.spawn_tick);
                b.push_back(pc.is_rockburst ? 1u : 0u);
            }
        }
    }

    return b;
}

// How WLD5 writes a structural span: 3.0.0 to 3.2.0 without its stress and without its natural pillars, and nothing
// after the event queue; 3.2.1 and later with them and with the snapshot header at the end. The magic is the same.
enum class Wld5Spans : std::uint8_t { WithStress, Of320 };

Result<world::World> read_authoritative_channels(const Seed128& seed, WorldId expected_wid, const FileHeaderV2& hdr,
                                                 std::span<const std::uint8_t> raw, bool allow_incompatible_generator,
                                                 Wld5Spans wld5_spans) {
    BinReader rd{raw, 0};
    std::uint32_t magic = 0;
    if (!rd.read_u32(magic) ||
        (magic != kWld2Magic && magic != kWld3Magic && magic != kWld4Magic && magic != kWld5Magic)) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "container_v2", "invalid WLD2/WLD3/WLD4/WLD5 checkpoint magic"});
    }
    if (magic == kWld2Magic && !allow_incompatible_generator) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2",
                                     "incompatible legacy v2.2.0 WLD2 save checkpoint (terrain/simulation generator "
                                     "changed since v2.2.0); start a new world or inspect with islwe_worldtool"});
    }
    const bool is_wld3 = (magic == kWld3Magic || magic == kWld4Magic || magic == kWld5Magic);
    const bool is_wld4 = (magic == kWld4Magic || magic == kWld5Magic);
    const bool is_wld5 = (magic == kWld5Magic);
    const bool spans_with_stress = is_wld5 && wld5_spans == Wld5Spans::WithStress;

    auto fail = [](const char* msg = "invalid or truncated checkpoint payload") {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", msg});
    };

    if (is_wld3) {
        std::uint8_t emb_wid[16]{};
        std::uint8_t emb_seed[16]{};
        std::uint8_t emb_cmh[32]{};
        std::uint8_t emb_gbh[32]{};
        if (!rd.read_bytes(emb_wid, 16u) || !rd.read_bytes(emb_seed, 16u) || !rd.read_bytes(emb_cmh, 32u) ||
            !rd.read_bytes(emb_gbh, 32u)) {
            return fail("truncated WLD3/WLD4/WLD5 identity header");
        }
        if (decode_stable_id_le(emb_wid) != expected_wid || std::memcmp(emb_seed, seed.data(), 16u) != 0 ||
            std::memcmp(emb_gbh, hdr.generator_bundle_hash, 32u) != 0) {
            return std::unexpected(
                Error{FailureKind::ChecksumMismatch, "container_v2",
                      "WLD3/WLD4/WLD5 embedded identity or generator_bundle_hash mismatches header"});
        }
    }

    BranchId wld5_branch_id{};
    if (is_wld5 && !rd.read_id(wld5_branch_id)) {
        return fail("truncated WLD5 branch_id");
    }

    std::string preset;
    if (!rd.read_str(preset, 128u)) return fail("corrupt preset_id");
    // 2.24: Never silently fall back to "default" on invalid preset_id!
    if (!config::is_valid_rule_preset(preset)) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2",
                                     "invalid rule preset_id in checkpoint: '" + preset + "'"});
    }
    auto rules = config::resolve_rule_stack(preset, seed);
    if (!rules) return std::unexpected(rules.error());

    std::uint32_t step_val = 0;
    std::uint8_t b0 = 0, b1 = 0, b2 = 0;
    if (!rd.read_u32(rules->identity.generator_epoch) || !rd.read_u32(rules->identity.history_years) ||
        !rd.read_i32(rules->identity.geothermal_bias_mK_per_m) ||
        !rd.read_u16(rules->identity.karst_solubility_scale_u16) || !rd.read_u16(rules->identity.ore_richness_u16) ||
        !rd.read_u32(step_val) || !rd.read_u16(rules->gameplay.hazard_lethality_u16) ||
        !rd.read_u16(rules->gameplay.gas_emission_scale_u16) || !rd.read_u16(rules->gameplay.seismic_rate_u16) ||
        !rd.read_u8(b0) || !rd.read_u8(b1) || !rd.read_u8(b2)) {
        return fail("truncated rules");
    }
    if (const auto named = generator_named_by(hdr);
        named && (*named != config::generator_of(rules->identity) ||
                  rules->identity.generator_epoch > static_cast<std::uint32_t>(config::kNewestGenerator))) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2",
                                     "generator_epoch of the checkpoint mismatches generator_bundle_hash"});
    }
    if (wld5_spans == Wld5Spans::Of320 && rules->identity.generator_epoch != 2u) {
        return fail("only 3.0.0 to 3.2.0 wrote spans without their stress");
    }
    if (is_wld5) {
        if (step_val < 120u || step_val > 1'200'000u) {
            return fail("invalid fixed_step_ticks");
        }
        rules->gameplay.fixed_step_ticks = step_val;
    } else {
        if (step_val < 1u || step_val > 10'000u) {
            return fail("invalid fixed_step_ms");
        }
        std::int64_t step_ticks = 0LL;
        if (!v2_ms_to_v3_ticks(static_cast<std::int64_t>(step_val), step_ticks) || step_ticks < 120LL ||
            step_ticks > 1'200'000LL) {
            return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 fixed_step_ms overflow"});
        }
        rules->gameplay.fixed_step_ticks = static_cast<std::uint32_t>(step_ticks);
    }
    rules->gameplay.enable_firedamp_deflagration = (b0 != 0);
    rules->gameplay.enable_silt_out = (b1 != 0);
    rules->gameplay.enable_rescue_expeditions = (b2 != 0);
    config::recompute_hashes(*rules);

    world::World w = world::World::create(seed, *rules);
    w.Omega.world_id = expected_wid;
    if (is_wld5) {
        w.Omega.branch_id = wld5_branch_id;
    }
    if (!rd.read_i64(w.Omega.now.ticks)) return fail("truncated ticks");
    if (!is_wld5 && !v2_ms_to_v3_ticks(w.Omega.now.ticks, w.Omega.now.ticks)) {
        return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 Omega.now overflow"});
    }

    // Hcal
    std::uint64_t n = 0;
    if (!rd.read_u64(n) || !rd.check_count(n, is_wld3 ? 309u : 281u)) return fail();
    w.Hcal.chambers.resize(static_cast<std::size_t>(n));
    for (auto& ch : w.Hcal.chambers) {
        std::uint8_t fl = 0;
        if (!rd.read_id(ch.id) || !rd.read_i64(ch.chunk.x) || !rd.read_i64(ch.chunk.y) || !rd.read_i64(ch.chunk.z) ||
            !rd.read_i64(ch.floor_y_mm) || !rd.read_i64(ch.ceil_y_mm) || !rd.read_i64(ch.capacity_mL) ||
            !rd.read_i64(ch.water_mL) || !rd.read_i32(ch.pH_q8) || !rd.read_i32(ch.temperature_mK) ||
            !rd.read_i32(ch.pressure_Pa) || !rd.read_i32(ch.silt_turbidity_q16))
            return fail();
        if (!is_wld5 && !v2_mC_to_v3_mK(ch.temperature_mK, ch.temperature_mK)) {
            return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 chamber temp overflow"});
        }
        ch.wall_temperature_mK = ch.temperature_mK;
        ch.gas_heat_rem_mJ = 0LL;
        ch.wall_heat_rem_mJ = 0LL;
        if (is_wld3) {
            if (!rd.read_i32(ch.scent_intensity_q16) || !rd.read_i64(ch.scent_source_chunk.x) ||
                !rd.read_i64(ch.scent_source_chunk.y) || !rd.read_i64(ch.scent_source_chunk.z))
                return fail();
        }
        if (!rd.read_u8(fl)) return fail();
        ch.sealed = (fl & 1u) != 0;
        ch.vented = (fl & 2u) != 0;
        ch.exposes_sulfide = (fl & 4u) != 0;
        ch.exposes_coal = (fl & 8u) != 0;
        for (std::size_t z = 0; z < 3u; ++z)
            for (std::size_t s = 0; s < 8u; ++s)
                if (!rd.read_i64(ch.gas_umol[z][s])) return fail();
    }
    if (is_wld3) {
        if (!rd.read_u64(n) || !rd.check_count(n, 51u)) return fail();
        w.Hcal.conduits.resize(static_cast<std::size_t>(n));
        const std::uint8_t max_mid = is_wld5 ? 4u : 3u;
        for (auto& cd : w.Hcal.conduits) {
            std::uint8_t mid = 0;
            if (!rd.read_u32(cd.node_a) || !rd.read_u32(cd.node_b) || !rd.read_u8(mid) || mid > max_mid ||
                !rd.read_i64(cd.crest_y_mm) || !rd.read_i64(cd.conductance) || !rd.read_u16(cd.aperture_u16) ||
                !rd.read_i64(cd.air_conductance) || !rd.read_i64(cd.last_water_flux_mL) ||
                !rd.read_i64(cd.last_air_flux_mL))
                return fail();
            cd.model = static_cast<world::HydraulicEdgeModelId>(mid);
        }
        if (!rd.read_u64(n) || !rd.check_count(n, 29u + 1024u * 28u, 4096ull)) return fail();
        for (std::uint64_t i = 0; i < n; ++i) {
            ChunkCoord3D cc{};
            std::uint32_t sump = 0;
            std::uint8_t act = 0;
            if (!rd.read_i64(cc.x) || !rd.read_i64(cc.y) || !rd.read_i64(cc.z) || !rd.read_u32(sump) ||
                !rd.read_u8(act))
                return fail();
            auto& sg = w.Hcal.surge_grids[cc];
            sg.chunk = cc;
            sg.target_sump_node = sump;
            sg.active = (act != 0u);
            for (std::size_t c = 0; c < sg.floor_mm.size(); ++c) {
                if (!rd.read_i32(sg.floor_mm[c]) || !rd.read_i64(sg.water_mL[c]) || !rd.read_i32(sg.flux_n_mL[c]) ||
                    !rd.read_i32(sg.flux_s_mL[c]) || !rd.read_i32(sg.flux_e_mL[c]) || !rd.read_i32(sg.flux_w_mL[c]))
                    return fail();
            }
        }
        if (!rd.read_u64(n) || !rd.check_count(n, 37u + world::SpatialGasGrid::kCellCount * 64u, 4096ull))
            return fail();
        for (std::uint64_t i = 0; i < n; ++i) {
            ChunkCoord3D cc{};
            std::uint32_t parent = 0;
            std::int32_t dvx = 0, dvz = 0;
            std::uint8_t act = 0;
            if (!rd.read_i64(cc.x) || !rd.read_i64(cc.y) || !rd.read_i64(cc.z) || !rd.read_u32(parent) ||
                !rd.read_i32(dvx) || !rd.read_i32(dvz) || !rd.read_u8(act))
                return fail();
            auto& gg = w.Hcal.gas_grids[cc];
            gg.chunk = cc;
            gg.parent_chamber_idx = parent;
            gg.draft_vx_mm_s = dvx;
            gg.draft_vz_mm_s = dvz;
            gg.active = (act != 0u);
            for (auto& cell : gg.gas_umol)
                for (auto& m : cell)
                    if (!rd.read_i64(m)) return fail();
        }
    }
    if (!rd.read_i64(w.Hcal.barometric_phase_ticks) || !rd.read_i64(w.Hcal.conserved_vapor_sink_mL) ||
        !rd.read_i64(w.Hcal.conserved_co2_sink_g))
        return fail();
    if (!is_wld5 && !v2_ms_to_v3_ticks(w.Hcal.barometric_phase_ticks, w.Hcal.barometric_phase_ticks)) {
        return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 barometric_phase overflow"});
    }

    // Dcal
    if (!rd.read_u64(n) || !rd.check_count(n, 32u)) return fail();
    for (std::uint64_t i = 0; i < n; ++i) {
        ChunkCoord3D cc{};
        std::uint64_t ne = 0;
        if (!rd.read_i64(cc.x) || !rd.read_i64(cc.y) || !rd.read_i64(cc.z) || !rd.read_u64(ne) ||
            !rd.check_count(ne, 67u))
            return fail();
        auto& vec = w.Dcal.sdf_edits[cc];
        vec.resize(static_cast<std::size_t>(ne));
        for (auto& e : vec) {
            std::uint8_t k = 0;
            if (!rd.read_u8(k) || k > static_cast<std::uint8_t>(geometry::SdfEditKind::ChalkBlaze) ||
                !rd.read_i64(e.local_center_mm.x) || !rd.read_i64(e.local_center_mm.y) ||
                !rd.read_i64(e.local_center_mm.z) || !rd.read_i64(e.half_extents_mm.x) ||
                !rd.read_i64(e.half_extents_mm.y) || !rd.read_i64(e.half_extents_mm.z) || !rd.read_i32(e.radius_mm) ||
                !rd.read_u16(e.mat_id) || !rd.read_u32(e.flags) || !rd.read_i64(e.tick))
                return fail();
            if (!is_wld5 && !v2_ms_to_v3_ticks(e.tick, e.tick)) {
                return std::unexpected(
                    Error{FailureKind::Overflow, "container_v2", "V2->V3 SdfEditDelta tick overflow"});
            }
            e.kind = static_cast<geometry::SdfEditKind>(k);
        }
    }
    if (is_wld3) {
        if (!rd.read_u64(n) || !rd.check_count(n, 18u)) return fail();
        for (std::uint64_t i = 0; i < n; ++i) {
            StableId sid{};
            std::uint16_t ap = 0;
            if (!rd.read_id(sid) || !rd.read_u16(ap)) return fail();
            w.Dcal.sluice_apertures[sid] = ap;
        }
        if (!rd.read_u64(n) || !rd.check_count(n, 17u)) return fail();
        for (std::uint64_t i = 0; i < n; ++i) {
            StableId sid{};
            std::uint8_t op = 0;
            if (!rd.read_id(sid) || !rd.read_u8(op)) return fail();
            w.Dcal.door_states[sid] = (op != 0u);
        }
    }
    if (!rd.read_u64(n) || !rd.check_count(n, 76u)) return fail();
    w.Dcal.chalk_blazes.resize(static_cast<std::size_t>(n));
    for (auto& cb : w.Dcal.chalk_blazes) {
        if (!rd.read_id(cb.id) || !rd.read_i64(cb.chunk.x) || !rd.read_i64(cb.chunk.y) || !rd.read_i64(cb.chunk.z) ||
            !rd.read_i64(cb.local_mm.x) || !rd.read_i64(cb.local_mm.y) || !rd.read_i64(cb.local_mm.z) ||
            !rd.read_str(cb.symbol) || !rd.read_i64(cb.tick))
            return fail();
        if (!is_wld5 && !v2_ms_to_v3_ticks(cb.tick, cb.tick)) {
            return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 ChalkBlaze tick overflow"});
        }
    }
    if (!rd.read_u64(n) || !rd.check_count(n, 68u)) return fail();
    w.Dcal.guidelines.resize(static_cast<std::size_t>(n));
    for (auto& gl : w.Dcal.guidelines) {
        if (!rd.read_id(gl.id) || !rd.read_i64(gl.start_mm.x) || !rd.read_i64(gl.start_mm.y) ||
            !rd.read_i64(gl.start_mm.z) || !rd.read_i64(gl.end_mm.x) || !rd.read_i64(gl.end_mm.y) ||
            !rd.read_i64(gl.end_mm.z) || !rd.read_i32(gl.length_mm))
            return fail();
    }
    if (is_wld3) {
        if (!rd.read_u64(n) || !rd.check_count(n, 76u)) return fail();
        w.Dcal.stelae.resize(static_cast<std::size_t>(n));
        for (auto& st : w.Dcal.stelae) {
            if (!rd.read_id(st.id) || !rd.read_i64(st.chunk.x) || !rd.read_i64(st.chunk.y) ||
                !rd.read_i64(st.chunk.z) || !rd.read_i64(st.local_mm.x) || !rd.read_i64(st.local_mm.y) ||
                !rd.read_i64(st.local_mm.z) || !rd.read_u64(st.event_seq) || !rd.read_str(st.inscription))
                return fail();
        }
    }
    if (is_wld4) {
        if (!rd.read_u64(n) || !rd.check_count(n, 72u)) return fail();
        w.Dcal.shoring_posts.resize(static_cast<std::size_t>(n));
        for (auto& sp : w.Dcal.shoring_posts) {
            if (!rd.read_id(sp.id) || !rd.read_i64(sp.chunk.x) || !rd.read_i64(sp.chunk.y) ||
                !rd.read_i64(sp.chunk.z) || !rd.read_i64(sp.base_mm.x) || !rd.read_i64(sp.base_mm.y) ||
                !rd.read_i64(sp.base_mm.z) || !rd.read_i64(sp.ceil_y_mm))
                return fail();
        }
    }

    // A
    if (!rd.read_u64(n) || !rd.check_count(n, 72u)) return fail();
    w.A.anchors.resize(static_cast<std::size_t>(n));
    for (auto& a : w.A.anchors) {
        if (!rd.read_id(a.id) || !rd.read_str(a.kind) || !rd.read_i64(a.bounds.min.x) || !rd.read_i64(a.bounds.min.y) ||
            !rd.read_i64(a.bounds.min.z) || !rd.read_i64(a.bounds.max.x) || !rd.read_i64(a.bounds.max.y) ||
            !rd.read_i64(a.bounds.max.z) || !rd.read_u32(a.priority))
            return fail();
    }

    // E
    const std::size_t min_entity_bytes = is_wld3 ? 259u : 62u;
    if (!rd.read_u64(n) || !rd.check_count(n, min_entity_bytes)) return fail();
    w.E.entities.resize(static_cast<std::size_t>(n));
    for (auto& e : w.E.entities) {
        std::uint8_t k = 0;
        if (!rd.read_id(e.id) || !rd.read_u8(k) || k > static_cast<std::uint8_t>(world::EntityKind::GuidelineReel) ||
            !rd.read_str(e.tag) || !rd.read_i64(e.pos.x_mm) || !rd.read_i64(e.pos.y_mm) || !rd.read_i64(e.pos.z_mm))
            return fail();
        if (is_wld3) {
            if (!rd.read_i64(e.vel_mm_s.x) || !rd.read_i64(e.vel_mm_s.y) || !rd.read_i64(e.vel_mm_s.z) ||
                !rd.read_i32(e.yaw_mdeg) || !rd.read_i32(e.pitch_mdeg))
                return fail();
        }
        if (!rd.read_u8(e.posture) || e.posture > 6u || !rd.read_i32(e.health_hp)) return fail();
        if (is_wld5) {
            if (!rd.read_i32(e.stamina_ticks) || !rd.read_i32(e.pulmonary_o2_ticks)) return fail();
        } else if (is_wld3) {
            std::int32_t est_ms = 0;
            std::int32_t eo2_ms = 0;
            if (!rd.read_i32(est_ms) || !rd.read_i32(eo2_ms)) return fail();
            std::int64_t est_v3 = 0, eo2_v3 = 0;
            if (!v2_ms_to_v3_ticks(est_ms, est_v3) || !v2_ms_to_v3_ticks(eo2_ms, eo2_v3) ||
                est_v3 > std::numeric_limits<std::int32_t>::max() ||
                eo2_v3 > std::numeric_limits<std::int32_t>::max()) {
                return std::unexpected(
                    Error{FailureKind::Overflow, "container_v2", "V2->V3 entity stamina/o2 overflow"});
            }
            e.stamina_ticks = static_cast<std::int32_t>(est_v3);
            e.pulmonary_o2_ticks = static_cast<std::int32_t>(eo2_v3);
        } else {
            std::int32_t eo2_ms = 0;
            if (!rd.read_i32(eo2_ms)) return fail();
            std::int64_t eo2_v3 = 0;
            if (!v2_ms_to_v3_ticks(eo2_ms, eo2_v3) || eo2_v3 > std::numeric_limits<std::int32_t>::max()) {
                return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 entity o2 overflow"});
            }
            e.pulmonary_o2_ticks = static_cast<std::int32_t>(eo2_v3);
        }
        if (is_wld3) {
            std::uint8_t lfl = 0;
            if (!rd.read_u8(lfl) || !rd.read_id(e.faction_id)) return fail();
            e.lantern_lit = (lfl & 1u) != 0u;
            e.safety_lamp_intact = (lfl & 2u) != 0u;
            for (auto& u : e.inventory_units)
                if (!rd.read_i64(u)) return fail();
        }
        if (!rd.read_i64(e.credits)) return fail();
        e.kind = static_cast<world::EntityKind>(k);
    }
    w.E.sync_from_entities();

    // Theta
    const std::uint8_t max_ev_type = is_wld5 ? static_cast<std::uint8_t>(world::WorldEventType::FiredampBlast)
                                             : static_cast<std::uint8_t>(world::WorldEventType::MicroTremor);
    if (!rd.read_u64(w.Theta.next_seq) || !rd.read_u64(n) || !rd.check_count(n, 101u)) return fail();
    w.Theta.events.resize(static_cast<std::size_t>(n));
    for (auto& ev : w.Theta.events) {
        std::uint8_t tp = 0;
        if (!rd.read_u64(ev.sequence) || !rd.read_i64(ev.timestamp.ticks) || !rd.read_u8(tp) || tp > max_ev_type ||
            !rd.read_id(ev.actor_id) || !rd.read_id(ev.target_id) || !rd.read_i64(ev.location_chunk.x) ||
            !rd.read_i64(ev.location_chunk.y) || !rd.read_i64(ev.location_chunk.z) || !rd.read_i64(ev.location_mm.x) ||
            !rd.read_i64(ev.location_mm.y) || !rd.read_i64(ev.location_mm.z) || !rd.read_str(ev.summary))
            return fail();
        if (!is_wld5 && !v2_ms_to_v3_ticks(ev.timestamp.ticks, ev.timestamp.ticks)) {
            return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 event timestamp overflow"});
        }
        ev.type = static_cast<world::WorldEventType>(tp);
    }
    if (!rd.read_u64(n) || !rd.check_count(n, is_wld3 ? 100u : 92u)) return fail();
    w.Theta.artifacts.resize(static_cast<std::size_t>(n));
    for (auto& art : w.Theta.artifacts) {
        if (!rd.read_id(art.artifact_id) || !rd.read_str(art.name) || !rd.read_i64(art.forged_at.ticks) ||
            !rd.read_id(art.current_custodian) || !rd.read_i64(art.current_chunk.x) ||
            !rd.read_i64(art.current_chunk.y) || !rd.read_i64(art.current_chunk.z) ||
            !rd.read_i64(art.current_pos_mm.x) || !rd.read_i64(art.current_pos_mm.y) ||
            !rd.read_i64(art.current_pos_mm.z))
            return fail();
        if (!is_wld5 && !v2_ms_to_v3_ticks(art.forged_at.ticks, art.forged_at.ticks)) {
            return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 artifact forged_at overflow"});
        }
        if (is_wld3) {
            std::uint64_t ec_n = 0;
            if (!rd.read_u64(ec_n) || !rd.check_count(ec_n, 8u, 100'000ull)) return fail();
            art.event_chain.resize(static_cast<std::size_t>(ec_n));
            for (auto& seq : art.event_chain)
                if (!rd.read_u64(seq)) return fail();
        }
    }
    if (is_wld5) {
        if (!rd.read_u64(n) || !rd.check_count(n, 4u + world::kEventStubBaseWireBytes, 262'144ull)) return fail();
        w.Theta.event_stubs.reserve(static_cast<std::size_t>(n));
        for (std::uint64_t i = 0; i < n; ++i) {
            std::uint32_t slen = 0;
            if (!rd.read_u32(slen) || slen < world::kEventStubBaseWireBytes || slen > rd.remaining()) {
                return fail("invalid EventStub slice in WLD5");
            }
            const auto sp = rd.buf.subspan(rd.pos, slen);
            rd.pos += slen;
            std::size_t consumed = 0u;
            auto es_res = world::deserialize_event_stub(sp, &consumed);
            if (!es_res || consumed != slen) {
                return fail("corrupt EventStub in WLD5");
            }
            w.Theta.event_stubs.push_back(std::move(*es_res));
        }
        if (!rd.read_u64(n) || !rd.check_count(n, 123u, 100'000ull)) return fail();
        w.Theta.frontier_contracts.resize(static_cast<std::size_t>(n));
        for (auto& fc : w.Theta.frontier_contracts) {
            std::uint16_t fk = 0u;
            std::uint8_t ff = 0u;
            if (!rd.read_id(fc.contract_id) || !rd.read_i64(fc.source_region.x) || !rd.read_i64(fc.source_region.y) ||
                !rd.read_i64(fc.source_region.z) || !rd.read_i64(fc.target_region.x) ||
                !rd.read_i64(fc.target_region.y) || !rd.read_i64(fc.target_region.z) ||
                !rd.read_i64(fc.committed_at.ticks) || !rd.read_u16(fk) ||
                fk > static_cast<std::uint16_t>(world::FrontierContractKind::Rumor) || !rd.read_id(fc.subject_id) ||
                !rd.read_bytes(fc.constraint_hash.data(), 32u) || !rd.read_u8(ff)) {
                return fail("corrupt FrontierContract in WLD5");
            }
            fc.kind = static_cast<world::FrontierContractKind>(fk);
            fc.fulfilled = (ff != 0u);
        }
    }

    // Kappa
    if (!rd.read_u64(n) || !rd.check_count(n, 32u)) return fail();
    for (std::uint64_t i = 0; i < n; ++i) {
        ObjectId aid{};
        std::uint64_t nb = 0, nm = 0;
        if (!rd.read_id(aid) || !rd.read_u64(nb) || !rd.check_count(nb, 57u, 100'000ull)) return fail();
        auto& ak = w.Kappa.agent_knowledge[aid];
        ak.agent_id = aid;
        ak.beliefs.resize(static_cast<std::size_t>(nb));
        for (auto& bl : ak.beliefs) {
            std::uint8_t st = 0;
            if (!rd.read_id(bl.subject_id) || !rd.read_i64(bl.believed_chunk.x) || !rd.read_i64(bl.believed_chunk.y) ||
                !rd.read_i64(bl.believed_chunk.z) || !rd.read_str(bl.claim) || !rd.read_i32(bl.confidence_q16) ||
                !rd.read_i64(bl.last_updated.ticks) || !rd.read_u8(st))
                return fail();
            if (!is_wld5 && !v2_ms_to_v3_ticks(bl.last_updated.ticks, bl.last_updated.ticks)) {
                return std::unexpected(
                    Error{FailureKind::Overflow, "container_v2", "V2->V3 belief timestamp overflow"});
            }
            bl.stale_or_distorted = (st != 0);
        }
        if (!rd.read_u64(nm) || !rd.check_count(nm, is_wld3 ? 57u : 41u, 100'000ull)) return fail();
        ak.maps.resize(static_cast<std::size_t>(nm));
        for (auto& mp : ak.maps) {
            std::uint8_t dr = 0;
            if (!rd.read_id(mp.map_id) || !rd.read_id(mp.author_id) || !rd.read_i64(mp.authored_at.ticks))
                return fail();
            if (!is_wld5 && !v2_ms_to_v3_ticks(mp.authored_at.ticks, mp.authored_at.ticks)) {
                return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 map authored_at overflow"});
            }
            if (is_wld3) {
                std::uint64_t nkc = 0, nann = 0;
                if (!rd.read_u64(nkc) || !rd.check_count(nkc, 24u, 100'000ull)) return fail();
                mp.known_chunks.resize(static_cast<std::size_t>(nkc));
                for (auto& kc : mp.known_chunks) {
                    if (!rd.read_i64(kc.x) || !rd.read_i64(kc.y) || !rd.read_i64(kc.z)) return fail();
                }
                if (!rd.read_u64(nann) || !rd.check_count(nann, 4u, 100'000ull)) return fail();
                mp.annotations.resize(static_cast<std::size_t>(nann));
                for (auto& ann : mp.annotations) {
                    if (!rd.read_str(ann)) return fail();
                }
            }
            if (!rd.read_u8(dr)) return fail();
            mp.contains_outdated_drift = (dr != 0);
        }
        if (is_wld3) {
            std::uint64_t nvc = 0;
            if (!rd.read_u64(nvc) || !rd.check_count(nvc, 24u, 262'144ull)) return fail();
            ak.visited_chunks.resize(static_cast<std::size_t>(nvc));
            for (auto& vc : ak.visited_chunks) {
                if (!rd.read_i64(vc.x) || !rd.read_i64(vc.y) || !rd.read_i64(vc.z)) return fail();
            }
        }
    }
    if (is_wld3) {
        if (!rd.read_u64(n) || !rd.check_count(n, 32u, 100'000ull)) return fail();
        for (std::uint64_t i = 0; i < n; ++i) {
            StableId fid{};
            std::uint64_t nb = 0, nvc = 0;
            if (!rd.read_id(fid) || !rd.read_u64(nb) || !rd.check_count(nb, 57u, 100'000ull)) return fail();
            auto& fk = w.Kappa.faction_knowledge[fid];
            fk.agent_id = fid;
            fk.beliefs.resize(static_cast<std::size_t>(nb));
            for (auto& bl : fk.beliefs) {
                std::uint8_t st = 0;
                if (!rd.read_id(bl.subject_id) || !rd.read_i64(bl.believed_chunk.x) ||
                    !rd.read_i64(bl.believed_chunk.y) || !rd.read_i64(bl.believed_chunk.z) || !rd.read_str(bl.claim) ||
                    !rd.read_i32(bl.confidence_q16) || !rd.read_i64(bl.last_updated.ticks) || !rd.read_u8(st))
                    return fail();
                if (!is_wld5 && !v2_ms_to_v3_ticks(bl.last_updated.ticks, bl.last_updated.ticks)) {
                    return std::unexpected(
                        Error{FailureKind::Overflow, "container_v2", "V2->V3 faction belief overflow"});
                }
                bl.stale_or_distorted = (st != 0);
            }
            if (!rd.read_u64(nvc) || !rd.check_count(nvc, 24u, 262'144ull)) return fail();
            fk.visited_chunks.resize(static_cast<std::size_t>(nvc));
            for (auto& vc : fk.visited_chunks) {
                if (!rd.read_i64(vc.x) || !rd.read_i64(vc.y) || !rd.read_i64(vc.z)) return fail();
            }
        }
        if (!rd.read_u64(n) || !rd.check_count(n, 124u, 100'000ull)) return fail();
        w.Kappa.in_flight_rumors.resize(static_cast<std::size_t>(n));
        for (auto& rm : w.Kappa.in_flight_rumors) {
            if (!rd.read_id(rm.origin_agent) || !rd.read_id(rm.origin_faction) || !rd.read_id(rm.target_faction) ||
                !rd.read_str(rm.claim) || !rd.read_i64(rm.chunk.x) || !rd.read_i64(rm.chunk.y) ||
                !rd.read_i64(rm.chunk.z) || !rd.read_i64(rm.target_chunk.x) || !rd.read_i64(rm.target_chunk.y) ||
                !rd.read_i64(rm.target_chunk.z) || !rd.read_i32(rm.hops) || !rd.read_i64(rm.transit_ticks_remaining) ||
                !rd.read_i32(rm.confidence_q16) || !rd.read_i64(rm.emitted_at.ticks))
                return fail();
            if (!is_wld5 && (!v2_ms_to_v3_ticks(rm.transit_ticks_remaining, rm.transit_ticks_remaining) ||
                             !v2_ms_to_v3_ticks(rm.emitted_at.ticks, rm.emitted_at.ticks))) {
                return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 rumor tick overflow"});
            }
        }
    }

    // Lambda
    if (!rd.read_u64(n) || !rd.check_count(n, is_wld3 ? 200u : 152u)) return fail();
    for (std::uint64_t i = 0; i < n; ++i) {
        ChunkCoord3D cc{};
        if (!rd.read_i64(cc.x) || !rd.read_i64(cc.y) || !rd.read_i64(cc.z)) return fail();
        auto& reg = w.Lambda.regions[cc];
        reg.region_chunk = cc;
        if (!rd.read_i64(reg.e_sulfide_iron) || !rd.read_i64(reg.e_serpentinization_h2) ||
            !rd.read_i64(reg.e_radiolysis) || !rd.read_i64(reg.e_detritus))
            return fail();
        for (auto& bm : reg.biomass_mg)
            if (!rd.read_i64(bm)) return fail();
        if (is_wld3) {
            if (!rd.read_i64(reg.cumulative_geochem_input_mg) || !rd.read_i64(reg.detritus_respiration_sink_mg) ||
                !rd.read_i64(reg.mycelial_vibration_tick) || !rd.read_i64(reg.mycelial_vibration_src.x) ||
                !rd.read_i64(reg.mycelial_vibration_src.y) || !rd.read_i64(reg.mycelial_vibration_src.z))
                return fail();
            if (!is_wld5 && !v2_ms_to_v3_ticks(reg.mycelial_vibration_tick, reg.mycelial_vibration_tick)) {
                return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 lambda tick overflow"});
            }
        }
    }

    // Xi
    if (!rd.read_u64(n) || !rd.check_count(n, 196u)) return fail();
    w.Xi.holds.resize(static_cast<std::size_t>(n));
    for (auto& h : w.Xi.holds) {
        if (!rd.read_id(h.hold_id) || !rd.read_i64(h.chunk.x) || !rd.read_i64(h.chunk.y) || !rd.read_i64(h.chunk.z) ||
            !rd.read_str(h.name) || !rd.read_i64(h.credits))
            return fail();
        for (auto& u : h.goods_units)
            if (!rd.read_i64(u)) return fail();
    }
    if (!rd.read_u64(n) || !rd.check_count(n, is_wld3 ? 106u : 89u)) return fail();
    w.Xi.caravans.resize(static_cast<std::size_t>(n));
    for (auto& cv : w.Xi.caravans) {
        if (!rd.read_id(cv.caravan_id) || !rd.read_id(cv.from_hold) || !rd.read_id(cv.to_hold) ||
            !rd.read_u8(cv.good_id) || cv.good_id >= 18u || !rd.read_i64(cv.units) ||
            !rd.read_i64(cv.remaining_ticks) || !rd.read_i64(cv.current_chunk.x) || !rd.read_i64(cv.current_chunk.y) ||
            !rd.read_i64(cv.current_chunk.z))
            return fail();
        if (!is_wld5 && !v2_ms_to_v3_ticks(cv.remaining_ticks, cv.remaining_ticks)) {
            return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 caravan ticks overflow"});
        }
        if (is_wld3) {
            std::uint64_t nr = 0, ridx = 0;
            std::uint8_t ret = 0;
            if (!rd.read_u64(nr) || !rd.check_count(nr, 24u, 10'000ull)) return fail();
            cv.route.resize(static_cast<std::size_t>(nr));
            for (auto& rc : cv.route) {
                if (!rd.read_i64(rc.x) || !rd.read_i64(rc.y) || !rd.read_i64(rc.z)) return fail();
            }
            if (!rd.read_u64(ridx) || !rd.read_u8(ret)) return fail();
            cv.route_index = static_cast<std::size_t>(ridx);
            cv.returning = (ret != 0u);
        }
    }
    if (is_wld3) {
        if (!rd.read_u64(n) || !rd.check_count(n, 41u)) return fail();
        w.Xi.active_jobs.resize(static_cast<std::size_t>(n));
        for (auto& jb : w.Xi.active_jobs) {
            std::uint64_t hi = 0;
            if (!rd.read_id(jb.job_id) || !rd.read_u64(hi) || !rd.read_u8(jb.recipe_id) || jb.recipe_id >= 12u ||
                !rd.read_i64(jb.remaining_ticks) || !rd.read_i64(jb.committed_input_mass_g))
                return fail();
            if (!is_wld5 && !v2_ms_to_v3_ticks(jb.remaining_ticks, jb.remaining_ticks)) {
                return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 job ticks overflow"});
            }
            jb.hold_index = static_cast<std::size_t>(hi);
        }
    }
    if (!rd.read_i64(w.Xi.total_crafted_recipes)) return fail();

    // Sigma
    if (!rd.read_u64(n) || !rd.check_count(n, 41u)) return fail();
    w.Sigma.factions.resize(static_cast<std::size_t>(n));
    for (auto& f : w.Sigma.factions) {
        std::uint8_t cu = 0;
        if (!rd.read_id(f.id) || !rd.read_str(f.name) || !rd.read_u8(cu) ||
            cu > static_cast<std::uint8_t>(world::CultureId::Wardens) || !rd.read_id(f.home_hold) ||
            !rd.read_i32(f.relation_to_player))
            return fail();
        f.culture = static_cast<world::CultureId>(cu);
    }
    if (!rd.read_u64(n) || !rd.check_count(n, is_wld3 ? 89u : 73u)) return fail();
    w.Sigma.expeditions.resize(static_cast<std::size_t>(n));
    for (auto& ex : w.Sigma.expeditions) {
        std::uint8_t fl = 0;
        if (!rd.read_id(ex.charter_id) || !rd.read_id(ex.hold_id)) return fail();
        if (is_wld3) {
            std::uint64_t nm = 0, nr = 0;
            if (!rd.read_u64(nm) || !rd.check_count(nm, 16u, 10'000ull)) return fail();
            ex.members.resize(static_cast<std::size_t>(nm));
            for (auto& mem : ex.members)
                if (!rd.read_id(mem)) return fail();
            if (!rd.read_u64(nr) || !rd.check_count(nr, 24u, 10'000ull)) return fail();
            ex.filed_route.resize(static_cast<std::size_t>(nr));
            for (auto& rc : ex.filed_route)
                if (!rd.read_i64(rc.x) || !rd.read_i64(rc.y) || !rd.read_i64(rc.z)) return fail();
        }
        if (!rd.read_i64(ex.departed_at.ticks) || !rd.read_i64(ex.expected_return.ticks) ||
            !rd.read_i64(ex.grace_ticks) || !rd.read_u8(fl) || !rd.read_id(ex.rescue_charter_id))
            return fail();
        if (!is_wld5 && (!v2_ms_to_v3_ticks(ex.departed_at.ticks, ex.departed_at.ticks) ||
                         !v2_ms_to_v3_ticks(ex.expected_return.ticks, ex.expected_return.ticks) ||
                         !v2_ms_to_v3_ticks(ex.grace_ticks, ex.grace_ticks))) {
            return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 expedition ticks overflow"});
        }
        ex.trapped = (fl & 1u) != 0;
        ex.returned = (fl & 2u) != 0;
        ex.rescue_dispatched = (fl & 4u) != 0;
    }

    // Rho
    if (!rd.read_u64(n) || !rd.check_count(n, spans_with_stress ? 130u : (is_wld3 ? 106u : 53u))) return fail();
    w.Rho.spans.resize(static_cast<std::size_t>(n));
    for (auto& sp : w.Rho.spans) {
        std::uint8_t fl = 0;
        if (!rd.read_id(sp.id) || !rd.read_i64(sp.chunk.x) || !rd.read_i64(sp.chunk.y) || !rd.read_i64(sp.chunk.z))
            return fail();
        if (is_wld3) {
            if (!rd.read_i64(sp.center_mm.x) || !rd.read_i64(sp.center_mm.y) || !rd.read_i64(sp.center_mm.z) ||
                !rd.read_u8(sp.rock_unit_id) || sp.rock_unit_id == 0u || sp.rock_unit_id > 12u ||
                !rd.read_i32(sp.gsi) || !rd.read_i32(sp.sigma_ci_mpa) || !rd.read_i32(sp.density_kg_m3) ||
                !rd.read_i32(sp.span_mm) || !rd.read_i32(sp.arch_thickness_mm) || !rd.read_i32(sp.shoring_support_mm) ||
                !rd.read_i32(sp.depth_m))
                return fail();
        }
        if (!rd.read_i64(sp.safety_factor_q16) || !rd.read_u8(fl) || !rd.read_i32(sp.iron_corrosion_u16)) return fail();
        if (spans_with_stress) {
            if (!rd.read_i32(sp.principal_stress_s1_q16) || !rd.read_i32(sp.principal_stress_s2_q16) ||
                !rd.read_i32(sp.principal_stress_s3_q16) || !rd.read_i32(sp.principal_stress_azimuth_q16) ||
                !rd.read_i32(sp.span_azimuth_q16) || !rd.read_i32(sp.column_support_mm)) {
                return fail();
            }
        }
        sp.collapsed = (fl & 1u) != 0;
        sp.precursor_pop_emitted = (fl & 2u) != 0;
        sp.rockburst_triggered = (fl & 4u) != 0;
        sp.pore_water_saturated = (fl & 8u) != 0;
    }
    if (is_wld3) {
        if (!rd.read_u64(n) || !rd.check_count(n, 34u)) return fail();
        w.Rho.fires.resize(static_cast<std::size_t>(n));
        for (auto& fi : w.Rho.fires) {
            std::uint8_t ffl = 0;
            if (!rd.read_id(fi.id) || !rd.read_u32(fi.chamber_index) || !rd.read_u8(fi.gas_zone) || fi.gas_zone >= 3u ||
                !rd.read_i64(fi.fuel_g) || !rd.read_i32(fi.temperature_mK) || !rd.read_u8(ffl))
                return fail();
            if (!is_wld5 && !v2_mC_to_v3_mK(fi.temperature_mK, fi.temperature_mK)) {
                return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 fire temp overflow"});
            }
            fi.shielded_safety_lamp = (ffl & 1u) != 0;
            fi.active = (ffl & 2u) != 0;
        }
        if (!rd.read_u64(n) || !rd.check_count(n, 64u)) return fail();
        w.Rho.fault_strains.resize(static_cast<std::size_t>(n));
        for (auto& fs : w.Rho.fault_strains) {
            if (!rd.read_id(fs.fault_id) || !rd.read_i64(fs.chunk.x) || !rd.read_i64(fs.chunk.y) ||
                !rd.read_i64(fs.chunk.z) || !rd.read_i64(fs.accumulated_strain_q16) || !rd.read_i64(fs.threshold_q16) ||
                !rd.read_i64(fs.last_tremor_tick))
                return fail();
            if (!is_wld5 && !v2_ms_to_v3_ticks(fs.last_tremor_tick, fs.last_tremor_tick)) {
                return std::unexpected(Error{FailureKind::Overflow, "container_v2", "V2->V3 fault tick overflow"});
            }
        }
        if (!rd.read_u64(w.Rho.last_tick_accepted_proposals) || !rd.read_u64(w.Rho.last_tick_rejected_proposals)) {
            return fail();
        }
    }

    // Rcal
    if (!rd.read_u64(n) || !rd.check_count(n, 61u)) return fail();
    for (std::uint64_t i = 0; i < n; ++i) {
        ChunkCoord3D cc{};
        std::uint8_t t = 0;
        if (!rd.read_i64(cc.x) || !rd.read_i64(cc.y) || !rd.read_i64(cc.z) || !rd.read_u8(t) ||
            t > static_cast<std::uint8_t>(world::RealizationTier::R4))
            return fail();
        auto& rr = w.Rcal.regions[cc];
        rr.region_chunk = cc;
        rr.tier = static_cast<world::RealizationTier>(t);
        if (!rd.read_i64(rr.stock_water_mL) || !rd.read_i64(rr.stock_biomass_mg) || !rd.read_i64(rr.stock_goods_g) ||
            !rd.read_i64(rr.stock_credits) || !rd.read_u32(rr.artifact_count))
            return fail();
    }

    if (is_wld5) {
        // H (Authoritative Locks)
        if (!rd.read_u64(n) || !rd.check_count(n, 49u, 100'000ull)) return fail();
        for (std::uint64_t i = 0; i < n; ++i) {
            world::ConstraintLock lk{};
            std::uint8_t st = 0u;
            if (!rd.read_id(lk.lock_id) || !rd.read_id(lk.scope_id) || !rd.read_u8(st) ||
                st > static_cast<std::uint8_t>(world::LockStrength::Hard) || !rd.read_str(lk.fact_key) ||
                !rd.read_str(lk.canonical_value_json) || !rd.read_i64(lk.created_at.ticks)) {
                return fail("corrupt LockChannel entry in WLD5");
            }
            lk.strength = static_cast<world::LockStrength>(st);
            if (!w.H.add_lock(std::move(lk))) {
                return fail("invalid or duplicate ConstraintLock in WLD5");
            }
        }

        // T (Authoritative Scheduled Event Queue)
        std::uint64_t qn = 0u;
        if (!rd.read_u64(w.T.next_seq) || !rd.read_u64(qn) || !rd.check_count(qn, 48u, 262'144ull)) {
            return fail("corrupt TemporalChannel header in WLD5");
        }
        for (std::uint64_t i = 0; i < qn; ++i) {
            world::ScheduledEvent ev{};
            std::uint32_t plen = 0u;
            if (!rd.read_i64(ev.due_tick.ticks) || !rd.read_u16(ev.phase) || !rd.read_u16(ev.priority) ||
                !rd.read_id(ev.owner_id) || !rd.read_u32(ev.action_id) || !rd.read_u64(ev.ordinal) ||
                !rd.read_u64(ev.seq) || !rd.read_u32(plen) || plen > rd.remaining()) {
                return fail("corrupt ScheduledEvent in WLD5");
            }
            ev.payload.resize(plen);
            if (plen > 0u && !rd.read_bytes(ev.payload.data(), plen)) {
                return fail("truncated ScheduledEvent payload in WLD5");
            }
            w.T.queue.insert(std::move(ev));
        }

        if (spans_with_stress && rd.remaining() >= 40u) {
            if (!rd.read_u64(w.Omega.snapshot.world_rev) || !rd.read_u64(w.Omega.snapshot.geom_rev) ||
                !rd.read_u64(w.Omega.snapshot.phys_epoch) || !rd.read_u64(w.Omega.snapshot.env_epoch) ||
                !rd.read_u64(w.next_flux_tx_ordinal)) {
                return fail("corrupt WorldSnapshotHeader tail in WLD5");
            }
            w.Omega.snapshot.tick = w.Omega.now;
            if (rd.remaining() > 0u) {
                std::uint32_t ext_magic = 0u;
                std::uint32_t ext_sections = 0u;
                if (!rd.read_u32(ext_magic) || ext_magic != kWld5ExtMagic || !rd.read_u32(ext_sections) ||
                    ext_sections > 64u) {
                    return fail("invalid W5EX extension header in WLD5");
                }
                bool seen_surge = false;
                bool seen_chem_ice = false;
                bool seen_thermal = false;
                bool seen_pending_collapses = false;
                for (std::uint32_t si = 0u; si < ext_sections; ++si) {
                    std::uint16_t tag = 0u;
                    std::uint32_t byte_len = 0u;
                    if (!rd.read_u16(tag) || !rd.read_u32(byte_len) || byte_len > rd.remaining()) {
                        return fail("truncated W5EX extension section in WLD5");
                    }
                    const std::size_t sec_end = rd.pos + byte_len;
                    if (tag == kW5ExtSurgeMomentum) {
                        if (seen_surge) {
                            return fail("duplicate W5EX surge momentum section in WLD5");
                        }
                        seen_surge = true;
                        std::uint64_t gn = 0u;
                        if (!rd.read_u64(gn) || gn > 4096ull || gn != w.Hcal.surge_grids.size()) {
                            return fail("corrupt W5EX surge momentum count in WLD5");
                        }
                        for (std::uint64_t gi = 0u; gi < gn; ++gi) {
                            ChunkCoord3D cc{};
                            if (!rd.read_i64(cc.x) || !rd.read_i64(cc.y) || !rd.read_i64(cc.z)) {
                                return fail("truncated W5EX surge momentum chunk key in WLD5");
                            }
                            auto sit = w.Hcal.surge_grids.find(cc);
                            if (sit == w.Hcal.surge_grids.end()) {
                                return fail("orphan W5EX surge momentum chunk in WLD5");
                            }
                            for (std::size_t ci = 0u; ci < 32u * 32u; ++ci) {
                                if (!rd.read_i64(sit->second.hu_mm2_s[ci]) || !rd.read_i64(sit->second.hv_mm2_s[ci])) {
                                    return fail("truncated W5EX surge momentum payload in WLD5");
                                }
                            }
                        }
                        if (rd.pos != sec_end) {
                            return fail("W5EX surge momentum section length mismatch in WLD5");
                        }
                    } else if (tag == kW5ExtChamberChemIce) {
                        if (seen_chem_ice) {
                            return fail("duplicate W5EX chamber chem/ice section in WLD5");
                        }
                        seen_chem_ice = true;
                        std::uint64_t cn = 0u;
                        if (!rd.read_u64(cn) || cn > 65536ull || cn != w.Hcal.chambers.size()) {
                            return fail("corrupt W5EX chamber chem/ice count in WLD5");
                        }
                        for (std::uint64_t ci = 0u; ci < cn; ++ci) {
                            std::int64_t dissolved_mg = 0LL;
                            std::int64_t ice_mg = 0LL;
                            std::int32_t cycles = 0;
                            std::uint8_t was_frozen = 0u;
                            if (!rd.read_i64(dissolved_mg) || !rd.read_i64(ice_mg) || !rd.read_i32(cycles) ||
                                !rd.read_u8(was_frozen)) {
                                return fail("truncated W5EX chamber chem/ice payload in WLD5");
                            }
                            if (dissolved_mg < 0LL || ice_mg < 0LL || cycles < 0 || was_frozen > 1u) {
                                return fail("invalid W5EX chamber chem/ice field in WLD5");
                            }
                            auto& ch = w.Hcal.chambers[static_cast<std::size_t>(ci)];
                            ch.dissolved_mass_mg = dissolved_mg;
                            ch.ice_mass_mg = ice_mg;
                            ch.freeze_thaw_cycles = cycles;
                            ch.freeze_thaw_was_frozen = (was_frozen != 0u);
                        }
                        if (rd.pos != sec_end) {
                            return fail("W5EX chamber chem/ice section length mismatch in WLD5");
                        }
                    } else if (tag == kW5ExtThermalState) {
                        if (seen_thermal) {
                            return fail("duplicate W5EX thermal state section in WLD5");
                        }
                        seen_thermal = true;
                        std::uint64_t cn = 0u;
                        if (!rd.read_u64(cn) || cn > 65536ull || cn != w.Hcal.chambers.size()) {
                            return fail("corrupt W5EX thermal chamber count in WLD5");
                        }
                        for (std::uint64_t ci = 0u; ci < cn; ++ci) {
                            std::int32_t wall_t = 0;
                            std::int64_t gas_rem = 0LL;
                            std::int64_t wall_rem = 0LL;
                            if (!rd.read_i32(wall_t) || !rd.read_i64(gas_rem) || !rd.read_i64(wall_rem)) {
                                return fail("truncated W5EX thermal chamber payload in WLD5");
                            }
                            if (wall_t < 1'000 || wall_t > 5'000'000 || gas_rem < 0LL || wall_rem < 0LL) {
                                return fail("invalid W5EX thermal chamber field in WLD5");
                            }
                            auto& ch = w.Hcal.chambers[static_cast<std::size_t>(ci)];
                            ch.wall_temperature_mK = wall_t;
                            ch.gas_heat_rem_mJ = gas_rem;
                            ch.wall_heat_rem_mJ = wall_rem;
                        }
                        std::uint64_t gn = 0u;
                        if (!rd.read_u64(gn) || gn > 4096ull || gn > w.Hcal.gas_grids.size()) {
                            return fail("corrupt W5EX thermal gas grid count in WLD5");
                        }
                        for (std::uint64_t gi = 0u; gi < gn; ++gi) {
                            ChunkCoord3D cc{};
                            if (!rd.read_i64(cc.x) || !rd.read_i64(cc.y) || !rd.read_i64(cc.z)) {
                                return fail("truncated W5EX thermal gas grid chunk key in WLD5");
                            }
                            auto git = w.Hcal.gas_grids.find(cc);
                            if (git == w.Hcal.gas_grids.end()) {
                                return fail("orphan W5EX thermal gas grid chunk in WLD5");
                            }
                            for (std::size_t qi = 0u; qi < world::SpatialGasGrid::kCellCount; ++qi) {
                                std::int64_t qv = 0LL;
                                if (!rd.read_i64(qv) || qv < 0LL) {
                                    return fail("invalid W5EX thermal gas grid payload in WLD5");
                                }
                                git->second.thermal_mJ[qi] = qv;
                            }
                        }
                        if (rd.pos != sec_end) {
                            return fail("W5EX thermal state section length mismatch in WLD5");
                        }
                    } else if (tag == kW5ExtPendingCollapses) {
                        if (seen_pending_collapses) {
                            return fail("duplicate W5EX pending collapses section in WLD5");
                        }
                        seen_pending_collapses = true;
                        std::uint64_t pn = 0u;
                        if (!rd.read_u64(pn) || pn == 0u || pn > 256ull) {
                            return fail("corrupt W5EX pending collapses count in WLD5");
                        }
                        w.Rho.pending_collapses.reserve(static_cast<std::size_t>(pn));
                        for (std::uint64_t pi = 0u; pi < pn; ++pi) {
                            world::PendingCollapseDebris pc{};
                            std::uint8_t rb = 0u;
                            if (!rd.read_id(pc.collapse_id) || !rd.read_i64(pc.chunk.x) || !rd.read_i64(pc.chunk.y) ||
                                !rd.read_i64(pc.chunk.z) || !rd.read_i64(pc.detached_slab_mm.min.x) ||
                                !rd.read_i64(pc.detached_slab_mm.min.y) || !rd.read_i64(pc.detached_slab_mm.min.z) ||
                                !rd.read_i64(pc.detached_slab_mm.max.x) || !rd.read_i64(pc.detached_slab_mm.max.y) ||
                                !rd.read_i64(pc.detached_slab_mm.max.z) || !rd.read_i64(pc.floor_target_mm.x) ||
                                !rd.read_i64(pc.floor_target_mm.y) || !rd.read_i64(pc.floor_target_mm.z) ||
                                !rd.read_i64(pc.breakout_local_mm.x) || !rd.read_i64(pc.breakout_local_mm.y) ||
                                !rd.read_i64(pc.breakout_local_mm.z) || !rd.read_i32(pc.breakout_radius_mm) ||
                                !rd.read_i32(pc.density_kg_m3) || !rd.read_u32(pc.requested_shards) ||
                                !rd.read_i64(pc.spawn_tick) || !rd.read_u8(rb)) {
                                return fail("truncated W5EX pending collapse payload in WLD5");
                            }
                            if (pc.detached_slab_mm.min.x >= pc.detached_slab_mm.max.x ||
                                pc.detached_slab_mm.min.y >= pc.detached_slab_mm.max.y ||
                                pc.detached_slab_mm.min.z >= pc.detached_slab_mm.max.z ||
                                pc.detached_slab_mm.max.x - pc.detached_slab_mm.min.x > kChunkExtentMm ||
                                pc.detached_slab_mm.max.y - pc.detached_slab_mm.min.y > kChunkExtentMm ||
                                pc.detached_slab_mm.max.z - pc.detached_slab_mm.min.z > kChunkExtentMm ||
                                pc.breakout_radius_mm < 1 || pc.breakout_radius_mm > 8'000 || pc.density_kg_m3 < 100 ||
                                pc.density_kg_m3 > 20'000 || pc.requested_shards < 2u || pc.requested_shards > 24u ||
                                pc.spawn_tick < 0LL || rb > 1u) {
                                return fail("invalid W5EX pending collapse field in WLD5");
                            }
                            pc.is_rockburst = (rb != 0u);
                            w.Rho.pending_collapses.push_back(pc);
                        }
                        if (rd.pos != sec_end) {
                            return fail("W5EX pending collapses section length mismatch in WLD5");
                        }
                    } else {
                        return std::unexpected(
                            Error{FailureKind::SchemaMismatch, "container_v2", "unknown W5EX extension tag in WLD5"});
                    }
                }
            }
        }
    }

    if (rd.pos != rd.buf.size()) {
        return fail("trailing bytes in checkpoint payload");
    }

    return w;
}

Result<world::World> deserialize_authoritative_channels(const Seed128& seed, WorldId expected_wid,
                                                        const FileHeaderV2& hdr, std::span<const std::uint8_t> raw,
                                                        bool allow_incompatible_generator) {
    auto w =
        read_authoritative_channels(seed, expected_wid, hdr, raw, allow_incompatible_generator, Wld5Spans::WithStress);
    if (w || raw.size() < 4u || decode_u32_le(raw.data()) != kWld5Magic) return w;
    auto of_320 =
        read_authoritative_channels(seed, expected_wid, hdr, raw, allow_incompatible_generator, Wld5Spans::Of320);
    return of_320 ? std::move(of_320) : std::move(w);
}

} // namespace

Result<SuperblockPayloadV2> SaveContainer::save_world_snapshot(const world::World& w, bool include_derivable_cache,
                                                               const PlayerStateSnapshot* player_state,
                                                               OperatingProfile profile) {
    if (profile == OperatingProfile::ULab) {
        return std::unexpected(Error{FailureKind::InputValidation, "PolicyDenied",
                                     "U-LAB operating profile cannot write U-LIVE saves (§1.3)"});
    }
    const auto named = generator_named_by(header_);
    if (!named && active_superblock().generation > 0u) return std::unexpected(unknown_generator());
    if (named && *named != w.generator()) {
        return std::unexpected(Error{FailureKind::InputValidation, "container_v2",
                                     "the save holds a world that other generators made; nothing was written"});
    }
    std::vector<SegmentWriteSpec> segs;
    const std::uint64_t lseq = static_cast<std::uint64_t>(std::max<std::int64_t>(1, w.Omega.now.ticks + 1));

    // 1. RuleConfig (Authoritative — embeds container identity for torn-header self-recovery)
    {
        JsonValue cfg = config::rule_stack_to_json(w.Omega.rules);
        cfg["container_world_id_hex"] = hex_encode(std::span<const std::uint8_t>(header_.world_id, 16u));
        cfg["container_master_seed_hex"] = hex_encode(std::span<const std::uint8_t>(header_.master_seed, 16u));
        cfg["container_content_manifest_hash_hex"] =
            hex_encode(std::span<const std::uint8_t>(header_.content_manifest_hash, 32u));
        cfg["container_generator_bundle_hash_hex"] =
            hex_encode(std::span<const std::uint8_t>(header_.generator_bundle_hash, 32u));
        const std::string cfg_json = cfg.to_canonical_json();
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::RuleConfig;
        s.scope_id = w.Omega.world_id;
        s.logical_sequence = lseq;
        s.state_class = world::StateClass::Authoritative;
        s.codec = CodecIdV2::FramedLzBlock;
        s.raw_payload.assign(cfg_json.begin(), cfg_json.end());
        segs.push_back(std::move(s));
    }

    // 2. Checkpoint (Complete Authoritative & Irreversible binary LE 23-channel state, WLD5)
    {
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::Checkpoint;
        s.scope_id = w.Omega.world_id;
        s.logical_sequence = lseq;
        s.state_class = world::StateClass::Authoritative;
        s.codec = (header_.container_version == kContainerVersionV3) ? CodecIdV2::ZstdFrame : CodecIdV2::FramedLzBlock;
        s.raw_payload = serialize_authoritative_channels(w, header_);
        segs.push_back(std::move(s));
    }

    // 3. Optional PlayerState (Authoritative live play-session state, PLS4)
    if (player_state != nullptr) {
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::PlayerState;
        s.scope_id = w.Omega.world_id;
        s.logical_sequence = lseq;
        s.state_class = world::StateClass::Authoritative;
        s.codec = (header_.container_version == kContainerVersionV3) ? CodecIdV2::ZstdFrame : CodecIdV2::FramedLzBlock;
        s.raw_payload = serialize_player_state(*player_state);
        segs.push_back(std::move(s));
    }

    // 3b. EventStubArchive when EventStubs are present (§16.1.3 #2, record_type = 7 / segment_type = 12)
    if (!w.Theta.event_stubs.empty() && header_.container_version == kContainerVersionV3) {
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::EventStubArchive;
        s.scope_id = w.Omega.world_id;
        s.logical_sequence = lseq;
        s.state_class = world::StateClass::Irreversible;
        s.codec = CodecIdV2::ZstdFrame;
        s.raw_payload = world::serialize_event_stub_batch(w.Theta.event_stubs);
        segs.push_back(std::move(s));
    }

    // 3c. FluxLedgerArchive when latest UPGX batch is present (§4.2, §16.1.3 #3, record_type = 8 / segment_type = 11)
    if (auto upgx = w.upgx_batch_for_save(); !upgx.empty() && header_.container_version == kContainerVersionV3) {
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::FluxLedgerArchive;
        s.scope_id = w.Omega.world_id;
        s.logical_sequence = lseq;
        s.state_class = world::StateClass::Irreversible;
        s.codec = CodecIdV2::ZstdFrame;
        s.raw_payload = std::move(upgx);
        segs.push_back(std::move(s));
    }

    // 3d. Population: who lives and what lies in the rooms, as far as it differs from their plans, after the hash of
    // the Checkpoint that it belongs to. A version before 3.6.0 passes over it, and keeps it when it saves a later
    // Checkpoint.
    const world::Population kept = w.E.population.stored();
    if (header_.container_version == kContainerVersionV3 &&
        (!kept.empty() || entry_of(SegmentTypeV2::Population, w.Omega.world_id) != nullptr)) {
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::Population;
        s.scope_id = w.Omega.world_id;
        s.logical_sequence = lseq;
        s.state_class = world::StateClass::Authoritative;
        s.flags = kRecordFlagSafeToSkip;
        s.codec = CodecIdV2::ZstdFrame;
        const Blake3Hash checkpoint = blake3_hash(segs[1].raw_payload);
        std::vector<std::uint8_t> population = world::serialize_population(kept);
        // What could not be read again, or does not fit, must not take the world with it.
        if (population.size() > limits_.max_record_raw_bytes - checkpoint.size() ||
            !world::deserialize_population(population))
            population = world::serialize_population({});
        s.raw_payload.assign(checkpoint.begin(), checkpoint.end());
        s.raw_payload.insert(s.raw_payload.end(), population.begin(), population.end());
        segs.push_back(std::move(s));
    }

    // 3e. PlayMoment, after the hash of the Checkpoint that it belongs to. A save without it opens as well.
    if (header_.container_version == kContainerVersionV3 && player_state != nullptr) {
        const std::vector<std::uint8_t> moment =
            player_state->write_moment ? player_state->write_moment() : player_state->moment;
        const Blake3Hash checkpoint = blake3_hash(segs[1].raw_payload);
        if (!moment.empty() && moment.size() <= limits_.max_record_raw_bytes - checkpoint.size()) {
            SegmentWriteSpec s{};
            s.segment_type = SegmentTypeV2::PlayMoment;
            s.scope_id = w.Omega.world_id;
            s.logical_sequence = lseq;
            s.state_class = world::StateClass::Derivable;
            s.flags = kRecordFlagSafeToSkip;
            s.codec = CodecIdV2::ZstdFrame;
            s.raw_payload.assign(checkpoint.begin(), checkpoint.end());
            s.raw_payload.insert(s.raw_payload.end(), moment.begin(), moment.end());
            segs.push_back(std::move(s));
        }
    }

    // 3f. DeltaArchive ("SBK3") for compacted SparseChunkVolume bricks (§7.1)
    for (const auto& [cc, vol] : w.V.chunks) {
        if (!vol || vol->compaction_count() == 0u) continue;
        std::array<std::uint8_t, 24> scope_buf{};
        encode_u64_le(scope_buf.data() + 0, static_cast<std::uint64_t>(cc.x));
        encode_u64_le(scope_buf.data() + 8, static_cast<std::uint64_t>(cc.y));
        encode_u64_le(scope_buf.data() + 16, static_cast<std::uint64_t>(cc.z));
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::DeltaArchive;
        s.scope_id = derive_stable_id(w.Omega.world_key, "DELTA_BRICK_CHUNK", scope_buf, 0u);
        s.logical_sequence = lseq;
        s.state_class = world::StateClass::Irreversible;
        s.codec = (header_.container_version == kContainerVersionV3) ? CodecIdV2::ZstdFrame : CodecIdV2::FramedLzBlock;
        s.raw_payload = vol->serialize_compacted_bricks(cc);
        segs.push_back(std::move(s));
    }

    // 4. Optional DerivedCache (Real Derivable Gcal/M/S cache — excluded from world_checkpoint_hash, AP5-C2)
    if (include_derivable_cache) {
        JsonValue dc = JsonValue::object();
        dc["schema"] = "DCV1";
        JsonValue g_arr = JsonValue::array();
        for (const auto& [cc, gs] : w.Gcal.chunk_cache) {
            JsonValue e = JsonValue::object();
            e["cx"] = cc.x;
            e["cy"] = cc.y;
            e["cz"] = cc.z;
            e["rock"] = static_cast<std::int64_t>(gs.primary_rock_id);
            e["regime"] = static_cast<std::int64_t>(gs.depth_regime);
            e["intrusion"] = gs.has_intrusion;
            e["fault"] = gs.has_fault;
            e["ore"] = gs.has_ore;
            e["mag_mdeg"] = static_cast<std::int64_t>(gs.mag_deflection_mdeg);
            e["dom_regime"] = static_cast<std::int64_t>(gs.dominant_crustal_regime);
            e["prov_neighbors"] = static_cast<std::int64_t>(gs.province_neighbor_count);
            e["prov_bdist_mm"] = gs.nearest_province_boundary_mm;
            e["strat_thick_mm"] = static_cast<std::int64_t>(gs.stratum_thickness_mm);
            e["strat_rank"] = static_cast<std::int64_t>(gs.stratum_layer_rank);
            g_arr.mutable_array().push_back(std::move(e));
        }
        dc["geology_chunks"] = std::move(g_arr);

        JsonValue m_arr = JsonValue::array();
        for (const auto& [cc, mp] : w.M.chunks) {
            JsonValue e = JsonValue::object();
            e["cx"] = cc.x;
            e["cy"] = cc.y;
            e["cz"] = cc.z;
            e["wet"] = static_cast<std::int64_t>(mp.wetness_u16);
            e["ochre"] = static_cast<std::int64_t>(mp.yellowboy_ochre_u16);
            e["soot"] = static_cast<std::int64_t>(mp.soot_u16);
            e["ox"] = static_cast<std::int64_t>(mp.oxidation_u16);
            e["sheen"] = static_cast<std::int64_t>(mp.flowstone_sheen_u16);
            m_arr.mutable_array().push_back(std::move(e));
        }
        dc["surface_materials"] = std::move(m_arr);

        JsonValue s_arr = JsonValue::array();
        for (const auto& [cc, se] : w.S.chunks) {
            JsonValue e = JsonValue::object();
            e["cx"] = cc.x;
            e["cy"] = cc.y;
            e["cz"] = cc.z;
            e["culture"] = static_cast<std::int64_t>(se.culture);
            e["motif"] = static_cast<std::int64_t>(se.masonry_motif);
            e["mode"] = static_cast<std::int64_t>(se.musical_mode);
            s_arr.mutable_array().push_back(std::move(e));
        }
        dc["cultural_styles"] = std::move(s_arr);

        const std::string dc_json = dc.to_canonical_json();
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::DerivedCache;
        s.scope_id = w.Omega.world_id;
        s.logical_sequence = lseq;
        s.state_class = world::StateClass::Derivable;
        s.codec = CodecIdV2::FramedLzBlock;
        s.raw_payload.assign(dc_json.begin(), dc_json.end());
        segs.push_back(std::move(s));
    }

    return commit_transaction(segs);
}

Result<world::World> SaveContainer::load_world_snapshot(bool allow_incompatible_generator) const {
    if (!identity_valid_) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2",
                                     "world identity unrecoverable from torn header; cannot load snapshot"});
    }
    // 1.3 (Delegated Decision 7) + §16.1.3 #5: Refuse saves with all-zero v2.2.0 or unknown generator hashes
    // (unless allow_incompatible_generator == true).
    if (!allow_incompatible_generator) {
        if (is_all_zero_hash(header_.generator_bundle_hash)) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2",
                                         "incompatible legacy save (all-zero generator_bundle_hash from v2.2.0 or "
                                         "earlier): refusing to load into mismatched terrain"});
        }
        if (!generator_named_by(header_)) return std::unexpected(unknown_generator());
    }
    const WorldId wid = decode_stable_id_le(header_.world_id);
    auto ck_res = read_segment(SegmentTypeV2::Checkpoint, wid);
    if (!ck_res) return std::unexpected(ck_res.error());
    Seed128 seed{};
    std::memcpy(seed.data(), header_.master_seed, 16u);
    auto w_res = deserialize_authoritative_channels(seed, wid, header_, *ck_res, allow_incompatible_generator);
    if (!w_res) return std::unexpected(w_res.error());

    // Strictly verify RuleConfig segment against checkpoint rules if present in directory (AP5-C3)
    std::uint8_t wid_bytes[16];
    encode_stable_id_le(wid_bytes, wid);
    bool has_rule_seg = false;
    bool has_derived_seg = false;
    bool has_flux_seg = false;
    for (const auto& e : directory_) {
        if (std::memcmp(e.scope_id, wid_bytes, 16u) != 0) continue;
        if (e.segment_type == static_cast<std::uint32_t>(SegmentTypeV2::RuleConfig)) has_rule_seg = true;
        if (e.segment_type == static_cast<std::uint32_t>(SegmentTypeV2::DerivedCache)) has_derived_seg = true;
        if (e.segment_type == static_cast<std::uint32_t>(SegmentTypeV2::FluxLedgerArchive)) has_flux_seg = true;
    }
    if (has_rule_seg) {
        auto rc_res = read_segment(SegmentTypeV2::RuleConfig, wid);
        if (!rc_res) return std::unexpected(rc_res.error());
        const std::string_view sv(reinterpret_cast<const char*>(rc_res->data()), rc_res->size());
        auto parsed = parse_json(sv, limits_);
        if (!parsed || !parsed->is_object()) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "container_v2", "corrupt RuleConfig segment"});
        }
        const auto& obj = parsed->as_object();
        const std::string exp_id_hex = hex_encode(w_res->Omega.rules.identity_hash);
        const std::string exp_gp_hex = (header_.container_version == kContainerVersionV2)
                                           ? hex_encode(compute_v2_rule_gameplay_hash(w_res->Omega.rules))
                                           : hex_encode(w_res->Omega.rules.gameplay_hash);
        if (auto it = obj.find("preset_id"); it == obj.end() || !it->second.is_string() ||
                                             it->second.as_string() != w_res->Omega.rules.identity.preset_id) {
            return std::unexpected(
                Error{FailureKind::ChecksumMismatch, "container_v2", "RuleConfig preset_id mismatches checkpoint"});
        }
        if (auto it = obj.find("identity_hash");
            it == obj.end() || !it->second.is_string() || it->second.as_string() != exp_id_hex) {
            return std::unexpected(
                Error{FailureKind::ChecksumMismatch, "container_v2", "RuleConfig identity_hash mismatches checkpoint"});
        }
        if (auto it = obj.find("gameplay_hash");
            it == obj.end() || !it->second.is_string() || it->second.as_string() != exp_gp_hex) {
            return std::unexpected(
                Error{FailureKind::ChecksumMismatch, "container_v2", "RuleConfig gameplay_hash mismatches checkpoint"});
        }
    }

    // Hydrate optional Derivable Gcal/M/S caches when present (cleanly omitted after drop_derivable_caches, AP5-C2)
    if (has_derived_seg) {
        auto dc_res = read_segment(SegmentTypeV2::DerivedCache, wid);
        if (dc_res) {
            const std::string_view sv(reinterpret_cast<const char*>(dc_res->data()), dc_res->size());
            if (auto parsed = parse_json(sv, limits_); parsed && parsed->is_object()) {
                const auto& obj = parsed->as_object();
                if (auto git = obj.find("geology_chunks"); git != obj.end() && git->second.is_array()) {
                    for (const auto& item : git->second.as_array()) {
                        if (!item.is_object()) continue;
                        const auto& o = item.as_object();
                        if (!o.count("cx") || !o.count("cy") || !o.count("cz")) continue;
                        ChunkCoord3D cc{o.at("cx").as_int(), o.at("cy").as_int(), o.at("cz").as_int()};
                        world::GeologySummaryEntry gs{};
                        gs.chunk = cc;
                        if (o.count("rock") && o.at("rock").is_int())
                            gs.primary_rock_id =
                                static_cast<std::uint8_t>(std::clamp<std::int64_t>(o.at("rock").as_int(), 1, 12));
                        if (o.count("regime") && o.at("regime").is_int())
                            gs.depth_regime =
                                static_cast<std::uint8_t>(std::clamp<std::int64_t>(o.at("regime").as_int(), 0, 5));
                        if (o.count("intrusion") && o.at("intrusion").is_bool())
                            gs.has_intrusion = o.at("intrusion").as_bool();
                        if (o.count("fault") && o.at("fault").is_bool()) gs.has_fault = o.at("fault").as_bool();
                        if (o.count("ore") && o.at("ore").is_bool()) gs.has_ore = o.at("ore").as_bool();
                        if (o.count("mag_mdeg") && o.at("mag_mdeg").is_int())
                            gs.mag_deflection_mdeg = static_cast<std::int32_t>(o.at("mag_mdeg").as_int());
                        if (o.count("dom_regime") && o.at("dom_regime").is_int())
                            gs.dominant_crustal_regime =
                                static_cast<std::uint8_t>(std::clamp<std::int64_t>(o.at("dom_regime").as_int(), 0, 5));
                        if (o.count("prov_neighbors") && o.at("prov_neighbors").is_int())
                            gs.province_neighbor_count = static_cast<std::uint8_t>(
                                std::clamp<std::int64_t>(o.at("prov_neighbors").as_int(), 0, 26));
                        if (o.count("prov_bdist_mm") && o.at("prov_bdist_mm").is_int())
                            gs.nearest_province_boundary_mm = o.at("prov_bdist_mm").as_int();
                        if (o.count("strat_thick_mm") && o.at("strat_thick_mm").is_int())
                            gs.stratum_thickness_mm = static_cast<std::int32_t>(
                                std::clamp<std::int64_t>(o.at("strat_thick_mm").as_int(), 512, 1'000'000));
                        if (o.count("strat_rank") && o.at("strat_rank").is_int())
                            gs.stratum_layer_rank = static_cast<std::uint16_t>(
                                std::clamp<std::int64_t>(o.at("strat_rank").as_int(), 0, 65535));
                        w_res->Gcal.chunk_cache[cc] = gs;
                    }
                }
                if (auto mit = obj.find("surface_materials"); mit != obj.end() && mit->second.is_array()) {
                    for (const auto& item : mit->second.as_array()) {
                        if (!item.is_object()) continue;
                        const auto& o = item.as_object();
                        if (!o.count("cx") || !o.count("cy") || !o.count("cz")) continue;
                        ChunkCoord3D cc{o.at("cx").as_int(), o.at("cy").as_int(), o.at("cz").as_int()};
                        world::SurfacePatchState mp{};
                        mp.chunk = cc;
                        if (o.count("wet") && o.at("wet").is_int())
                            mp.wetness_u16 =
                                static_cast<std::uint16_t>(std::clamp<std::int64_t>(o.at("wet").as_int(), 0, 65535));
                        if (o.count("ochre") && o.at("ochre").is_int())
                            mp.yellowboy_ochre_u16 =
                                static_cast<std::uint16_t>(std::clamp<std::int64_t>(o.at("ochre").as_int(), 0, 65535));
                        if (o.count("soot") && o.at("soot").is_int())
                            mp.soot_u16 =
                                static_cast<std::uint16_t>(std::clamp<std::int64_t>(o.at("soot").as_int(), 0, 65535));
                        if (o.count("ox") && o.at("ox").is_int())
                            mp.oxidation_u16 =
                                static_cast<std::uint16_t>(std::clamp<std::int64_t>(o.at("ox").as_int(), 0, 65535));
                        if (o.count("sheen") && o.at("sheen").is_int())
                            mp.flowstone_sheen_u16 =
                                static_cast<std::uint16_t>(std::clamp<std::int64_t>(o.at("sheen").as_int(), 0, 65535));
                        w_res->M.chunks[cc] = mp;
                    }
                }
                if (auto sit = obj.find("cultural_styles"); sit != obj.end() && sit->second.is_array()) {
                    for (const auto& item : sit->second.as_array()) {
                        if (!item.is_object()) continue;
                        const auto& o = item.as_object();
                        if (!o.count("cx") || !o.count("cy") || !o.count("cz")) continue;
                        ChunkCoord3D cc{o.at("cx").as_int(), o.at("cy").as_int(), o.at("cz").as_int()};
                        world::CulturalStyleEntry se{};
                        se.chunk = cc;
                        if (o.count("culture") && o.at("culture").is_int())
                            se.culture =
                                static_cast<world::CultureId>(std::clamp<std::int64_t>(o.at("culture").as_int(), 0, 2));
                        if (o.count("motif") && o.at("motif").is_int())
                            se.masonry_motif =
                                static_cast<std::uint8_t>(std::clamp<std::int64_t>(o.at("motif").as_int(), 0, 255));
                        if (o.count("mode") && o.at("mode").is_int())
                            se.musical_mode =
                                static_cast<std::uint8_t>(std::clamp<std::int64_t>(o.at("mode").as_int(), 0, 255));
                        w_res->S.chunks[cc] = se;
                    }
                }
            }
        }
    }
    if (entry_of(SegmentTypeV2::Population, wid) != nullptr) {
        auto bytes = read_segment(SegmentTypeV2::Population, wid);
        if (!bytes) return std::unexpected(bytes.error());
        const Blake3Hash checkpoint = blake3_hash(*ck_res);
        if (bytes->size() < checkpoint.size()) {
            return std::unexpected(
                Error{FailureKind::SchemaMismatch, "container_v2", "the segment of creatures and things is too short"});
        }
        // One of another Checkpoint is older: a version before 3.6.0 has saved into this container since, and kept it.
        if (std::equal(checkpoint.begin(), checkpoint.end(), bytes->begin())) {
            auto population = world::deserialize_population(std::span(*bytes).subspan(checkpoint.size()));
            if (!population) return std::unexpected(population.error());
            w_res->E.population = std::move(*population);
        }
    }
    w_res->flux_gate.restore_committed_ledger({}, 0u, w_res->Omega.now.ticks);
    if (has_flux_seg) {
        auto fl_res = read_flux_ledger_batch(wid);
        if (!fl_res) return std::unexpected(fl_res.error());
        // Animals that changed their level since the last step are booked anew, in receipts with ids of their own: the
        // revision is part of the id. They alone move biomass between two steps, and are no events in the world.
        const std::int64_t now = w_res->Omega.now.ticks;
        const auto since_last_step = std::ranges::count(*fl_res, now, &tx::FluxReceipt::tick);
        const bool only_levels = now == 0 && std::ranges::all_of(*fl_res, [](const tx::FluxReceipt& r) {
                                     return r.quantity == tx::ConservedQuantity::BiomassMg;
                                 });
        w_res->flux_gate.restore_committed_ledger(*fl_res, 1u + static_cast<std::uint64_t>(since_last_step), now);
        if (only_levels) w_res->level_bookings = w_res->flux_gate.revision();
        if (auto upgx = tx::serialize_upgx_batch(w_res->flux_gate.committed_receipts())) {
            w_res->last_upgx_batch = std::move(*upgx);
        }
    }

    // Hydrate compacted SBK3 DeltaArchive brick segments into World::V (§7.1)
    for (const auto& e : directory_) {
        if (e.segment_type != static_cast<std::uint32_t>(SegmentTypeV2::DeltaArchive)) continue;
        const StableId scope = decode_stable_id_le(e.scope_id);
        auto seg_res = read_segment(SegmentTypeV2::DeltaArchive, scope);
        if (!seg_res) return std::unexpected(seg_res.error());
        if (seg_res->size() >= 4u && std::memcmp(seg_res->data(), "SBK3", 4u) == 0) {
            auto vol_res = geometry::SparseChunkVolume::deserialize_compacted_bricks(*seg_res);
            if (!vol_res) return std::unexpected(vol_res.error());
            w_res->V.chunks[vol_res->first] = std::move(vol_res->second);
        }
    }
    return w_res;
}

Result<PlayerStateSnapshot> SaveContainer::load_player_state() const {
    if (!identity_valid_) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "container_v2", "world identity invalid"});
    }
    const WorldId wid = decode_stable_id_le(header_.world_id);
    auto ps_res = read_segment(SegmentTypeV2::PlayerState, wid);
    if (!ps_res) return std::unexpected(ps_res.error());
    auto ps = deserialize_player_state(*ps_res);
    if (!ps || entry_of(SegmentTypeV2::PlayMoment, wid) == nullptr) return ps;
    // Without it, or with one of another Checkpoint, the player goes on from the rest.
    const auto moment = read_segment(SegmentTypeV2::PlayMoment, wid);
    const auto world = read_segment(SegmentTypeV2::Checkpoint, wid);
    if (!moment || !world) return ps;
    const Blake3Hash checkpoint = blake3_hash(*world);
    if (moment->size() > checkpoint.size() && std::equal(checkpoint.begin(), checkpoint.end(), moment->begin()))
        ps->moment.assign(moment->begin() + static_cast<std::ptrdiff_t>(checkpoint.size()), moment->end());
    return ps;
}

Result<SuperblockPayloadV3> SaveContainer::append_flux_ledger_batch(StableId scope_id, std::uint64_t logical_sequence,
                                                                    std::span<const tx::FluxReceipt> receipts,
                                                                    CodecIdV3 codec) {
    auto upgx = tx::serialize_upgx_batch(receipts);
    if (!upgx) return std::unexpected(upgx.error());
    SegmentWriteSpec spec{};
    spec.segment_type = SegmentTypeV3::FluxLedgerArchive;
    spec.scope_id = scope_id;
    spec.logical_sequence = logical_sequence;
    spec.state_class = world::StateClass::Irreversible;
    spec.flags = 0u;
    spec.codec = codec;
    spec.raw_payload = std::move(*upgx);
    return commit_transaction({spec});
}

Result<std::vector<tx::FluxReceipt>> SaveContainer::read_flux_ledger_batch(StableId scope_id) const {
    auto seg = read_segment(SegmentTypeV3::FluxLedgerArchive, scope_id);
    if (!seg) return std::unexpected(seg.error());
    return tx::deserialize_upgx_batch(*seg, limits_.max_record_raw_bytes);
}

Result<SuperblockPayloadV3> SaveContainer::append_event_stub_batch(StableId scope_id, std::uint64_t logical_sequence,
                                                                   std::span<const world::EventStub> stubs,
                                                                   CodecIdV3 codec) {
    SegmentWriteSpec spec{};
    spec.segment_type = SegmentTypeV3::EventStubArchive;
    spec.scope_id = scope_id;
    spec.logical_sequence = logical_sequence;
    spec.state_class = world::StateClass::Irreversible;
    spec.flags = 0u;
    spec.codec = codec;
    spec.raw_payload = world::serialize_event_stub_batch(stubs);
    return commit_transaction({spec});
}

Result<std::vector<world::EventStub>> SaveContainer::read_event_stub_batch(StableId scope_id) const {
    auto seg = read_segment(SegmentTypeV3::EventStubArchive, scope_id);
    if (!seg) return std::unexpected(seg.error());
    return world::deserialize_event_stub_batch(*seg);
}

namespace {

std::filesystem::path default_migration_path(const std::filesystem::path& source_v2_path) {
    std::filesystem::path out = source_v2_path;
    if (out.extension() == ".islwe") {
        out.replace_extension(".v3.islwe");
    } else {
        out += ".v3.islwe";
    }
    return out;
}

} // namespace

Result<MigrationReport> migrate_v2_to_v3(const std::filesystem::path& source_v2_path,
                                         const std::filesystem::path& output_v3_path, const ParserLimits& limits) {
    std::error_code ec;
    const std::filesystem::path src_abs = std::filesystem::weakly_canonical(source_v2_path, ec);
    if (!std::filesystem::exists(source_v2_path, ec)) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "migrate_v2_to_v3", "source V2 container does not exist"});
    }
    std::filesystem::path dst_path = output_v3_path;
    if (dst_path.empty()) dst_path = default_migration_path(source_v2_path);
    const std::filesystem::path dst_abs = std::filesystem::weakly_canonical(dst_path, ec);
    if (src_abs == dst_abs || std::filesystem::equivalent(source_v2_path, dst_path, ec)) {
        return std::unexpected(Error{FailureKind::InputValidation, "migrate_v2_to_v3",
                                     "non-destructive V2->V3 migration refuses to overwrite source V2 file in place"});
    }

    RecoveryReport rep{};
    auto v2_res = SaveContainer::open_existing(source_v2_path, limits, &rep);
    if (!v2_res) return std::unexpected(v2_res.error());
    if (v2_res->header().container_version != kContainerVersionV2) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "migrate_v2_to_v3",
                                     "source container is not version 2 (found version " +
                                         std::to_string(v2_res->header().container_version) + ")"});
    }

    // Read V2 world state & pin exact generator_bundle_hash from the V2 container (§16.1.3 #5)
    auto world_res = v2_res->load_world_snapshot(true);
    if (!world_res) return std::unexpected(world_res.error());

    PlayerStateSnapshot ps_buf{};
    const PlayerStateSnapshot* ps_ptr = nullptr;
    auto ps_res = v2_res->load_player_state();
    if (ps_res) {
        ps_buf = *ps_res;
        ps_ptr = &ps_buf;
    }

    const FileHeaderV2& src_hdr = v2_res->header();
    const WorldId wid = decode_stable_id_le(src_hdr.world_id);
    Seed128 seed{};
    std::memcpy(seed.data(), src_hdr.master_seed, 16u);
    Blake3Hash cmh{}, gbh{};
    std::memcpy(cmh.data(), src_hdr.content_manifest_hash, 32u);
    std::memcpy(gbh.data(), src_hdr.generator_bundle_hash, 32u);
    if (is_all_zero_hash(gbh)) {
        gbh = frozen_v2_generator_bundle_hash();
    }

    std::filesystem::path tmp_dst = dst_path;
    tmp_dst += ".tmp";
    std::filesystem::remove(tmp_dst, ec);

    auto v3_res = SaveContainer::create_new(tmp_dst, wid, seed, cmh, gbh);
    if (!v3_res) return std::unexpected(v3_res.error());

    const std::uint32_t v3_flags = src_hdr.flags | kFileFlagMigratedFromV2;
    auto hdr_upd = v3_res->set_header_flags_and_generator(v3_flags, gbh);
    if (!hdr_upd) {
        std::filesystem::remove(tmp_dst, ec);
        return std::unexpected(hdr_upd.error());
    }

    auto snap_res = v3_res->save_world_snapshot(*world_res, false, ps_ptr);
    if (!snap_res) {
        std::filesystem::remove(tmp_dst, ec);
        return std::unexpected(snap_res.error());
    }

    // Migrate any V2 DeltaArchive segments (and invert BRK2 SDF sample polarity -> BRK3, §16.1.3 #5)
    std::vector<SegmentWriteSpec> migrated_deltas;
    for (const auto& e : v2_res->directory()) {
        if (e.segment_type != static_cast<std::uint32_t>(SegmentTypeV2::DeltaArchive)) continue;
        const StableId scope = decode_stable_id_le(e.scope_id);
        auto seg_res = v2_res->read_segment(SegmentTypeV2::DeltaArchive, scope);
        if (!seg_res) {
            std::filesystem::remove(tmp_dst, ec);
            return std::unexpected(seg_res.error());
        }
        SegmentWriteSpec ds{};
        ds.segment_type = SegmentTypeV3::DeltaArchive;
        ds.scope_id = scope;
        ds.logical_sequence = e.logical_sequence;
        ds.state_class = static_cast<world::StateClass>(e.state_class);
        ds.flags = e.flags | kFileFlagMigratedFromV2;
        ds.codec = CodecIdV3::ZstdFrame;
        if (seg_res->size() >= 8u && seg_res->data()[0] == 'B' && seg_res->data()[1] == 'R' &&
            seg_res->data()[2] == 'K' && seg_res->data()[3] == '2') {
            const std::uint32_t count = decode_u32_le(seg_res->data() + 4u);
            if (static_cast<std::uint64_t>(count) * 2ull + 8ull != seg_res->size()) {
                std::filesystem::remove(tmp_dst, ec);
                return std::unexpected(
                    Error{FailureKind::SchemaMismatch, "migrate_v2_to_v3", "corrupt BRK2 DeltaArchive length"});
            }
            std::vector<std::int16_t> samples(count);
            for (std::uint32_t i = 0; i < count; ++i) {
                const std::uint16_t raw_u =
                    static_cast<std::uint16_t>(decode_u16_le(seg_res->data() + 8u + static_cast<std::size_t>(i) * 2u));
                samples[i] = static_cast<std::int16_t>(raw_u);
            }
            migrate_v2_brick_samples_to_v3(samples);
            ds.raw_payload.reserve(8u + static_cast<std::size_t>(count) * 2u);
            ds.raw_payload.push_back(static_cast<std::uint8_t>('B'));
            ds.raw_payload.push_back(static_cast<std::uint8_t>('R'));
            ds.raw_payload.push_back(static_cast<std::uint8_t>('K'));
            ds.raw_payload.push_back(static_cast<std::uint8_t>('3'));
            append_u32_le(ds.raw_payload, count);
            for (std::int16_t s : samples) {
                append_u16_le(ds.raw_payload, static_cast<std::uint16_t>(s));
            }
        } else {
            ds.raw_payload = std::move(*seg_res);
        }
        migrated_deltas.push_back(std::move(ds));
    }
    if (!migrated_deltas.empty()) {
        auto d_sb = v3_res->commit_transaction(migrated_deltas);
        if (!d_sb) {
            std::filesystem::remove(tmp_dst, ec);
            return std::unexpected(d_sb.error());
        }
    }

    // Record immutable MigrationEpoch audit segment (§16.1.3 #5)
    JsonValue epoch = JsonValue::object();
    epoch["schema"] = "MIGE_V2_TO_V3";
    epoch["source_container_version"] = static_cast<std::int64_t>(src_hdr.container_version);
    epoch["target_container_version"] = static_cast<std::int64_t>(kContainerVersionV3);
    epoch["pinned_generator_bundle_hash"] = hex_encode(gbh);
    epoch["pre_migration_checkpoint_hash"] = hex_encode(v2_res->world_checkpoint_hash());
    epoch["post_migration_authoritative_hash"] = hex_encode(world_res->compute_authoritative_hash());
    epoch["migrated_player_state"] = (ps_ptr != nullptr);
    const std::string epoch_json = epoch.to_canonical_json();

    SegmentWriteSpec mig_seg{};
    mig_seg.segment_type = SegmentTypeV3::MigrationEpoch;
    mig_seg.scope_id = wid;
    mig_seg.logical_sequence = 1ull;
    mig_seg.state_class = world::StateClass::Irreversible;
    mig_seg.flags = kFileFlagMigratedFromV2;
    mig_seg.codec = CodecIdV3::ZstdFrame;
    mig_seg.raw_payload.assign(epoch_json.begin(), epoch_json.end());
    auto mig_sb = v3_res->commit_transaction({mig_seg});
    if (!mig_sb) {
        std::filesystem::remove(tmp_dst, ec);
        return std::unexpected(mig_sb.error());
    }

    if (!atomic_replace_file(tmp_dst, dst_path)) {
        std::filesystem::remove(tmp_dst, ec);
        return std::unexpected(
            Error{FailureKind::InternalInvariant, "migrate_v2_to_v3", "atomic rename to V3 output path failed"});
    }

    MigrationReport report{};
    report.source_v2_path = source_v2_path;
    report.output_v3_path = dst_path;
    report.world_id = wid;
    report.source_container_version = src_hdr.container_version;
    report.output_container_version = kContainerVersionV3;
    report.output_flags = v3_flags;
    report.migrated_player_state = (ps_ptr != nullptr);
    report.pinned_generator_bundle_hash = gbh;
    report.pre_migration_checkpoint_hash = v2_res->world_checkpoint_hash();
    report.post_migration_checkpoint_hash = v3_res->world_checkpoint_hash();
    report.post_migration_authoritative_hash = world_res->compute_authoritative_hash();
    return report;
}

namespace {

// Moves the file of an earlier migration to a free name next to it, because it can hold everything that was saved
// since. Returns an empty path when there is no such file.
Result<std::filesystem::path> set_aside_earlier_migration(const std::filesystem::path& migrated) {
    std::error_code ec;
    if (!std::filesystem::exists(migrated, ec) && !ec) return std::filesystem::path{};
    std::filesystem::path kept;
    for (int n = 1; !ec; ++n) {
        kept = migrated;
        kept.replace_extension();
        kept += ".old-" + std::to_string(n) + ".islwe";
        if (!std::filesystem::exists(kept, ec)) break;
    }
    if (!ec) std::filesystem::rename(migrated, kept, ec);
    if (ec) {
        return std::unexpected(Error{FailureKind::InputValidation, "open_or_migrate_world_container",
                                     "the world has to be converted again, but its earlier converted copy \"" +
                                         migrated.filename().string() +
                                         "\" could not be moved out of the way and is not replaced, because it can "
                                         "hold saved progress. Rename it and start again (" +
                                         ec.message() + ")"});
    }
    return kept;
}

} // namespace

Result<SaveContainer> open_or_migrate_world_container(const std::filesystem::path& path, const ParserLimits& limits,
                                                      RecoveryReport* report_out,
                                                      std::filesystem::path* migrated_out_path,
                                                      std::filesystem::path* kept_out_path) {
    if (migrated_out_path) migrated_out_path->clear();
    if (kept_out_path) kept_out_path->clear();
    auto sc_res = SaveContainer::open_existing(path, limits, report_out);
    if (!sc_res) return std::unexpected(sc_res.error());
    if (sc_res->header().container_version == kContainerVersionV2) {
        // The migrated file holds everything that was saved since. A damaged one may open, but not load.
        const std::filesystem::path migrated = default_migration_path(path);
        std::error_code v2_ec, v3_ec;
        const auto v2_time = std::filesystem::last_write_time(path, v2_ec);
        const auto v3_time = std::filesystem::last_write_time(migrated, v3_ec);
        if (!v2_ec && !v3_ec && v3_time >= v2_time) {
            auto earlier = SaveContainer::open_existing(migrated, limits, report_out);
            if (earlier && std::memcmp(earlier->header().world_id, sc_res->header().world_id, 16u) == 0 &&
                earlier->load_world_snapshot().has_value()) {
                if (migrated_out_path) *migrated_out_path = migrated;
                return earlier;
            }
        }
        const auto kept = set_aside_earlier_migration(migrated);
        if (!kept) return std::unexpected(kept.error());
        auto mig_res = migrate_v2_to_v3(path, {}, limits);
        if (!mig_res) {
            if (!kept->empty()) std::filesystem::rename(*kept, migrated, v3_ec);
            return std::unexpected(mig_res.error());
        }
        if (kept_out_path) *kept_out_path = *kept;
        if (migrated_out_path) *migrated_out_path = mig_res->output_v3_path;
        return SaveContainer::open_existing(mig_res->output_v3_path, limits, report_out);
    }
    return sc_res;
}

Result<BranchConflictInfo> detect_branch_conflict(const SaveContainer& primary, const SaveContainer& incoming) {
    BranchConflictInfo info{};
    const WorldId p_wid = decode_stable_id_le(primary.header().world_id);
    const WorldId i_wid = decode_stable_id_le(incoming.header().world_id);
    info.world_id = p_wid;
    info.same_world = (p_wid == i_wid) && !p_wid.is_null();
    std::memcpy(info.primary_tx_hash.data(), primary.active_superblock().committed_tx_hash, 32u);
    std::memcpy(info.incoming_tx_hash.data(), incoming.active_superblock().committed_tx_hash, 32u);

    if (auto pw = primary.load_world_snapshot(true)) {
        info.primary_branch_id = pw->Omega.branch_id;
    }
    if (auto iw = incoming.load_world_snapshot(true)) {
        info.incoming_branch_id = iw->Omega.branch_id;
    }

    info.divergent = info.same_world && ((info.primary_tx_hash != info.incoming_tx_hash) ||
                                         (info.primary_branch_id != info.incoming_branch_id) ||
                                         ((primary.header().flags & kFileFlagForkedBranch) != 0u) ||
                                         ((incoming.header().flags & kFileFlagForkedBranch) != 0u));
    return info;
}

Result<SaveContainer> fork_local_branch(const std::filesystem::path& source_v3_path,
                                        const std::filesystem::path& forked_v3_path, const ParserLimits& limits) {
    if (forked_v3_path.empty()) {
        return std::unexpected(Error{FailureKind::InputValidation, "fork_local_branch", "empty forked output path"});
    }
    std::error_code ec;
    if (!std::filesystem::exists(source_v3_path, ec)) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "fork_local_branch", "source V3 container does not exist"});
    }
    const std::filesystem::path src_abs = std::filesystem::weakly_canonical(source_v3_path, ec);
    const std::filesystem::path dst_abs = std::filesystem::weakly_canonical(forked_v3_path, ec);
    if (src_abs == dst_abs || std::filesystem::equivalent(source_v3_path, forked_v3_path, ec)) {
        return std::unexpected(Error{FailureKind::InputValidation, "fork_local_branch",
                                     "non-destructive branch fork refuses to overwrite source container"});
    }

    auto src_res = SaveContainer::open_existing(source_v3_path, limits);
    if (!src_res) return std::unexpected(src_res.error());
    if (src_res->header().container_version != kContainerVersionV3) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "fork_local_branch", "source container must be V3"});
    }

    auto world_res = src_res->load_world_snapshot(true);
    if (!world_res) return std::unexpected(world_res.error());

    PlayerStateSnapshot ps_buf{};
    const PlayerStateSnapshot* ps_ptr = nullptr;
    if (auto ps_res = src_res->load_player_state()) {
        ps_buf = *ps_res;
        ps_ptr = &ps_buf;
    }

    const FileHeaderV2& src_hdr = src_res->header();
    const WorldId wid = decode_stable_id_le(src_hdr.world_id);
    Seed128 seed{};
    std::memcpy(seed.data(), src_hdr.master_seed, 16u);
    Blake3Hash cmh{}, gbh{};
    std::memcpy(cmh.data(), src_hdr.content_manifest_hash, 32u);
    std::memcpy(gbh.data(), src_hdr.generator_bundle_hash, 32u);

    const WorldKey wk = derive_world_key(seed);
    std::vector<std::uint8_t> fork_ctx;
    fork_ctx.reserve(64u);
    fork_ctx.insert(fork_ctx.end(), src_res->active_superblock().committed_tx_hash,
                    src_res->active_superblock().committed_tx_hash + 32u);
    append_u64_le(fork_ctx, src_res->active_superblock().committed_tx_seq);
    append_stable_id_le(fork_ctx, world_res->Omega.branch_id);
    const Blake3Hash fork_digest = blake3_hash(fork_ctx);
    const std::uint64_t fork_ord = src_res->active_superblock().generation + 1ull;
    const BranchId prev_branch = world_res->Omega.branch_id;
    world_res->Omega.branch_id =
        derive_stable_id_v3(wk, "ISLWE/BRANCH-FORK/v3", 1u, std::span<const std::uint8_t, 16>(fork_digest.data(), 16u),
                            fork_ord, &world_res->id_registry);
    if (world_res->Omega.branch_id == prev_branch) {
        world_res->Omega.branch_id = derive_stable_id_v3(wk, "ISLWE/BRANCH-FORK/v3", 1u,
                                                         std::span<const std::uint8_t, 16>(fork_digest.data(), 16u),
                                                         fork_ord + 1ull, &world_res->id_registry);
    }

    std::filesystem::path tmp_dst = forked_v3_path;
    tmp_dst += ".tmp";
    std::filesystem::remove(tmp_dst, ec);

    auto forked_res = SaveContainer::create_new(tmp_dst, wid, seed, cmh, gbh);
    if (!forked_res) return std::unexpected(forked_res.error());

    auto hdr_upd = forked_res->set_header_flags_and_generator(src_hdr.flags | kFileFlagForkedBranch, gbh);
    if (!hdr_upd) {
        std::filesystem::remove(tmp_dst, ec);
        return std::unexpected(hdr_upd.error());
    }
    auto snap_res = forked_res->save_world_snapshot(*world_res, false, ps_ptr, OperatingProfile::ULive);
    if (!snap_res) {
        std::filesystem::remove(tmp_dst, ec);
        return std::unexpected(snap_res.error());
    }

    if (!atomic_replace_file(tmp_dst, forked_v3_path)) {
        std::filesystem::remove(tmp_dst, ec);
        return std::unexpected(
            Error{FailureKind::InternalInvariant, "fork_local_branch", "atomic rename to forked output failed"});
    }
    return SaveContainer::open_existing(forked_v3_path, limits);
}

} // namespace islwe::persistence
