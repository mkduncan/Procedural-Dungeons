#include "islwe/persistence/container_v2.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace islwe::persistence {

namespace {

inline std::uint64_t align8(std::uint64_t v) noexcept {
    return (v + 7ull) & ~7ull;
}

inline void flush_and_sync(std::FILE* fp) noexcept {
    if (!fp) return;
    std::fflush(fp);
#ifdef _WIN32
    (void)_commit(_fileno(fp));
#else
    (void)fsync(fileno(fp));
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

inline Result<FileHeaderV2> deserialize_header(std::span<const std::uint8_t> b) {
    if (b.size() < 192u) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "header too short", "container_v2"});
    }
    if (std::memcmp(b.data(), kFileMagicV2.data(), 8) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "bad magic", "container_v2"});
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

    if (h.container_version != kContainerVersionV2 || h.header_size != 192u || h.endian_marker != kEndianMarkerV2) {
        return std::unexpected(Error{FailureKind::SchemaFailure, "invalid header fields", "container_v2"});
    }
    for (std::uint8_t z : h.reserved) {
        if (z != 0u)
            return std::unexpected(Error{FailureKind::SchemaFailure, "non-zero reserved bytes", "container_v2"});
    }
    if (h.reserved_trailer != 0u) {
        return std::unexpected(Error{FailureKind::SchemaFailure, "non-zero reserved trailer", "container_v2"});
    }
    const std::uint32_t expected_crc = crc32c(b.subspan(0, 0x0B8));
    if (h.header_crc32c != expected_crc) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "header crc mismatch", "container_v2"});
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

inline Result<RecordHeaderV2> deserialize_record_header(std::span<const std::uint8_t> b) {
    if (b.size() < 64u) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "record header short", "container_v2"});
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

    if (r.record_magic != kRecordMagicV2 || r.header_bytes != 64u || r.schema_version != 1u) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "bad record header magic", "container_v2"});
    }
    if (r.record_type < 1u || r.record_type > 6u || r.codec_id > 2u) {
        return std::unexpected(Error{FailureKind::SchemaFailure, "bad record type or codec", "container_v2"});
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

inline Result<std::vector<DirectoryEntryV2>> deserialize_directory(std::span<const std::uint8_t> raw,
                                                                   const ParserLimits& limits) {
    if (raw.size() < 4u) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "directory short", "container_v2"});
    }
    const std::uint32_t count = decode_u32_le(raw.data());
    if (count > limits.max_directory_entries) {
        return std::unexpected(Error{FailureKind::ParserBoundFailure, "directory count exceeds limit", "container_v2"});
    }
    if (raw.size() != 4u + static_cast<std::size_t>(count) * 116u) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "directory size mismatch", "container_v2"});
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
            return std::unexpected(Error{FailureKind::SchemaFailure, "non-zero dir entry pad", "container_v2"});
        }
        e.flags = decode_u32_le(raw.data() + off + 0x50);
        std::memcpy(e.semantic_hash, raw.data() + off + 0x54, 32);
        off += 116u;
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
        return std::unexpected(Error{FailureKind::SchemaFailure, "superblock must be 128 bytes", "container_v2"});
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

inline Result<std::vector<std::uint8_t>> read_file_bytes(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return std::unexpected(Error{FailureKind::InputValidationFailure, "failed to open file", "container_v2"});
    }
    const auto sz = ifs.tellg();
    if (sz < 0) {
        return std::unexpected(Error{FailureKind::InternalInvariantFailure, "tellg failed", "container_v2"});
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (!data.empty() && !ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()))) {
        return std::unexpected(Error{FailureKind::InternalInvariantFailure, "read failed", "container_v2"});
    }
    return data;
}

struct DecodedRecord {
    RecordHeaderV2 header{};
    std::vector<std::uint8_t> raw_payload;
    Blake3Hash stored_hash{};
};

inline Result<DecodedRecord> read_and_verify_record(std::span<const std::uint8_t> file_bytes, std::uint64_t offset,
                                                    const ParserLimits& limits) {
    if ((offset & 7ull) != 0ull || offset + 64u > file_bytes.size()) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "record offset invalid", "container_v2"});
    }
    auto rh = deserialize_record_header(file_bytes.subspan(static_cast<std::size_t>(offset), 64u));
    if (!rh) return std::unexpected(rh.error());
    if (rh->raw_bytes > limits.max_record_raw_bytes) {
        return std::unexpected(Error{FailureKind::ParserBoundFailure, "record raw_bytes limit", "container_v2"});
    }
    if (offset + 64u + rh->payload_bytes > file_bytes.size()) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "record payload truncated", "container_v2"});
    }
    const auto stored =
        file_bytes.subspan(static_cast<std::size_t>(offset + 64u), static_cast<std::size_t>(rh->payload_bytes));
    if (crc32c(stored) != rh->payload_crc32c) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "record payload crc mismatch", "container_v2"});
    }
    const Blake3Hash h = blake3_hash(stored);
    if (std::memcmp(h.data(), rh->payload_hash_prefix, 16u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "record blake3 prefix mismatch", "container_v2"});
    }

    DecodedRecord out{};
    out.header = *rh;
    out.stored_hash = h;
    const auto codec = static_cast<CodecIdV2>(rh->codec_id);
    if (codec == CodecIdV2::None) {
        if (rh->payload_bytes != rh->raw_bytes) {
            return std::unexpected(Error{FailureKind::ChecksumFailure, "uncompressed size mismatch", "container_v2"});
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
    } else {
        return std::unexpected(Error{FailureKind::SchemaFailure, "unknown codec_id", "container_v2"});
    }
    return out;
}

inline Result<std::pair<std::uint64_t, std::uint64_t>>
append_record_to_file(std::FILE* fp, std::uint64_t& cur_offset, RecordTypeV2 type, std::uint64_t record_seq,
                      std::uint32_t flags, CodecIdV2 codec, std::span<const std::uint8_t> raw_payload,
                      Blake3Hash* stored_hash_out = nullptr) {
    std::vector<std::uint8_t> stored;
    if (codec == CodecIdV2::None) {
        stored.assign(raw_payload.begin(), raw_payload.end());
    } else if (codec == CodecIdV2::LzBlock) {
        stored = lz_block_compress(raw_payload);
    } else {
        stored = framed_lz_block_compress(raw_payload);
    }

    const Blake3Hash h = blake3_hash(stored);
    if (stored_hash_out) *stored_hash_out = h;

    RecordHeaderV2 rh{};
    rh.record_magic = kRecordMagicV2;
    rh.record_type = static_cast<std::uint16_t>(type);
    rh.header_bytes = 64u;
    rh.schema_version = 1u;
    rh.flags = flags;
    rh.record_sequence = record_seq;
    rh.payload_bytes = static_cast<std::uint64_t>(stored.size());
    rh.raw_bytes = static_cast<std::uint64_t>(raw_payload.size());
    rh.codec_id = static_cast<std::uint32_t>(codec);
    rh.payload_crc32c = crc32c(stored);
    std::memcpy(rh.payload_hash_prefix, h.data(), 16u);

    const std::uint64_t start_off = align8(cur_offset);
    if (start_off > cur_offset) {
        std::uint8_t zeros[8]{};
        const std::size_t pad = static_cast<std::size_t>(start_off - cur_offset);
        if (std::fwrite(zeros, 1, pad, fp) != pad) {
            return std::unexpected(Error{FailureKind::InternalInvariantFailure, "pad write failed", "container_v2"});
        }
        cur_offset = start_off;
    }

    const auto hdr_bytes = serialize_record_header(rh);
    if (std::fwrite(hdr_bytes.data(), 1, hdr_bytes.size(), fp) != hdr_bytes.size()) {
        return std::unexpected(
            Error{FailureKind::InternalInvariantFailure, "record header write failed", "container_v2"});
    }
    if (!stored.empty() && std::fwrite(stored.data(), 1, stored.size(), fp) != stored.size()) {
        return std::unexpected(
            Error{FailureKind::InternalInvariantFailure, "record payload write failed", "container_v2"});
    }
    const std::uint64_t unpadded_len = 64ull + static_cast<std::uint64_t>(stored.size());
    cur_offset += unpadded_len;

    const std::uint64_t aligned_end = align8(cur_offset);
    if (aligned_end > cur_offset) {
        std::uint8_t zeros[8]{};
        const std::size_t pad = static_cast<std::size_t>(aligned_end - cur_offset);
        if (std::fwrite(zeros, 1, pad, fp) != pad) {
            return std::unexpected(
                Error{FailureKind::InternalInvariantFailure, "tail pad write failed", "container_v2"});
        }
        cur_offset = aligned_end;
    }
    return std::make_pair(start_off, unpadded_len);
}

inline Result<std::pair<SuperblockPayloadV2, std::vector<DirectoryEntryV2>>>
validate_superblock_at(std::span<const std::uint8_t> file_bytes, std::uint64_t sb_offset, const ParserLimits& limits) {
    auto sb_rec = read_and_verify_record(file_bytes, sb_offset, limits);
    if (!sb_rec) return std::unexpected(sb_rec.error());
    if (sb_rec->header.record_type != static_cast<std::uint16_t>(RecordTypeV2::Superblock)) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "not a superblock record", "container_v2"});
    }
    auto sb = deserialize_superblock(sb_rec->raw_payload);
    if (!sb) return std::unexpected(sb.error());

    auto dir_rec = read_and_verify_record(file_bytes, sb->directory_record_offset, limits);
    if (!dir_rec) return std::unexpected(dir_rec.error());
    if (dir_rec->header.record_type != static_cast<std::uint16_t>(RecordTypeV2::Directory)) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "directory pointer invalid", "container_v2"});
    }
    const Blake3Hash dir_hash = blake3_hash(dir_rec->raw_payload);
    if (std::memcmp(dir_hash.data(), sb->directory_hash, 32u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "directory hash mismatch", "container_v2"});
    }
    auto dir = deserialize_directory(dir_rec->raw_payload, limits);
    if (!dir) return std::unexpected(dir.error());

    const Blake3Hash chk_hash = SaveContainer::compute_world_checkpoint_hash(*dir);
    if (std::memcmp(chk_hash.data(), sb->world_checkpoint_hash, 32u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "checkpoint hash mismatch", "container_v2"});
    }
    return std::make_pair(*sb, std::move(*dir));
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

Result<SaveContainer> SaveContainer::create_new(const std::filesystem::path& path, WorldId world_id,
                                                const Seed128& master_seed, const Blake3Hash& content_manifest_hash,
                                                const Blake3Hash& generator_bundle_hash) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    SaveContainer sc{};
    sc.path_ = path;
    std::memcpy(sc.header_.magic, kFileMagicV2.data(), 8u);
    sc.header_.container_version = kContainerVersionV2;
    sc.header_.header_size = 192u;
    sc.header_.flags = 0u;
    sc.header_.endian_marker = kEndianMarkerV2;
    encode_stable_id_le(sc.header_.world_id, world_id);
    std::memcpy(sc.header_.master_seed, master_seed.data(), 16u);
    std::memcpy(sc.header_.content_manifest_hash, content_manifest_hash.data(), 32u);
    std::memcpy(sc.header_.generator_bundle_hash, generator_bundle_hash.data(), 32u);
    sc.header_.superblock_a_offset = 0ull;
    sc.header_.superblock_a_generation = 0ull;
    sc.header_.superblock_b_offset = 0ull;
    sc.header_.superblock_b_generation = 0ull;
    std::memset(sc.header_.reserved, 0, 32u);
    sc.header_.reserved_trailer = 0u;

    const auto hdr_bytes = serialize_header(sc.header_);
    sc.header_.header_crc32c = decode_u32_le(hdr_bytes.data() + 0x0B8);

    std::FILE* fp = std::fopen(path.string().c_str(), "wb");
    if (!fp) {
        return std::unexpected(Error{FailureKind::InternalInvariantFailure, "cannot create save file", "container_v2"});
    }
    const bool ok = (std::fwrite(hdr_bytes.data(), 1, hdr_bytes.size(), fp) == hdr_bytes.size());
    flush_and_sync(fp);
    std::fclose(fp);
    if (!ok) {
        return std::unexpected(Error{FailureKind::InternalInvariantFailure, "header write failed", "container_v2"});
    }
    return sc;
}

Result<SaveContainer> SaveContainer::open_existing(const std::filesystem::path& path, const ParserLimits& limits,
                                                   RecoveryReport* report_out) {
    auto bytes_res = read_file_bytes(path);
    if (!bytes_res) return std::unexpected(bytes_res.error());
    const auto& bytes = *bytes_res;
    if (bytes.size() < 192u) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "file smaller than 192B header", "container_v2"});
    }

    SaveContainer sc{};
    sc.path_ = path;
    sc.limits_ = limits;

    RecoveryReport rep{};
    auto hdr_res = deserialize_header(bytes);
    bool have_valid_sb = false;

    if (hdr_res) {
        sc.header_ = *hdr_res;
        // Try both superblock slots, preferring higher valid generation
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
            auto val = validate_superblock_at(bytes, c.off, limits);
            if (val) {
                sc.active_sb_ = val->first;
                sc.directory_ = std::move(val->second);
                sc.active_sb_offset_ = c.off;
                have_valid_sb = true;
                break;
            }
        }
        // Empty freshly created file (no commits yet)
        if (!have_valid_sb && sc.header_.superblock_a_offset == 0 && sc.header_.superblock_b_offset == 0 &&
            bytes.size() == 192u) {
            have_valid_sb = true;
        }
    }

    // Reverse scan from EOF on 8-byte boundaries for valid "IWR2" Superblock records (§12.2).
    // Runs BOTH when the 192B header is corrupt (Phase 6 torn write) AND whenever trailing bytes
    // after the header's best superblock may hold a newer durable Phase 5 superblock.
    const bool may_have_newer_tail_sb = (!have_valid_sb && bytes.size() >= 192u + 64u + 128u) ||
                                        (have_valid_sb && sc.active_sb_offset_ + 64u + 128u + 8u <= bytes.size());

    if (may_have_newer_tail_sb && bytes.size() >= 192u + 64u + 128u) {
        std::uint64_t best_gen = have_valid_sb ? sc.active_sb_.generation : 0ull;
        std::uint64_t best_off = have_valid_sb ? sc.active_sb_offset_ : 0ull;
        SuperblockPayloadV2 best_sb{};
        std::vector<DirectoryEntryV2> best_dir;
        bool found_better = false;

        const std::uint64_t stop_off = have_valid_sb ? (sc.active_sb_offset_ + 8ull) : 192ull;
        const std::uint64_t max_off =
            align8(bytes.size() - 64u) - ((align8(bytes.size() - 64u) > bytes.size() - 64u) ? 8ull : 0ull);
        for (std::uint64_t off = max_off; off >= stop_off;) {
            if (decode_u32_le(bytes.data() + off) == kRecordMagicV2 &&
                decode_u16_le(bytes.data() + off + 4) == static_cast<std::uint16_t>(RecordTypeV2::Superblock)) {
                auto val = validate_superblock_at(bytes, off, limits);
                if (val && ((!have_valid_sb && !found_better) || val->first.generation > best_gen)) {
                    best_gen = val->first.generation;
                    best_off = off;
                    best_sb = val->first;
                    best_dir = std::move(val->second);
                    found_better = true;
                }
            }
            if (off < stop_off + 8ull) break;
            off -= 8ull;
        }

        if (found_better) {
            sc.active_sb_ = best_sb;
            sc.directory_ = std::move(best_dir);
            sc.active_sb_offset_ = best_off;
            rep.recovered_via_reverse_scan = true;
            have_valid_sb = true;
            if (!hdr_res) {
                // Reconstruct valid header metadata if header was torn
                std::memcpy(sc.header_.magic, kFileMagicV2.data(), 8u);
                sc.header_.container_version = kContainerVersionV2;
                sc.header_.header_size = 192u;
                sc.header_.endian_marker = kEndianMarkerV2;
                sc.header_.superblock_a_offset = best_off;
                sc.header_.superblock_a_generation = best_gen;
                std::memset(sc.header_.reserved, 0, 32u);
                sc.header_.reserved_trailer = 0u;
                const auto hb = serialize_header(sc.header_);
                sc.header_.header_crc32c = decode_u32_le(hb.data() + 0x0B8);
            }
        }
    }

    if (!have_valid_sb) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "no valid superblock found", "container_v2"});
    }

    // Track next record & tx sequence
    sc.next_tx_seq_ = sc.active_sb_.committed_tx_seq + 1ull;
    sc.next_record_seq_ = (sc.active_sb_.generation + 1ull) * 1024ull;

    rep.active_generation = sc.active_sb_.generation;
    rep.active_superblock_offset = sc.active_sb_offset_;
    rep.world_checkpoint_hash = sc.world_checkpoint_hash();
    rep.live_segment_count = sc.directory_.size();
    if (report_out) *report_out = rep;
    return sc;
}

Result<SuperblockPayloadV2> SaveContainer::commit_transaction(const std::vector<SegmentWriteSpec>& segments,
                                                              int fault_after_phase) {
    std::FILE* fp = std::fopen(path_.string().c_str(), "r+b");
    if (!fp) {
        return std::unexpected(
            Error{FailureKind::InternalInvariantFailure, "cannot open container for write", "container_v2"});
    }
    std::fseek(fp, 0, SEEK_END);
    std::uint64_t cur_off = static_cast<std::uint64_t>(std::ftell(fp));
    if (cur_off < 192ull) cur_off = 192ull;

    const std::uint64_t tx_seq = next_tx_seq_++;
    std::vector<std::uint8_t> tx_begin_raw(16u, 0u);
    encode_u64_le(tx_begin_raw.data(), tx_seq);
    encode_u64_le(tx_begin_raw.data() + 8, static_cast<std::uint64_t>(segments.size()));

    // Phase 1: TxBegin
    auto r_begin = append_record_to_file(fp, cur_off, RecordTypeV2::TxBegin, next_record_seq_++, 0u, CodecIdV2::None,
                                         tx_begin_raw);
    if (!r_begin) {
        std::fclose(fp);
        return std::unexpected(r_begin.error());
    }
    if (fault_after_phase == 1) {
        std::fflush(fp);
        std::fclose(fp);
        return active_sb_;
    }

    // Phase 2: Segments
    std::vector<DirectoryEntryV2> next_dir = directory_;
    std::vector<std::uint8_t> tx_hash_accum;
    append_u64_le(tx_hash_accum, tx_seq);

    for (const auto& seg : segments) {
        Blake3Hash stored_hash{};
        auto r_seg = append_record_to_file(fp, cur_off, RecordTypeV2::Segment, next_record_seq_++, seg.flags, seg.codec,
                                           seg.raw_payload, &stored_hash);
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

        // Replace existing entry with same (segment_type, scope_id) or append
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
        std::fflush(fp);
        std::fclose(fp);
        return active_sb_;
    }

    // Phase 3: TxCommit
    const Blake3Hash tx_hash = blake3_hash(tx_hash_accum);
    std::vector<std::uint8_t> tx_commit_raw(40u, 0u);
    encode_u64_le(tx_commit_raw.data(), tx_seq);
    std::memcpy(tx_commit_raw.data() + 8, tx_hash.data(), 32u);
    auto r_commit = append_record_to_file(fp, cur_off, RecordTypeV2::TxCommit, next_record_seq_++, 0u, CodecIdV2::None,
                                          tx_commit_raw);
    if (!r_commit) {
        std::fclose(fp);
        return std::unexpected(r_commit.error());
    }
    if (fault_after_phase == 3) {
        std::fflush(fp);
        std::fclose(fp);
        return active_sb_;
    }

    // Phase 4: Directory
    const std::vector<std::uint8_t> dir_raw = serialize_directory(next_dir);
    const Blake3Hash dir_hash = blake3_hash(dir_raw);
    auto r_dir = append_record_to_file(fp, cur_off, RecordTypeV2::Directory, next_record_seq_++, 0u,
                                       CodecIdV2::FramedLzBlock, dir_raw);
    if (!r_dir) {
        std::fclose(fp);
        return std::unexpected(r_dir.error());
    }
    if (fault_after_phase == 4) {
        std::fflush(fp);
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
    auto r_sb =
        append_record_to_file(fp, cur_off, RecordTypeV2::Superblock, next_record_seq_++, 0u, CodecIdV2::None, sb_raw);
    if (!r_sb) {
        std::fclose(fp);
        return std::unexpected(r_sb.error());
    }
    flush_and_sync(fp);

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
        std::fseek(fp, 0, SEEK_SET);
        (void)std::fwrite(hdr_bytes.data(), 1, hdr_bytes.size(), fp);
        flush_and_sync(fp);
        std::fclose(fp);
        return sb;
    }

    std::fseek(fp, 0, SEEK_SET);
    const bool hdr_ok = (std::fwrite(hdr_bytes.data(), 1, hdr_bytes.size(), fp) == hdr_bytes.size());
    flush_and_sync(fp);
    std::fclose(fp);
    if (!hdr_ok) {
        return std::unexpected(
            Error{FailureKind::InternalInvariantFailure, "header update write failed", "container_v2"});
    }

    header_ = next_hdr;
    active_sb_ = sb;
    active_sb_offset_ = r_sb->first;
    directory_ = std::move(next_dir);
    return sb;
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
    directory_ = std::move(filtered);
    // Commit empty segment list so updated Directory + Superblock are persisted with identical world_checkpoint_hash
    return commit_transaction({});
}

Result<SuperblockPayloadV2> SaveContainer::compact() {
    auto all_live = read_all_live_segments();
    if (!all_live) return std::unexpected(all_live.error());

    std::filesystem::path tmp_path = path_;
    tmp_path += ".tmp";

    WorldId wid = decode_stable_id_le(header_.world_id);
    Seed128 seed{};
    std::memcpy(seed.data(), header_.master_seed, 16u);
    Blake3Hash cmh{}, gbh{};
    std::memcpy(cmh.data(), header_.content_manifest_hash, 32u);
    std::memcpy(gbh.data(), header_.generator_bundle_hash, 32u);

    auto fresh = SaveContainer::create_new(tmp_path, wid, seed, cmh, gbh);
    if (!fresh) return std::unexpected(fresh.error());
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
        sp.codec = CodecIdV2::FramedLzBlock;
        sp.raw_payload = std::move(ls.raw_payload);
        specs.push_back(std::move(sp));
    }

    auto sb_res = fresh->commit_transaction(specs);
    if (!sb_res) {
        std::error_code ec;
        std::filesystem::remove(tmp_path, ec);
        return std::unexpected(sb_res.error());
    }

    // Atomic file replacement
    std::error_code ec;
    std::filesystem::rename(tmp_path, path_, ec);
    if (ec) {
        std::filesystem::remove(path_, ec);
        ec.clear();
        std::filesystem::rename(tmp_path, path_, ec);
        if (ec) {
            return std::unexpected(
                Error{FailureKind::InternalInvariantFailure, "atomic compact rename failed", "container_v2"});
        }
    }

    header_ = fresh->header_;
    active_sb_ = fresh->active_sb_;
    active_sb_offset_ = fresh->active_sb_offset_;
    directory_ = std::move(fresh->directory_);
    next_tx_seq_ = fresh->next_tx_seq_;
    next_record_seq_ = fresh->next_record_seq_;
    return active_sb_;
}

Result<std::vector<std::uint8_t>> SaveContainer::read_segment(SegmentTypeV2 type, StableId scope_id) const {
    std::uint8_t sid_bytes[16];
    encode_stable_id_le(sid_bytes, scope_id);
    const DirectoryEntryV2* target = nullptr;
    for (const auto& e : directory_) {
        if (e.segment_type == static_cast<std::uint32_t>(type) && std::memcmp(e.scope_id, sid_bytes, 16u) == 0) {
            target = &e;
            break;
        }
    }
    if (!target) {
        return std::unexpected(Error{FailureKind::InputValidationFailure, "segment not found", "container_v2"});
    }
    auto bytes_res = read_file_bytes(path_);
    if (!bytes_res) return std::unexpected(bytes_res.error());
    auto rec = read_and_verify_record(*bytes_res, target->record_offset, limits_);
    if (!rec) return std::unexpected(rec.error());
    if (std::memcmp(rec->stored_hash.data(), target->payload_hash, 32u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "segment stored hash mismatch", "container_v2"});
    }
    return rec->raw_payload;
}

Result<std::vector<LoadedSegment>> SaveContainer::read_all_live_segments() const {
    auto bytes_res = read_file_bytes(path_);
    if (!bytes_res) return std::unexpected(bytes_res.error());
    std::vector<LoadedSegment> out;
    out.reserve(directory_.size());
    for (const auto& e : directory_) {
        auto rec = read_and_verify_record(*bytes_res, e.record_offset, limits_);
        if (!rec) return std::unexpected(rec.error());
        out.push_back(LoadedSegment{e, std::move(rec->raw_payload)});
    }
    return out;
}

namespace {

void append_str_le(std::vector<std::uint8_t>& out, const std::string& s) {
    append_u32_le(out, static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

struct BinReader {
    std::span<const std::uint8_t> buf;
    std::size_t pos{0};

    bool read_u8(std::uint8_t& v) noexcept {
        if (pos + 1 > buf.size()) return false;
        v = buf[pos++];
        return true;
    }
    bool read_u16(std::uint16_t& v) noexcept {
        if (pos + 2 > buf.size()) return false;
        v = decode_u16_le(buf.data() + pos);
        pos += 2;
        return true;
    }
    bool read_u32(std::uint32_t& v) noexcept {
        if (pos + 4 > buf.size()) return false;
        v = decode_u32_le(buf.data() + pos);
        pos += 4;
        return true;
    }
    bool read_i32(std::int32_t& v) noexcept {
        if (pos + 4 > buf.size()) return false;
        v = decode_i32_le(buf.data() + pos);
        pos += 4;
        return true;
    }
    bool read_u64(std::uint64_t& v) noexcept {
        if (pos + 8 > buf.size()) return false;
        v = decode_u64_le(buf.data() + pos);
        pos += 8;
        return true;
    }
    bool read_i64(std::int64_t& v) noexcept {
        if (pos + 8 > buf.size()) return false;
        v = decode_i64_le(buf.data() + pos);
        pos += 8;
        return true;
    }
    bool read_id(StableId& id) noexcept {
        if (pos + 16 > buf.size()) return false;
        id = decode_stable_id_le(buf.data() + pos);
        pos += 16;
        return true;
    }
    bool read_str(std::string& s, std::size_t max_len = 65536u) {
        std::uint32_t len = 0;
        if (!read_u32(len) || len > max_len || pos + len > buf.size()) return false;
        s.assign(reinterpret_cast<const char*>(buf.data() + pos), len);
        pos += len;
        return true;
    }
};

std::vector<std::uint8_t> serialize_authoritative_channels(const world::World& w) {
    std::vector<std::uint8_t> b;
    b.reserve(8192);
    append_u32_le(b, 0x574C4432u); // "WLD2" binary world state magic
    append_str_le(b, w.Omega.rules.identity.preset_id);
    append_u32_le(b, w.Omega.rules.identity.generator_epoch);
    append_u32_le(b, w.Omega.rules.identity.history_years);
    append_i32_le(b, w.Omega.rules.identity.geothermal_bias_mK_per_m);
    append_u16_le(b, w.Omega.rules.identity.karst_solubility_scale_u16);
    append_u16_le(b, w.Omega.rules.identity.ore_richness_u16);
    append_u32_le(b, w.Omega.rules.gameplay.fixed_step_ms);
    append_u16_le(b, w.Omega.rules.gameplay.hazard_lethality_u16);
    append_u16_le(b, w.Omega.rules.gameplay.gas_emission_scale_u16);
    append_u16_le(b, w.Omega.rules.gameplay.seismic_rate_u16);
    b.push_back(w.Omega.rules.gameplay.enable_firedamp_deflagration ? 1u : 0u);
    b.push_back(w.Omega.rules.gameplay.enable_silt_out ? 1u : 0u);
    b.push_back(w.Omega.rules.gameplay.enable_rescue_expeditions ? 1u : 0u);
    append_i64_le(b, w.Omega.now.ticks);

    // Hcal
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
        b.push_back(static_cast<std::uint8_t>((ch.sealed ? 1u : 0u) | (ch.vented ? 2u : 0u) |
                                              (ch.exposes_sulfide ? 4u : 0u) | (ch.exposes_coal ? 8u : 0u)));
        for (int z = 0; z < 3; ++z)
            for (int s = 0; s < 8; ++s)
                append_i64_le(b, ch.gas_umol[z][s]);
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

    // E (Entities)
    append_u64_le(b, w.E.entities.size());
    for (const auto& e : w.E.entities) {
        append_stable_id_le(b, e.id);
        b.push_back(static_cast<std::uint8_t>(e.kind));
        append_str_le(b, e.tag);
        append_i64_le(b, e.pos.x_mm);
        append_i64_le(b, e.pos.y_mm);
        append_i64_le(b, e.pos.z_mm);
        b.push_back(e.posture);
        append_i32_le(b, e.health_hp);
        append_i32_le(b, e.pulmonary_o2_ms);
        append_i64_le(b, e.credits);
    }

    // Theta (History + Artifacts)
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
    }

    // Kappa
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
            b.push_back(mp.contains_outdated_drift ? 1u : 0u);
        }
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
    }
    append_i64_le(b, w.Xi.total_crafted_recipes);

    // Sigma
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
        append_i64_le(b, ex.departed_at.ticks);
        append_i64_le(b, ex.expected_return.ticks);
        append_i64_le(b, ex.grace_ticks);
        b.push_back(static_cast<std::uint8_t>((ex.trapped ? 1u : 0u) | (ex.returned ? 2u : 0u) |
                                              (ex.rescue_dispatched ? 4u : 0u)));
        append_stable_id_le(b, ex.rescue_charter_id);
    }

    // Rho
    append_u64_le(b, w.Rho.spans.size());
    for (const auto& sp : w.Rho.spans) {
        append_stable_id_le(b, sp.id);
        append_i64_le(b, sp.chunk.x);
        append_i64_le(b, sp.chunk.y);
        append_i64_le(b, sp.chunk.z);
        append_i64_le(b, sp.safety_factor_q16);
        b.push_back(sp.collapsed ? 1u : 0u);
        append_i32_le(b, sp.iron_corrosion_u16);
    }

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

    return b;
}

Result<world::World> deserialize_authoritative_channels(const Seed128& seed, std::span<const std::uint8_t> raw) {
    BinReader rd{raw, 0};
    std::uint32_t magic = 0;
    if (!rd.read_u32(magic) || magic != 0x574C4432u) {
        return std::unexpected(Error{FailureKind::SchemaFailure, "invalid WLD2 checkpoint magic", "container_v2"});
    }
    std::string preset;
    if (!rd.read_str(preset, 128u)) {
        return std::unexpected(Error{FailureKind::SchemaFailure, "corrupt preset_id", "container_v2"});
    }
    auto rules = config::resolve_rule_stack(config::is_valid_rule_preset(preset) ? preset : "default", seed);
    if (!rules) return std::unexpected(rules.error());

    std::uint8_t b0 = 0, b1 = 0, b2 = 0;
    if (!rd.read_u32(rules->identity.generator_epoch) || !rd.read_u32(rules->identity.history_years) ||
        !rd.read_i32(rules->identity.geothermal_bias_mK_per_m) ||
        !rd.read_u16(rules->identity.karst_solubility_scale_u16) || !rd.read_u16(rules->identity.ore_richness_u16) ||
        !rd.read_u32(rules->gameplay.fixed_step_ms) || !rd.read_u16(rules->gameplay.hazard_lethality_u16) ||
        !rd.read_u16(rules->gameplay.gas_emission_scale_u16) || !rd.read_u16(rules->gameplay.seismic_rate_u16) ||
        !rd.read_u8(b0) || !rd.read_u8(b1) || !rd.read_u8(b2)) {
        return std::unexpected(Error{FailureKind::SchemaFailure, "truncated rules", "container_v2"});
    }
    rules->gameplay.enable_firedamp_deflagration = (b0 != 0);
    rules->gameplay.enable_silt_out = (b1 != 0);
    rules->gameplay.enable_rescue_expeditions = (b2 != 0);
    config::recompute_hashes(*rules);

    world::World w = world::World::create(seed, *rules);
    if (!rd.read_i64(w.Omega.now.ticks)) {
        return std::unexpected(Error{FailureKind::SchemaFailure, "truncated ticks", "container_v2"});
    }

    auto fail = []() {
        return std::unexpected(Error{FailureKind::SchemaFailure, "truncated WLD2 payload", "container_v2"});
    };

    // Hcal
    std::uint64_t n = 0;
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.Hcal.chambers.resize(static_cast<std::size_t>(n));
    for (auto& ch : w.Hcal.chambers) {
        std::uint8_t fl = 0;
        if (!rd.read_id(ch.id) || !rd.read_i64(ch.chunk.x) || !rd.read_i64(ch.chunk.y) || !rd.read_i64(ch.chunk.z) ||
            !rd.read_i64(ch.floor_y_mm) || !rd.read_i64(ch.ceil_y_mm) || !rd.read_i64(ch.capacity_mL) ||
            !rd.read_i64(ch.water_mL) || !rd.read_i32(ch.pH_q8) || !rd.read_i32(ch.temperature_mK) ||
            !rd.read_i32(ch.pressure_Pa) || !rd.read_i32(ch.silt_turbidity_q16) || !rd.read_u8(fl))
            return fail();
        ch.sealed = (fl & 1u) != 0;
        ch.vented = (fl & 2u) != 0;
        ch.exposes_sulfide = (fl & 4u) != 0;
        ch.exposes_coal = (fl & 8u) != 0;
        for (int z = 0; z < 3; ++z)
            for (int s = 0; s < 8; ++s)
                if (!rd.read_i64(ch.gas_umol[z][s])) return fail();
    }
    if (!rd.read_i64(w.Hcal.barometric_phase_ticks) || !rd.read_i64(w.Hcal.conserved_vapor_sink_mL) ||
        !rd.read_i64(w.Hcal.conserved_co2_sink_g))
        return fail();

    // Dcal
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    for (std::uint64_t i = 0; i < n; ++i) {
        ChunkCoord3D cc{};
        std::uint64_t ne = 0;
        if (!rd.read_i64(cc.x) || !rd.read_i64(cc.y) || !rd.read_i64(cc.z) || !rd.read_u64(ne) || ne > 1'000'000ull)
            return fail();
        auto& vec = w.Dcal.sdf_edits[cc];
        vec.resize(static_cast<std::size_t>(ne));
        for (auto& e : vec) {
            std::uint8_t k = 0;
            if (!rd.read_u8(k) || !rd.read_i64(e.local_center_mm.x) || !rd.read_i64(e.local_center_mm.y) ||
                !rd.read_i64(e.local_center_mm.z) || !rd.read_i64(e.half_extents_mm.x) ||
                !rd.read_i64(e.half_extents_mm.y) || !rd.read_i64(e.half_extents_mm.z) || !rd.read_i32(e.radius_mm) ||
                !rd.read_u16(e.mat_id) || !rd.read_u32(e.flags) || !rd.read_i64(e.tick))
                return fail();
            e.kind = static_cast<geometry::SdfEditKind>(k);
        }
    }
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.Dcal.chalk_blazes.resize(static_cast<std::size_t>(n));
    for (auto& cb : w.Dcal.chalk_blazes) {
        if (!rd.read_id(cb.id) || !rd.read_i64(cb.chunk.x) || !rd.read_i64(cb.chunk.y) || !rd.read_i64(cb.chunk.z) ||
            !rd.read_i64(cb.local_mm.x) || !rd.read_i64(cb.local_mm.y) || !rd.read_i64(cb.local_mm.z) ||
            !rd.read_str(cb.symbol) || !rd.read_i64(cb.tick))
            return fail();
    }
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.Dcal.guidelines.resize(static_cast<std::size_t>(n));
    for (auto& gl : w.Dcal.guidelines) {
        if (!rd.read_id(gl.id) || !rd.read_i64(gl.start_mm.x) || !rd.read_i64(gl.start_mm.y) ||
            !rd.read_i64(gl.start_mm.z) || !rd.read_i64(gl.end_mm.x) || !rd.read_i64(gl.end_mm.y) ||
            !rd.read_i64(gl.end_mm.z) || !rd.read_i32(gl.length_mm))
            return fail();
    }

    // A
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.A.anchors.resize(static_cast<std::size_t>(n));
    for (auto& a : w.A.anchors) {
        if (!rd.read_id(a.id) || !rd.read_str(a.kind) || !rd.read_i64(a.bounds.min.x) || !rd.read_i64(a.bounds.min.y) ||
            !rd.read_i64(a.bounds.min.z) || !rd.read_i64(a.bounds.max.x) || !rd.read_i64(a.bounds.max.y) ||
            !rd.read_i64(a.bounds.max.z) || !rd.read_u32(a.priority))
            return fail();
    }

    // E
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.E.entities.resize(static_cast<std::size_t>(n));
    for (auto& e : w.E.entities) {
        std::uint8_t k = 0;
        if (!rd.read_id(e.id) || !rd.read_u8(k) || !rd.read_str(e.tag) || !rd.read_i64(e.pos.x_mm) ||
            !rd.read_i64(e.pos.y_mm) || !rd.read_i64(e.pos.z_mm) || !rd.read_u8(e.posture) ||
            !rd.read_i32(e.health_hp) || !rd.read_i32(e.pulmonary_o2_ms) || !rd.read_i64(e.credits))
            return fail();
        e.kind = static_cast<world::EntityKind>(k);
    }

    // Theta
    if (!rd.read_u64(w.Theta.next_seq) || !rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.Theta.events.resize(static_cast<std::size_t>(n));
    for (auto& ev : w.Theta.events) {
        std::uint8_t tp = 0;
        if (!rd.read_u64(ev.sequence) || !rd.read_i64(ev.timestamp.ticks) || !rd.read_u8(tp) ||
            !rd.read_id(ev.actor_id) || !rd.read_id(ev.target_id) || !rd.read_i64(ev.location_chunk.x) ||
            !rd.read_i64(ev.location_chunk.y) || !rd.read_i64(ev.location_chunk.z) || !rd.read_i64(ev.location_mm.x) ||
            !rd.read_i64(ev.location_mm.y) || !rd.read_i64(ev.location_mm.z) || !rd.read_str(ev.summary))
            return fail();
        ev.type = static_cast<world::WorldEventType>(tp);
    }
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.Theta.artifacts.resize(static_cast<std::size_t>(n));
    for (auto& art : w.Theta.artifacts) {
        if (!rd.read_id(art.artifact_id) || !rd.read_str(art.name) || !rd.read_i64(art.forged_at.ticks) ||
            !rd.read_id(art.current_custodian) || !rd.read_i64(art.current_chunk.x) ||
            !rd.read_i64(art.current_chunk.y) || !rd.read_i64(art.current_chunk.z) ||
            !rd.read_i64(art.current_pos_mm.x) || !rd.read_i64(art.current_pos_mm.y) ||
            !rd.read_i64(art.current_pos_mm.z))
            return fail();
    }

    // Kappa
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    for (std::uint64_t i = 0; i < n; ++i) {
        ObjectId aid{};
        std::uint64_t nb = 0, nm = 0;
        if (!rd.read_id(aid) || !rd.read_u64(nb) || nb > 100'000ull) return fail();
        auto& ak = w.Kappa.agent_knowledge[aid];
        ak.agent_id = aid;
        ak.beliefs.resize(static_cast<std::size_t>(nb));
        for (auto& bl : ak.beliefs) {
            std::uint8_t st = 0;
            if (!rd.read_id(bl.subject_id) || !rd.read_i64(bl.believed_chunk.x) || !rd.read_i64(bl.believed_chunk.y) ||
                !rd.read_i64(bl.believed_chunk.z) || !rd.read_str(bl.claim) || !rd.read_i32(bl.confidence_q16) ||
                !rd.read_i64(bl.last_updated.ticks) || !rd.read_u8(st))
                return fail();
            bl.stale_or_distorted = (st != 0);
        }
        if (!rd.read_u64(nm) || nm > 100'000ull) return fail();
        ak.maps.resize(static_cast<std::size_t>(nm));
        for (auto& mp : ak.maps) {
            std::uint8_t dr = 0;
            if (!rd.read_id(mp.map_id) || !rd.read_id(mp.author_id) || !rd.read_i64(mp.authored_at.ticks) ||
                !rd.read_u8(dr))
                return fail();
            mp.contains_outdated_drift = (dr != 0);
        }
    }

    // Lambda
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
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
    }

    // Xi
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.Xi.holds.resize(static_cast<std::size_t>(n));
    for (auto& h : w.Xi.holds) {
        if (!rd.read_id(h.hold_id) || !rd.read_i64(h.chunk.x) || !rd.read_i64(h.chunk.y) || !rd.read_i64(h.chunk.z) ||
            !rd.read_str(h.name) || !rd.read_i64(h.credits))
            return fail();
        for (auto& u : h.goods_units)
            if (!rd.read_i64(u)) return fail();
    }
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.Xi.caravans.resize(static_cast<std::size_t>(n));
    for (auto& cv : w.Xi.caravans) {
        if (!rd.read_id(cv.caravan_id) || !rd.read_id(cv.from_hold) || !rd.read_id(cv.to_hold) ||
            !rd.read_u8(cv.good_id) || !rd.read_i64(cv.units) || !rd.read_i64(cv.remaining_ticks) ||
            !rd.read_i64(cv.current_chunk.x) || !rd.read_i64(cv.current_chunk.y) || !rd.read_i64(cv.current_chunk.z))
            return fail();
    }
    if (!rd.read_i64(w.Xi.total_crafted_recipes)) return fail();

    // Sigma
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.Sigma.factions.resize(static_cast<std::size_t>(n));
    for (auto& f : w.Sigma.factions) {
        std::uint8_t cu = 0;
        if (!rd.read_id(f.id) || !rd.read_str(f.name) || !rd.read_u8(cu) || !rd.read_id(f.home_hold) ||
            !rd.read_i32(f.relation_to_player))
            return fail();
        f.culture = static_cast<world::CultureId>(cu);
    }
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.Sigma.expeditions.resize(static_cast<std::size_t>(n));
    for (auto& ex : w.Sigma.expeditions) {
        std::uint8_t fl = 0;
        if (!rd.read_id(ex.charter_id) || !rd.read_id(ex.hold_id) || !rd.read_i64(ex.departed_at.ticks) ||
            !rd.read_i64(ex.expected_return.ticks) || !rd.read_i64(ex.grace_ticks) || !rd.read_u8(fl) ||
            !rd.read_id(ex.rescue_charter_id))
            return fail();
        ex.trapped = (fl & 1u) != 0;
        ex.returned = (fl & 2u) != 0;
        ex.rescue_dispatched = (fl & 4u) != 0;
    }

    // Rho
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    w.Rho.spans.resize(static_cast<std::size_t>(n));
    for (auto& sp : w.Rho.spans) {
        std::uint8_t col = 0;
        if (!rd.read_id(sp.id) || !rd.read_i64(sp.chunk.x) || !rd.read_i64(sp.chunk.y) || !rd.read_i64(sp.chunk.z) ||
            !rd.read_i64(sp.safety_factor_q16) || !rd.read_u8(col) || !rd.read_i32(sp.iron_corrosion_u16))
            return fail();
        sp.collapsed = (col != 0);
    }

    // Rcal
    if (!rd.read_u64(n) || n > 1'000'000ull) return fail();
    for (std::uint64_t i = 0; i < n; ++i) {
        ChunkCoord3D cc{};
        std::uint8_t t = 0;
        if (!rd.read_i64(cc.x) || !rd.read_i64(cc.y) || !rd.read_i64(cc.z) || !rd.read_u8(t)) return fail();
        auto& rr = w.Rcal.regions[cc];
        rr.region_chunk = cc;
        rr.tier = static_cast<world::RealizationTier>(t);
        if (!rd.read_i64(rr.stock_water_mL) || !rd.read_i64(rr.stock_biomass_mg) || !rd.read_i64(rr.stock_goods_g) ||
            !rd.read_i64(rr.stock_credits) || !rd.read_u32(rr.artifact_count))
            return fail();
    }

    return w;
}

} // namespace

Result<SuperblockPayloadV2> SaveContainer::save_world_snapshot(const world::World& w, bool include_derivable_cache) {
    std::vector<SegmentWriteSpec> segs;

    // 1. RuleConfig (Authoritative)
    {
        const std::string cfg_json = config::rule_stack_to_json(w.Omega.rules).to_canonical_json();
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::RuleConfig;
        s.scope_id = w.Omega.world_id;
        s.logical_sequence = static_cast<std::uint64_t>(std::max<std::int64_t>(1, w.Omega.now.ticks + 1));
        s.state_class = world::StateClass::Authoritative;
        s.codec = CodecIdV2::FramedLzBlock;
        s.raw_payload.assign(cfg_json.begin(), cfg_json.end());
        segs.push_back(std::move(s));
    }

    // 2. Checkpoint (Full Authoritative & Irreversible binary LE channels, FramedLzBlock compressed)
    {
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::Checkpoint;
        s.scope_id = w.Omega.world_id;
        s.logical_sequence = static_cast<std::uint64_t>(std::max<std::int64_t>(1, w.Omega.now.ticks + 1));
        s.state_class = world::StateClass::Authoritative;
        s.codec = CodecIdV2::FramedLzBlock;
        s.raw_payload = serialize_authoritative_channels(w);
        segs.push_back(std::move(s));
    }

    // 3. Optional DerivedCache (Derivable — excluded from world_checkpoint_hash)
    if (include_derivable_cache) {
        JsonValue dc = JsonValue::object();
        dc["cached_geology_chunks"] = static_cast<std::int64_t>(w.Gcal.chunk_cache.size());
        dc["cached_topology_nodes"] = static_cast<std::int64_t>(w.Gamma.nodes.size());
        const std::string dc_json = dc.to_canonical_json();
        SegmentWriteSpec s{};
        s.segment_type = SegmentTypeV2::DerivedCache;
        s.scope_id = w.Omega.world_id;
        s.logical_sequence = static_cast<std::uint64_t>(std::max<std::int64_t>(1, w.Omega.now.ticks + 1));
        s.state_class = world::StateClass::Derivable;
        s.codec = CodecIdV2::FramedLzBlock;
        s.raw_payload.assign(dc_json.begin(), dc_json.end());
        segs.push_back(std::move(s));
    }

    return commit_transaction(segs);
}

Result<world::World> SaveContainer::load_world_snapshot() const {
    const WorldId wid = decode_stable_id_le(header_.world_id);
    auto ck_res = read_segment(SegmentTypeV2::Checkpoint, wid);
    if (!ck_res) return std::unexpected(ck_res.error());
    Seed128 seed{};
    std::memcpy(seed.data(), header_.master_seed, 16u);
    return deserialize_authoritative_channels(seed, *ck_res);
}

} // namespace islwe::persistence
