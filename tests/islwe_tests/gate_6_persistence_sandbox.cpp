#include "test_harness.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/types.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/persistence/lz_block.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/mod_sandbox.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace islwe::tests {

// =============================================================================
// GATE 6: V2 Persistence (128B Superblock), LzBlock, 7-Phase Crash Recovery & Compaction
// =============================================================================
void gate_6_persistence_crash_recovery_sandbox() {
    std::cout << "[Gate 6] V2 Persistence (128B Superblock), LzBlock, 7-Phase Crash Recovery & Compaction...\n";

    static_assert(sizeof(persistence::FileHeaderV2) == 192);
    static_assert(sizeof(persistence::RecordHeaderV2) == 64);
    static_assert(sizeof(persistence::DirectoryEntryV2) == 116);
    static_assert(sizeof(persistence::SuperblockPayloadV2) == 128);

    // 6.1 LzBlock & FramedLzBlock round-trip, bit-flip rejection, ratio bomb rejection
    std::vector<std::uint8_t> payload;
    payload.reserve(4096u);
    for (int i = 0; i < 4096; ++i) {
        payload.push_back(static_cast<std::uint8_t>((i < 2048) ? (i % 13) : ((i * 73) & 0xFF)));
    }
    const auto comp = persistence::lz_block_compress(payload);
    CHECK(comp.size() < payload.size());
    const auto dec = persistence::lz_block_decompress(comp, payload.size());
    CHECK(dec.has_value() && *dec == payload);

    auto fcomp = persistence::framed_lz_block_compress(payload);
    const auto fdec = persistence::framed_lz_block_decompress(fcomp, payload.size());
    CHECK(fdec.has_value() && *fdec == payload);
    // Flip 1 bit in CRC trailer -> MUST fail checksum.
    fcomp.back() ^= 0x01u;
    CHECK(!persistence::framed_lz_block_decompress(fcomp, payload.size()).has_value());
    // Ratio bomb test: claim 10 MiB raw from 10-byte compressed buffer -> MUST fail ParserBoundFailure.
    ParserLimits strict_lim{};
    strict_lim.max_decompression_ratio = 8u;
    const auto bomb = persistence::lz_block_decompress(comp, 10'000'000u, strict_lim);
    CHECK(!bomb.has_value() && bomb.error().kind == FailureKind::ParserBoundFailure);

    // 6.2 7-Phase Crash Recovery across fault_after_phase = 1.6 + drop_derivable_caches + compact()
    const auto tmp_dir = std::filesystem::temp_directory_path() / "islwe_gate6_tests";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::create_directories(tmp_dir, ec);

    const Seed128 seed = seed128_from_u64(0x20260101ull, 0x99887766ull);
    const auto rs = *config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, rs);
    simulation::run_world_genesis(w, 120u);

    for (int fault_phase = 1; fault_phase <= 6; ++fault_phase) {
        const auto fpath = tmp_dir / ("crash_phase_" + std::to_string(fault_phase) + ".islwe");
        auto c_res = persistence::SaveContainer::create_new(fpath, w.Omega.world_id, seed);
        CHECK(c_res.has_value());
        auto& c = *c_res;
        const auto sb1 = c.save_world_snapshot(w, true);
        CHECK(sb1.has_value());
        const auto gen1 = sb1->generation;
        const auto hash1 = c.world_checkpoint_hash();

        // Inject torn commit at fault_phase
        persistence::SegmentWriteSpec delta{};
        delta.segment_type = persistence::SegmentTypeV2::DeltaArchive;
        delta.scope_id = StableId{999, static_cast<std::uint64_t>(fault_phase)};
        delta.logical_sequence = 2;
        delta.state_class = world::StateClass::Irreversible;
        delta.raw_payload = {1, 2, 3, 4, 5, 6, 7, 8};
        const auto sb2 = c.commit_transaction({delta}, fault_phase);
        CHECK(sb2.has_value());

        persistence::RecoveryReport rep{};
        const auto reopened = persistence::SaveContainer::open_existing(fpath, ParserLimits{}, &rep);
        CHECK_MSG(reopened.has_value(), "open_existing failed after fault_phase=" + std::to_string(fault_phase));
        if (reopened.has_value()) {
            if (fault_phase <= 4) {
                // Uncommitted transaction must roll back cleanly to gen1 with full world intact
                CHECK(rep.active_generation == gen1);
                CHECK(reopened->world_checkpoint_hash() == hash1);
                const auto lw = reopened->load_world_snapshot();
                CHECK(lw.has_value() && lw->compute_authoritative_hash() == w.compute_authoritative_hash());
            } else {
                // Phase 5/6 wrote valid superblock -> reverse-scan must recover gen1 + 1 and new delta.
                CHECK(rep.recovered_via_reverse_scan);
                CHECK(rep.active_generation == gen1 + 1);
                const auto live_segs = reopened->read_all_live_segments();
                CHECK(live_segs.has_value());
                bool found_delta = false;
                if (live_segs) {
                    for (const auto& ls : *live_segs) {
                        if (ls.entry.segment_type ==
                                static_cast<std::uint32_t>(persistence::SegmentTypeV2::DeltaArchive) &&
                            ls.raw_payload == delta.raw_payload) {
                            found_delta = true;
                        }
                    }
                }
                CHECK(found_delta);
            }
        }
    }

    // Dual Superblock A/B alternation, corrupted newer superblock fallback, and checksum/header tampering
    {
        const auto ab_path = tmp_dir / "dual_superblock_ab.islwe";
        auto c = *persistence::SaveContainer::create_new(ab_path, w.Omega.world_id, seed);
        const auto sb1 = c.save_world_snapshot(w, true); // gen 1 -> Slot A
        CHECK(sb1.has_value() && c.header().superblock_a_generation == 1u && c.header().superblock_b_generation == 0u);

        persistence::SegmentWriteSpec d2{};
        d2.segment_type = persistence::SegmentTypeV2::DeltaArchive;
        d2.scope_id = StableId{500, 2};
        d2.logical_sequence = 2;
        d2.state_class = world::StateClass::Irreversible;
        d2.raw_payload = {10, 20, 30, 40};
        const auto sb2 = c.commit_transaction({d2}); // gen 2 -> Slot B
        CHECK(sb2.has_value() && c.header().superblock_b_generation == 2u);
        const auto h_gen2 = c.world_checkpoint_hash();

        persistence::SegmentWriteSpec d3 = d2;
        d3.scope_id = StableId{500, 3};
        d3.logical_sequence = 3;
        d3.raw_payload = {99, 88, 77, 66};
        const auto sb3 = c.commit_transaction({d3}); // gen 3 -> Slot A (Slot B stays gen 2)
        CHECK(sb3.has_value() && c.header().superblock_a_generation == 3u && c.header().superblock_b_generation == 2u);
        CHECK(c.header().superblock_a_offset != c.header().superblock_b_offset);
        const std::uint64_t sb3_off = c.header().superblock_a_offset;
        const std::uint64_t dir3_off = sb3->directory_record_offset;

        // Corrupt Slot A's (gen 3) superblock record on disk -> open_existing must fall back cleanly to Slot B (gen 2).
        {
            const auto fb_path = tmp_dir / "dual_superblock_fallback.islwe";
            std::filesystem::copy_file(ab_path, fb_path, std::filesystem::copy_options::overwrite_existing);
            std::fstream fs(fb_path, std::ios::binary | std::ios::in | std::ios::out);
            fs.seekp(static_cast<std::streamoff>(sb3_off + 72u), std::ios::beg);
            char bad = '\x5A';
            fs.write(&bad, 1);
            fs.close();

            persistence::RecoveryReport rep{};
            const auto reopened = persistence::SaveContainer::open_existing(fb_path, ParserLimits{}, &rep);
            CHECK(reopened.has_value());
            if (reopened) {
                CHECK(rep.active_generation == 2u);
                CHECK(reopened->world_checkpoint_hash() == h_gen2);
            }
        }

        // Corrupt Slot A's (gen 3) directory record -> validation rejects gen 3 and falls back to Slot B (gen 2).
        {
            const auto dir_bad_path = tmp_dir / "dual_superblock_bad_dir.islwe";
            std::filesystem::copy_file(ab_path, dir_bad_path, std::filesystem::copy_options::overwrite_existing);
            std::fstream fs(dir_bad_path, std::ios::binary | std::ios::in | std::ios::out);
            fs.seekp(static_cast<std::streamoff>(dir3_off + 64u), std::ios::beg);
            char bad = '\xA5';
            fs.write(&bad, 1);
            fs.close();

            persistence::RecoveryReport rep{};
            const auto reopened = persistence::SaveContainer::open_existing(dir_bad_path, ParserLimits{}, &rep);
            CHECK(reopened.has_value() && rep.active_generation == 2u && reopened->world_checkpoint_hash() == h_gen2);
        }

        // Corrupt a live segment payload byte -> read_all_live_segments rejects with ChecksumFailure.
        {
            const auto seg_bad_path = tmp_dir / "corrupt_segment_payload.islwe";
            std::filesystem::copy_file(ab_path, seg_bad_path, std::filesystem::copy_options::overwrite_existing);
            CHECK(!c.directory().empty());
            const std::uint64_t seg_off = c.directory().back().record_offset;
            std::fstream fs(seg_bad_path, std::ios::binary | std::ios::in | std::ios::out);
            fs.seekp(static_cast<std::streamoff>(seg_off + 64u), std::ios::beg);
            char orig = 0;
            fs.read(&orig, 1);
            orig ^= static_cast<char>(0xFF);
            fs.seekp(static_cast<std::streamoff>(seg_off + 64u), std::ios::beg);
            fs.write(&orig, 1);
            fs.close();

            const auto reopened = persistence::SaveContainer::open_existing(seg_bad_path);
            CHECK(reopened.has_value());
            if (reopened) {
                const auto segs = reopened->read_all_live_segments();
                CHECK(!segs.has_value() && segs.error().kind == FailureKind::ChecksumFailure);
            }
        }

        // Header-only container with non-zero reserved byte must be rejected.
        {
            const auto hdr_bad_path = tmp_dir / "bad_reserved_hdr.islwe";
            auto hc = persistence::SaveContainer::create_new(hdr_bad_path, w.Omega.world_id, seed);
            CHECK(hc.has_value());
            std::fstream fs(hdr_bad_path, std::ios::binary | std::ios::in | std::ios::out);
            fs.seekp(0x098, std::ios::beg);
            char nz = '\x01';
            fs.write(&nz, 1);
            fs.close();

            const auto bad_open = persistence::SaveContainer::open_existing(hdr_bad_path);
            CHECK(!bad_open.has_value());
        }
    }

    // Drop derivable caches + compact() preserve world_checkpoint_hash bit-identically.
    {
        const auto cpath = tmp_dir / "compact_test.islwe";
        auto c = *persistence::SaveContainer::create_new(cpath, w.Omega.world_id, seed);
        CHECK(c.save_world_snapshot(w, true).has_value());
        const auto h_orig = c.world_checkpoint_hash();

        CHECK(c.drop_derivable_caches().has_value());
        CHECK(c.world_checkpoint_hash() == h_orig);

        const auto size_before = std::filesystem::file_size(cpath);
        CHECK(c.compact().has_value());
        CHECK(c.world_checkpoint_hash() == h_orig);
        const auto size_after = std::filesystem::file_size(cpath);
        CHECK(size_after <= size_before);

        const auto reloaded = persistence::SaveContainer::open_existing(cpath);
        CHECK(reloaded.has_value() && reloaded->world_checkpoint_hash() == h_orig);
        const auto loaded_w = reloaded->load_world_snapshot();
        CHECK(loaded_w.has_value());
        CHECK(loaded_w->compute_authoritative_hash() == w.compute_authoritative_hash());
    }

    std::filesystem::remove_all(tmp_dir, ec);

    // 6.3 Mod Sandbox Path Traversal & Deterministic Load Ranking (§19)
    CHECK(!world::validate_sandboxed_pak_path("../secret.json").has_value());
    CHECK(!world::validate_sandboxed_pak_path("/etc/passwd").has_value());
    CHECK(!world::validate_sandboxed_pak_path("C:\\Windows\\cmd.exe").has_value());
    CHECK(!world::validate_sandboxed_pak_path("mods/native.dll").has_value());
    CHECK(world::validate_sandboxed_pak_path("packs/delver_expansion/biomes.json").has_value());

    std::vector<world::ModPackageManifest> mods = {
        {"mod.z", 10, {}, {}},
        {"mod.b", 5, {}, {}},
        {"mod.a", 5, {}, {}},
    };
    world::sort_mod_packages_deterministic(mods);
    CHECK(mods[0].package_id_utf8 == "mod.a" && mods[1].package_id_utf8 == "mod.b" &&
          mods[2].package_id_utf8 == "mod.z");
}

} // namespace islwe::tests
