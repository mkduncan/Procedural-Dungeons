#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"
#include "islwe/persistence/lz_block.hpp"
#include "islwe/world/channels.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace islwe::persistence {

inline constexpr std::array<std::uint8_t, 8> kFileMagicV2 = {'I', 'S', 'L', 'W', 'E', 'W', 'L', 'D'};
inline constexpr std::uint32_t kContainerVersionV2 = 2u;
inline constexpr std::uint32_t kEndianMarkerV2 = 0x01020304u;
inline constexpr std::uint32_t kRecordMagicV2 = 0x32525749u; // ASCII "IWR2"
inline constexpr std::uint32_t kRecordFlagSafeToSkip = 1u << 0; // §12.1.2 bit 0 = SafeToSkip

// Deterministic non-zero default manifest & generator bundle hashes (§12.1.1)
[[nodiscard]] Blake3Hash default_content_manifest_hash() noexcept;
[[nodiscard]] Blake3Hash default_generator_bundle_hash() noexcept;

enum class RecordTypeV2 : std::uint16_t {
    TxBegin = 1,
    Segment = 2,
    TxCommit = 3,
    Directory = 4,
    Superblock = 5,
    Tombstone = 6,
};

enum class CodecIdV2 : std::uint32_t {
    None = 0,
    LzBlock = 1,
    FramedLzBlock = 2,
};

enum class SegmentTypeV2 : std::uint32_t {
    EventArchive = 1,
    DeltaArchive = 2,
    Checkpoint = 3,
    DerivedCache = 4,
    PhysicalProjection = 5,
    Provenance = 6,
    MigrationEpoch = 7,
    AutosaveMarker = 8,
    RuleConfig = 9,
    PlayerState = 10,
};

#pragma pack(push, 1)

// Exact 192-byte File Header (§12.1.1)
struct FileHeaderV2 {
    std::uint8_t magic[8];                  // 0x000
    std::uint32_t container_version;        // 0x008 == 2
    std::uint32_t header_size;              // 0x00C == 192
    std::uint32_t flags;                    // 0x010
    std::uint32_t endian_marker;            // 0x014 == 0x01020304
    std::uint8_t world_id[16];              // 0x018
    std::uint8_t master_seed[16];           // 0x028
    std::uint8_t content_manifest_hash[32]; // 0x038
    std::uint8_t generator_bundle_hash[32]; // 0x058
    std::uint64_t superblock_a_offset;      // 0x078
    std::uint64_t superblock_a_generation;  // 0x080
    std::uint64_t superblock_b_offset;      // 0x088
    std::uint64_t superblock_b_generation;  // 0x090
    std::uint8_t reserved[32];              // 0x098 (must be all 0x00)
    std::uint32_t header_crc32c;            // 0x0B8 crc32c(bytes[0x000.0x0B7])
    std::uint32_t reserved_trailer;         // 0x0BC (must be 0x00000000)
};

// Exact 64-byte Framed Record Header (§12.1.2)
struct RecordHeaderV2 {
    std::uint32_t record_magic;           // 0x00 == 0x32525749 ("IWR2")
    std::uint16_t record_type;            // 0x04 1.6
    std::uint16_t header_bytes;           // 0x06 == 64
    std::uint32_t schema_version;         // 0x08 == 1
    std::uint32_t flags;                  // 0x0C (bit 0 = SafeToSkip)
    std::uint64_t record_sequence;        // 0x10
    std::uint64_t payload_bytes;          // 0x18
    std::uint64_t raw_bytes;              // 0x20
    std::uint32_t codec_id;               // 0x28 0=None,1=LzBlock,2=FramedLzBlock
    std::uint32_t payload_crc32c;         // 0x2C
    std::uint8_t payload_hash_prefix[16]; // 0x30 blake3(stored_payload)[0.15]
};

// Exact 116-byte Directory Entry (§12.1.3)
struct DirectoryEntryV2 {
    std::uint32_t segment_type;     // 0x00 1.10
    std::uint8_t scope_id[16];      // 0x04
    std::uint64_t logical_sequence; // 0x14
    std::uint64_t record_offset;    // 0x1C
    std::uint64_t record_length;    // 0x24
    std::uint8_t payload_hash[32];  // 0x2C
    std::uint8_t state_class;       // 0x4C
    std::uint8_t pad[3];            // 0x4D == {0,0,0}
    std::uint32_t flags;            // 0x50
    std::uint8_t semantic_hash[32]; // 0x54
};

// Exact 128-byte Superblock Payload (§12.1.3)
struct SuperblockPayloadV2 {
    std::uint64_t generation;               // 0x00
    std::uint64_t committed_tx_seq;         // 0x08
    std::uint8_t committed_tx_hash[32];     // 0x10
    std::uint64_t directory_record_offset;  // 0x30
    std::uint8_t directory_hash[32];        // 0x38
    std::uint64_t prev_superblock_offset;   // 0x58
    std::uint8_t world_checkpoint_hash[32]; // 0x60
};

#pragma pack(pop)

static_assert(sizeof(FileHeaderV2) == 192, "FileHeaderV2 must be exactly 192 bytes");
static_assert(sizeof(RecordHeaderV2) == 64, "RecordHeaderV2 must be exactly 64 bytes");
static_assert(sizeof(DirectoryEntryV2) == 116, "DirectoryEntryV2 must be exactly 116 bytes");
static_assert(sizeof(SuperblockPayloadV2) == 128, "SuperblockPayloadV2 must be exactly 128 bytes");

struct SegmentWriteSpec {
    SegmentTypeV2 segment_type{SegmentTypeV2::Checkpoint};
    StableId scope_id{};
    std::uint64_t logical_sequence{1};
    world::StateClass state_class{world::StateClass::Authoritative};
    std::uint32_t flags{0};
    CodecIdV2 codec{CodecIdV2::FramedLzBlock};
    std::vector<std::uint8_t> raw_payload;
};

struct LoadedSegment {
    DirectoryEntryV2 entry{};
    std::vector<std::uint8_t> raw_payload;
};

struct RecoveryReport {
    bool recovered_via_reverse_scan{false};
    bool identity_recovered{true};
    bool truncated_uncommitted_tail{false};
    bool legacy_zero_hashes{false};
    bool manifest_hash_mismatch{false};
    bool generator_hash_mismatch{false};
    std::uint64_t active_generation{0};
    std::uint64_t active_superblock_offset{0};
    Blake3Hash world_checkpoint_hash{};
    std::size_t live_segment_count{0};
};

// Serialized player live-session state stored in SegmentTypeV2::PlayerState (§12.1.3, PLS3 with PLS1/PLS2 backward read)
struct PlayerStateSnapshot {
    QuantizedWorldPoint pos{};
    QuantizedWorldPoint auth_body_pos{}; // Authoritative CharacterBody integer-mm feet position (PLS3, 1.4)
    Vec3Mm auth_body_vel_mm_s{};         // Authoritative CharacterBody integer-mm/s velocity (PLS3, 1.4)
    std::int32_t auth_eye_offset_mm{1720};
    bool auth_grounded{true};
    MacroCoord macro_shift{}; // Province origin shift preserved across save/load (AP1-A2)
    std::int32_t yaw_mdeg{0};
    std::int32_t pitch_mdeg{0};
    std::uint8_t posture{0};
    std::int32_t health_hp{100};
    std::int32_t stamina_ms{10000};
    std::int32_t pulmonary_o2_ms{45000};
    std::int32_t body_temp_mC{37000}; // 37.000 C
    std::int32_t wetness_u16{0};      // 0..65535
    std::int32_t lamp_oil_mL{1000};
    bool lantern_lit{true};
    bool safety_lamp_intact{true};
    bool free_fly{false};
    std::int32_t flares{6};
    std::int32_t pitons{8};
    std::int32_t chalk_charges{24};
    std::int32_t shoring_timbers{4};
    std::int32_t ore_collected{0};
    std::int32_t flora_collected{0};
    std::int32_t artifacts_collected{0};
    std::int32_t maps_collected{0};
    std::uint32_t defeated_predators{0};
    std::uint32_t death_count{0};
    bool has_breadcrumb{false};
    ChunkCoord3D breadcrumb_chunk{};
    Vec3Mm breadcrumb_mm{};
    std::array<std::int64_t, 18> inventory_units{};
    std::vector<ChunkCoord3D> visited_chunks;
};

// Transactional V2 .islwe Binary Container (§12)
class SaveContainer {
public:
    SaveContainer() = default;

    static Result<SaveContainer> create_new(const std::filesystem::path& path, WorldId world_id,
                                            const Seed128& master_seed, const Blake3Hash& content_manifest_hash = {},
                                            const Blake3Hash& generator_bundle_hash = {});

    static Result<SaveContainer> open_existing(const std::filesystem::path& path, const ParserLimits& limits = {},
                                               RecoveryReport* report_out = nullptr);

    // Pure in-memory container verification & parsing (for fuzzing and zero-I/O inspection)
    static Result<SaveContainer> open_from_bytes(std::span<const std::uint8_t> bytes, const ParserLimits& limits = {},
                                                 RecoveryReport* report_out = nullptr);

    // 7-phase transactional commit (§12.2):
    // fault_after_phase in [1..7] simulates a power-loss / torn write after that phase for crash-recovery testing.
    //   Phase 1: TxBegin written
    //   Phase 2: Segments written
    //   Phase 3: TxCommit written
    //   Phase 4: Directory written
    //   Phase 5: Superblock written + fsync
    //   Phase 6: Torn header CRC write (half-written header)
    //   Phase 7: Full header wipe (all 192 bytes overwritten with 0xFF)
    //   Phase 0 (default): Full clean 7-phase commit
    Result<SuperblockPayloadV2> commit_transaction(const std::vector<SegmentWriteSpec>& segments,
                                                   int fault_after_phase = 0);

    // Writes a RecordTypeV2::Tombstone and removes the target (segment_type, scope_id) from the next Directory
    Result<SuperblockPayloadV2> tombstone_segment(SegmentTypeV2 type, StableId scope_id);

    // Drops all Derivable directory entries while preserving world_checkpoint_hash bit-identically
    Result<SuperblockPayloadV2> drop_derivable_caches();

    // Rewrites live segments into fresh .islwe.tmp and atomically swaps while preserving world_checkpoint_hash
    Result<SuperblockPayloadV2> compact();

    // Reads a live segment by (segment_type, scope_id)
    [[nodiscard]] Result<std::vector<std::uint8_t>> read_segment(SegmentTypeV2 type, StableId scope_id) const;
    [[nodiscard]] Result<std::vector<LoadedSegment>> read_all_live_segments() const;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }
    [[nodiscard]] const FileHeaderV2& header() const noexcept { return header_; }
    [[nodiscard]] const SuperblockPayloadV2& active_superblock() const noexcept { return active_sb_; }
    [[nodiscard]] const std::vector<DirectoryEntryV2>& directory() const noexcept { return directory_; }
    [[nodiscard]] bool has_valid_identity() const noexcept { return identity_valid_; }
    [[nodiscard]] Blake3Hash world_checkpoint_hash() const noexcept;

    // Convenience: serialize/deserialize core World snapshot (WLD4; backward-compatible read of WLD3;
    // refuses incompatible generator_bundle_hash / legacy WLD2 unless allow_incompatible_generator=true, 1.3)
    Result<SuperblockPayloadV2> save_world_snapshot(const world::World& w, bool include_derivable_cache = true,
                                                    const PlayerStateSnapshot* player_state = nullptr);
    Result<world::World> load_world_snapshot(bool allow_incompatible_generator = false) const;
    [[nodiscard]] Result<PlayerStateSnapshot> load_player_state() const;

    [[nodiscard]] static Blake3Hash compute_world_checkpoint_hash(const std::vector<DirectoryEntryV2>& dir);

private:
    Result<SuperblockPayloadV2> commit_transaction_impl(const std::vector<SegmentWriteSpec>& segments,
                                                        const std::vector<DirectoryEntryV2>& base_dir,
                                                        const std::vector<std::pair<SegmentTypeV2, StableId>>& tombstones,
                                                        int fault_after_phase);
    Result<std::vector<LoadedSegment>> read_all_live_segments_internal(bool preserve_unknown_safe_to_skip) const;
    Result<std::vector<std::uint8_t>> load_backing_bytes() const;

    std::filesystem::path path_;
    std::vector<std::uint8_t> memory_backing_;
    bool in_memory_{false};
    bool identity_valid_{true};
    ParserLimits limits_{};
    FileHeaderV2 header_{};
    SuperblockPayloadV2 active_sb_{};
    std::uint64_t active_sb_offset_{0};
    std::uint64_t next_record_seq_{1};
    std::uint64_t next_tx_seq_{1};
    std::vector<DirectoryEntryV2> directory_;
};

} // namespace islwe::persistence
