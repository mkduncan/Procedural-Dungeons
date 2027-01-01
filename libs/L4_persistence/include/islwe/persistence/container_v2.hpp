#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"
#include "islwe/persistence/lz_block.hpp"
#include "islwe/persistence/zstd_codec.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/flux_ledger.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace islwe::persistence {

inline constexpr std::array<std::uint8_t, 8> kFileMagicV2 = {'I', 'S', 'L', 'W', 'E', 'W', 'L', 'D'};
inline constexpr std::uint32_t kContainerVersionV2 = 2u;
inline constexpr std::uint32_t kContainerVersionV3 = 3u;
inline constexpr std::uint32_t kEndianMarkerV2 = 0x01020304u;
inline constexpr std::uint32_t kRecordMagicV2 = 0x32525749u;      // ASCII "IWR2"
inline constexpr std::uint32_t kRecordMagicV3 = 0x33525749u;      // ASCII "IWR3"
inline constexpr std::uint32_t kRecordFlagSafeToSkip = 1u << 0;   // §16.1.2 bit 0 = SafeToSkip
inline constexpr std::uint32_t kFileFlagMigratedFromV2 = 1u << 0; // §16.1.1 bit 0 = MigratedFromV2
inline constexpr std::uint32_t kFileFlagForkedBranch = 1u << 1;   // §16.1.1 bit 1 = ForkedBranch

// Deterministic non-zero default V3 & frozen V2 manifest / generator bundle hashes (§16.1.1, §16.1.3)
[[nodiscard]] Blake3Hash default_content_manifest_hash() noexcept;
// The name that a save gives to the generators of its world. The default is that of a new world.
[[nodiscard]] Blake3Hash generator_bundle_hash(config::WorldGenerator generator) noexcept;
[[nodiscard]] Blake3Hash default_generator_bundle_hash() noexcept;
[[nodiscard]] Blake3Hash frozen_v2_content_manifest_hash() noexcept;
[[nodiscard]] Blake3Hash frozen_v2_generator_bundle_hash() noexcept;

// Saturated V2 -> V3 SDF sample sign inversion (d_v3 = -d_v2, INT16_MIN -> +32767, §16.1.3 #5)
[[nodiscard]] constexpr std::int16_t invert_v2_sdf_sample_i16(std::int16_t d_v2) noexcept {
    return (d_v2 == std::numeric_limits<std::int16_t>::min()) ? std::int16_t{32767} : static_cast<std::int16_t>(-d_v2);
}

inline void migrate_v2_brick_samples_to_v3(std::span<std::int16_t> samples) noexcept {
    for (auto& d : samples) {
        d = invert_v2_sdf_sample_i16(d);
    }
}

enum class RecordTypeV2 : std::uint16_t {
    TxBegin = 1,
    Segment = 2,
    TxCommit = 3,
    Directory = 4,
    Superblock = 5,
    Tombstone = 6,
    EventStubRecord = 7,
    FluxLedgerRecord = 8,
};
using RecordTypeV3 = RecordTypeV2;

enum class CodecIdV2 : std::uint32_t {
    None = 0,
    LzBlock = 1,
    FramedLzBlock = 2,
    ZstdFrame = 3,
};
using CodecIdV3 = CodecIdV2;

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
    FluxLedgerArchive = 11,
    EventStubArchive = 12,
    Population = 13,
    PlayMoment = 14,
};
using SegmentTypeV3 = SegmentTypeV2;

#pragma pack(push, 1)

// Exact 192-byte File Header (§16.1.1)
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

// Exact 64-byte Framed Record Header (§16.1.2)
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

// Exact 116-byte Directory Entry (§16.1.3)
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

// Exact 128-byte Superblock Payload (§16.1.3)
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

using FileHeaderV3 = FileHeaderV2;
using RecordHeaderV3 = RecordHeaderV2;
using DirectoryEntryV3 = DirectoryEntryV2;
using SuperblockPayloadV3 = SuperblockPayloadV2;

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

// The Error::code of a save whose world was made by generators that this program does not have
inline constexpr std::string_view kUnknownGenerator = "E_UNKNOWN_GENERATOR";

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

// Serialized player live-session state stored in SegmentTypeV2::PlayerState (§16.1.3, PLS3 with PLS1/PLS2 backward
// read)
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
    std::int32_t stamina_ticks{1'200'000};
    std::int32_t pulmonary_o2_ticks{5'400'000};
    std::int32_t body_temp_mK{310'150}; // 310.150 K (37.000 C)
    std::int32_t wetness_u16{0};        // 0..65535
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
    // What the next step of the game needs besides (§16.1.3 item 7): what a save holds of it, or nothing if the save
    // has none that belongs to its world, and the function that makes it on the thread that saves
    std::vector<std::uint8_t> moment;
    std::function<std::vector<std::uint8_t>()> write_moment;
};

struct MigrationReport;

// Transactional V2/V3 .islwe Binary Container (§16)
class SaveContainer {
public:
    SaveContainer() = default;

    static Result<SaveContainer> create_new(const std::filesystem::path& path, WorldId world_id,
                                            const Seed128& master_seed, const Blake3Hash& content_manifest_hash = {},
                                            const Blake3Hash& generator_bundle_hash = {});
    // An empty save for this world, which names the generators that made it
    static Result<SaveContainer> create_new(const std::filesystem::path& path, const world::World& w);

    static Result<SaveContainer> open_existing(const std::filesystem::path& path, const ParserLimits& limits = {},
                                               RecoveryReport* report_out = nullptr);

    // Pure in-memory container verification & parsing (for fuzzing and zero-I/O inspection)
    static Result<SaveContainer> open_from_bytes(std::span<const std::uint8_t> bytes, const ParserLimits& limits = {},
                                                 RecoveryReport* report_out = nullptr);

    // 7-phase transactional commit (§16.1.4):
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

    // Convenience: serialize/deserialize core World snapshot (WLD5 native V3; backward-compatible read of WLD3/WLD4
    // V2 saves with MigratedFromV2 flag; refuses incompatible generator_bundle_hash / legacy WLD2 unless
    // allow_incompatible_generator=true, 1.3; rejects U-LAB save writes with PolicyDenied). A save that names
    // generators which this program does not have is refused with the code kUnknownGenerator, and nothing is ever
    // added to it, nor to one whose generators are not those of the world.
    Result<SuperblockPayloadV2> save_world_snapshot(const world::World& w, bool include_derivable_cache = true,
                                                    const PlayerStateSnapshot* player_state = nullptr,
                                                    OperatingProfile profile = OperatingProfile::ULive);
    Result<world::World> load_world_snapshot(bool allow_incompatible_generator = false) const;
    [[nodiscard]] Result<PlayerStateSnapshot> load_player_state() const;

    // V3 FluxLedgerRecord (UPGX 56B+86B) & EventStubRecord (124B+) segment helpers (§16.1.3)
    Result<SuperblockPayloadV3> append_flux_ledger_batch(StableId scope_id, std::uint64_t logical_sequence,
                                                         std::span<const tx::FluxReceipt> receipts,
                                                         CodecIdV3 codec = CodecIdV3::ZstdFrame);
    [[nodiscard]] Result<std::vector<tx::FluxReceipt>> read_flux_ledger_batch(StableId scope_id) const;

    Result<SuperblockPayloadV3> append_event_stub_batch(StableId scope_id, std::uint64_t logical_sequence,
                                                        std::span<const world::EventStub> stubs,
                                                        CodecIdV3 codec = CodecIdV3::ZstdFrame);
    [[nodiscard]] Result<std::vector<world::EventStub>> read_event_stub_batch(StableId scope_id) const;

    [[nodiscard]] static Blake3Hash compute_world_checkpoint_hash(const std::vector<DirectoryEntryV2>& dir);

private:
    Result<SuperblockPayloadV2>
    commit_transaction_impl(const std::vector<SegmentWriteSpec>& segments,
                            const std::vector<DirectoryEntryV2>& base_dir,
                            const std::vector<std::pair<SegmentTypeV2, StableId>>& tombstones, int fault_after_phase);
    Result<void> set_header_flags_and_generator(std::uint32_t flags, const Blake3Hash& generator_bundle_hash);
    [[nodiscard]] const DirectoryEntryV2* entry_of(SegmentTypeV2 type, StableId scope_id) const;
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

    friend struct MigrationAccess;
    friend Result<MigrationReport> migrate_v2_to_v3(const std::filesystem::path&, const std::filesystem::path&,
                                                    const ParserLimits&);
    friend Result<SaveContainer> fork_local_branch(const std::filesystem::path&, const std::filesystem::path&,
                                                   const ParserLimits&);
};

struct MigrationReport {
    std::filesystem::path source_v2_path;
    std::filesystem::path output_v3_path;
    WorldId world_id{};
    std::uint32_t source_container_version{2};
    std::uint32_t output_container_version{3};
    std::uint32_t output_flags{0};
    bool migrated_player_state{false};
    Blake3Hash pinned_generator_bundle_hash{};
    Blake3Hash pre_migration_checkpoint_hash{};
    Blake3Hash post_migration_checkpoint_hash{};
    Blake3Hash post_migration_authoritative_hash{};
};

// Non-destructive V2 -> V3 container migration (§16.1.3 #5): never overwrites source_v2_path in place.
[[nodiscard]] Result<MigrationReport> migrate_v2_to_v3(const std::filesystem::path& source_v2_path,
                                                       const std::filesystem::path& output_v3_path = {},
                                                       const ParserLimits& limits = {});

// Direct open helper for runtime/tools: automatically runs non-destructive migrate_v2_to_v3 on V2 files (§16.1.3 #5).
// The file of an earlier migration is opened instead, unless V2 was changed after it. It is never replaced: before V2
// is migrated again, that file is moved to a free name (`<name>.v3.old-1.islwe`), which kept_out_path returns.
[[nodiscard]] Result<SaveContainer> open_or_migrate_world_container(const std::filesystem::path& path,
                                                                    const ParserLimits& limits = {},
                                                                    RecoveryReport* report_out = nullptr,
                                                                    std::filesystem::path* migrated_out_path = nullptr,
                                                                    std::filesystem::path* kept_out_path = nullptr);

// Local save-branch conflict detection & non-merging explicit fork (§16.1.1 ForkedBranch, §16.2)
struct BranchConflictInfo {
    bool same_world{false};
    bool divergent{false};
    WorldId world_id{};
    BranchId primary_branch_id{};
    BranchId incoming_branch_id{};
    Blake3Hash primary_tx_hash{};
    Blake3Hash incoming_tx_hash{};
};

[[nodiscard]] Result<BranchConflictInfo> detect_branch_conflict(const SaveContainer& primary,
                                                                const SaveContainer& incoming);
[[nodiscard]] Result<SaveContainer> fork_local_branch(const std::filesystem::path& source_v3_path,
                                                      const std::filesystem::path& forked_v3_path,
                                                      const ParserLimits& limits = {});

} // namespace islwe::persistence
