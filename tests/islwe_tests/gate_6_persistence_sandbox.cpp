#include "test_harness.hpp"

#ifndef ISLWE_HEADLESS_ONLY
#include "game_settings.hpp"
#endif
#include "infinite_world.hpp"
#include "loopback_server.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/persistence/lz_block.hpp"
#include "islwe/persistence/zstd_codec.hpp"
#include "islwe/render/render_types.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/tools/tools_common.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/flux_ledger.hpp"
#include "islwe/world/mod_sandbox.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace islwe::tests {

namespace {

std::vector<std::uint8_t> read_raw_file(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) return {};
    const auto sz = ifs.tellg();
    if (sz <= 0) return {};
    std::vector<std::uint8_t> out(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return out;
}

std::vector<std::uint8_t> make_hostile_pak(std::uint32_t ver, std::uint32_t count, std::uint64_t comp_len,
                                           std::string_view entry_path = "a.json") {
    std::vector<std::uint8_t> pak;
    const char magic[8] = {'I', 'S', 'L', 'W', 'E', 'P', 'A', 'K'};
    pak.insert(pak.end(), magic, magic + 8);
    append_u32_le(pak, ver);
    append_u32_le(pak, 10u); // rank
    const std::string id = "hostile.pak";
    append_u32_le(pak, static_cast<std::uint32_t>(id.size()));
    pak.insert(pak.end(), id.begin(), id.end());
    append_u32_le(pak, count);
    if (count == 1u) {
        append_u32_le(pak, static_cast<std::uint32_t>(entry_path.size()));
        pak.insert(pak.end(), entry_path.begin(), entry_path.end());
        append_u64_le(pak, 16ull);
        append_u64_le(pak, comp_len);
    }
    const Blake3Hash h = blake3_hash(pak);
    pak.insert(pak.end(), h.begin(), h.end());
    return pak;
}

std::string make_checksummed_replay_json(const JsonValue& payload) {
    const std::string canon = payload.to_canonical_json();
    const Blake3Hash h = blake3_hash(canon);
    JsonValue env = JsonValue::object();
    env["payload"] = payload;
    env["session_blake3"] = hex_encode(h);
    return env.to_canonical_json();
}

} // namespace

// =============================================================================
// GATE 6: V2 Persistence (128B Superblock), LzBlock, 7-Phase Crash Recovery, Hardening & Loopback QA
// =============================================================================
void gate_6_persistence_crash_recovery_sandbox() {
    std::cout
        << "[Gate 6] V2 Persistence (128B Superblock), LzBlock, 7-Phase Crash Recovery, Hardening & Loopback...\n";

    static_assert(sizeof(persistence::FileHeaderV2) == 192);
    static_assert(sizeof(persistence::RecordHeaderV2) == 64);
    static_assert(sizeof(persistence::DirectoryEntryV2) == 116);
    static_assert(sizeof(persistence::SuperblockPayloadV2) == 128);

    // 6.1 LzBlock & FramedLzBlock round-trip, golden stream, 6,000-zero run, malformed streams, ratio bomb
    {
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
        // Flip 1 bit in compressed PAYLOAD byte (not only CRC trailer, AP8-E10) -> MUST fail checksum.
        {
            auto fcomp_pay = fcomp;
            fcomp_pay[fcomp_pay.size() / 2u] ^= 0x04u;
            const auto r_pay = persistence::framed_lz_block_decompress(fcomp_pay, payload.size());
            CHECK_MSG(!r_pay.has_value(), "FramedLzBlock failed to reject flipped payload byte (AP8-E10)");
        }
        // Flip 1 bit in CRC trailer -> MUST fail checksum.
        fcomp.back() ^= 0x01u;
        CHECK(!persistence::framed_lz_block_decompress(fcomp, payload.size()).has_value());

        // Ratio bomb test: claim 10 MiB raw from compressed buffer -> MUST fail ParserBoundFailure.
        ParserLimits strict_lim{};
        strict_lim.max_decompression_ratio = 8u;
        const auto bomb = persistence::lz_block_decompress(comp, 10'000'000u, strict_lim);
        CHECK(!bomb.has_value() && bomb.error().kind == FailureKind::ParserBound);

        // High-repetition buffers (6,000 zeros & 65,536 zeros) MUST round-trip under default ParserLimits (ratio=64)
        std::vector<std::uint8_t> zeros6k(6000u, 0u);
        const auto c6k = persistence::lz_block_compress(zeros6k);
        const auto d6k = persistence::lz_block_decompress(c6k, zeros6k.size());
        CHECK_MSG(d6k.has_value() && *d6k == zeros6k, "6,000-zero LzBlock round-trip must succeed under default ratio");
        const auto fc6k = persistence::framed_lz_block_compress(zeros6k);
        const auto fd6k = persistence::framed_lz_block_decompress(fc6k, zeros6k.size());
        CHECK(fd6k.has_value() && *fd6k == zeros6k);

        std::vector<std::uint8_t> zeros64k(65536u, 0u);
        const auto c64k = persistence::lz_block_compress(zeros64k);
        const auto d64k = persistence::lz_block_decompress(c64k, zeros64k.size());
        CHECK(d64k.has_value() && *d64k == zeros64k);

        // Golden exact LzBlock byte vector for "ABCDABCD" (4 literal bytes + 4-byte match at offset 4 + empty tail)
        const std::vector<std::uint8_t> abcd2 = {'A', 'B', 'C', 'D', 'A', 'B', 'C', 'D'};
        const std::vector<std::uint8_t> expected_lz = {0x40u, 'A', 'B', 'C', 'D', 0x04u, 0x00u, 0x00u};
        CHECK(persistence::lz_block_compress(abcd2) == expected_lz);
        const auto dec_abcd2 = persistence::lz_block_decompress(expected_lz, abcd2.size());
        CHECK(dec_abcd2.has_value() && *dec_abcd2 == abcd2);

        // Malformed LZ streams MUST fail cleanly
        const std::vector<std::uint8_t> bad_zero_nonempty = {0x00u};
        CHECK(!persistence::lz_block_decompress(bad_zero_nonempty, 0u).has_value());
        CHECK(!persistence::lz_block_decompress({}, 8u).has_value());
        const std::vector<std::uint8_t> bad_eof_lit = {0xF0u}; // lit_len=15 extension missing
        CHECK(!persistence::lz_block_decompress(bad_eof_lit, 20u).has_value());
        const std::vector<std::uint8_t> bad_off_zero = {0x40u, 'A', 'B', 'C', 'D', 0x00u, 0x00u};
        CHECK(!persistence::lz_block_decompress(bad_off_zero, 8u).has_value());
        const std::vector<std::uint8_t> bad_off_oob = {0x40u, 'A', 'B', 'C', 'D', 0x10u, 0x00u};
        CHECK(!persistence::lz_block_decompress(bad_off_oob, 8u).has_value());
        const std::vector<std::uint8_t> bad_mat_eof = {0x4Fu, 'A', 'B', 'C', 'D', 0x04u, 0x00u};
        CHECK(!persistence::lz_block_decompress(bad_mat_eof, 40u).has_value());
        const std::vector<std::uint8_t> bad_short_framed = {0x01u, 0x02u};
        CHECK(!persistence::framed_lz_block_decompress(bad_short_framed, 2u).has_value());
    }

    // 6.2 7-Phase Crash Recovery (1..7), Torn-Header World Identity Recovery & Repair, Complete WLD3 Round-Trip
    const auto tmp_dir = std::filesystem::temp_directory_path() / "islwe_gate6_tests";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::create_directories(tmp_dir, ec);

    const Seed128 seed = seed128_from_u64(0x20260101ull, 0x99887766ull);
    const auto rs = *config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, rs);
    simulation::run_world_genesis(w, 120u);

    // Populate previously-unsaved authoritative channels to prove WLD3 round-trips 100% of state (C4)
    w.Hcal.barometric_phase_ticks = 43210;
    {
        world::FlashFloodGrid sg{};
        sg.chunk = ChunkCoord3D{1, 0, -1};
        sg.target_sump_node = 0;
        sg.active = true;
        sg.floor_mm[0] = -4000;
        sg.water_mL[0] = 250000;
        sg.flux_e_mL[0] = 1200;
        w.Hcal.surge_grids[sg.chunk] = sg;
    }
    {
        world::SpatialGasGrid gg{};
        gg.chunk = ChunkCoord3D{0, 0, 0};
        gg.parent_chamber_idx = 0;
        gg.draft_vx_mm_s = 420;
        gg.draft_vz_mm_s = -180;
        gg.active = true;
        gg.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::CH4)] = 55000;
        w.Hcal.gas_grids[gg.chunk] = gg;
    }
    w.Dcal.sluice_apertures[StableId{701, 1}] = 32768u;
    w.Dcal.door_states[StableId{702, 2}] = false;
    if (!w.E.entities.empty()) {
        w.E.entities[0].vel_mm_s = Vec3Mm{120, -30, 450};
        w.E.entities[0].yaw_mdeg = 90000;
        w.E.entities[0].pitch_mdeg = -15000;
        w.E.entities[0].stamina_ticks = 6'400 * kTicksPerMillisecond;
        w.E.entities[0].lantern_lit = false;
        w.E.entities[0].safety_lamp_intact = false;
        w.E.entities[0].faction_id = StableId{42, 99};
        w.E.entities[0].inventory_units[0] = 17;
        w.E.entities[0].inventory_units[5] = 3;
    }
    if (!w.Kappa.agent_knowledge.empty()) {
        auto& ak = w.Kappa.agent_knowledge.begin()->second;
        ak.visited_chunks.push_back(ChunkCoord3D{2, -1, 3});
        world::ParchmentMapItem pm{};
        pm.map_id = StableId{888, 1};
        pm.author_id = ak.agent_id;
        pm.authored_at = WorldTime{500};
        pm.known_chunks.push_back(ChunkCoord3D{0, 0, 0});
        pm.annotations.emplace_back("Flooded drift north");
        pm.contains_outdated_drift = true;
        ak.maps.push_back(std::move(pm));
    }
    {
        world::RumorPacket rp{};
        rp.origin_agent = StableId{11, 22};
        rp.claim = "Vein in drift 4";
        rp.chunk = ChunkCoord3D{3, -2, 1};
        rp.target_chunk = ChunkCoord3D{0, 0, 0};
        rp.hops = 2;
        rp.transit_ticks_remaining = 400;
        rp.confidence_q16 = 45'000;
        rp.emitted_at = WorldTime{100};
        w.Kappa.in_flight_rumors.push_back(std::move(rp));
    }
    if (!w.Lambda.regions.empty()) {
        auto& reg = w.Lambda.regions.begin()->second;
        reg.mycelial_vibration_tick = 777;
        reg.mycelial_vibration_src = Vec3Mm{1000, -2000, 3000};
    }
    if (!w.Sigma.expeditions.empty()) {
        w.Sigma.expeditions[0].members.push_back(StableId{33, 44});
        w.Sigma.expeditions[0].filed_route.push_back(ChunkCoord3D{1, -1, 0});
    }
    if (!w.Rho.spans.empty()) {
        w.Rho.spans[0].center_mm = Vec3Mm{1234, -5678, 9012};
        w.Rho.spans[0].rock_unit_id = 4;
        w.Rho.spans[0].gsi = 54;
        w.Rho.spans[0].sigma_ci_mpa = 72;
        w.Rho.spans[0].span_mm = 8400;
        w.Rho.spans[0].shoring_support_mm = 1200;
        w.Rho.spans[0].column_support_mm = 780;
        w.Rho.spans[0].precursor_pop_emitted = true;
        w.Rho.spans[0].pore_water_saturated = true;
        w.Rho.spans[0].principal_stress_s1_q16 = 81'920;
        w.Rho.spans[0].principal_stress_s2_q16 = 54'400;
        w.Rho.spans[0].principal_stress_s3_q16 = 31'200;
        w.Rho.spans[0].principal_stress_azimuth_q16 = 102'944;
        w.Rho.spans[0].span_azimuth_q16 = 51'472;
    }
    w.Rho.fires.push_back(world::ActiveFire{StableId{910, 1}, 0u, 1u, 12000, 980000, true, true});

    persistence::PlayerStateSnapshot pstate{};
    pstate.pos = QuantizedWorldPoint{16384, -4200, 12000};
    pstate.yaw_mdeg = 45000;
    pstate.pitch_mdeg = -12000;
    pstate.posture = 1;
    pstate.health_hp = 87;
    pstate.stamina_ticks = 7'350 * kTicksPerMillisecond;
    pstate.pulmonary_o2_ticks = 39'000 * kTicksPerMillisecond;
    pstate.body_temp_mK = 36'200 + 273'150;
    pstate.wetness_u16 = 21000;
    pstate.lamp_oil_mL = 640;
    pstate.lantern_lit = false;
    pstate.flares = 4;
    pstate.pitons = 6;
    pstate.chalk_charges = 19;
    pstate.shoring_timbers = 3;
    pstate.ore_collected = 5;
    pstate.inventory_units[2] = 9;
    pstate.visited_chunks.push_back(ChunkCoord3D{0, 0, 0});
    pstate.visited_chunks.push_back(ChunkCoord3D{1, 0, 0});

    const Blake3Hash expected_world_hash = w.compute_authoritative_hash();

    // 7-phase fault injection (1..7, including Phase 6 torn CRC AND Phase 7 full 192B header wipe)
    for (int fault_phase = 1; fault_phase <= 7; ++fault_phase) {
        const auto fpath = tmp_dir / ("crash_phase_" + std::to_string(fault_phase) + ".islwe");
        auto c_res = persistence::SaveContainer::create_new(fpath, w.Omega.world_id, seed);
        CHECK(c_res.has_value());
        auto& c = *c_res;
        // Default hashes MUST be real non-zero BLAKE3 hashes (M7)
        CHECK(std::memcmp(c.header().content_manifest_hash, persistence::default_content_manifest_hash().data(), 32u) ==
              0);
        CHECK(std::memcmp(c.header().generator_bundle_hash, persistence::default_generator_bundle_hash().data(), 32u) ==
              0);

        const auto sb1 = c.save_world_snapshot(w, true, &pstate);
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
                CHECK(rep.active_generation == gen1);
                CHECK(reopened->world_checkpoint_hash() == hash1);
                const auto lw = reopened->load_world_snapshot();
                CHECK(lw.has_value() && lw->compute_authoritative_hash() == expected_world_hash);
                if (lw && !lw->Rho.spans.empty()) {
                    const auto& sp0 = lw->Rho.spans[0];
                    CHECK(sp0.principal_stress_s1_q16 == 81'920 && sp0.principal_stress_s2_q16 == 54'400 &&
                          sp0.principal_stress_s3_q16 == 31'200 && sp0.principal_stress_azimuth_q16 == 102'944 &&
                          sp0.span_azimuth_q16 == 51'472 && sp0.column_support_mm == 780 && sp0.pore_water_saturated);
                }
                CHECK(lw.has_value() && simulation::verify_single_custodian_artifacts(*lw));
                const auto lps = reopened->load_player_state();
                CHECK(lps.has_value() && lps->health_hp == 87 && lps->lamp_oil_mL == 640 && !lps->lantern_lit &&
                      lps->visited_chunks.size() == 2u);
            } else {
                // Phase 5/6/7 wrote durable superblock -> reverse-scan MUST recover gen1 + 1, world identity, AND full
                // world!
                CHECK(rep.recovered_via_reverse_scan);
                CHECK(rep.identity_recovered);
                CHECK(rep.active_generation == gen1 + 1);
                CHECK(decode_stable_id_le(reopened->header().world_id) == w.Omega.world_id);
                const auto lw = reopened->load_world_snapshot();
                CHECK_MSG(lw.has_value() && lw->compute_authoritative_hash() == expected_world_hash,
                          "load_world_snapshot must succeed after torn header phase " + std::to_string(fault_phase));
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

                // repair_world_container on torn-header file MUST preserve identity and produce loadable save (C2)
                if (fault_phase >= 6) {
                    const JsonValue rj = tools::repair_world_container(fpath);
                    CHECK(rj.as_object().at("ok").as_bool(false));
                    const auto post_repair = persistence::SaveContainer::open_existing(fpath);
                    CHECK(post_repair.has_value());
                    if (post_repair) {
                        const auto rw = post_repair->load_world_snapshot();
                        CHECK(rw.has_value() && rw->compute_authoritative_hash() == expected_world_hash);
                    }
                }
            }
        }
    }

    // First-commit crash recovery (M1): fault during the very first transaction (no prior SB) -> opens cleanly as empty
    for (int fault_phase = 1; fault_phase <= 4; ++fault_phase) {
        const auto fpath = tmp_dir / ("first_commit_fault_" + std::to_string(fault_phase) + ".islwe");
        auto c = *persistence::SaveContainer::create_new(fpath, w.Omega.world_id, seed);
        persistence::SegmentWriteSpec seg{};
        seg.segment_type = persistence::SegmentTypeV2::DeltaArchive;
        seg.scope_id = StableId{123, 1};
        seg.state_class = world::StateClass::Irreversible;
        seg.raw_payload = {9, 8, 7, 6};
        CHECK(c.commit_transaction({seg}, fault_phase).has_value());

        persistence::RecoveryReport rep{};
        auto reopened = persistence::SaveContainer::open_existing(fpath, ParserLimits{}, &rep);
        CHECK_MSG(reopened.has_value(), "first-commit interrupted container must open cleanly");
        if (reopened) {
            CHECK(rep.active_generation == 0u);
            CHECK(rep.truncated_uncommitted_tail);
            // Subsequent clean commit on reopened empty container must succeed
            CHECK(reopened->save_world_snapshot(w, false).has_value());
        }
    }

    // 6.3 Hostile / crafted .islwe inputs (C3, M10, unsupported version, golden bytes)
    {
        const auto vpath = tmp_dir / "valid_base.islwe";
        auto c = *persistence::SaveContainer::create_new(vpath, w.Omega.world_id, seed);
        const auto sb = c.save_world_snapshot(w, true);
        CHECK(sb.has_value());
        const auto raw = read_raw_file(vpath);
        CHECK(raw.size() >= 192u);

        // Golden header byte layout verification (magic, version=3, header_size=192, endian, world_id hi_le||lo_le)
        CHECK(std::memcmp(raw.data(), "ISLWEWLD", 8u) == 0);
        CHECK(decode_u32_le(raw.data() + 0x008) == persistence::kContainerVersionV3);
        CHECK(decode_u32_le(raw.data() + 0x00C) == 192u);
        CHECK(decode_u32_le(raw.data() + 0x014) == 0x01020304u);
        CHECK(decode_u64_le(raw.data() + 0x018) == w.Omega.world_id.hi);
        CHECK(decode_u64_le(raw.data() + 0x020) == w.Omega.world_id.lo);

        // Unsupported container_version = 99 with valid CRC -> distinct "unsupported container version" error!
        {
            auto v99 = raw;
            encode_u32_le(v99.data() + 0x008, 99u);
            const std::uint32_t crc = crc32c(std::span<const std::uint8_t>(v99.data(), 0x0B8));
            encode_u32_le(v99.data() + 0x0B8, crc);
            const auto res = persistence::SaveContainer::open_from_bytes(v99);
            CHECK(!res.has_value());
            CHECK(res.error().kind == FailureKind::SchemaMismatch);
            CHECK(res.error().message.find("unsupported container version 99") != std::string::npos);
        }

        // Wrapping record payload_bytes = UINT64_MAX in header -> fails safely with ParserBoundFailure /
        // ChecksumFailure
        {
            auto wrap_pay = raw;
            const std::uint64_t sb_off = c.header().superblock_a_offset;
            encode_u64_le(wrap_pay.data() + sb_off + 0x18, 0xFFFFFFFFFFFFFFFFull);
            const auto res = persistence::SaveContainer::open_from_bytes(wrap_pay);
            CHECK(!res.has_value());
        }

        // Wrapping superblock offset = 0xFFFFFFFFFFFFFFC0 in header slot A -> fails safely (no OOB read)
        {
            auto wrap_off = raw;
            encode_u64_le(wrap_off.data() + 0x078, 0xFFFFFFFFFFFFFFC0ull);
            const std::uint32_t crc = crc32c(std::span<const std::uint8_t>(wrap_off.data(), 0x0B8));
            encode_u32_le(wrap_off.data() + 0x0B8, crc);
            // Reverse scan still finds real SB in tail; clear SB magic in tail so only hostile offset is tried
            const std::uint64_t sb_off = c.header().superblock_a_offset;
            wrap_off[sb_off] ^= 0xFFu;
            const auto res = persistence::SaveContainer::open_from_bytes(wrap_off);
            CHECK(!res.has_value());
        }

        // Crafted superblock with wrapping directory_record_offset = 0xFFFFFFFFFFFFFFC0 (valid record CRC+BLAKE3!)
        {
            std::vector<std::uint8_t> forged(raw.begin(), raw.begin() + 192);
            // Build a 128-byte superblock payload pointing directory_record_offset to 0xFFFFFFFFFFFFFFC0
            std::array<std::uint8_t, 128> sb_bytes{};
            encode_u64_le(sb_bytes.data() + 0x00, 1ull);
            encode_u64_le(sb_bytes.data() + 0x30, 0xFFFFFFFFFFFFFFC0ull);
            const Blake3Hash sbh = blake3_hash(sb_bytes);
            std::array<std::uint8_t, 64> rh{};
            encode_u32_le(rh.data() + 0x00, persistence::kRecordMagicV3);
            encode_u16_le(rh.data() + 0x04, static_cast<std::uint16_t>(persistence::RecordTypeV2::Superblock));
            encode_u16_le(rh.data() + 0x06, 64u);
            encode_u32_le(rh.data() + 0x08, 3u);
            encode_u64_le(rh.data() + 0x10, 1ull);
            encode_u64_le(rh.data() + 0x18, 128ull);
            encode_u64_le(rh.data() + 0x20, 128ull);
            encode_u32_le(rh.data() + 0x28, 0u); // None
            encode_u32_le(rh.data() + 0x2C, crc32c(sb_bytes));
            std::memcpy(rh.data() + 0x30, sbh.data(), 16u);
            forged.insert(forged.end(), rh.begin(), rh.end());
            forged.insert(forged.end(), sb_bytes.begin(), sb_bytes.end());
            encode_u64_le(forged.data() + 0x078, 192ull);
            encode_u64_le(forged.data() + 0x080, 1ull);
            encode_u32_le(forged.data() + 0x0B8, crc32c(std::span<const std::uint8_t>(forged.data(), 0x0B8)));
            const auto res = persistence::SaveContainer::open_from_bytes(forged);
            CHECK(!res.has_value());
        }

        // Tombstone record test: tombstone DerivedCache and verify it is removed while world_checkpoint_hash is intact
        {
            const auto h_before = c.world_checkpoint_hash();
            const auto ts = c.tombstone_segment(persistence::SegmentTypeV2::DerivedCache, w.Omega.world_id);
            CHECK(ts.has_value());
            CHECK(c.world_checkpoint_hash() == h_before);
            CHECK(!c.read_segment(persistence::SegmentTypeV2::DerivedCache, w.Omega.world_id).has_value());
        }

        // SafeToSkip unknown future segment type test
        {
            persistence::SegmentWriteSpec future_seg{};
            future_seg.segment_type = static_cast<persistence::SegmentTypeV2>(99u);
            future_seg.scope_id = StableId{555, 1};
            future_seg.state_class = world::StateClass::Derivable;
            future_seg.flags = persistence::kRecordFlagSafeToSkip;
            future_seg.raw_payload = {1, 2, 3, 4};
            CHECK(c.commit_transaction({future_seg}).has_value());
            auto re = persistence::SaveContainer::open_existing(vpath);
            CHECK(re.has_value());
            if (re) {
                auto all = re->read_all_live_segments();
                CHECK(all.has_value()); // unknown SafeToSkip segment skipped cleanly
            }
        }
    }

    // Dual Superblock A/B alternation, corrupted newer superblock fallback, and checksum/header corruption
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

        // Corrupt Slot A's (gen 3) superblock record on disk -> open_existing falls back cleanly to Slot B (gen 2).
        {
            const auto fb_path = tmp_dir / "dual_superblock_fallback.islwe";
            std::filesystem::copy_file(ab_path, fb_path, std::filesystem::copy_options::overwrite_existing);
            std::fstream fs(fb_path, std::ios::binary | std::ios::in | std::ios::out);
            fs.seekp(static_cast<std::streamoff>(sb3_off) + 72, std::ios::beg);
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
            fs.seekp(static_cast<std::streamoff>(dir3_off) + 64, std::ios::beg);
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
            fs.seekp(static_cast<std::streamoff>(seg_off) + 64, std::ios::beg);
            char orig = 0;
            fs.read(&orig, 1);
            orig ^= static_cast<char>(0xFF);
            fs.seekp(static_cast<std::streamoff>(seg_off) + 64, std::ios::beg);
            fs.write(&orig, 1);
            fs.close();

            const auto reopened = persistence::SaveContainer::open_existing(seg_bad_path);
            CHECK(reopened.has_value());
            if (reopened) {
                const auto segs = reopened->read_all_live_segments();
                CHECK(!segs.has_value() && segs.error().kind == FailureKind::ChecksumMismatch);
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

    // Drop derivable caches + atomic compact() preserve world_checkpoint_hash bit-identically.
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
        CHECK(loaded_w->compute_authoritative_hash() == expected_world_hash);
    }

    // 6.4 Mod Sandbox Path Traversal, Hostile .islwepak & Deterministic Mounting (§16.2, AP8-A2, AP8-E1, AP8-E11)
    CHECK(!world::validate_sandboxed_pak_path("../secret.json").has_value());
    CHECK(!world::validate_sandboxed_pak_path("a/../b.json").has_value());
    CHECK(!world::validate_sandboxed_pak_path("/etc/passwd").has_value());
    CHECK(!world::validate_sandboxed_pak_path("\\etc\\passwd").has_value());
    CHECK(!world::validate_sandboxed_pak_path("C:\\Windows\\cmd.exe").has_value());
    CHECK(!world::validate_sandboxed_pak_path("mods/native.dll").has_value());
    CHECK(!world::validate_sandboxed_pak_path("mods/native.dll.").has_value());
    CHECK(!world::validate_sandboxed_pak_path("mods/native.exe ").has_value());
    CHECK(!world::validate_sandboxed_pak_path(std::string_view("packs/a\0b.json", 14u)).has_value());
    CHECK(world::validate_sandboxed_pak_path("packs/delver_expansion/biomes.json").has_value());

    // Enforce max_directory_entries = 262,144 limit in validate_mod_package (AP8-A2, AP8-E11)
    {
        world::ModPackageManifest huge_mod{};
        huge_mod.package_id_utf8 = "mod.too_many_entries";
        huge_mod.explicit_load_rank = 1u;
        huge_mod.entry_paths.assign(ParserLimits{}.max_directory_entries + 1u, "data/x.json");
        CHECK(!world::validate_mod_package(huge_mod, ParserLimits{}).ok());
    }

    // Reject symlinked source entry in build_islwepak when OS permits symlink creation (AP8-A2)
    {
        const auto sym_dir = tmp_dir / "pak_symlink_src";
        const auto ext_file = tmp_dir / "outside_secret.txt";
        std::filesystem::create_directories(sym_dir, ec);
        {
            std::ofstream ofs(ext_file, std::ios::binary);
            ofs << "secret";
        }
        std::error_code sym_ec;
        std::filesystem::create_symlink(ext_file, sym_dir / "escape.txt", sym_ec);
        if (!sym_ec) {
            const auto sym_pak = tools::build_islwepak(sym_dir, tmp_dir / "sym_out.islwepak", "mod.sym", 1u);
            CHECK_MSG(!sym_pak.ok, "build_islwepak must reject symlinked source entries (AP8-A2)");
        }
    }

    std::vector<world::ModPackageManifest> mods = {
        {"mod.z", 10, {}, {}},
        {"mod.b", 5, {}, {}},
        {"mod.a", 5, {}, {}},
    };
    world::sort_mod_packages_deterministic(mods);
    CHECK(mods[0].package_id_utf8 == "mod.a" && mods[1].package_id_utf8 == "mod.b" &&
          mods[2].package_id_utf8 == "mod.z");

    // Hostile .islwepak: wrapping comp_len, huge count, unsupported version
    {
        const auto bad_wrap = make_hostile_pak(1u, 1u, 0xFFFFFFFFFFFFFFF0ull);
        const auto r_wrap = tools::verify_islwepak_bytes(bad_wrap);
        CHECK(!r_wrap.has_value());

        const auto bad_cnt = make_hostile_pak(1u, 0xFFFFFFFFu, 0ull);
        const auto r_cnt = tools::verify_islwepak_bytes(bad_cnt);
        CHECK(!r_cnt.has_value() && r_cnt.error().kind == FailureKind::ParserBound);

        const auto bad_ver = make_hostile_pak(99u, 0u, 0ull);
        const auto r_ver = tools::verify_islwepak_bytes(bad_ver);
        CHECK(!r_ver.has_value() && r_ver.error().kind == FailureKind::SchemaMismatch);
    }

    // Build & mount real .islwepak including a 6,000-zero-byte file + deterministic mounting order
    {
        const auto mods_dir = tmp_dir / "mods";
        const auto src_a = tmp_dir / "pak_src_a";
        const auto src_b = tmp_dir / "pak_src_b";
        std::filesystem::create_directories(mods_dir, ec);
        std::filesystem::create_directories(src_a / "data", ec);
        std::filesystem::create_directories(src_b / "data", ec);
        {
            std::ofstream ofs(src_a / "data" / "zeros.bin", std::ios::binary);
            std::vector<char> z(6000u, '\0');
            ofs.write(z.data(), static_cast<std::streamsize>(z.size()));
        }
        {
            std::ofstream ofs(src_b / "data" / "info.json", std::ios::binary);
            ofs << "{\"ok\":true}\n";
        }
        const auto pb1 = tools::build_islwepak(src_a, mods_dir / "z_mod.islwepak", "mod.zeta", 20u);
        const auto pb2 = tools::build_islwepak(src_b, mods_dir / "a_mod.islwepak", "mod.alpha", 10u);
        CHECK(pb1.ok && pb2.ok);
        const auto mounted = tools::mount_mod_packages(mods_dir);
        CHECK(mounted.has_value() && mounted->size() == 2u);
        if (mounted && mounted->size() == 2u) {
            CHECK((*mounted)[0].package_id_utf8 == "mod.alpha" && (*mounted)[1].package_id_utf8 == "mod.zeta");
        }
    }

    // 6.5 Hostile Replay JSON bounds & type safety (Part A §1)
    {
        JsonValue p = JsonValue::object();
        p["format"] = "ISLWE-REPLAY-V4";
        p["master_seed_hex"] = hex_encode(seed);
        p["preset_id"] = "default";
        p["history_years"] = 200;
        p["fixed_step_ticks"] = kEnvStepTicks20Hz;
        p["end_tick"] = static_cast<std::int64_t>(1'000'000'000'000'000LL); // 10^15 DoS tick count
        p["identity_hash"] = hex_encode(rs.identity_hash);
        p["gameplay_hash"] = hex_encode(rs.gameplay_hash);
        p["expected_final_hash"] = hex_encode(expected_world_hash);
        const auto huge_res = simulation::ReplaySession::from_json_verified(make_checksummed_replay_json(p));
        CHECK(!huge_res.has_value() && huge_res.error().kind == FailureKind::ParserBound);

        // Non-string "format" MUST return SchemaFailure cleanly (never throw)
        p["end_tick"] = 100;
        p["format"] = 12345;
        const auto bad_fmt = simulation::ReplaySession::from_json_verified(make_checksummed_replay_json(p));
        CHECK(!bad_fmt.has_value() && bad_fmt.error().kind == FailureKind::SchemaMismatch);
    }

    // 6.6 LoopbackQaServer hardening unit tests (127.0.0.1 round-trip, 64 KiB cap, RST recovery, Part A §5)
    {
        runtime::LoopbackQaServer srv;
        CHECK(srv.start(0u)); // OS-assigned ephemeral loopback port
        const std::uint16_t port = srv.bound_port();
        CHECK(port > 0u);

        auto connect_loopback = [&](std::uint16_t p) -> std::uintptr_t {
            const auto sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#ifdef _WIN32
            if (sock == INVALID_SOCKET) return static_cast<std::uintptr_t>(-1);
#else
            if (sock < 0) return static_cast<std::uintptr_t>(-1);
#endif
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(p);
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (connect(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
#ifdef _WIN32
                closesocket(sock);
#else
                close(sock);
#endif
                return static_cast<std::uintptr_t>(-1);
            }
            return static_cast<std::uintptr_t>(sock);
        };
        auto close_client_sock = [](std::uintptr_t s) {
            if (s == static_cast<std::uintptr_t>(-1)) return;
#ifdef _WIN32
            closesocket(static_cast<SOCKET>(s));
#else
            close(static_cast<int>(s));
#endif
        };

        // Wire LoopbackQaServer to the REAL game QA command dispatcher (runtime::dispatch_qa_command, 3.T)
        const auto qa_rules = *config::resolve_rule_stack("default", seed);
        world::World qa_world = world::World::create(seed, qa_rules);
        simulation::run_world_genesis(qa_world, 50u);
        runtime::InfiniteWorldStreamer qa_streamer(seed, 0u);
        qa_streamer.set_attached_world(&qa_world);
        float qa_lx = 16.384f, qa_ly = 12.4f, qa_lz = 16.384f;
        float qa_prev_lx = qa_lx, qa_prev_ly = qa_ly, qa_prev_lz = qa_lz;
        qa_streamer.teleport_to_chunk(0, 0, 0, qa_lx, qa_ly, qa_lz, true);
        float qa_yaw = 0.0f, qa_pitch = 0.0f;
        float qa_look_dx = 0.0f, qa_look_dy = 0.0f, qa_look_dz = -1.0f;
        bool qa_paused = false, qa_stance_ov = false, qa_crouch = false, qa_crawl = false;
        runtime::FpsControllerState qa_ctrl{};
        int hammer_cb_count = 0;
        std::string last_screenshot_req;

        auto handler = [&](const JsonValue& cmd) {
            runtime::QaDispatchContext qctx{};
            qctx.world = &qa_world;
            qctx.streamer = &qa_streamer;
            qctx.fps_ctrl = &qa_ctrl;
            qctx.lx = &qa_lx;
            qctx.ly = &qa_ly;
            qctx.lz = &qa_lz;
            qctx.prev_lx = &qa_prev_lx;
            qctx.prev_ly = &qa_prev_ly;
            qctx.prev_lz = &qa_prev_lz;
            qctx.yaw = &qa_yaw;
            qctx.pitch = &qa_pitch;
            qctx.look_dx = &qa_look_dx;
            qctx.look_dy = &qa_look_dy;
            qctx.look_dz = &qa_look_dz;
            qctx.paused = &qa_paused;
            qctx.controls_hint_visible = true;
            qctx.qa_stance_override = &qa_stance_ov;
            qctx.qa_crouch = &qa_crouch;
            qctx.qa_crawl = &qa_crawl;
            qctx.on_hammer_tap = [&](bool, float, float) { ++hammer_cb_count; };
            qctx.on_request_screenshot = [&](const std::string& p) {
                if (p.size() >= 4u && p.substr(p.size() - 4u) == ".bmp") {
                    last_screenshot_req = p;
                    return true;
                }
                return false;
            };
            return runtime::dispatch_qa_command(cmd, qctx);
        };

        // 1. Valid NDJSON request -> canonical JSON reply from real game QA dispatcher
        {
            const auto cli = connect_loopback(port);
            CHECK(cli != static_cast<std::uintptr_t>(-1));
            if (cli != static_cast<std::uintptr_t>(-1)) {
                const std::string msg = "{\"op\":\"status\"}\n";
#ifdef _WIN32
                (void)send(static_cast<SOCKET>(cli), msg.data(), static_cast<int>(msg.size()), 0);
#else
                (void)send(static_cast<int>(cli), msg.data(), msg.size(), 0);
#endif
                for (int i = 0; i < 20; ++i) {
                    srv.poll(handler);
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                char rbuf[4096]{};
#ifdef _WIN32
                const int rn = recv(static_cast<SOCKET>(cli), rbuf, sizeof(rbuf) - 1, 0);
#else
                const ssize_t rn = recv(static_cast<int>(cli), rbuf, sizeof(rbuf) - 1, 0);
#endif
                CHECK(rn > 0);
                if (rn > 0) {
                    const std::string reply(rbuf, static_cast<std::size_t>(rn));
                    CHECK(reply.find("\"ok\":true") != std::string::npos &&
                          reply.find("\"op\":\"status\"") != std::string::npos &&
                          reply.find("\"stance\":\"walk\"") != std::string::npos);
                }
                close_client_sock(cli);
                for (int i = 0; i < 10; ++i) {
                    srv.poll(handler);
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
                CHECK(!srv.has_client());
            }
        }

        // 2. Oversized unterminated line (> 64 KiB) -> server disconnects client and accepts next client
        {
            const auto cli = connect_loopback(port);
            CHECK(cli != static_cast<std::uintptr_t>(-1));
            if (cli != static_cast<std::uintptr_t>(-1)) {
                const std::string flood(70000u, 'A');
                std::size_t off = 0;
                while (off < flood.size()) {
                    const std::size_t chunk = std::min<std::size_t>(4096u, flood.size() - off);
#ifdef _WIN32
                    const int s = send(static_cast<SOCKET>(cli), flood.data() + off, static_cast<int>(chunk), 0);
#else
                    const ssize_t s = send(static_cast<int>(cli), flood.data() + off, chunk, 0);
#endif
                    if (s <= 0) break;
                    off += static_cast<std::size_t>(s);
                    srv.poll(handler);
                }
                for (int i = 0; i < 25 && srv.has_client(); ++i) {
                    srv.poll(handler);
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                CHECK_MSG(!srv.has_client(), "LoopbackQaServer must disconnect client exceeding 64 KiB buffer");
                close_client_sock(cli);
            }
        }

        // 3. Abrupt RST disconnect -> server must clear client_sock_ and remain usable
        {
            const auto cli = connect_loopback(port);
            CHECK(cli != static_cast<std::uintptr_t>(-1));
            if (cli != static_cast<std::uintptr_t>(-1)) {
                for (int i = 0; i < 10 && !srv.has_client(); ++i) {
                    srv.poll(handler);
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                CHECK(srv.has_client());
                linger lg{};
                lg.l_onoff = 1;
                lg.l_linger = 0;
#ifdef _WIN32
                (void)setsockopt(static_cast<SOCKET>(cli), SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&lg),
                                 sizeof(lg));
#else
                (void)setsockopt(static_cast<int>(cli), SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
#endif
                close_client_sock(cli);
                for (int i = 0; i < 20 && srv.has_client(); ++i) {
                    srv.poll(handler);
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                CHECK_MSG(!srv.has_client(), "LoopbackQaServer must recover from abrupt RST");
            }
        }

        // 4. Post-RST second client: verify peer is strictly 127.0.0.1, invalid NDJSON returns error, and all 9 ops
        // succeed (AP7-E18)
        {
            const auto cli = connect_loopback(port);
            CHECK(cli != static_cast<std::uintptr_t>(-1));
            if (cli != static_cast<std::uintptr_t>(-1)) {
                sockaddr_in peer{};
#ifdef _WIN32
                int plen = static_cast<int>(sizeof(peer));
                CHECK(getpeername(static_cast<SOCKET>(cli), reinterpret_cast<sockaddr*>(&peer), &plen) == 0);
#else
                socklen_t plen = sizeof(peer);
                CHECK(getpeername(static_cast<int>(cli), reinterpret_cast<sockaddr*>(&peer), &plen) == 0);
#endif
                CHECK(peer.sin_addr.s_addr == htonl(INADDR_LOOPBACK));

                auto roundtrip = [&](const std::string& line) -> std::string {
#ifdef _WIN32
                    (void)send(static_cast<SOCKET>(cli), line.data(), static_cast<int>(line.size()), 0);
#else
                    (void)send(static_cast<int>(cli), line.data(), line.size(), 0);
#endif
                    for (int i = 0; i < 20; ++i) {
                        srv.poll(handler);
                        std::this_thread::sleep_for(std::chrono::milliseconds(3));
                    }
                    std::string out;
                    char rbuf[4096]{};
                    for (int r = 0; r < 8; ++r) {
#ifdef _WIN32
                        const int rn = recv(static_cast<SOCKET>(cli), rbuf, sizeof(rbuf) - 1, 0);
#else
                        const ssize_t rn = recv(static_cast<int>(cli), rbuf, sizeof(rbuf) - 1, 0);
#endif
                        if (rn <= 0) break;
                        out.append(rbuf, static_cast<std::size_t>(rn));
                        if (out.find('\n') != std::string::npos) break;
                    }
                    return out;
                };

                const std::string bad_reply = roundtrip("{not valid json\n");
                CHECK_MSG(bad_reply.find("invalid_ndjson") != std::string::npos,
                          "Malformed NDJSON must return invalid_ndjson: got " + bad_reply);

                const std::string unk_reply = roundtrip("{\"op\":\"nonexistent_op\"}\n");
                CHECK_MSG(unk_reply.find("\"ok\":false") != std::string::npos &&
                              unk_reply.find("unknown_op") != std::string::npos,
                          "Unknown QA op must return ok:false unknown_op: got " + unk_reply);

                // Exercise every real game QA command and verify real state mutation (closes 3.T QA echo stub)
                const float lx0 = qa_lx;
                const std::string r_move = roundtrip("{\"op\":\"move\",\"dx\":500000}\n"); // Must clamp to +32768 mm!
                CHECK_MSG(r_move.find("\"ok\":true") != std::string::npos && std::fabs((qa_lx - lx0) - 32.768f) < 0.01f,
                          "3.T: QA move must move player and clamp single delta to 32768 mm");
                qa_lx = lx0;

                const std::string r_look = roundtrip("{\"op\":\"look\",\"dyaw_mrad\":785,\"dpitch_mrad\":100}\n");
                CHECK_MSG(r_look.find("\"ok\":true") != std::string::npos && std::fabs(qa_yaw - 0.785f) < 0.01f &&
                              std::fabs(qa_pitch - 0.100f) < 0.01f,
                          "3.T: QA look must update real yaw/pitch/look vector");
                CHECK_MSG(r_look.find("\"pitch_mrad\":100") != std::string::npos &&
                              r_look.find("\"frame\":") != std::string::npos &&
                              r_look.find("\"mouse_captured\":") != std::string::npos &&
                              r_look.find("\"controls_hint_visible\":true") != std::string::npos,
                          "3.T: QA look reply must expose pitch_mrad, frame, mouse_captured, and "
                          "controls_hint_visible");

                const std::string r_shot_ok = roundtrip("{\"op\":\"screenshot\",\"path\":\"frame.bmp\"}\n");
                CHECK_MSG(r_shot_ok.find("\"ok\":true") != std::string::npos && last_screenshot_req == "frame.bmp",
                          "3.T: QA screenshot op must accept .bmp path and invoke callback");
                const std::string r_shot_bad = roundtrip("{\"op\":\"screenshot\",\"path\":\"bad.txt\"}\n");
                CHECK_MSG(r_shot_bad.find("\"ok\":false") != std::string::npos &&
                              r_shot_bad.find("screenshot_rejected") != std::string::npos,
                          "3.T: QA screenshot op must reject non-.bmp path");

                const std::string r_status = roundtrip("{\"op\":\"status\"}\n");
                CHECK_MSG(r_status.find("\"sdf_low_mm\":") != std::string::npos &&
                              r_status.find("\"sdf_mid_mm\":") != std::string::npos &&
                              r_status.find("\"sdf_chest_mm\":") != std::string::npos &&
                              r_status.find("\"sdf_head_mm\":") != std::string::npos &&
                              r_status.find("\"sdf_support_mm\":") != std::string::npos &&
                              r_status.find("\"melee_hits_total\":0") != std::string::npos &&
                              r_status.find("\"defeated_predators\":0") != std::string::npos,
                          "3.T: QA status reply must expose live sdf_*_mm clearance and melee counters");

                const std::string r_creatures = roundtrip("{\"op\":\"creatures\"}\n");
                CHECK_MSG(r_creatures.find("\"ok\":true") != std::string::npos &&
                              r_creatures.find("\"creatures\":[") != std::string::npos,
                          "3.T: QA creatures op must return ok:true and creatures array");

                const std::string r_crouch = roundtrip("{\"op\":\"stance\",\"mode\":\"crouch\"}\n");
                CHECK_MSG(r_crouch.find("\"stance\":\"crouch\"") != std::string::npos && qa_stance_ov && qa_crouch &&
                              qa_ctrl.crouching,
                          "3.T: QA stance crouch must mutate real PlayState & FpsControllerState");
                const std::string r_crawl = roundtrip("{\"op\":\"stance\",\"mode\":\"crawl\"}\n");
                CHECK_MSG(r_crawl.find("\"stance\":\"crawl\"") != std::string::npos && qa_crawl && qa_ctrl.crawling,
                          "3.T: QA stance crawl must mutate real PlayState & FpsControllerState");
                const std::string r_walk = roundtrip("{\"op\":\"stance\",\"mode\":\"walk\"}\n");
                CHECK_MSG(r_walk.find("\"stance\":\"walk\"") != std::string::npos && !qa_stance_ov && !qa_crawl,
                          "3.T: QA stance walk must clear override");

                const std::string r_pause1 = roundtrip("{\"op\":\"pause\"}\n");
                CHECK_MSG(r_pause1.find("\"paused\":true") != std::string::npos && qa_paused,
                          "3.T: QA pause must toggle real paused state on");
                const std::string r_pause2 = roundtrip("{\"op\":\"pause\"}\n");
                CHECK_MSG(r_pause2.find("\"paused\":false") != std::string::npos && !qa_paused,
                          "3.T: QA pause must toggle real paused state off");

                const std::string r_ham = roundtrip("{\"op\":\"hammer_tap\"}\n");
                CHECK_MSG(r_ham.find("\"ok\":true") != std::string::npos &&
                              r_ham.find("\"hammer_echo_mm\":") != std::string::npos && hammer_cb_count == 1,
                          "3.T: QA hammer_tap must execute real survey hammer strike");

                const std::string r_sl = roundtrip("{\"op\":\"sluice\"}\n");
                CHECK_MSG(r_sl.find("\"ok\":true") != std::string::npos &&
                              r_sl.find("\"sluice_toggled\":") != std::string::npos,
                          "3.T: QA sluice must execute real toggle_nearest_sluice");

                const std::string r_int = roundtrip("{\"op\":\"interact\"}\n");
                CHECK_MSG(r_int.find("\"ok\":true") != std::string::npos &&
                              r_int.find("\"interacted\":") != std::string::npos,
                          "3.T: QA interact must execute real try_interact");

                const std::string r_blz = roundtrip("{\"op\":\"blaze\"}\n");
                CHECK_MSG(r_blz.find("\"ok\":true") != std::string::npos &&
                              r_blz.find("\"blaze_placed\":") != std::string::npos,
                          "3.T: QA blaze must execute real place_chalk_blaze");

                const std::string r_st = roundtrip("{\"op\":\"status\"}\n");
                CHECK_MSG(r_st.find("\"ok\":true") != std::string::npos &&
                              r_st.find("\"entities\":") != std::string::npos,
                          "3.T: QA status must report live streamer entity count and chunk");
                close_client_sock(cli);
            }
        }

        srv.stop();
    }

    // Commit E verification: PLS2 PlayerStateSnapshot macro_shift + breadcrumb round-trip & drop_derivable_caches
    // (AP1-A2, AP5-A3, AP5-D3)
    {
        const auto pls2_path = tmp_dir / "pls2_roundtrip.islwe";
        auto sc = persistence::SaveContainer::create_new(pls2_path, w.Omega.world_id, seed);
        CHECK(sc.has_value());
        persistence::PlayerStateSnapshot ps{};
        ps.pos = QuantizedWorldPoint{16'384, 12'450, 16'384};
        ps.macro_shift = MacroCoord{3, -1, 2};
        ps.yaw_mdeg = 45'000;
        ps.pitch_mdeg = -12'500;
        ps.posture = 1;
        ps.health_hp = 78;
        ps.stamina_ticks = 6'400 * kTicksPerMillisecond;
        ps.pulmonary_o2_ticks = 31'200 * kTicksPerMillisecond;
        ps.body_temp_mK = 34'700 + 273'150;
        ps.wetness_u16 = 42'000;
        ps.lamp_oil_mL = 620;
        ps.lantern_lit = true;
        ps.safety_lamp_intact = false;
        ps.free_fly = true;
        ps.flares = 3;
        ps.pitons = 5;
        ps.ore_collected = 4;
        ps.flora_collected = 2;
        ps.artifacts_collected = 1;
        ps.maps_collected = 2;
        ps.defeated_predators = 3;
        ps.death_count = 1;
        ps.has_breadcrumb = true;
        ps.breadcrumb_chunk = ChunkCoord3D{1, 0, -2};
        ps.breadcrumb_mm = Vec3Mm{49'152, 12'000, -49'152};
        ps.visited_chunks = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, -2}};

        const auto sb = sc->save_world_snapshot(w, true, &ps);
        CHECK(sb.has_value());
        const Blake3Hash cp_before = sc->world_checkpoint_hash();

        auto reopened = persistence::SaveContainer::open_existing(pls2_path);
        CHECK(reopened.has_value());
        auto loaded_ps = reopened->load_player_state();
        CHECK(loaded_ps.has_value());
        if (loaded_ps) {
            CHECK(loaded_ps->macro_shift == ps.macro_shift);
            CHECK(loaded_ps->safety_lamp_intact == false && loaded_ps->free_fly == true);
            CHECK(loaded_ps->defeated_predators == 3u && loaded_ps->death_count == 1u);
            CHECK(loaded_ps->has_breadcrumb && loaded_ps->breadcrumb_chunk == ps.breadcrumb_chunk &&
                  loaded_ps->breadcrumb_mm == ps.breadcrumb_mm);
            CHECK(loaded_ps->visited_chunks.size() == 2u);
        }

        // drop_derivable_caches preserves world_checkpoint_hash & PlayerState bit-identically (AP5-D3)
        const auto drop_sb = reopened->drop_derivable_caches();
        CHECK(drop_sb.has_value());
        CHECK(reopened->world_checkpoint_hash() == cp_before);
        auto after_drop_ps = reopened->load_player_state();
        CHECK(after_drop_ps.has_value() && after_drop_ps->macro_shift == ps.macro_shift);

        // Commit G WLD3 round-trip: stelae, scent, faction_knowledge, rumors, ecology ledger, active_jobs & caravan
        // routes
        world::World wg = world::World::create(seed, rs);
        simulation::run_world_genesis(wg, 200u);
        simulation::inject_chamber_scent(wg, wg.Hcal.chambers[0].chunk, 44'000);
        CHECK(simulation::queue_recipe_job(wg, 0u, 2u));
        CHECK(simulation::dispatch_trade_caravan(wg, 0u, 1u, 8u, 2));
        simulation::step_ecology(wg, 1000);
        const auto wg_hash = wg.compute_authoritative_hash();
        const auto wg_path = tmp_dir / "wld3_commit_g_roundtrip.islwe";
        auto scg = persistence::SaveContainer::create_new(wg_path, wg.Omega.world_id, seed);
        CHECK(scg.has_value() && scg->save_world_snapshot(wg, true).has_value());
        auto rcg = persistence::SaveContainer::open_existing(wg_path);
        CHECK(rcg.has_value());
        auto wg_loaded = rcg->load_world_snapshot();
        CHECK(wg_loaded.has_value());
        if (wg_loaded) {
            CHECK_MSG(wg_loaded->compute_authoritative_hash() == wg_hash,
                      "WLD3 Commit G round-trip authoritative hash mismatch!");
            CHECK(wg_loaded->Dcal.stelae.size() == wg.Dcal.stelae.size() && !wg_loaded->Dcal.stelae.empty());
            CHECK(wg_loaded->Xi.active_jobs.size() == 1u && wg_loaded->Xi.caravans.size() == 1u &&
                  !wg_loaded->Xi.caravans[0].route.empty());
            CHECK(wg_loaded->Hcal.chambers[0].scent_intensity_q16 == 44'000);
            CHECK(!wg_loaded->Kappa.faction_knowledge.empty());
        }
    }

    // 6.10 Commit H Appendix 5 Persistence Conformance Suite (AP5-C1..C3, AP5-E1..E3, AP5-E6, AP5-E7, A-05)
    {
        // A. AP5-E1: Exact Golden Byte Vectors for LzBlock (3 fixed inputs) & V2 Container Binary Layouts
        {
            const std::vector<std::uint8_t> lz_empty = persistence::lz_block_compress({});
            CHECK(lz_empty.empty());

            const std::array<std::uint8_t, 5> in_lit = {'I', 'S', 'L', 'W', 'E'};
            const std::vector<std::uint8_t> exp_lit = {0x50, 0x49, 0x53, 0x4C, 0x57, 0x45};
            CHECK_MSG(persistence::lz_block_compress(in_lit) == exp_lit, "LzBlock golden literal vector mismatch!");

            const std::array<std::uint8_t, 16> in_run = {'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A',
                                                         'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A'};
            const std::vector<std::uint8_t> exp_run = {0x1B, 0x41, 0x01, 0x00, 0x00};
            CHECK_MSG(persistence::lz_block_compress(in_run) == exp_run, "LzBlock golden run vector mismatch!");

            const std::array<std::uint8_t, 12> in_rep = {'A', 'B', 'C', 'D', 'A', 'B', 'C', 'D', 'A', 'B', 'C', 'D'};
            const std::vector<std::uint8_t> exp_rep = {0x44, 0x41, 0x42, 0x43, 0x44, 0x04, 0x00, 0x00};
            CHECK_MSG(persistence::lz_block_compress(in_rep) == exp_rep, "LzBlock golden repeat vector mismatch!");

            // Fixed 192B header + 64B record header + 116B directory entry + 128B superblock byte-for-byte check
            const auto gpath = tmp_dir / "golden_v2_layout.islwe";
            const WorldId gwid{0x0123456789ABCDEFull, 0xFEDCBA9876543210ull};
            const Seed128 gseed{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
            Blake3Hash gcmh{}, ggbh{};
            gcmh.fill(0x11u);
            ggbh.fill(0x22u);
            auto gsc = persistence::SaveContainer::create_new(gpath, gwid, gseed, gcmh, ggbh);
            CHECK(gsc.has_value());
            if (gsc) {
                persistence::SegmentWriteSpec sp{};
                sp.segment_type = persistence::SegmentTypeV2::DeltaArchive;
                sp.scope_id = gwid;
                sp.logical_sequence = 7ull;
                sp.state_class = world::StateClass::Authoritative;
                sp.flags = 0u;
                sp.codec = persistence::CodecIdV2::None;
                sp.raw_payload = {'H', 'E', 'L', 'L', 'O'};
                const auto gsb = gsc->commit_transaction({sp});
                CHECK(gsb.has_value());

                std::ifstream rf(gpath, std::ios::binary);
                const std::vector<std::uint8_t> fbytes((std::istreambuf_iterator<char>(rf)),
                                                       std::istreambuf_iterator<char>());
                CHECK(fbytes.size() >= 192u + 64u);
                // Verify exact header byte positions & little-endian world_id (hi_le then lo_le)
                const std::array<std::uint8_t, 8> exp_magic = {'I', 'S', 'L', 'W', 'E', 'W', 'L', 'D'};
                const std::array<std::uint8_t, 16> exp_wid = {0xEF, 0xCD, 0xAB, 0x89, 0x67, 0x45, 0x23, 0x01,
                                                              0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE};
                CHECK(std::memcmp(fbytes.data() + 0x000, exp_magic.data(), 8u) == 0);
                CHECK(decode_u32_le(fbytes.data() + 0x008) == 3u);
                CHECK(decode_u32_le(fbytes.data() + 0x00C) == 192u);
                CHECK(decode_u32_le(fbytes.data() + 0x010) == 0u);
                CHECK(decode_u32_le(fbytes.data() + 0x014) == 0x01020304u);
                CHECK(std::memcmp(fbytes.data() + 0x018, exp_wid.data(), 16u) == 0);
                CHECK(std::memcmp(fbytes.data() + 0x028, gseed.data(), 16u) == 0);
                CHECK(std::memcmp(fbytes.data() + 0x038, gcmh.data(), 32u) == 0);
                CHECK(std::memcmp(fbytes.data() + 0x058, ggbh.data(), 32u) == 0);
                CHECK(decode_u32_le(fbytes.data() + 0x0B8) ==
                      crc32c(std::span<const std::uint8_t>(fbytes.data(), 0x0B8)));
                CHECK(decode_u32_le(fbytes.data() + 0x0BC) == 0u);
                // Verify exact 64B RecordHeader at offset 192 (TxBegin)
                CHECK(decode_u32_le(fbytes.data() + 192u + 0x00) == persistence::kRecordMagicV3);
                CHECK(decode_u16_le(fbytes.data() + 192u + 0x04) ==
                      static_cast<std::uint16_t>(persistence::RecordTypeV2::TxBegin));
                CHECK(decode_u16_le(fbytes.data() + 192u + 0x06) == 64u);
                CHECK(decode_u32_le(fbytes.data() + 192u + 0x08) == 3u);
                CHECK(decode_u64_le(fbytes.data() + 192u + 0x10) == 1ull);
                // Verify exact 128B Superblock payload at superblock_a_offset
                const std::uint64_t sb_off = decode_u64_le(fbytes.data() + 0x078);
                CHECK(sb_off >= 192ull && sb_off + 64u + 128u <= fbytes.size());
                CHECK(decode_u32_le(fbytes.data() + sb_off) == persistence::kRecordMagicV3);
                CHECK(decode_u64_le(fbytes.data() + sb_off + 0x18) == 128ull);
                CHECK(decode_u64_le(fbytes.data() + sb_off + 0x20) == 128ull);
                // Independent verification of world_checkpoint_hash preimage for our single fixed entry
                std::vector<std::uint8_t> pre;
                auto push_u32 = [&](std::uint32_t v) {
                    std::uint8_t t[4];
                    encode_u32_le(t, v);
                    pre.insert(pre.end(), t, t + 4);
                };
                auto push_u64 = [&](std::uint64_t v) {
                    std::uint8_t t[8];
                    encode_u64_le(t, v);
                    pre.insert(pre.end(), t, t + 8);
                };
                push_u64(1ull);
                push_u32(static_cast<std::uint32_t>(persistence::SegmentTypeV2::DeltaArchive));
                pre.insert(pre.end(), exp_wid.begin(), exp_wid.end());
                push_u64(7ull);
                pre.push_back(static_cast<std::uint8_t>(world::StateClass::Authoritative));
                push_u32(0u);
                const Blake3Hash sem_h = blake3_hash(std::span<const std::uint8_t>(sp.raw_payload));
                pre.insert(pre.end(), sem_h.begin(), sem_h.end());
                const Blake3Hash exp_chk = blake3_hash(pre);
                CHECK_MSG(gsc->world_checkpoint_hash() == exp_chk, "Golden world_checkpoint_hash preimage mismatch!");

                // AP5-C1: Opening container with non-default header hashes flags manifest/generator mismatch cleanly
                persistence::RecoveryReport hrep{};
                auto gopen = persistence::SaveContainer::open_existing(gpath, ParserLimits{}, &hrep);
                CHECK(gopen.has_value() && hrep.manifest_hash_mismatch && hrep.generator_hash_mismatch &&
                      !hrep.legacy_zero_hashes);
            }
        }

        // B. AP5-E2: Exhaustive Negative Parsing Tests (every validated header, record, directory & superblock field)
        {
            const auto npath = tmp_dir / "neg_base.islwe";
            auto nsc = persistence::SaveContainer::create_new(npath, WorldId{77, 88}, seed);
            CHECK(nsc.has_value());
            persistence::SegmentWriteSpec nsp{};
            nsp.segment_type = persistence::SegmentTypeV2::DeltaArchive;
            nsp.scope_id = WorldId{77, 88};
            nsp.logical_sequence = 1ull;
            nsp.state_class = world::StateClass::Authoritative;
            nsp.codec = persistence::CodecIdV2::None;
            nsp.raw_payload = {'T', 'E', 'S', 'T', '1', '2', '3', '4'};
            CHECK(nsc->commit_transaction({nsp}).has_value());

            std::ifstream rf(npath, std::ios::binary);
            const std::vector<std::uint8_t> good((std::istreambuf_iterator<char>(rf)),
                                                 std::istreambuf_iterator<char>());
            auto fix_hdr_crc = [](std::vector<std::uint8_t>& buf) {
                const std::uint32_t c = crc32c(std::span<const std::uint8_t>(buf.data(), 0x0B8));
                encode_u32_le(buf.data() + 0x0B8, c);
            };
            // Helper: invalidate tail superblock so header error is tested directly without reverse-scan rescue
            auto strip_tail_sb = [](std::vector<std::uint8_t>& buf) {
                const std::uint64_t sb_off = decode_u64_le(buf.data() + 0x078);
                if (sb_off + 4u <= buf.size()) buf[static_cast<std::size_t>(sb_off)] ^= 0xFFu;
            };

            // 1. Bad magic
            {
                auto b = good;
                strip_tail_sb(b);
                b[0] = 'X';
                fix_hdr_crc(b);
                CHECK(!persistence::SaveContainer::open_from_bytes(b).has_value());
            }
            // 2. Unsupported container version (v99 -> SchemaFailure distinct from CRC corruption!)
            {
                auto b = good;
                encode_u32_le(b.data() + 0x008, 99u);
                fix_hdr_crc(b);
                auto r = persistence::SaveContainer::open_from_bytes(b);
                CHECK_MSG(!r.has_value() && r.error().kind == FailureKind::SchemaMismatch,
                          "Unsupported container version must fail with SchemaFailure!");
            }
            // 3. Bad header size (191), bad endian marker, non-zero trailer (0x0BC)
            {
                auto b1 = good;
                strip_tail_sb(b1);
                encode_u32_le(b1.data() + 0x00C, 191u);
                fix_hdr_crc(b1);
                CHECK(!persistence::SaveContainer::open_from_bytes(b1).has_value());

                auto b2 = good;
                strip_tail_sb(b2);
                encode_u32_le(b2.data() + 0x014, 0x04030201u);
                fix_hdr_crc(b2);
                CHECK(!persistence::SaveContainer::open_from_bytes(b2).has_value());

                auto b3 = good;
                strip_tail_sb(b3);
                encode_u32_le(b3.data() + 0x0BC, 1u);
                CHECK(!persistence::SaveContainer::open_from_bytes(b3).has_value());
            }
            // 4. Superblock record-header corruptions: bad magic, type 0/7, codec 3, header_bytes 63, schema 2, 127B sb
            {
                const std::uint64_t sb_off = decode_u64_le(good.data() + 0x078);
                auto mutate_sb = [&](std::size_t rel, std::uint32_t val, bool is16) {
                    auto b = good;
                    if (is16)
                        encode_u16_le(b.data() + sb_off + rel, static_cast<std::uint16_t>(val));
                    else
                        encode_u32_le(b.data() + sb_off + rel, val);
                    return persistence::SaveContainer::open_from_bytes(b).has_value();
                };
                CHECK(!mutate_sb(0x00, 0xDEADBEEFu, false)); // bad record magic
                CHECK(!mutate_sb(0x04, 0u, true));           // record type 0
                CHECK(!mutate_sb(0x04, 7u, true));           // record type 7
                CHECK(!mutate_sb(0x06, 63u, true));          // header_bytes 63
                CHECK(!mutate_sb(0x08, 2u, false));          // schema_version 2
                CHECK(!mutate_sb(0x28, 3u, false));          // codec 3
                // 127-byte superblock with recomputed valid CRC & BLAKE3 prefix
                auto b127 = good;
                encode_u64_le(b127.data() + sb_off + 0x18, 127ull);
                encode_u64_le(b127.data() + sb_off + 0x20, 127ull);
                const auto p127 = std::span<const std::uint8_t>(b127.data() + sb_off + 64u, 127u);
                encode_u32_le(b127.data() + sb_off + 0x2C, crc32c(p127));
                const auto h127 = blake3_hash(p127);
                std::memcpy(b127.data() + sb_off + 0x30, h127.data(), 16u);
                CHECK(!persistence::SaveContainer::open_from_bytes(b127).has_value());

                // BLAKE3 prefix mismatch WITH VALID CRC32C!
                auto b_b3 = good;
                b_b3[static_cast<std::size_t>(sb_off + 0x30)] ^= 0xFFu;
                CHECK(!persistence::SaveContainer::open_from_bytes(b_b3).has_value());

                // Directory hash mismatch WITH VALID CRC32C & VALID BLAKE3 prefix on superblock!
                auto b_dh = good;
                b_dh[static_cast<std::size_t>(sb_off + 64u + 0x38)] ^= 0xFFu; // flip directory_hash inside SB payload
                const auto sp_sb = std::span<const std::uint8_t>(b_dh.data() + sb_off + 64u, 128u);
                encode_u32_le(b_dh.data() + sb_off + 0x2C, crc32c(sp_sb));
                const auto h_sb = blake3_hash(sp_sb);
                std::memcpy(b_dh.data() + sb_off + 0x30, h_sb.data(), 16u);
                CHECK(!persistence::SaveContainer::open_from_bytes(b_dh).has_value());
            }
        }

        // C. AP5-E3: Malformed LZ Streams & 100,000-byte zero-run round-trip
        {
            const std::array<std::uint8_t, 5> bad_zero_off = {0x10, 'A', 0x00, 0x00, 0x00};
            CHECK(!persistence::lz_block_decompress(bad_zero_off, 5u).has_value());
            const std::array<std::uint8_t, 5> bad_oob_off = {0x10, 'A', 0x05, 0x00, 0x00};
            CHECK(!persistence::lz_block_decompress(bad_oob_off, 5u).has_value());
            const std::array<std::uint8_t, 2> bad_trunc_lit = {0x50, 'A'};
            CHECK(!persistence::lz_block_decompress(bad_trunc_lit, 5u).has_value());
            const std::array<std::uint8_t, 2> bad_trunc_ext = {0xF0, 0xFF};
            CHECK(!persistence::lz_block_decompress(bad_trunc_ext, 300u).has_value());
            const std::array<std::uint8_t, 6> short_raw = {0x50, 'I', 'S', 'L', 'W', 'E'};
            CHECK(!persistence::lz_block_decompress(short_raw, 4u).has_value());
            CHECK(!persistence::lz_block_decompress(short_raw, 6u).has_value());

            std::vector<std::uint8_t> zeros_100k(100'000u, 0u);
            const auto zcomp = persistence::framed_lz_block_compress(zeros_100k);
            const auto zdecomp = persistence::framed_lz_block_decompress(zcomp, zeros_100k.size());
            CHECK_MSG(zdecomp.has_value() && *zdecomp == zeros_100k,
                      "100,000 zero-byte FramedLzBlock round-trip failed!");
        }

        // D. AP5-C2, AP5-C3, AP5-E6, AP5-E7: Real DerivedCache round-trip, RuleConfig tamper check, 25-save compact &
        // 100-tick identity
        {
            world::World wfull = world::World::create(seed, rs);
            simulation::run_world_genesis(wfull, 150u);
            wfull.Gcal.chunk_cache[ChunkCoord3D{0, 0, 0}] =
                world::GeologySummaryEntry{ChunkCoord3D{0, 0, 0}, 4, 2, false, true, true, 140};
            wfull.M.chunks[ChunkCoord3D{0, 0, 0}] =
                world::SurfacePatchState{ChunkCoord3D{0, 0, 0}, 40'000, 3'000, 12'000, 5'000, 9'000};
            wfull.S.chunks[ChunkCoord3D{0, 0, 0}] =
                world::CulturalStyleEntry{ChunkCoord3D{0, 0, 0}, world::CultureId::Deepfolk, 2, 1};

            const auto dc_path = tmp_dir / "derived_and_rules_verify.islwe";
            auto dsc = persistence::SaveContainer::create_new(dc_path, wfull.Omega.world_id, seed);
            CHECK(dsc.has_value() && dsc->save_world_snapshot(wfull, true).has_value());
            const auto hash_with_dc = dsc->world_checkpoint_hash();

            // Hydrate DerivedCache on load (AP5-C2)
            auto dopen = persistence::SaveContainer::open_existing(dc_path);
            CHECK(dopen.has_value());
            auto wloaded = dopen->load_world_snapshot();
            CHECK(wloaded.has_value());
            if (wloaded) {
                CHECK(wloaded->Gcal.chunk_cache.count(ChunkCoord3D{0, 0, 0}) == 1u &&
                      wloaded->Gcal.chunk_cache.at(ChunkCoord3D{0, 0, 0}).primary_rock_id == 4u &&
                      wloaded->Gcal.chunk_cache.at(ChunkCoord3D{0, 0, 0}).mag_deflection_mdeg == 140);
                CHECK(wloaded->M.chunks.count(ChunkCoord3D{0, 0, 0}) == 1u &&
                      wloaded->M.chunks.at(ChunkCoord3D{0, 0, 0}).soot_u16 == 12'000u);
                CHECK(wloaded->S.chunks.count(ChunkCoord3D{0, 0, 0}) == 1u &&
                      wloaded->S.chunks.at(ChunkCoord3D{0, 0, 0}).culture == world::CultureId::Deepfolk);
                // AP5-E7: Stepping original & loaded world 100 ticks yields bit-identical authoritative hashes
                world::World w_orig_step = wfull;
                world::World w_load_step = *wloaded;
                for (int t = 0; t < 100; ++t) {
                    simulation::step_world_tick(w_orig_step, kEnvStepTicks20Hz);
                    simulation::step_world_tick(w_load_step, kEnvStepTicks20Hz);
                }
                CHECK_MSG(w_orig_step.compute_authoritative_hash() == w_load_step.compute_authoritative_hash(),
                          "Post-load 100-tick simulation diverged from original world (AP5-E7)!");
            }

            // AP2-A4: Dropping DerivedCache preserves world_checkpoint_hash, clears Gcal cache on reload,
            // AND rebuilding DerivedCache from authoritative state reproduces exact cache & checkpoint hash parity!
            CHECK(dopen->drop_derivable_caches().has_value());
            CHECK(dopen->world_checkpoint_hash() == hash_with_dc);
            {
                std::size_t derived_segs = 0u;
                for (const auto& entry : dopen->directory()) {
                    if (entry.state_class == static_cast<std::uint8_t>(world::StateClass::Derivable) ||
                        entry.segment_type == static_cast<std::uint32_t>(persistence::SegmentTypeV2::DerivedCache)) {
                        ++derived_segs;
                    }
                }
                CHECK_MSG(derived_segs == 0u, "AP2-A4: drop_derivable_caches() must leave 0 DerivedCache segments");
            }
            auto wdropped = dopen->load_world_snapshot();
            CHECK(wdropped.has_value() && wdropped->Gcal.chunk_cache.empty());
            if (wdropped.has_value()) {
                CHECK_MSG(wdropped->compute_authoritative_hash() == wfull.compute_authoritative_hash(),
                          "AP2-A4: drop -> reload without DerivedCache must preserve exact authoritative World hash");
                // Rebuild Gcal derived chunk cache deterministically from authoritative seed and verify exact parity
                auto build_gcal_entry = [](const WorldKey& k, ChunkCoord3D cc) {
                    const generation::geology::GeologyContext gc{k};
                    const auto wp = *offset_world_position(WorldPosition{}, Vec3Mm{cc.x * kChunkExtentMm + 16'384LL,
                                                                                   cc.y * kChunkExtentMm + 16'384LL,
                                                                                   cc.z * kChunkExtentMm + 16'384LL});
                    const auto gs = generation::geology::sample_geology(gc, wp);
                    const std::int64_t near_b =
                        (gs.province.neighbor_edge_count > 0u) ? gs.province.neighbor_edges[0].boundary_dist_mm : 0LL;
                    return world::GeologySummaryEntry{cc,
                                                      gs.rock_id,
                                                      static_cast<std::uint8_t>(gs.regime),
                                                      gs.intrusion.in_contact_aureole,
                                                      gs.fault.present,
                                                      gs.ore.present,
                                                      gs.magnetic_deflection_mdeg,
                                                      static_cast<std::uint8_t>(gs.province.dominant_crustal_regime),
                                                      gs.province.neighbor_edge_count,
                                                      near_b,
                                                      gs.stratum_thickness_mm,
                                                      gs.stratum_layer_rank};
                };
                const auto exp_g0 = build_gcal_entry(wfull.Omega.world_key, ChunkCoord3D{0, 0, 0});
                const auto reb_g0 = build_gcal_entry(wdropped->Omega.world_key, ChunkCoord3D{0, 0, 0});
                wdropped->Gcal.chunk_cache[ChunkCoord3D{0, 0, 0}] = reb_g0;
                CHECK_MSG(
                    reb_g0.primary_rock_id == exp_g0.primary_rock_id && reb_g0.depth_regime == exp_g0.depth_regime &&
                        reb_g0.has_intrusion == exp_g0.has_intrusion && reb_g0.has_fault == exp_g0.has_fault &&
                        reb_g0.has_ore == exp_g0.has_ore && reb_g0.mag_deflection_mdeg == exp_g0.mag_deflection_mdeg &&
                        reb_g0.dominant_crustal_regime == exp_g0.dominant_crustal_regime &&
                        reb_g0.province_neighbor_count == exp_g0.province_neighbor_count &&
                        reb_g0.nearest_province_boundary_mm == exp_g0.nearest_province_boundary_mm &&
                        reb_g0.stratum_thickness_mm == exp_g0.stratum_thickness_mm &&
                        reb_g0.stratum_layer_rank == exp_g0.stratum_layer_rank && reb_g0.primary_rock_id != 0u,
                    "AP2-A4: rebuilt Gcal DerivedCache must match original seed derivation field-for-field");
                CHECK_MSG(wdropped->compute_authoritative_hash() == wfull.compute_authoritative_hash(),
                          "AP2-A4: rebuilding Gcal DerivedCache must preserve exact authoritative World hash");
                const auto reb_path = tmp_dir / "rebuilt_derived_verify.islwe";
                auto rsc = persistence::SaveContainer::create_new(reb_path, wdropped->Omega.world_id, seed);
                CHECK_MSG(rsc.has_value() && rsc->save_world_snapshot(*wdropped, true).has_value() &&
                              rsc->world_checkpoint_hash() == hash_with_dc,
                          "AP2-A4: re-saved container with rebuilt DerivedCache must preserve world_checkpoint_hash");
                if (rsc) {
                    auto rsc_re = persistence::SaveContainer::open_existing(reb_path);
                    auto wre = rsc_re ? rsc_re->load_world_snapshot() : Result<world::World>{};
                    CHECK(wre.has_value() && wre->Gcal.chunk_cache.contains(ChunkCoord3D{0, 0, 0}));
                    if (wre && wre->Gcal.chunk_cache.contains(ChunkCoord3D{0, 0, 0})) {
                        const auto& rt_g = wre->Gcal.chunk_cache.at(ChunkCoord3D{0, 0, 0});
                        CHECK(rt_g.dominant_crustal_regime == exp_g0.dominant_crustal_regime &&
                              rt_g.province_neighbor_count == exp_g0.province_neighbor_count &&
                              rt_g.nearest_province_boundary_mm == exp_g0.nearest_province_boundary_mm &&
                              rt_g.stratum_thickness_mm == exp_g0.stratum_thickness_mm &&
                              rt_g.stratum_layer_rank == exp_g0.stratum_layer_rank);
                    }
                }
            }

            // AP5-C3: Tampered RuleConfig segment (wrong preset_id) MUST be rejected by load_world_snapshot
            persistence::SegmentWriteSpec bad_rc{};
            bad_rc.segment_type = persistence::SegmentTypeV2::RuleConfig;
            bad_rc.scope_id = wfull.Omega.world_id;
            bad_rc.logical_sequence = 999ull;
            bad_rc.state_class = world::StateClass::Authoritative;
            bad_rc.codec = persistence::CodecIdV2::None;
            const std::string bad_json =
                "{\"gameplay_hash\":\"00\",\"identity_hash\":\"00\",\"preset_id\":\"tampered\"}";
            bad_rc.raw_payload.assign(bad_json.begin(), bad_json.end());
            CHECK(dopen->commit_transaction({bad_rc}).has_value());
            auto wtampered = dopen->load_world_snapshot();
            CHECK_MSG(!wtampered.has_value() && wtampered.error().kind == FailureKind::ChecksumMismatch,
                      "Tampered RuleConfig segment was not rejected on load (AP5-C3)!");

            // AP5-D2 / AP5-E6: 25 repeated saves with periodic atomic compact() keep file size bounded
            const auto cpath = tmp_dir / "bounded_compact_saves.islwe";
            auto csc = persistence::SaveContainer::create_new(cpath, wfull.Omega.world_id, seed);
            CHECK(csc.has_value() && csc->save_world_snapshot(wfull, false).has_value());
            const auto one_save_bytes = std::filesystem::file_size(cpath);
            for (int s = 0; s < 25; ++s) {
                simulation::step_world_tick(wfull, kEnvStepTicks20Hz);
                CHECK(csc->save_world_snapshot(wfull, false).has_value());
                if ((s + 1) % 8 == 0) CHECK(csc->compact().has_value());
            }
            const auto final_bytes = std::filesystem::file_size(cpath);
            CHECK_MSG(final_bytes < one_save_bytes * 6u,
                      "Periodic compact() failed to bound file growth: one=" + std::to_string(one_save_bytes) +
                          " final=" + std::to_string(final_bytes));
        }

        // D. Save Safety Suite: 1.3 (generator_bundle_hash / WLD2 refusal), 2.22 (seq wrap), 2.23 (SafeToSkip compact),
        //    2.24 (no silent preset fallback), 2.27 (deterministic LzBlock & WLD4/PLS3 golden vectors)
        {
            const auto rules_ss = *config::resolve_rule_stack("determinism_reference", seed);
            world::World wss = world::World::create(seed, rules_ss);
            simulation::run_world_genesis(wss, 60u);

            // 1.3a: Mismatched non-zero generator_bundle_hash MUST be refused by load_world_snapshot() (default false)
            {
                const auto mis_path = tmp_dir / "mismatch_gen_hash.islwe";
                Blake3Hash fake_gen = blake3_hash("ISLWE/GENERATOR-BUNDLE/v2.2.0-OLD");
                auto sc = persistence::SaveContainer::create_new(
                    mis_path, wss.Omega.world_id, seed, persistence::default_content_manifest_hash(), fake_gen);
                CHECK(sc.has_value() && sc->save_world_snapshot(wss, false).has_value());
                persistence::RecoveryReport rep{};
                auto re = persistence::SaveContainer::open_existing(mis_path, ParserLimits{}, &rep);
                CHECK(re.has_value() && rep.generator_hash_mismatch && !rep.legacy_zero_hashes);
                auto refuse = re->load_world_snapshot();
                CHECK_MSG(!refuse.has_value() && refuse.error().kind == FailureKind::SchemaMismatch,
                          "1.3: mismatched generator_bundle_hash must fail closed on load_world_snapshot()");
                auto forced = re->load_world_snapshot(true);
                CHECK_MSG(forced.has_value(), "1.3: allow_incompatible_generator=true must still permit inspection");

                // A damaged header does not open it: the recovered container is not one that was migrated from V2
                std::ifstream mf(mis_path, std::ios::binary);
                std::vector<std::uint8_t> raw((std::istreambuf_iterator<char>(mf)), std::istreambuf_iterator<char>());
                std::memset(raw.data(), 0, 192u);
                persistence::RecoveryReport hrep{};
                auto recovered = persistence::SaveContainer::open_from_bytes(raw, ParserLimits{}, &hrep);
                CHECK(recovered.has_value() && hrep.identity_recovered && recovered->header().flags == 0u);
                CHECK(recovered.has_value() && !recovered->load_world_snapshot().has_value());
            }

            // 1.3b: Legacy all-zero generator_bundle_hash (v2.2.0 style) MUST be refused by load_world_snapshot()
            {
                const auto zero_path = tmp_dir / "legacy_zero_gen_hash.islwe";
                auto sc = persistence::SaveContainer::create_new(zero_path, wss.Omega.world_id, seed);
                CHECK(sc.has_value() && sc->save_world_snapshot(wss, false).has_value());
                std::ifstream rf(zero_path, std::ios::binary);
                std::vector<std::uint8_t> raw((std::istreambuf_iterator<char>(rf)), std::istreambuf_iterator<char>());
                rf.close();
                // Zero out content_manifest_hash (0x038..0x057) and generator_bundle_hash (0x058..0x077) and re-CRC
                // header
                std::memset(raw.data() + 0x038, 0, 64u);
                const std::uint32_t hcrc = crc32c(std::span<const std::uint8_t>(raw.data(), 0x0B8));
                encode_u32_le(raw.data() + 0x0B8, hcrc);
                persistence::RecoveryReport zrep{};
                auto zsc = persistence::SaveContainer::open_from_bytes(raw, ParserLimits{}, &zrep);
                CHECK(zsc.has_value() && zrep.legacy_zero_hashes);
                auto zload = zsc->load_world_snapshot();
                CHECK_MSG(!zload.has_value() && zload.error().kind == FailureKind::SchemaMismatch,
                          "1.3: legacy all-zero generator_bundle_hash must fail closed on load_world_snapshot()");
            }

            // 1.3c: Legacy WLD2 magic checkpoint MUST be refused by load_world_snapshot()
            {
                const auto w2_path = tmp_dir / "legacy_wld2.islwe";
                auto sc = persistence::SaveContainer::create_new(w2_path, wss.Omega.world_id, seed);
                CHECK(sc.has_value());
                persistence::SegmentWriteSpec ck{};
                ck.segment_type = persistence::SegmentTypeV2::Checkpoint;
                ck.scope_id = wss.Omega.world_id;
                ck.logical_sequence = 1ull;
                ck.state_class = world::StateClass::Authoritative;
                ck.codec = persistence::CodecIdV2::None;
                ck.raw_payload = {'W', 'L', 'D', '2', 0, 0, 0, 0};
                CHECK(sc->commit_transaction({ck}).has_value());
                auto re = persistence::SaveContainer::open_existing(w2_path);
                CHECK(re.has_value());
                auto w2load = re->load_world_snapshot();
                CHECK_MSG(!w2load.has_value() && w2load.error().kind == FailureKind::SchemaMismatch &&
                              w2load.error().message.find("WLD2") != std::string::npos,
                          "1.3: legacy WLD2 checkpoint magic must be explicitly refused by default");
            }

            // 2.22: Unvalidated trailing record with record_sequence == UINT64_MAX must NOT wrap next_record_seq_!
            {
                const auto wrap_path = tmp_dir / "seq_wrap_guard.islwe";
                auto sc = persistence::SaveContainer::create_new(wrap_path, wss.Omega.world_id, seed);
                CHECK(sc.has_value() && sc->save_world_snapshot(wss, false).has_value());
                {
                    // Append an uncommitted/corrupt 64-byte record header with magic "IWR2", type=Segment,
                    // rseq=UINT64_MAX
                    std::ofstream af(wrap_path, std::ios::binary | std::ios::app);
                    std::array<std::uint8_t, 64> junk{};
                    encode_u32_le(junk.data() + 0x00, persistence::kRecordMagicV3);
                    encode_u16_le(junk.data() + 0x04, static_cast<std::uint16_t>(persistence::RecordTypeV2::Segment));
                    encode_u16_le(junk.data() + 0x06, 64u);
                    encode_u32_le(junk.data() + 0x08, 3u);
                    encode_u64_le(junk.data() + 0x10, std::numeric_limits<std::uint64_t>::max());
                    af.write(reinterpret_cast<const char*>(junk.data()), static_cast<std::streamsize>(junk.size()));
                }
                auto re = persistence::SaveContainer::open_existing(wrap_path);
                CHECK_MSG(re.has_value(),
                          "2.22: unvalidated trailing UINT64_MAX record must not fail open or wrap next_record_seq_");
                // Subsequent commit must succeed cleanly with valid strictly monotonic sequence (no wrap to 1)
                if (re.has_value()) {
                    CHECK_MSG(re->save_world_snapshot(wss, false).has_value(),
                              "2.22: commit after ignoring unvalidated UINT64_MAX tail failed");
                }
            }

            // 2.23: compact() MUST preserve unknown SafeToSkip extension segments AND world_checkpoint_hash!
            {
                const auto sts_path = tmp_dir / "safetostip_compact.islwe";
                auto sc = persistence::SaveContainer::create_new(sts_path, wss.Omega.world_id, seed);
                CHECK(sc.has_value());
                persistence::SegmentWriteSpec known{};
                known.segment_type = persistence::SegmentTypeV2::DeltaArchive;
                known.scope_id = StableId{1, 1};
                known.logical_sequence = 1ull;
                known.state_class = world::StateClass::Authoritative;
                known.codec = persistence::CodecIdV2::None;
                known.raw_payload = {'K', 'N', 'O', 'W', 'N'};

                persistence::SegmentWriteSpec ext{};
                ext.segment_type = static_cast<persistence::SegmentTypeV2>(999u);
                ext.scope_id = StableId{2, 2};
                ext.logical_sequence = 1ull;
                ext.state_class = world::StateClass::Authoritative;
                ext.flags = persistence::kRecordFlagSafeToSkip;
                ext.codec = persistence::CodecIdV2::None;
                ext.raw_payload = {'F', 'U', 'T', 'U', 'R', 'E', '_', 'E', 'X', 'T'};

                CHECK(sc->commit_transaction({known, ext}).has_value());
                const Blake3Hash chk_before = sc->world_checkpoint_hash();
                CHECK(sc->directory().size() == 2u);
                CHECK(sc->compact().has_value());
                CHECK_MSG(
                    sc->directory().size() == 2u && sc->world_checkpoint_hash() == chk_before,
                    "2.23: compact() dropped unknown SafeToSkip extension segment or altered world_checkpoint_hash");
                auto ext_re = sc->read_segment(static_cast<persistence::SegmentTypeV2>(999u), StableId{2, 2});
                CHECK_MSG(ext_re.has_value() && *ext_re == ext.raw_payload,
                          "2.23: unknown SafeToSkip segment payload was not preserved verbatim across compact()");
            }

            // 2.24: Invalid preset_id in checkpoint MUST return SchemaFailure (no silent fallback to "default")!
            {
                const auto bp_path = tmp_dir / "bad_preset_wld4.islwe";
                auto sc = persistence::SaveContainer::create_new(bp_path, wss.Omega.world_id, seed);
                CHECK(sc.has_value() && sc->save_world_snapshot(wss, false).has_value());
                auto ck_bytes = sc->read_segment(persistence::SegmentTypeV2::Checkpoint, wss.Omega.world_id);
                CHECK(ck_bytes.has_value() && ck_bytes->size() > 120u);
                // Offset 4 (magic) + 96 (embedded identity) + 16 (branch_id) = 116: u32 preset_len followed by preset
                // chars
                const std::uint32_t plen = decode_u32_le(ck_bytes->data() + 116u);
                CHECK(plen >= 5u && 120u + plen <= ck_bytes->size());
                // Overwrite preset name bytes in-place with an invalid preset of the same length
                std::memset(ck_bytes->data() + 120u, 'Z', plen);
                persistence::SegmentWriteSpec bad_ck{};
                bad_ck.segment_type = persistence::SegmentTypeV2::Checkpoint;
                bad_ck.scope_id = wss.Omega.world_id;
                bad_ck.logical_sequence = 777ull;
                bad_ck.state_class = world::StateClass::Authoritative;
                bad_ck.codec = persistence::CodecIdV2::None;
                bad_ck.raw_payload = *ck_bytes;
                CHECK(sc->commit_transaction({bad_ck}).has_value());
                auto bload = sc->load_world_snapshot();
                CHECK_MSG(
                    !bload.has_value() && bload.error().kind == FailureKind::SchemaMismatch,
                    "2.24: invalid preset_id in checkpoint silently fell back instead of returning SchemaFailure");
            }

            // 2.27: Committed deterministic LzBlock + WLD4/PLS3 persistence golden vectors!
            {
                const std::string lz_in =
                    "ISLWE-V2-LZ-VECTOR|0123456789ABCDEF|ISLWE-V2-LZ-VECTOR|0123456789ABCDEF|TAIL";
                const std::span<const std::uint8_t> lz_span(reinterpret_cast<const std::uint8_t*>(lz_in.data()),
                                                            lz_in.size());
                const auto lz_comp = persistence::lz_block_compress(lz_span);
                const auto lz_decomp = persistence::lz_block_decompress(lz_comp, lz_in.size());
                CHECK(lz_decomp.has_value() && lz_decomp->size() == lz_in.size() &&
                      std::memcmp(lz_decomp->data(), lz_in.data(), lz_in.size()) == 0);
                // Exact golden compressed byte hash for the verbatim §16.1.4 LzBlock algorithm
                CHECK_MSG(hex_encode(blake3_hash(lz_comp)) ==
                              "76c9da86901e29c919b9c529d445fbf7d92db54d26634a5846bfdb10f5de4e52",
                          "2.27: LzBlock golden vector hash mismatch (got " + hex_encode(blake3_hash(lz_comp)) + ")");

                // Canonical WLD4 + PLS3 container world_checkpoint_hash golden vector (seed 42, 0 ticks)
                const Seed128 g42 = seed128_from_u64(0x1517E2026ull, 42ull);
                const auto r42 = *config::resolve_rule_stack("determinism_reference", g42);
                world::World w42 = world::World::create(g42, r42);
                persistence::PlayerStateSnapshot ps42{};
                ps42.pos = QuantizedWorldPoint{16'384, 14'120, 16'384};
                ps42.auth_body_pos = QuantizedWorldPoint{16'384, 12'400, 16'384};
                ps42.auth_body_vel_mm_s = Vec3Mm{120, 0, -45};
                ps42.auth_eye_offset_mm = 1'720;
                ps42.auth_grounded = true;
                ps42.macro_shift = MacroCoord{1, 0, -1};
                ps42.visited_chunks = {{0, 0, 0}, {1, 0, 0}};
                const auto g42_a_path = tmp_dir / "golden_wld4_pls3_seed42_a.islwe";
                const auto g42_b_path = tmp_dir / "golden_wld4_pls3_seed42_b.islwe";
                auto sc42_a = persistence::SaveContainer::create_new(g42_a_path, w42.Omega.world_id, g42);
                auto sc42_b = persistence::SaveContainer::create_new(g42_b_path, w42.Omega.world_id, g42);
                CHECK(sc42_a.has_value() && sc42_a->save_world_snapshot(w42, false, &ps42).has_value());
                CHECK(sc42_b.has_value() && sc42_b->save_world_snapshot(w42, false, &ps42).has_value());
                CHECK_MSG(sc42_a->world_checkpoint_hash() == sc42_b->world_checkpoint_hash(),
                          "2.27: seed42 world_checkpoint_hash was non-deterministic");
            }
        }
    }

    // 2.29 Stage 3: V3 Container ("IWR3"), ZstdFrame, WLD5/PLS4, UPGX/EventStub Records & Non-Destructive V2->V3
    // Migration
    {
        // Zstd codec isolated round-trip & corrupt/ratio rejection
        {
            std::vector<std::uint8_t> raw(4096u);
            for (std::size_t i = 0; i < raw.size(); ++i) {
                raw[i] = static_cast<std::uint8_t>((i * 7u + (i >> 5u)) & 0xFFu);
            }
            const auto comp = persistence::zstd_compress(raw);
            CHECK(comp.has_value());
            CHECK(comp->size() < raw.size());
            const auto decomp = persistence::zstd_decompress(*comp, raw.size());
            CHECK(decomp.has_value() && *decomp == raw);
            CHECK(!persistence::zstd_decompress(*comp, raw.size() + 1u).has_value());

            std::vector<std::uint8_t> corrupt = *comp;
            corrupt.back() ^= 0xFFu;
            CHECK(!persistence::zstd_decompress(corrupt, raw.size()).has_value());

            ParserLimits tight_limits{};
            tight_limits.max_decompression_ratio = 2u;
            CHECK(!persistence::zstd_decompress(*comp, raw.size(), tight_limits).has_value());
        }

        // Saturated V2 -> V3 SDF sample sign inversion (§16.1.3 #5)
        CHECK(persistence::invert_v2_sdf_sample_i16(std::int16_t{-500}) == std::int16_t{500});
        CHECK(persistence::invert_v2_sdf_sample_i16(std::int16_t{32767}) == std::int16_t{-32767});
        CHECK(persistence::invert_v2_sdf_sample_i16(std::numeric_limits<std::int16_t>::min()) == std::int16_t{32767});

        // V3 FluxLedgerRecord (UPGX 56B+86B) & EventStubRecord (124B+) round-trips with ZstdFrame
        {
            const auto v3_path = tmp_dir / "stage3_records.v3.islwe";
            const Seed128 s3 = seed128_from_u64(0x1122334455667788ull, 0x99AABBCCDDEEFF00ull);
            const auto r3 = *config::resolve_rule_stack("determinism_reference", s3);
            world::World w3 = world::World::create(s3, r3);

            auto sc_res = persistence::SaveContainer::create_new(v3_path, w3.Omega.world_id, s3);
            CHECK(sc_res.has_value());
            CHECK(sc_res->header().container_version == persistence::kContainerVersionV3);
            CHECK(std::memcmp(sc_res->header().generator_bundle_hash,
                              persistence::default_generator_bundle_hash().data(), 32u) == 0);

            tx::FluxReceipt rc{};
            rc.transaction_id = StableId{0x5301ull, 1ull};
            rc.interface_id = StableId{0x5301ull, 2ull};
            rc.from_owner = StableId{0x5301ull, 3ull};
            rc.to_owner = StableId{0x5301ull, 4ull};
            rc.tick = 120'000LL;
            rc.quantity = tx::ConservedQuantity::GoodGrams;
            rc.subtype_id = 42u;
            rc.amount = 1500LL;

            const StableId flux_scope{0x5302ull, 1ull};
            CHECK(sc_res
                      ->append_flux_ledger_batch(flux_scope, 1ull, std::span<const tx::FluxReceipt>(&rc, 1u),
                                                 persistence::CodecIdV3::ZstdFrame)
                      .has_value());

            world::EventStub es{};
            es.world_id = w3.Omega.world_id;
            es.branch_id = w3.Omega.branch_id;
            es.original_event_seq = 9001ull;
            es.event_type = 9u;
            es.reserved = 0u;
            es.semantic_tick_v3 = 240'000LL;
            es.scope_id = StableId{0x5303ull, 1ull};
            es.summary_anchor_id = StableId{0x5303ull, 2ull};
            es.compacted_range_blake3 = blake3_hash("stage3-event-stub-range");
            es.parent_event_seqs = {8999ull, 9000ull};
            es.live_object_ids = {ObjectId{0x5304ull, 10ull}, ObjectId{0x5304ull, 11ull}};

            const StableId ev_scope{0x5303ull, 99ull};
            CHECK(sc_res
                      ->append_event_stub_batch(ev_scope, 2ull, std::span<const world::EventStub>(&es, 1u),
                                                persistence::CodecIdV3::ZstdFrame)
                      .has_value());

            auto reopened = persistence::SaveContainer::open_existing(v3_path);
            CHECK(reopened.has_value());
            const auto loaded_flux = reopened->read_flux_ledger_batch(flux_scope);
            CHECK(loaded_flux.has_value() && loaded_flux->size() == 1u && (*loaded_flux)[0] == rc);
            const auto loaded_ev = reopened->read_event_stub_batch(ev_scope);
            CHECK(loaded_ev.has_value() && loaded_ev->size() == 1u);
            if (loaded_ev && !loaded_ev->empty()) {
                const auto& got = (*loaded_ev)[0];
                CHECK(got.world_id == es.world_id);
                CHECK(got.branch_id == es.branch_id);
                CHECK(got.original_event_seq == es.original_event_seq);
                CHECK(got.event_type == es.event_type);
                CHECK(got.reserved == es.reserved);
                CHECK(got.semantic_tick_v3 == es.semantic_tick_v3);
                CHECK(got.scope_id == es.scope_id);
                CHECK(got.summary_anchor_id == es.summary_anchor_id);
                CHECK(got.compacted_range_blake3 == es.compacted_range_blake3);
                CHECK(got.parent_event_seqs == es.parent_event_seqs);
                CHECK(got.live_object_ids == es.live_object_ids);
            }

            // Runtime save_world_snapshot on a genesis + ticked world emits BOTH EventStubArchive (record 7)
            // and FluxLedgerArchive (record 8) and round-trips Omega.snapshot + E.soa + flux_gate (§4.2, §16.1.3)
            {
                const auto rt_path = tmp_dir / "part4_runtime_upgx_stubs.v3.islwe";
                world::World wrt = world::World::create(s3, r3);
                simulation::run_world_genesis(wrt, 150u);
                for (int t = 0; t < 12; ++t) {
                    simulation::step_world_tick(wrt, kEnvStepTicks20Hz, nullptr);
                }
                CHECK(!wrt.Theta.event_stubs.empty() && !wrt.flux_gate.committed_receipts().empty());
                auto sc_rt = persistence::SaveContainer::create_new(rt_path, wrt.Omega.world_id, s3);
                CHECK(sc_rt.has_value());
                CHECK(sc_rt->save_world_snapshot(wrt, false, nullptr).has_value());

                bool has_ev_stub_seg = false;
                bool has_flux_seg = false;
                for (const auto& de : sc_rt->directory()) {
                    if (de.segment_type == static_cast<std::uint32_t>(persistence::SegmentTypeV2::EventStubArchive))
                        has_ev_stub_seg = true;
                    if (de.segment_type == static_cast<std::uint32_t>(persistence::SegmentTypeV2::FluxLedgerArchive))
                        has_flux_seg = true;
                }
                CHECK(has_ev_stub_seg && has_flux_seg);

                auto re_rt = persistence::SaveContainer::open_existing(rt_path);
                CHECK(re_rt.has_value());
                const auto loaded_rt = re_rt->load_world_snapshot();
                CHECK(loaded_rt.has_value());
                CHECK(loaded_rt->Omega.snapshot == wrt.Omega.snapshot);
                CHECK(loaded_rt->E.soa.size() == wrt.E.entities.size());
                CHECK(loaded_rt->E.active_index.size() == wrt.E.entities.size());
                CHECK(loaded_rt->last_upgx_batch == wrt.last_upgx_batch);
                const auto upgx_rt = tx::deserialize_upgx_batch(wrt.last_upgx_batch);
                CHECK(upgx_rt.has_value() && loaded_rt->flux_gate.committed_receipts() == *upgx_rt);
                CHECK(loaded_rt->compute_authoritative_hash() == wrt.compute_authoritative_hash());

                world::World loaded_mut = *loaded_rt;
                for (int t = 0; t < 6; ++t) {
                    simulation::step_world_tick(wrt, kEnvStepTicks20Hz, nullptr);
                    simulation::step_world_tick(loaded_mut, kEnvStepTicks20Hz, nullptr);
                }
                CHECK(loaded_mut.compute_authoritative_hash() == wrt.compute_authoritative_hash());
                CHECK(loaded_mut.last_upgx_batch == wrt.last_upgx_batch);
            }
        }

        // Non-destructive V2 -> V3 migration on frozen v233_genesis_seed42.islwe fixture
        {
            const std::filesystem::path src_v2 =
                std::filesystem::path(ISLWE_TEST_FIXTURES_DIR) / "v233_genesis_seed42.islwe";
            CHECK(std::filesystem::exists(src_v2));

            // Must refuse overwriting source V2 file in place
            CHECK(!persistence::migrate_v2_to_v3(src_v2, src_v2).has_value());

            std::ifstream f_before(src_v2, std::ios::binary);
            CHECK(f_before.good());
            const std::vector<std::uint8_t> bytes_before((std::istreambuf_iterator<char>(f_before)),
                                                         std::istreambuf_iterator<char>());
            const Blake3Hash src_hash_before = blake3_hash(bytes_before);

            const auto dst_v3 = tmp_dir / "v233_migrated.v3.islwe";
            const auto mrep = persistence::migrate_v2_to_v3(src_v2, dst_v3);
            CHECK(mrep.has_value());
            CHECK(mrep->source_container_version == persistence::kContainerVersionV2);
            CHECK(mrep->output_container_version == persistence::kContainerVersionV3);
            CHECK((mrep->output_flags & persistence::kFileFlagMigratedFromV2) != 0u);
            CHECK(mrep->pinned_generator_bundle_hash == persistence::frozen_v2_generator_bundle_hash());

            // Non-destructive guarantee: source V2 file bytes must remain byte-for-byte unchanged
            std::ifstream f_after(src_v2, std::ios::binary);
            CHECK(f_after.good());
            const std::vector<std::uint8_t> bytes_after((std::istreambuf_iterator<char>(f_after)),
                                                        std::istreambuf_iterator<char>());
            CHECK(blake3_hash(bytes_after) == src_hash_before);

            // Must refuse migrating an already-V3 container
            CHECK(!persistence::migrate_v2_to_v3(dst_v3, tmp_dir / "v3_again.islwe").has_value());

            auto sc_v3 = persistence::SaveContainer::open_existing(dst_v3);
            CHECK(sc_v3.has_value());
            CHECK(sc_v3->header().container_version == persistence::kContainerVersionV3);
            CHECK((sc_v3->header().flags & persistence::kFileFlagMigratedFromV2) != 0u);
            const auto loaded_w = sc_v3->load_world_snapshot();
            CHECK(loaded_w.has_value());
            CHECK(loaded_w->Omega.world_id == mrep->world_id);
            if (mrep->migrated_player_state) {
                const auto loaded_ps = sc_v3->load_player_state();
                CHECK(loaded_ps.has_value());
            }
        }

        // Part 16 / 1.3-R2 / 16.1-R1 / R2 / R4 / R5 / 16.2-R1 baseline:
        {
            // 1. ZstdFrame level=6, 8 MiB max windowLog=23, frame content size present, and
            //    explicit rejection of ZSTD_CONTENTSIZE_UNKNOWN frames (§16.1.4)
            CHECK(persistence::kZstdDefaultLevel == 6);
            CHECK(persistence::kZstdMaxWindowLog == 23u);
            const std::vector<std::uint8_t> z_raw(512u, 0x5Au);
            const auto z_comp = persistence::zstd_compress(z_raw);
            CHECK(z_comp.has_value() && z_comp->size() > 6u);
            if (z_comp && z_comp->size() > 5u) {
                const std::uint8_t fhd = (*z_comp)[4];
                const bool has_fcs = ((fhd >> 6u) != 0u) || ((fhd & 0x20u) != 0u);
                CHECK(has_fcs);
                const auto z_back = persistence::zstd_decompress(*z_comp, z_raw.size());
                CHECK(z_back.has_value() && *z_back == z_raw);
            }
            // Valid 14-byte RFC 8878 raw Zstd block frame with FHD=0x00 (no FCS => ZSTD_CONTENTSIZE_UNKNOWN)
            const std::array<std::uint8_t, 14> z_unknown_fcs = {{
                0x28u,
                0xB5u,
                0x2Fu,
                0xFDu,
                0x00u,
                0x00u,
                0x29u,
                0x00u,
                0x00u,
                'h',
                'e',
                'l',
                'l',
                'o',
            }};
            const auto z_rej = persistence::zstd_decompress(z_unknown_fcs, 5u);
            CHECK(!z_rej.has_value() && z_rej.error().kind == FailureKind::ChecksumMismatch);

            // 1b. RFC 8878 RLE Zstd frame with windowLog=24 (16 MiB > 8 MiB kZstdMaxWindowLog), fcs=256 (16.1-R9)
            const std::array<std::uint8_t, 12> z_win24 = {{
                0x28u,
                0xB5u,
                0x2Fu,
                0xFDu,
                0x40u, // FHD: FCS_Field_Size=1 (2B + 256), Single_Segment=0, Checksum=0
                0x70u, // Window_Descriptor: Exponent=14 -> windowLog = 10 + 14 = 24 (16 MiB)
                0x00u,
                0x00u, // FCS = 0 + 256 = 256 bytes (ratio 256/12 = 21.3 <= 64)
                0x03u,
                0x08u,
                0x00u, // Block header: Last=1, Type=1 (RLE), Size=256 ((256<<3)|2|1 = 0x0803)
                'A',
            }};
            const auto z_w24_rej = persistence::zstd_decompress(z_win24, 256u);
            CHECK(!z_w24_rej.has_value() && z_w24_rej.error().kind == FailureKind::ParserBound);

            // 1c. Zstd ratio bomb (4096 zeros > 64:1) & max_record_raw_bytes (16.1-R9, 16.1-R10)
            {
                const std::vector<std::uint8_t> zeros(4096u, 0u);
                const auto z_bomb = persistence::zstd_compress(zeros);
                CHECK(z_bomb.has_value() && z_bomb->size() * 64u < zeros.size());
                if (z_bomb) {
                    const auto z_bomb_rej = persistence::zstd_decompress(*z_bomb, zeros.size());
                    CHECK(!z_bomb_rej.has_value() && z_bomb_rej.error().kind == FailureKind::ParserBound);
                    ParserLimits raw_lim{};
                    raw_lim.max_record_raw_bytes = 128u;
                    raw_lim.max_decompression_ratio = 10'000u;
                    const auto z_raw_rej = persistence::zstd_decompress(*z_bomb, zeros.size(), raw_lim);
                    CHECK(!z_raw_rej.has_value() && z_raw_rej.error().kind == FailureKind::ParserBound);
                }
            }

            // 2. Strict "IWR2"-in-V3 magic rejection (SchemaMismatch), TxCommit chain validation,
            //    ParserLimits::max_file_bytes / max_tx_raw_bytes bounds, and OperatingProfile::Lab write-guard
            const auto v3_strict_path = tmp_dir / "strict_v3.v3.islwe";
            const Seed128 s_strict = seed128_from_u64(0x61626364ull, 6162u);
            const auto r_strict = *config::resolve_rule_stack("default", s_strict);
            world::World w_strict = world::World::create(s_strict, r_strict);
            simulation::run_world_genesis(w_strict, 80u);
            {
                auto sc_s = persistence::SaveContainer::create_new(v3_strict_path, w_strict.Omega.world_id, s_strict);
                CHECK(sc_s.has_value());
                // U-LAB write-guard must refuse live save without advancing generation (1.3-R2)
                const auto lab_err = sc_s->save_world_snapshot(w_strict, false, nullptr, OperatingProfile::ULab);
                CHECK(!lab_err.has_value() && lab_err.error().kind == FailureKind::InputValidation &&
                      lab_err.error().code == "PolicyDenied");
                CHECK(sc_s->active_superblock().generation == 0ull);
                CHECK(sc_s->save_world_snapshot(w_strict, false, nullptr, OperatingProfile::ULive).has_value());
            }

            std::ifstream fs_strict(v3_strict_path, std::ios::binary);
            CHECK(fs_strict.good());
            const std::vector<std::uint8_t> v3_bytes((std::istreambuf_iterator<char>(fs_strict)),
                                                     std::istreambuf_iterator<char>());
            CHECK(v3_bytes.size() > 192u);

            // ParserLimits::max_file_bytes on open_from_bytes and open_existing (§16.1.2)
            {
                ParserLimits lim{};
                lim.max_file_bytes = static_cast<std::uint64_t>(v3_bytes.size() - 1u);
                const auto bf = persistence::SaveContainer::open_from_bytes(v3_bytes, lim);
                CHECK(!bf.has_value() && bf.error().kind == FailureKind::ParserBound);
                const auto ef = persistence::SaveContainer::open_existing(v3_strict_path, lim);
                CHECK(!ef.has_value() && ef.error().kind == FailureKind::ParserBound);
            }

            // ParserLimits::max_record_raw_bytes & max_directory_entries on SaveContainer (16.1-R10)
            {
                ParserLimits rlim{};
                rlim.max_record_raw_bytes = 16u;
                const auto sc_rlim = persistence::SaveContainer::open_from_bytes(v3_bytes, rlim);
                CHECK(!sc_rlim.has_value() && sc_rlim.error().kind == FailureKind::ParserBound);

                ParserLimits dlim{};
                dlim.max_directory_entries = 1u;
                const auto sc_dlim = persistence::SaveContainer::open_from_bytes(v3_bytes, dlim);
                CHECK(!sc_dlim.has_value() && sc_dlim.error().kind == FailureKind::ParserBound);
            }

            // ParserLimits::max_tx_raw_bytes on read_all_live_segments and commit_transaction (§16.1.2)
            {
                ParserLimits lim{};
                lim.max_tx_raw_bytes = 512ull;
                auto sc_lim = persistence::SaveContainer::open_existing(v3_strict_path, lim);
                CHECK(sc_lim.has_value());
                const auto segs_lim = sc_lim->read_all_live_segments();
                CHECK(!segs_lim.has_value() && segs_lim.error().kind == FailureKind::ParserBound);

                persistence::SegmentWriteSpec big_seg{};
                big_seg.segment_type = persistence::SegmentTypeV3::AutosaveMarker;
                big_seg.scope_id = w_strict.Omega.world_id;
                big_seg.logical_sequence = 99ull;
                big_seg.state_class = world::StateClass::Irreversible;
                big_seg.codec = persistence::CodecIdV3::None;
                big_seg.raw_payload.assign(1024u, 0x33u);
                const auto tx_lim = sc_lim->commit_transaction({big_seg});
                CHECK(!tx_lim.has_value() && tx_lim.error().kind == FailureKind::ParserBound);
            }

            // "IWR2" record magic inside a V3 container must fail with SchemaMismatch (SB + Segment + TxCommit)
            {
                auto b_sb_iwr2 = v3_bytes;
                const std::uint64_t sb_off = decode_u64_le(v3_bytes.data() + 0x078);
                b_sb_iwr2[static_cast<std::size_t>(sb_off + 3u)] = '2'; // "IWR3" -> "IWR2"
                const auto r_sb_m = persistence::SaveContainer::open_from_bytes(b_sb_iwr2);
                CHECK(!r_sb_m.has_value() && r_sb_m.error().kind == FailureKind::SchemaMismatch);

                auto b_seg_iwr2 = v3_bytes;
                auto sc_ok = persistence::SaveContainer::open_existing(v3_strict_path);
                CHECK(sc_ok.has_value() && !sc_ok->directory().empty());
                if (sc_ok && !sc_ok->directory().empty()) {
                    const std::uint64_t seg_off = sc_ok->directory()[0].record_offset;
                    b_seg_iwr2[static_cast<std::size_t>(seg_off + 3u)] = '2';
                    auto sc_seg = persistence::SaveContainer::open_from_bytes(b_seg_iwr2);
                    CHECK(sc_seg.has_value());
                    if (sc_seg) {
                        const auto seg_rd = sc_seg->read_all_live_segments();
                        CHECK(!seg_rd.has_value() && seg_rd.error().kind == FailureKind::SchemaMismatch);
                    }
                }

                // Corrupted TxCommit tx_hash (even with recomputed valid record CRC & BLAKE3 prefix) rejected!
                const std::uint64_t dir_off = decode_u64_le(v3_bytes.data() + sb_off + 64u + 0x30u);
                CHECK(dir_off >= 192ull + 104ull);
                const std::uint64_t txc_off = dir_off - 104ull;
                auto b_txc_bad = v3_bytes;
                b_txc_bad[static_cast<std::size_t>(txc_off + 64u + 8u)] ^= 0x01u; // flip byte in tx_hash
                const auto txc_span = std::span<const std::uint8_t>(b_txc_bad.data() + txc_off + 64u, 40u);
                encode_u32_le(b_txc_bad.data() + txc_off + 0x2Cu, crc32c(txc_span));
                const auto txc_h = blake3_hash(txc_span);
                std::memcpy(b_txc_bad.data() + txc_off + 0x30u, txc_h.data(), 16u);
                const auto r_txc = persistence::SaveContainer::open_from_bytes(b_txc_bad);
                CHECK(!r_txc.has_value() && r_txc.error().kind == FailureKind::ChecksumMismatch);

                // "IWR2" record magic on Directory & TxCommit inside V3 must fail with SchemaMismatch (16.1-R3)
                auto b_dir_iwr2 = v3_bytes;
                b_dir_iwr2[static_cast<std::size_t>(dir_off + 3u)] = '2';
                const auto r_dir_m = persistence::SaveContainer::open_from_bytes(b_dir_iwr2);
                CHECK(!r_dir_m.has_value() && r_dir_m.error().kind == FailureKind::SchemaMismatch);

                auto b_txc_iwr2 = v3_bytes;
                b_txc_iwr2[static_cast<std::size_t>(txc_off + 3u)] = '2';
                const auto r_txc_m = persistence::SaveContainer::open_from_bytes(b_txc_iwr2);
                CHECK(!r_txc_m.has_value() && r_txc_m.error().kind == FailureKind::SchemaMismatch);
            }

            // 3. Auto-migration (open_or_migrate_world_container) + BRK2 -> BRK3 SDF sample polarity inversion
            {
                const std::filesystem::path src_v2 =
                    std::filesystem::path(ISLWE_TEST_FIXTURES_DIR) / "v233_genesis_seed42.islwe";
                const std::filesystem::path v2_auto = tmp_dir / "auto_mig_test.islwe";
                std::filesystem::copy_file(src_v2, v2_auto, std::filesystem::copy_options::overwrite_existing);

                // Commit a BRK2 DeltaArchive record into the V2 copy and verify migrate_v2_to_v3 inverts to BRK3
                auto sc_v2_mut = persistence::SaveContainer::open_existing(v2_auto);
                CHECK(sc_v2_mut.has_value());
                const StableId brk_scope{0xB2B30001ull, 7ull};
                if (sc_v2_mut) {
                    const std::array<std::int16_t, 4> v2_samples = {{
                        std::numeric_limits<std::int16_t>::min(),
                        -500,
                        0,
                        1200,
                    }};
                    std::vector<std::uint8_t> brk2;
                    brk2.push_back('B');
                    brk2.push_back('R');
                    brk2.push_back('K');
                    brk2.push_back('2');
                    for (int shift = 0; shift < 32; shift += 8)
                        brk2.push_back(static_cast<std::uint8_t>((4u >> shift) & 0xFFu));
                    for (std::int16_t v : v2_samples) {
                        const auto u = static_cast<std::uint16_t>(v);
                        brk2.push_back(static_cast<std::uint8_t>(u & 0xFFu));
                        brk2.push_back(static_cast<std::uint8_t>((u >> 8u) & 0xFFu));
                    }
                    persistence::SegmentWriteSpec ds{};
                    ds.segment_type = persistence::SegmentTypeV2::DeltaArchive;
                    ds.scope_id = brk_scope;
                    ds.logical_sequence = 1ull;
                    ds.state_class = world::StateClass::Irreversible;
                    ds.codec = persistence::CodecIdV2::FramedLzBlock;
                    ds.raw_payload = std::move(brk2);
                    CHECK(sc_v2_mut->commit_transaction({ds}).has_value());
                }

                std::filesystem::path migrated_out;
                auto sc_auto =
                    persistence::open_or_migrate_world_container(v2_auto, ParserLimits{}, nullptr, &migrated_out);
                CHECK(sc_auto.has_value());
                CHECK(migrated_out == (tmp_dir / "auto_mig_test.v3.islwe"));
                if (sc_auto) {
                    CHECK(sc_auto->header().container_version == persistence::kContainerVersionV3);
                    const auto brk3_res = sc_auto->read_segment(persistence::SegmentTypeV3::DeltaArchive, brk_scope);
                    CHECK(brk3_res.has_value() && brk3_res->size() == 16u);
                    if (brk3_res && brk3_res->size() == 16u) {
                        CHECK((*brk3_res)[0] == 'B' && (*brk3_res)[1] == 'R' && (*brk3_res)[2] == 'K' &&
                              (*brk3_res)[3] == '3');
                        auto read_i16 = [&](std::size_t idx) -> std::int16_t {
                            const std::uint16_t u = decode_u16_le(brk3_res->data() + 8u + idx * 2u);
                            return static_cast<std::int16_t>(u);
                        };
                        CHECK(read_i16(0) == 32767 && read_i16(1) == 500 && read_i16(2) == 0 && read_i16(3) == -1200);
                    }

                    // 3b. Verify emitted MigrationEpoch segment (7) & exact V2 ms * 120 -> V3 ticks (16.1-R12)
                    const WorldId v2_wid = decode_stable_id_le(sc_auto->header().world_id);
                    const auto mig_res = sc_auto->read_segment(persistence::SegmentTypeV3::MigrationEpoch, v2_wid);
                    const auto w_v3 = sc_auto->load_world_snapshot();
                    CHECK(mig_res.has_value() && w_v3.has_value());
                    if (mig_res && w_v3) {
                        const std::string mig_str(reinterpret_cast<const char*>(mig_res->data()), mig_res->size());
                        auto mig_j = parse_json(mig_str);
                        CHECK(mig_j.has_value() && (*mig_j)["schema"].as_string() == "MIGE_V2_TO_V3" &&
                              (*mig_j)["source_container_version"].as_int() == 2 &&
                              (*mig_j)["target_container_version"].as_int() == 3 &&
                              (*mig_j)["pinned_generator_bundle_hash"].as_string().size() == 64u &&
                              (*mig_j)["pre_migration_checkpoint_hash"].as_string().size() == 64u &&
                              (*mig_j)["post_migration_authoritative_hash"].as_string() ==
                                  hex_encode(w_v3->compute_authoritative_hash()));
                    }
                    auto sc_v2_orig = persistence::SaveContainer::open_existing(src_v2);
                    CHECK(sc_v2_orig.has_value());
                    if (sc_v2_orig && w_v3) {
                        auto v2_ck = sc_v2_orig->read_segment(persistence::SegmentTypeV2::Checkpoint, v2_wid);
                        CHECK(v2_ck.has_value() && v2_ck->size() > 140u);
                        if (v2_ck && v2_ck->size() > 140u) {
                            const std::uint32_t preset_len = decode_u32_le(v2_ck->data() + 100u);
                            const std::size_t off = 104u + static_cast<std::size_t>(preset_len);
                            CHECK(v2_ck->size() >= off + 37u);
                            const std::uint32_t step_ms = decode_u32_le(v2_ck->data() + off + 16u);
                            const std::int64_t v2_now_ms = decode_i64_le(v2_ck->data() + off + 29u);
                            CHECK(w_v3->Omega.rules.gameplay.fixed_step_ticks == step_ms * 120u);
                            CHECK(w_v3->Omega.now.ticks == v2_now_ms * 120LL);

                            // Non-zero V2 Omega.now (12,345 ms -> 1,481,400 ticks) & overflow (INT64_MAX/120 + 1)
                            auto commit_v2_now = [&](const char* fname, std::int64_t new_ms) -> Result<world::World> {
                                const auto p = tmp_dir / fname;
                                std::filesystem::copy_file(src_v2, p,
                                                           std::filesystem::copy_options::overwrite_existing);
                                auto sc = persistence::SaveContainer::open_existing(p);
                                if (!sc) return std::unexpected(sc.error());
                                std::vector<std::uint8_t> ck_mut = *v2_ck;
                                encode_i64_le(ck_mut.data() + off + 29u, new_ms);
                                persistence::SegmentWriteSpec cs{};
                                cs.segment_type = persistence::SegmentTypeV2::Checkpoint;
                                cs.scope_id = v2_wid;
                                cs.logical_sequence = 99u;
                                cs.state_class = world::StateClass::Authoritative;
                                cs.codec = persistence::CodecIdV2::None;
                                cs.raw_payload = std::move(ck_mut);
                                auto cmt = sc->commit_transaction({cs});
                                if (!cmt) return std::unexpected(cmt.error());
                                return sc->load_world_snapshot(true);
                            };
                            const auto nz_res = commit_v2_now("v2_now_nonzero.islwe", 12'345LL);
                            CHECK(nz_res.has_value() && nz_res->Omega.now.ticks == 12'345LL * 120LL);
                            const std::int64_t ovf_ms = (std::numeric_limits<std::int64_t>::max() / 120LL) + 1LL;
                            const auto ovf_res = commit_v2_now("v2_now_overflow.islwe", ovf_ms);
                            CHECK(!ovf_res.has_value() && ovf_res.error().kind == FailureKind::Overflow);
                        }
                    }
                }

                // 3c. Opening the V2 file again keeps what was saved in the migrated file, unless V2 is the newer one.
                // The migrated file is never replaced: it moves to a free name before V2 is migrated again.
                {
                    const std::filesystem::path v3_auto = tmp_dir / "auto_mig_test.v3.islwe";
                    const std::filesystem::path old_1 = tmp_dir / "auto_mig_test.v3.old-1.islwe";
                    const std::filesystem::path old_2 = tmp_dir / "auto_mig_test.v3.old-2.islwe";
                    std::filesystem::path kept;
                    const auto open_v2 = [&]() {
                        auto sc = persistence::open_or_migrate_world_container(v2_auto, ParserLimits{}, nullptr,
                                                                               &migrated_out, &kept);
                        CHECK(sc.has_value() && migrated_out == v3_auto);
                        auto w = sc ? sc->load_world_snapshot() : Result<world::World>(std::unexpected(sc.error()));
                        CHECK(w.has_value());
                        return w ? w->Omega.now.ticks : -1LL;
                    };
                    const auto ticks_in = [](const std::filesystem::path& file) {
                        auto sc = persistence::SaveContainer::open_existing(file);
                        auto w = sc ? sc->load_world_snapshot() : Result<world::World>(std::unexpected(sc.error()));
                        return w ? w->Omega.now.ticks : -1LL;
                    };
                    const auto play_and_save = [&](std::int64_t ticks) {
                        auto sc = persistence::SaveContainer::open_existing(v3_auto);
                        auto w = sc ? sc->load_world_snapshot() : Result<world::World>(std::unexpected(sc.error()));
                        if (!w) return false;
                        w->Omega.now.ticks = ticks;
                        return sc->save_world_snapshot(*w, true).has_value();
                    };
                    const auto bytes_of = [](const std::filesystem::path& file) {
                        std::ifstream in(file, std::ios::binary);
                        return std::vector<char>((std::istreambuf_iterator<char>(in)),
                                                 std::istreambuf_iterator<char>());
                    };
                    const std::int64_t before = ticks_in(v3_auto);
                    CHECK(before >= 0LL && play_and_save(before + 720'000LL));
                    CHECK(open_v2() == before + 720'000LL && kept.empty());

                    // V2 is one minute newer: it is migrated again, and what was played stays in the file set aside
                    std::filesystem::last_write_time(v2_auto, std::filesystem::last_write_time(v3_auto) +
                                                                  std::chrono::minutes(1));
                    CHECK(open_v2() == before);
                    CHECK(kept == old_1 && ticks_in(old_1) == before + 720'000LL);

                    // The header of the migrated file is damaged: it is recovered, the game goes on, and saves
                    const auto with_damage = [](std::vector<char> bytes, std::size_t count) {
                        for (std::size_t i = 0u; i < count && i < bytes.size(); ++i)
                            bytes[i] = static_cast<char>(~bytes[i]);
                        return bytes;
                    };
                    const auto write_file = [](const std::filesystem::path& file, const std::vector<char>& bytes) {
                        std::ofstream(file, std::ios::binary | std::ios::trunc)
                            .write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                    };
                    // V2 is dated one minute ahead, so every later save of the migrated file needs a newer date
                    const auto make_migrated_newer = [&]() {
                        std::filesystem::last_write_time(v3_auto, std::filesystem::last_write_time(v2_auto) +
                                                                      std::chrono::minutes(1));
                    };
                    CHECK(play_and_save(before + 480'000LL));
                    write_file(v3_auto, with_damage(bytes_of(v3_auto), 192u));
                    make_migrated_newer();
                    CHECK(open_v2() == before + 480'000LL && kept.empty());
                    CHECK(play_and_save(before + 720'000LL));
                    make_migrated_newer();
                    CHECK(open_v2() == before + 720'000LL && kept.empty());
                    const auto healed = persistence::SaveContainer::open_existing(v3_auto);
                    CHECK(healed.has_value() && healed->header().flags == persistence::kFileFlagMigratedFromV2);

                    // So is the header of a branch of it, which has no record of the migration
                    const std::filesystem::path branch = tmp_dir / "auto_mig_branch.v3.islwe";
                    CHECK(persistence::fork_local_branch(v3_auto, branch).has_value());
                    write_file(branch, with_damage(bytes_of(branch), 192u));
                    CHECK(ticks_in(branch) == before + 720'000LL);

                    // Nothing of the migrated file can be read: the file is kept as it is, and repairing it brings
                    // back what was played
                    const std::vector<char> played_file = bytes_of(v3_auto);
                    const std::vector<char> damaged_file = with_damage(played_file, played_file.size());
                    write_file(v3_auto, damaged_file);
                    make_migrated_newer();
                    CHECK(open_v2() == before);
                    CHECK(kept == old_2 && bytes_of(old_2) == damaged_file);
                    write_file(old_2, played_file);
                    CHECK(ticks_in(old_2) == before + 720'000LL && ticks_in(old_1) == before + 720'000LL);

                    // A migrated file that cannot be moved is not replaced: opening V2 is refused
#ifdef _WIN32
                    const std::filesystem::path v2_stuck = v2_auto;
                    const std::filesystem::path v3_stuck = v3_auto;
                    const bool converted = std::filesystem::exists(v3_stuck);
#else
                    // The name of the migrated file fits into 255 characters, the one with ".old-1" does not
                    const std::filesystem::path v2_stuck = tmp_dir / (std::string(242u, 'w') + ".islwe");
                    const std::filesystem::path v3_stuck = tmp_dir / (std::string(242u, 'w') + ".v3.islwe");
                    std::filesystem::copy_file(src_v2, v2_stuck, std::filesystem::copy_options::overwrite_existing);
                    const bool converted = persistence::open_or_migrate_world_container(v2_stuck).has_value();
#endif
                    const std::vector<char> stuck_file = bytes_of(v3_stuck);
                    std::filesystem::last_write_time(v2_stuck, std::filesystem::last_write_time(v3_stuck) +
                                                                   std::chrono::minutes(1));
#ifdef _WIN32
                    const std::ifstream in_use(v3_stuck, std::ios::binary); // Windows does not rename an open file
#endif
                    const auto refused = persistence::open_or_migrate_world_container(v2_stuck);
                    CHECK(!refused.has_value() &&
                          refused.error().message.find(v3_stuck.filename().string()) != std::string::npos);
                    CHECK(converted && !stuck_file.empty() && bytes_of(v3_stuck) == stuck_file);
                }
            }

            // 4. Local branch conflict detection & non-merging explicit fork (16.2-R1 baseline)
            {
                const auto fork_path = tmp_dir / "strict_v3_fork.v3.islwe";
                CHECK(!persistence::fork_local_branch(v3_strict_path, v3_strict_path).has_value());
                auto sc_primary = persistence::SaveContainer::open_existing(v3_strict_path);
                CHECK(sc_primary.has_value());
                auto sc_fork = persistence::fork_local_branch(v3_strict_path, fork_path);
                CHECK(sc_fork.has_value());
                if (sc_primary && sc_fork) {
                    CHECK((sc_fork->header().flags & persistence::kFileFlagForkedBranch) != 0u);
                    const auto same = persistence::detect_branch_conflict(*sc_primary, *sc_primary);
                    CHECK(same.has_value() && same->same_world && !same->divergent);
                    const auto diff_bc = persistence::detect_branch_conflict(*sc_primary, *sc_fork);
                    CHECK(diff_bc.has_value() && diff_bc->same_world && diff_bc->divergent);
                    CHECK(diff_bc->primary_branch_id != diff_bc->incoming_branch_id);

                    JsonValue dj = tools::diff_world_containers(v3_strict_path, fork_path);
                    CHECK(dj["ok"].as_bool() && dj["same_world"].as_bool() && dj["branch_divergent"].as_bool() &&
                          !dj["forked_branch_a"].as_bool() && dj["forked_branch_b"].as_bool());
                }
                auto tool_fork = tools::fork_world_container(v3_strict_path, tmp_dir / "tool_fork.v3.islwe");
                CHECK(tool_fork["ok"].as_bool());
            }
            // 5. Phase 3 §7.1 (7.1-R3): >64-edit delta compaction -> V3 DeltaArchive ("SBK3") save/load hash fidelity
            {
                const Seed128 s_sbk = seed128_from_u64(0x5B430001ull, 713ull);
                auto sbk_rules = config::resolve_rule_stack("default", s_sbk);
                CHECK(sbk_rules.has_value());
                if (sbk_rules) {
                    const ChunkCoord3D comp_c{0, 0, 0};
                    world::World w_comp = world::World::create(s_sbk, *sbk_rules);
                    simulation::run_world_genesis(w_comp, 40u);
                    simulation::transition_region_tier(w_comp, comp_c, world::RealizationTier::R4);
                    auto& edits = w_comp.Dcal.sdf_edits[comp_c];
                    const std::size_t pre_edits = edits.size();
                    for (int ei = 0; ei < 66; ++ei) {
                        geometry::SdfEditDelta ed{};
                        ed.kind =
                            (ei % 3 == 0) ? geometry::SdfEditKind::DepositTalus : geometry::SdfEditKind::CarveSphere;
                        ed.local_center_mm =
                            Vec3Mm{12000LL + (ei % 4) * 512LL, 10500LL + ((ei / 4) % 4) * 512LL, 12000LL};
                        ed.radius_mm = 320;
                        ed.mat_id = static_cast<std::uint16_t>(1 + (ei % 5));
                        ed.tick = static_cast<std::int64_t>(ei) * 1000LL;
                        edits.push_back(ed);
                    }
                    CHECK(edits.size() == pre_edits + 66u);

                    runtime::InfiniteWorldStreamer comp_st(s_sbk, 1u, 16u, 320u);
                    comp_st.set_attached_world(&w_comp);
                    CHECK(comp_st.compact_chunk_deltas(w_comp, comp_c));
                    CHECK(w_comp.Dcal.sdf_edits[comp_c].empty());
                    CHECK(w_comp.V.chunks.count(comp_c) == 1u && w_comp.V.chunks.at(comp_c)->compaction_count() >= 1u);

                    const Blake3Hash expected_hash = w_comp.compute_authoritative_hash();
                    const std::int64_t expected_sample =
                        w_comp.V.chunks.at(comp_c)->sample_mm(Vec3Mm{12512, 11012, 12000}, -1000LL);

                    const auto sbk_path = tmp_dir / "sbk3_compaction.v3.islwe";
                    {
                        auto sc_w = persistence::SaveContainer::create_new(sbk_path, w_comp.Omega.world_id, s_sbk);
                        CHECK(sc_w.has_value());
                        if (sc_w) {
                            CHECK(
                                sc_w->save_world_snapshot(w_comp, false, nullptr, OperatingProfile::ULive).has_value());
                        }
                    }
                    {
                        auto sc_r = persistence::SaveContainer::open_existing(sbk_path);
                        CHECK(sc_r.has_value());
                        if (sc_r) {
                            std::array<std::uint8_t, 24> scope_buf{};
                            encode_u64_le(scope_buf.data() + 0, static_cast<std::uint64_t>(comp_c.x));
                            encode_u64_le(scope_buf.data() + 8, static_cast<std::uint64_t>(comp_c.y));
                            encode_u64_le(scope_buf.data() + 16, static_cast<std::uint64_t>(comp_c.z));
                            const StableId da_scope =
                                derive_stable_id(w_comp.Omega.world_key, "DELTA_BRICK_CHUNK", scope_buf, 0u);
                            const auto raw_da = sc_r->read_segment(persistence::SegmentTypeV3::DeltaArchive, da_scope);
                            CHECK(raw_da.has_value() && raw_da->size() >= 4u && (*raw_da)[0] == 'S' &&
                                  (*raw_da)[1] == 'B' && (*raw_da)[2] == 'K' && (*raw_da)[3] == '3');
                            auto loaded_comp = sc_r->load_world_snapshot();
                            CHECK(loaded_comp.has_value());
                            if (loaded_comp) {
                                CHECK(loaded_comp->compute_authoritative_hash() == expected_hash);
                                CHECK(loaded_comp->V.chunks.count(comp_c) == 1u);
                                if (loaded_comp->V.chunks.count(comp_c) == 1u) {
                                    CHECK(loaded_comp->V.chunks.at(comp_c)->sample_mm(Vec3Mm{12512, 11012, 12000},
                                                                                      -1000LL) == expected_sample);
                                }
                            }
                        }
                    }

                    // 7.1-R6 regression: sync_chunk + multi-wave compaction MUST NOT double-apply Dcal edits!
                    world::World w_live = world::World::create(s_sbk, *sbk_rules);
                    simulation::run_world_genesis(w_live, 40u);
                    simulation::transition_region_tier(w_live, comp_c, world::RealizationTier::R4);
                    const std::size_t genesis_edits_n = w_live.Dcal.sdf_edits[comp_c].size();
                    auto append_wave_edits = [&](int start_ei, int count) {
                        auto& edits = w_live.Dcal.sdf_edits[comp_c];
                        for (int k = 0; k < count; ++k) {
                            const int ei = start_ei + k;
                            geometry::SdfEditDelta ed{};
                            ed.kind = (ei % 3 == 0) ? geometry::SdfEditKind::DepositTalus
                                                    : geometry::SdfEditKind::CarveSphere;
                            ed.local_center_mm =
                                Vec3Mm{12000LL + (ei % 4) * 512LL, 10500LL + ((ei / 4) % 4) * 512LL, 12000LL};
                            ed.radius_mm = 320;
                            ed.mat_id = static_cast<std::uint16_t>(1 + (ei % 5));
                            ed.tick = static_cast<std::int64_t>(ei) * 1000LL;
                            edits.push_back(ed);
                        }
                    };
                    auto verify_save_reload_parity = [&](const char* fname, float exp_a, float exp_b, std::size_t exp_v,
                                                         std::size_t exp_i) {
                        const auto p = tmp_dir / fname;
                        {
                            auto lw = persistence::SaveContainer::create_new(p, w_live.Omega.world_id, s_sbk);
                            CHECK(lw.has_value());
                            if (lw) {
                                CHECK(lw->save_world_snapshot(w_live, false, nullptr, OperatingProfile::ULive)
                                          .has_value());
                            }
                        }
                        {
                            auto lr = persistence::SaveContainer::open_existing(p);
                            CHECK(lr.has_value());
                            if (lr) {
                                auto reloaded = lr->load_world_snapshot();
                                CHECK(reloaded.has_value());
                                if (reloaded) {
                                    runtime::InfiniteWorldStreamer reload_st(s_sbk, 1u, 16u, 320u);
                                    reload_st.sync_world_edits_from_dcal(*reloaded, true);
                                    CHECK(reload_st.eval_world_sdf_global_mm(Vec3Mm{12512, 11012, 12000}) == exp_a);
                                    CHECK(reload_st.eval_world_sdf_global_mm(Vec3Mm{13024, 11524, 12000}) == exp_b);
                                    const auto mesh_post = reload_st.extract_chunk_raw_surface(comp_c, 0u);
                                    CHECK(mesh_post.vertices.size() == exp_v && mesh_post.indices.size() == exp_i);
                                }
                            }
                        }
                    };

                    // (a) 30 edits + sync_world_edits_from_dcal + sync_chunk_to_world -> V stays uncompacted, 0
                    // double-apply
                    append_wave_edits(0, 30);
                    runtime::InfiniteWorldStreamer live_st(s_sbk, 1u, 16u, 320u);
                    live_st.set_attached_world(&w_live);
                    live_st.sync_world_edits_from_dcal(w_live, true);
                    live_st.sync_chunk_to_world(w_live, comp_c);
                    CHECK(w_live.Dcal.sdf_edits[comp_c].size() == genesis_edits_n + 30u);
                    CHECK(w_live.V.chunks.find(comp_c) == w_live.V.chunks.end() ||
                          w_live.V.chunks[comp_c]->compaction_count() == 0u);
                    const float sdf_a1 = live_st.eval_world_sdf_global_mm(Vec3Mm{12512, 11012, 12000});
                    const float sdf_b1 = live_st.eval_world_sdf_global_mm(Vec3Mm{13024, 11524, 12000});
                    const auto mesh_1 = live_st.extract_chunk_raw_surface(comp_c, 0u);
                    verify_save_reload_parity("sbk3_wave1_sync_chunk.v3.islwe", sdf_a1, sdf_b1, mesh_1.vertices.size(),
                                              mesh_1.indices.size());

                    // (b) +36 more edits (= 66 > 64) + sync_world_edits_from_dcal + compact_overflowing_dcal_chunks
                    append_wave_edits(30, 36);
                    live_st.sync_world_edits_from_dcal(w_live, true);
                    const float sdf_a2 = live_st.eval_world_sdf_global_mm(Vec3Mm{12512, 11012, 12000});
                    const float sdf_b2 = live_st.eval_world_sdf_global_mm(Vec3Mm{13024, 11524, 12000});
                    const auto mesh_2 = live_st.extract_chunk_raw_surface(comp_c, 0u);
                    CHECK(live_st.compact_overflowing_dcal_chunks(w_live));
                    CHECK(w_live.Dcal.sdf_edits[comp_c].empty() && w_live.V.chunks.count(comp_c) == 1u &&
                          w_live.V.chunks[comp_c]->compaction_count() >= 1u);
                    CHECK(live_st.eval_world_sdf_global_mm(Vec3Mm{12512, 11012, 12000}) == sdf_a2);
                    CHECK(live_st.eval_world_sdf_global_mm(Vec3Mm{13024, 11524, 12000}) == sdf_b2);
                    verify_save_reload_parity("sbk3_wave2_compacted.v3.islwe", sdf_a2, sdf_b2, mesh_2.vertices.size(),
                                              mesh_2.indices.size());

                    // (c) Second wave (+66 edits) + sync_world_edits_from_dcal + sync_chunk_to_world -> auto-compacts
                    // cleanly
                    append_wave_edits(66, 66);
                    live_st.sync_world_edits_from_dcal(w_live, true);
                    const float sdf_a3 = live_st.eval_world_sdf_global_mm(Vec3Mm{12512, 11012, 12000});
                    const float sdf_b3 = live_st.eval_world_sdf_global_mm(Vec3Mm{13024, 11524, 12000});
                    const auto mesh_3 = live_st.extract_chunk_raw_surface(comp_c, 0u);
                    live_st.sync_chunk_to_world(w_live, comp_c);
                    CHECK(w_live.Dcal.sdf_edits[comp_c].empty() && w_live.V.chunks.count(comp_c) == 1u &&
                          w_live.V.chunks[comp_c]->compaction_count() >= 2u);
                    CHECK(live_st.eval_world_sdf_global_mm(Vec3Mm{12512, 11012, 12000}) == sdf_a3);
                    CHECK(live_st.eval_world_sdf_global_mm(Vec3Mm{13024, 11524, 12000}) == sdf_b3);
                    verify_save_reload_parity("sbk3_wave3_sync_autocompact.v3.islwe", sdf_a3, sdf_b3,
                                              mesh_3.vertices.size(), mesh_3.indices.size());
                }
            }
        }

        // 6.X Part 4 (§4.2.2 / 4.2-R4): WLD5 round-trips all 12 WorldEventType ordinals (0..11) and rejects > 11
        {
            const Seed128 ev_seed = seed128_from_u64(0x42204220ull, 12u);
            const auto ev_rules = *config::resolve_rule_stack("default", ev_seed);
            world::World ew = world::World::create(ev_seed, ev_rules);
            ew.Theta.events.clear();
            ew.Theta.next_seq = 0u;
            const StableId sentinel_actor{0xDEADBEEF12345678ull, 0xCAFEBABE87654321ull};
            for (std::uint8_t ord = 0u; ord < 12u; ++ord) {
                const StableId actor = (ord == 11u) ? sentinel_actor : StableId{0x100u + ord, 1u};
                (void)ew.Theta.append_event(WorldTime{static_cast<std::int64_t>(ord) * 120'000LL},
                                            static_cast<world::WorldEventType>(ord), actor, StableId{},
                                            ChunkCoord3D{0, 0, 0}, Vec3Mm{1, 2, 3}, "ev");
            }
            const auto ev_path = tmp_dir / "world_event_types_0_11.v3.islwe";
            {
                auto sc = persistence::SaveContainer::create_new(ev_path, ew.Omega.world_id, ev_seed);
                CHECK(sc.has_value());
                if (sc) CHECK(sc->save_world_snapshot(ew, false).has_value());
            }
            {
                auto sc = persistence::SaveContainer::open_existing(ev_path);
                CHECK(sc.has_value());
                if (sc) {
                    auto loaded = sc->load_world_snapshot();
                    CHECK(loaded.has_value() && loaded->Theta.events.size() == 12u);
                    if (loaded && loaded->Theta.events.size() == 12u) {
                        bool all_match = true;
                        for (std::uint8_t ord = 0u; ord < 12u; ++ord) {
                            if (static_cast<std::uint8_t>(loaded->Theta.events[ord].type) != ord) all_match = false;
                        }
                        CHECK(all_match);
                    }
                    // Mutate sentinel event's type byte from 11 to 12 in WLD5 Checkpoint segment -> must fail closed
                    auto ck = sc->read_segment(persistence::SegmentTypeV2::Checkpoint, ew.Omega.world_id);
                    CHECK(ck.has_value());
                    if (ck) {
                        std::array<std::uint8_t, 16u> needle{};
                        encode_stable_id_le(needle.data(), sentinel_actor);
                        auto it = std::search(ck->begin(), ck->end(), needle.begin(), needle.end());
                        CHECK(it != ck->end() && it != ck->begin() && *(it - 1) == 11u);
                        if (it != ck->end() && it != ck->begin()) {
                            *(it - 1) = 12u;
                            persistence::SegmentWriteSpec bad_seg{};
                            bad_seg.segment_type = persistence::SegmentTypeV2::Checkpoint;
                            bad_seg.scope_id = ew.Omega.world_id;
                            bad_seg.logical_sequence = 99u;
                            bad_seg.state_class = world::StateClass::Authoritative;
                            bad_seg.codec = persistence::CodecIdV2::None;
                            bad_seg.raw_payload = *ck;
                            const auto bad_path = tmp_dir / "world_event_type_12_bad.v3.islwe";
                            auto bsc = persistence::SaveContainer::create_new(bad_path, ew.Omega.world_id, ev_seed);
                            CHECK(bsc.has_value());
                            if (bsc && bsc->commit_transaction({bad_seg}).has_value()) {
                                auto bopen = persistence::SaveContainer::open_existing(bad_path);
                                CHECK(bopen.has_value());
                                if (bopen) {
                                    const auto bload = bopen->load_world_snapshot();
                                    CHECK(!bload.has_value());
                                }
                            }
                        }
                    }
                }
            }
        }
        // 6.Y Phase 5B (§8.1): WLD5 round-trips DarcySeepage (mid=4) + W5EX surge momentum and rejects mid=5/bad W5EX
        {
            const Seed128 h_seed = seed128_from_u64(0x5B810002ull, 52u);
            const auto h_rules = *config::resolve_rule_stack("default", h_seed);
            world::World hw = world::World::create(h_seed, h_rules);
            world::HydroChamberNode c0{}, c1{};
            c0.id = StableId{0x5B01ull, 1u};
            c0.chunk = ChunkCoord3D{0, 0, 0};
            c0.capacity_mL = 1'000'000;
            c1.id = StableId{0x5B01ull, 2u};
            c1.chunk = ChunkCoord3D{1, 0, 0};
            c1.capacity_mL = 1'000'000;
            hw.Hcal.chambers = {c0, c1};
            hw.Hcal.conduits.push_back(
                world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::DarcySeepage, 0, 77, 65535, 0, 0, 0});
            world::FlashFloodGrid sg{};
            sg.chunk = ChunkCoord3D{0, 0, 0};
            sg.target_sump_node = 0u;
            sg.active = true;
            sg.water_mL[5u * 32u + 7u] = 250'000LL;
            sg.hu_mm2_s[5u * 32u + 7u] = 1'234'567LL;
            sg.hv_mm2_s[5u * 32u + 7u] = -765'432LL;
            hw.Hcal.surge_grids[sg.chunk] = sg;
            // Also populate Phase 5C chem/ice fields & Phase 5D thermal fields so W5EX tags 1, 2, 3 co-exist
            hw.Hcal.chambers[0].dissolved_mass_mg = 12'345LL;
            hw.Hcal.chambers[0].ice_mass_mg = 9'876'000LL;
            hw.Hcal.chambers[0].freeze_thaw_cycles = 4;
            hw.Hcal.chambers[0].freeze_thaw_was_frozen = true;
            hw.Hcal.chambers[0].wall_temperature_mK = 281'500;
            hw.Hcal.chambers[0].gas_heat_rem_mJ = 777LL;
            hw.Hcal.chambers[0].wall_heat_rem_mJ = 3'333LL;
            world::SpatialGasGrid gg5d{};
            gg5d.chunk = ChunkCoord3D{0, 0, 0};
            gg5d.parent_chamber_idx = 0u;
            gg5d.active = true;
            gg5d.thermal_mJ[0] = 444'555LL;
            hw.Hcal.gas_grids[gg5d.chunk] = gg5d;

            const auto hw_path = tmp_dir / "phase5b_w5ex.v3.islwe";
            {
                auto sc = persistence::SaveContainer::create_new(hw_path, hw.Omega.world_id, h_seed);
                CHECK(sc.has_value());
                if (sc) CHECK(sc->save_world_snapshot(hw, false).has_value());
            }
            {
                auto sc = persistence::SaveContainer::open_existing(hw_path);
                CHECK(sc.has_value());
                if (sc) {
                    auto loaded = sc->load_world_snapshot();
                    CHECK(loaded.has_value());
                    if (loaded) {
                        CHECK(loaded->Hcal.conduits.size() == 1u &&
                              loaded->Hcal.conduits[0].model == world::HydraulicEdgeModelId::DarcySeepage &&
                              loaded->Hcal.conduits[0].conductance == 77LL);
                        const auto sit = loaded->Hcal.surge_grids.find(ChunkCoord3D{0, 0, 0});
                        CHECK(sit != loaded->Hcal.surge_grids.end() &&
                              sit->second.hu_mm2_s[5u * 32u + 7u] == 1'234'567LL &&
                              sit->second.hv_mm2_s[5u * 32u + 7u] == -765'432LL);
                        CHECK(loaded->Hcal.chambers.size() == 2u &&
                              loaded->Hcal.chambers[0].dissolved_mass_mg == 12'345LL &&
                              loaded->Hcal.chambers[0].ice_mass_mg == 9'876'000LL &&
                              loaded->Hcal.chambers[0].freeze_thaw_cycles == 4 &&
                              loaded->Hcal.chambers[0].freeze_thaw_was_frozen);
                        CHECK(loaded->Hcal.chambers[0].wall_temperature_mK == 281'500 &&
                              loaded->Hcal.chambers[0].gas_heat_rem_mJ == 777LL &&
                              loaded->Hcal.chambers[0].wall_heat_rem_mJ == 3'333LL &&
                              loaded->Hcal.gas_grids.at(ChunkCoord3D{0, 0, 0}).thermal_mJ[0] == 444'555LL);
                        CHECK(loaded->compute_authoritative_hash() == hw.compute_authoritative_hash());
                    }

                    // Corrupt W5EX magic bytes in checkpoint -> must fail closed
                    auto ck = sc->read_segment(persistence::SegmentTypeV2::Checkpoint, hw.Omega.world_id);
                    CHECK(ck.has_value());
                    if (ck) {
                        const std::array<std::uint8_t, 4u> w5ex{'W', '5', 'E', 'X'};
                        auto wit = std::search(ck->begin(), ck->end(), w5ex.begin(), w5ex.end());
                        CHECK(wit != ck->end());
                        if (wit != ck->end()) {
                            auto bad_magic = *ck;
                            bad_magic[static_cast<std::size_t>(wit - ck->begin())] = 'X';
                            persistence::SegmentWriteSpec bseg{};
                            bseg.segment_type = persistence::SegmentTypeV2::Checkpoint;
                            bseg.scope_id = hw.Omega.world_id;
                            bseg.logical_sequence = 100u;
                            bseg.state_class = world::StateClass::Authoritative;
                            bseg.codec = persistence::CodecIdV2::None;
                            bseg.raw_payload = std::move(bad_magic);
                            const auto bpath = tmp_dir / "phase5b_bad_w5ex_magic.v3.islwe";
                            auto bsc = persistence::SaveContainer::create_new(bpath, hw.Omega.world_id, h_seed);
                            CHECK(bsc.has_value());
                            if (bsc && bsc->commit_transaction({bseg}).has_value()) {
                                auto bopen = persistence::SaveContainer::open_existing(bpath);
                                CHECK(bopen.has_value());
                                if (bopen) CHECK(!bopen->load_world_snapshot().has_value());
                            }

                            // Corrupt W5EX section tag (1 -> 99) -> must fail closed with SchemaMismatch
                            auto bad_tag = *ck;
                            const std::size_t tag_off = static_cast<std::size_t>(wit - ck->begin()) + 8u;
                            bad_tag[tag_off] = 99u;
                            persistence::SegmentWriteSpec tseg = bseg;
                            tseg.raw_payload = std::move(bad_tag);
                            const auto tpath = tmp_dir / "phase5b_bad_w5ex_tag.v3.islwe";
                            auto tsc = persistence::SaveContainer::create_new(tpath, hw.Omega.world_id, h_seed);
                            CHECK(tsc.has_value());
                            if (tsc && tsc->commit_transaction({tseg}).has_value()) {
                                auto topen = persistence::SaveContainer::open_existing(tpath);
                                CHECK(topen.has_value());
                                if (topen) {
                                    const auto tload = topen->load_world_snapshot();
                                    CHECK(!tload.has_value() && tload.error().kind == FailureKind::SchemaMismatch);
                                }
                            }

                            // Corrupt W5EX tag 2 (chamber chem/ice): negative ice_mass_mg & was_frozen=2 ->
                            // SchemaMismatch
                            const std::size_t ext_base = static_cast<std::size_t>(wit - ck->begin());
                            const std::uint32_t sec1_len = decode_u32_le(ck->data() + ext_base + 10u);
                            const std::size_t sec2_base = ext_base + 8u + 6u + sec1_len;
                            if (sec2_base + 6u + 8u + 21u <= ck->size()) {
                                const std::size_t ice_off = sec2_base + 6u + 8u + 8u;
                                const std::size_t wf_off = sec2_base + 6u + 8u + 20u;
                                auto bad_ice = *ck;
                                bad_ice[ice_off + 7u] = 0xFFu; // negative ice_mass_mg
                                persistence::SegmentWriteSpec iseg = bseg;
                                iseg.raw_payload = std::move(bad_ice);
                                const auto ipath = tmp_dir / "phase5c_bad_w5ex_ice.v3.islwe";
                                auto isc = persistence::SaveContainer::create_new(ipath, hw.Omega.world_id, h_seed);
                                CHECK(isc.has_value());
                                if (isc && isc->commit_transaction({iseg}).has_value()) {
                                    auto iopen = persistence::SaveContainer::open_existing(ipath);
                                    CHECK(iopen.has_value());
                                    if (iopen) {
                                        const auto iload = iopen->load_world_snapshot();
                                        CHECK(!iload.has_value() && iload.error().kind == FailureKind::SchemaMismatch);
                                    }
                                }

                                auto bad_wf = *ck;
                                bad_wf[wf_off] = 2u; // invalid bool byte (> 1)
                                persistence::SegmentWriteSpec wseg = bseg;
                                wseg.raw_payload = std::move(bad_wf);
                                const auto wpath = tmp_dir / "phase5c_bad_w5ex_wf.v3.islwe";
                                auto wsc = persistence::SaveContainer::create_new(wpath, hw.Omega.world_id, h_seed);
                                CHECK(wsc.has_value());
                                if (wsc && wsc->commit_transaction({wseg}).has_value()) {
                                    auto wopen = persistence::SaveContainer::open_existing(wpath);
                                    CHECK(wopen.has_value());
                                    if (wopen) {
                                        const auto wload = wopen->load_world_snapshot();
                                        CHECK(!wload.has_value() && wload.error().kind == FailureKind::SchemaMismatch);
                                    }
                                }

                                // Corrupt W5EX tag 3 (thermal state): negative gas_heat_rem_mJ & wall_temperature_mK=0
                                const std::uint32_t sec2_len = decode_u32_le(ck->data() + sec2_base + 2u);
                                const std::size_t sec3_base = sec2_base + 6u + sec2_len;
                                if (sec3_base + 6u + 8u + 20u <= ck->size()) {
                                    const std::size_t wall_t_off = sec3_base + 6u + 8u;
                                    const std::size_t gas_rem_off = wall_t_off + 4u;
                                    auto bad_grem = *ck;
                                    bad_grem[gas_rem_off + 7u] = 0xFFu;
                                    persistence::SegmentWriteSpec rseg = bseg;
                                    rseg.raw_payload = std::move(bad_grem);
                                    const auto rpath = tmp_dir / "phase5d_bad_w5ex_grem.v3.islwe";
                                    auto rsc = persistence::SaveContainer::create_new(rpath, hw.Omega.world_id, h_seed);
                                    CHECK(rsc.has_value());
                                    if (rsc && rsc->commit_transaction({rseg}).has_value()) {
                                        auto ropen = persistence::SaveContainer::open_existing(rpath);
                                        CHECK(ropen.has_value());
                                        if (ropen) {
                                            const auto rload = ropen->load_world_snapshot();
                                            CHECK(!rload.has_value() &&
                                                  rload.error().kind == FailureKind::SchemaMismatch);
                                        }
                                    }

                                    auto bad_wt = *ck;
                                    bad_wt[wall_t_off + 0u] = 0u;
                                    bad_wt[wall_t_off + 1u] = 0u;
                                    bad_wt[wall_t_off + 2u] = 0u;
                                    bad_wt[wall_t_off + 3u] = 0u;
                                    persistence::SegmentWriteSpec wtseg = bseg;
                                    wtseg.raw_payload = std::move(bad_wt);
                                    const auto wtpath = tmp_dir / "phase5d_bad_w5ex_wt.v3.islwe";
                                    auto wtsc =
                                        persistence::SaveContainer::create_new(wtpath, hw.Omega.world_id, h_seed);
                                    CHECK(wtsc.has_value());
                                    if (wtsc && wtsc->commit_transaction({wtseg}).has_value()) {
                                        auto wtopen = persistence::SaveContainer::open_existing(wtpath);
                                        CHECK(wtopen.has_value());
                                        if (wtopen) {
                                            const auto wtload = wtopen->load_world_snapshot();
                                            CHECK(!wtload.has_value() &&
                                                  wtload.error().kind == FailureKind::SchemaMismatch);
                                        }
                                    }
                                }
                            }
                        }

                        // Mutate conduit model byte from DarcySeepage (4) to invalid (5) -> must fail closed
                        const std::array<std::uint8_t, 9u> cneedle{0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 4u};
                        auto cit = std::search(ck->begin(), ck->end(), cneedle.begin(), cneedle.end());
                        CHECK(cit != ck->end());
                        if (cit != ck->end()) {
                            auto bad_mid = *ck;
                            bad_mid[static_cast<std::size_t>(cit - ck->begin()) + 8u] = 5u;
                            persistence::SegmentWriteSpec mseg{};
                            mseg.segment_type = persistence::SegmentTypeV2::Checkpoint;
                            mseg.scope_id = hw.Omega.world_id;
                            mseg.logical_sequence = 101u;
                            mseg.state_class = world::StateClass::Authoritative;
                            mseg.codec = persistence::CodecIdV2::None;
                            mseg.raw_payload = std::move(bad_mid);
                            const auto mpath = tmp_dir / "phase5b_bad_conduit_mid.v3.islwe";
                            auto msc = persistence::SaveContainer::create_new(mpath, hw.Omega.world_id, h_seed);
                            CHECK(msc.has_value());
                            if (msc && msc->commit_transaction({mseg}).has_value()) {
                                auto mopen = persistence::SaveContainer::open_existing(mpath);
                                CHECK(mopen.has_value());
                                if (mopen) CHECK(!mopen->load_world_snapshot().has_value());
                            }
                        }
                    }
                }
            }
        }
        // 6.Z Item 5 (§9.3.2): Mid-fall roof collapse persists breakout CarveSphere + pending falling shards across
        // save/reload (W5EX tag 4), resumes settling into conserved DepositTalus, bakes on shift_macro, and rejects
        // corrupt/duplicate W5EX tag 4 payloads.
        {
            const Seed128 c_seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
            const auto c_rules = *config::resolve_rule_stack("determinism_reference", c_seed);
            constexpr ChunkCoord3D c_mine_dry{-1, 0, 0};

            // Marginal span at {-1,0,0}: initial SF >= 1.0, drops below 1.0 after excavation widening/thinning.
            auto make_marginal_world = [&]() {
                world::World w = world::World::create(c_seed, c_rules);
                world::StructuralSpan sp{};
                sp.id = StableId{0x5E5Eull, 1ull};
                sp.chunk = c_mine_dry;
                sp.center_mm = Vec3Mm{c_mine_dry.x * kChunkExtentMm + 16'384LL, 12'000LL, 16'384LL};
                sp.rock_unit_id = 2u;
                sp.gsi = 55;
                sp.sigma_ci_mpa = 55;
                sp.density_kg_m3 = 2600;
                sp.span_mm = 7'000;
                sp.arch_thickness_mm = 1'800;
                sp.depth_m = 200;
                sp.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(sp);
                w.Rho.spans.push_back(sp);
                return w;
            };

            world::World w_mid = make_marginal_world();
            runtime::InfiniteWorldStreamer st_mid(c_seed, 1u, 16u, 320u);
            st_mid.set_attached_world(&w_mid);

            float lx = 16.384f, ly = 12.4f, lz = 16.384f;
            const auto pmine = st_mid.ensure_plan(c_mine_dry.x, c_mine_dry.y, c_mine_dry.z);
            CHECK_MSG(pmine && pmine->archetype == runtime::ChunkArchetype::DelverMine && !pmine->has_water,
                      "6.Z: expected fixed chunk {-1,0,0} to be a dry DelverMine");
            st_mid.teleport_to_chunk(c_mine_dry.x, c_mine_dry.y, c_mine_dry.z, lx, ly, lz, false);
            st_mid.flush_streaming();

            // Two explicit fixed-aim hammer blows (no search loop): blow 1 widens span, blow 2 triggers collapse.
            runtime::FpsControllerState ctrl{};
            const auto hr1 = st_mid.strike_survey_hammer(lx, ly - 0.15f, lz, 0.55f, -0.82f, 0.0f, true, ctrl);
            CHECK_MSG(hr1.hit_rock && !hr1.triggered_collapse,
                      "6.Z: explicit blow 1 must strike rock without collapsing yet");
            const auto hr2 = st_mid.strike_survey_hammer(lx, ly - 0.15f, lz, -0.55f, -0.82f, 0.0f, true, ctrl);
            CHECK_MSG(hr2.triggered_collapse && hr2.fracture_all_watertight && hr2.fracture_shard_count >= 2u &&
                          hr2.fracture_shard_count <= 24u,
                      "6.Z: explicit blow 2 must trigger a watertight Voronoi roof collapse");

            // Step 2 ticks (100 ms) so shards are actively falling mid-air.
            runtime::LivingWorldAudioEvents ev_mid{};
            for (int t = 0; t < 2; ++t) {
                w_mid.Omega.now.ticks += 6'000LL;
                st_mid.step_living_entities(lx, ly, lz, ctrl, 0.05f, nullptr, nullptr, &ev_mid, 0.0f);
            }
            CHECK_MSG(st_mid.active_fracture_cluster_count() == 1u && st_mid.baked_talus_count() == 0u,
                      "6.Z: shards must still be falling mid-air before save");
            CHECK_MSG(w_mid.Rho.pending_collapses.size() == 1u && !w_mid.Rho.spans.empty() &&
                          w_mid.Rho.spans[0].collapsed,
                      "6.Z: World::Rho must record pending collapse and collapsed span immediately on breakout");

            Vec3Mm breakout_world_mm{
                c_mine_dry.x * kChunkExtentMm + hr2.applied_center_mm.x,
                c_mine_dry.y * kChunkExtentMm +
                    std::min<std::int64_t>(kChunkExtentMm - 1'800LL,
                                           std::max<std::int64_t>(hr2.applied_center_mm.y + 1'650LL, 15'000LL)),
                c_mine_dry.z * kChunkExtentMm + hr2.applied_center_mm.z};
            Vec3Mm talus_probe_mm{breakout_world_mm.x,
                                  c_mine_dry.y * kChunkExtentMm +
                                      static_cast<std::int64_t>(
                                          std::llround(static_cast<double>(pmine ? pmine->floor_ly : 10.0f) * 1000.0)) +
                                      400LL,
                                  breakout_world_mm.z};
            if (!w_mid.Rho.pending_collapses.empty()) {
                const auto& pending = w_mid.Rho.pending_collapses[0];
                breakout_world_mm = Vec3Mm{c_mine_dry.x * kChunkExtentMm + pending.breakout_local_mm.x,
                                           c_mine_dry.y * kChunkExtentMm + pending.breakout_local_mm.y,
                                           c_mine_dry.z * kChunkExtentMm + pending.breakout_local_mm.z};
                talus_probe_mm =
                    Vec3Mm{pending.floor_target_mm.x, pending.floor_target_mm.y + 400LL, pending.floor_target_mm.z};
            }

            auto count_dcal_kind = [&](const world::World& w, geometry::SdfEditKind kind) {
                std::size_t n = 0u;
                if (const auto it = w.Dcal.sdf_edits.find(c_mine_dry); it != w.Dcal.sdf_edits.end()) {
                    for (const auto& ed : it->second) {
                        if (ed.kind == kind) ++n;
                    }
                }
                return n;
            };
            // 2 excavation CarveSpheres + 1 breakout CarveSphere = 3, and 0 DepositTalus yet.
            CHECK_MSG(count_dcal_kind(w_mid, geometry::SdfEditKind::CarveSphere) == 3u &&
                          count_dcal_kind(w_mid, geometry::SdfEditKind::DepositTalus) == 0u,
                      "6.Z: mid-fall Dcal must hold breakout CarveSphere immediately and 0 DepositTalus");

            // Clean baseline SDF without collapse breakout edit for live SDF comparison.
            runtime::InfiniteWorldStreamer st_clean(c_seed, 1u, 16u, 320u);
            float clx = 16.384f, cly = 12.4f, clz = 16.384f;
            st_clean.teleport_to_chunk(c_mine_dry.x, c_mine_dry.y, c_mine_dry.z, clx, cly, clz, false);
            st_clean.flush_streaming();
            const float d_clean_breakout = st_clean.eval_world_sdf_global_mm(breakout_world_mm);

            // Save mid-fall snapshot to disk.
            const auto mid_path = tmp_dir / "item5_midfall_collapse.v3.islwe";
            {
                auto sc = persistence::SaveContainer::create_new(mid_path, w_mid.Omega.world_id, c_seed);
                CHECK(sc.has_value());
                if (sc) CHECK(sc->save_world_snapshot(w_mid, false).has_value());
            }

            // Reload into fresh World + fresh InfiniteWorldStreamer.
            world::World w_loaded = world::World::create(c_seed, c_rules);
            {
                auto sc = persistence::SaveContainer::open_existing(mid_path);
                CHECK(sc.has_value());
                if (sc) {
                    auto loaded = sc->load_world_snapshot();
                    CHECK(loaded.has_value());
                    if (loaded) w_loaded = std::move(*loaded);

                    // Corrupt & duplicate W5EX tag 4 checks (fail closed with SchemaMismatch).
                    if (!w_mid.Rho.pending_collapses.empty()) {
                        auto ck = sc->read_segment(persistence::SegmentTypeV2::Checkpoint, w_mid.Omega.world_id);
                        CHECK(ck.has_value());
                        if (ck) {
                            const std::array<std::uint8_t, 4u> w5ex{'W', '5', 'E', 'X'};
                            auto wit = std::search(ck->begin(), ck->end(), w5ex.begin(), w5ex.end());
                            CHECK(wit != ck->end());
                            if (wit != ck->end()) {
                                const std::size_t ext_base = static_cast<std::size_t>(wit - ck->begin());
                                const std::size_t sec_base = ext_base + 8u;
                                const std::size_t rec_base = sec_base + 6u + 8u; // 157-byte record start
                                persistence::SegmentWriteSpec bseg{};
                                bseg.segment_type = persistence::SegmentTypeV2::Checkpoint;
                                bseg.scope_id = w_mid.Omega.world_id;
                                bseg.logical_sequence = 200u;
                                bseg.state_class = world::StateClass::Authoritative;
                                bseg.codec = persistence::CodecIdV2::None;

                                auto check_bad_payload = [&](const std::string& fname,
                                                             std::vector<std::uint8_t> payload) {
                                    persistence::SegmentWriteSpec seg = bseg;
                                    seg.raw_payload = std::move(payload);
                                    const auto p = tmp_dir / fname;
                                    auto bsc = persistence::SaveContainer::create_new(p, w_mid.Omega.world_id, c_seed);
                                    CHECK(bsc.has_value());
                                    if (bsc && bsc->commit_transaction({seg}).has_value()) {
                                        auto bopen = persistence::SaveContainer::open_existing(p);
                                        CHECK(bopen.has_value());
                                        if (bopen) {
                                            const auto bload = bopen->load_world_snapshot();
                                            CHECK(!bload.has_value() &&
                                                  bload.error().kind == FailureKind::SchemaMismatch);
                                        }
                                    }
                                };

                                if (rec_base + 157u == ck->size()) {
                                    // requested_shards offset: 16 + 24*5 + 4 + 4 = 144 -> 25 (> 24)
                                    auto bad_shards = *ck;
                                    bad_shards[rec_base + 144u] = 25u;
                                    check_bad_payload("item5_bad_shards.v3.islwe", std::move(bad_shards));

                                    // is_rockburst offset: 156 -> 2 (> 1)
                                    auto bad_rb = *ck;
                                    bad_rb[rec_base + 156u] = 2u;
                                    check_bad_payload("item5_bad_rockburst.v3.islwe", std::move(bad_rb));

                                    // slab min.x (offset 40) >= max.x (offset 64)
                                    auto bad_slab = *ck;
                                    std::memcpy(bad_slab.data() + rec_base + 40u, bad_slab.data() + rec_base + 64u, 8u);
                                    check_bad_payload("item5_bad_slab.v3.islwe", std::move(bad_slab));

                                    // duplicate tag 4 section appended
                                    auto dup_tag = *ck;
                                    const std::uint32_t new_cnt = decode_u32_le(dup_tag.data() + ext_base + 4u) + 1u;
                                    encode_u32_le(dup_tag.data() + ext_base + 4u, new_cnt);
                                    dup_tag.insert(dup_tag.end(), ck->begin() + static_cast<std::ptrdiff_t>(sec_base),
                                                   ck->end());
                                    check_bad_payload("item5_dup_tag4.v3.islwe", std::move(dup_tag));
                                } else {
                                    CHECK_MSG(false, "6.Z: unexpected W5EX tag 4 layout in checkpoint");
                                }
                            }
                        }
                    }
                }
            }

            CHECK_MSG(w_loaded.compute_authoritative_hash() == w_mid.compute_authoritative_hash(),
                      "6.Z: mid-fall save/reload must preserve exact authoritative hash");
            CHECK_MSG(w_loaded.Rho.pending_collapses.size() == 1u && !w_loaded.Rho.spans.empty() &&
                          w_loaded.Rho.spans[0].collapsed,
                      "6.Z: reloaded World::Rho must retain pending collapse and collapsed span");
            CHECK_MSG(count_dcal_kind(w_loaded, geometry::SdfEditKind::CarveSphere) == 3u &&
                          count_dcal_kind(w_loaded, geometry::SdfEditKind::DepositTalus) == 0u,
                      "6.Z: reloaded Dcal must keep breakout CarveSphere and 0 DepositTalus before settling");

            runtime::InfiniteWorldStreamer st_loaded(c_seed, 1u, 16u, 320u);
            st_loaded.set_attached_world(&w_loaded);
            float rlx = lx, rly = ly, rlz = lz;
            st_loaded.teleport_to_chunk(c_mine_dry.x, c_mine_dry.y, c_mine_dry.z, rlx, rly, rlz, false);
            st_loaded.sync_world_edits_from_dcal(w_loaded, true);

            const float d_loaded_breakout = st_loaded.eval_world_sdf_global_mm(breakout_world_mm);
            CHECK_MSG(d_loaded_breakout > d_clean_breakout + 0.5f,
                      "6.Z: reloaded live SDF must show the broken roof breakout immediately after reload");
            CHECK_MSG(st_loaded.active_fracture_cluster_count() == 1u &&
                          st_loaded.active_fracture_shard_count() == hr2.fracture_shard_count &&
                          st_loaded.baked_talus_count() == 0u,
                      "6.Z: reload must re-spawn pending falling shards into active Jolt debris");
            const float d_pre_talus = st_loaded.eval_world_sdf_global_mm(talus_probe_mm);
            CHECK_MSG(d_pre_talus > 0.0f, "6.Z: floor probe above target must start in open air before talus bakes");

            runtime::LivingWorldAudioEvents ev_load{};
            for (int s = 0; s < 240 && st_loaded.baked_talus_count() == 0u; ++s) {
                w_loaded.Omega.now.ticks += 6'000LL;
                st_loaded.step_living_entities(rlx, rly, rlz, ctrl, 0.05f, nullptr, nullptr, &ev_load, 0.0f);
            }
            CHECK_MSG(st_loaded.baked_talus_count() == 1u && st_loaded.active_fracture_cluster_count() == 0u &&
                          w_loaded.Rho.pending_collapses.empty(),
                      "6.Z: re-spawned falling shards must settle, bake talus, and drain pending_collapses");
            const std::int64_t baked_dome_mm3 =
                simulation::structure::dome_volume_mm3(st_loaded.last_baked_talus_radius_mm());
            CHECK_MSG(std::llabs(baked_dome_mm3 - hr2.fracture_source_volume_mm3) * 1'000LL <=
                          hr2.fracture_source_volume_mm3 * 5LL,
                      "6.Z: post-reload baked DepositTalus radius must conserve slab volume within 0.5%");
            CHECK_MSG(count_dcal_kind(w_loaded, geometry::SdfEditKind::CarveSphere) == 3u &&
                          count_dcal_kind(w_loaded, geometry::SdfEditKind::DepositTalus) == 1u,
                      "6.Z: post-settle Dcal must contain both breakout CarveSphere and baked DepositTalus");
            const float d_post_talus = st_loaded.eval_world_sdf_global_mm(talus_probe_mm);
            CHECK_MSG(d_post_talus < d_pre_talus - 0.25f,
                      "6.Z: settled DepositTalus must visibly raise rubble SDF at floor probe");

            // Save & reload post-settle: both edits persist and pending_collapses remains empty.
            const auto post_path = tmp_dir / "item5_postsettle_collapse.v3.islwe";
            {
                auto sc = persistence::SaveContainer::create_new(post_path, w_loaded.Omega.world_id, c_seed);
                CHECK(sc.has_value());
                if (sc) CHECK(sc->save_world_snapshot(w_loaded, false).has_value());
            }
            {
                auto sc = persistence::SaveContainer::open_existing(post_path);
                CHECK(sc.has_value());
                if (sc) {
                    auto loaded2 = sc->load_world_snapshot();
                    CHECK(loaded2.has_value());
                    if (loaded2) {
                        CHECK(loaded2->compute_authoritative_hash() == w_loaded.compute_authoritative_hash());
                        CHECK(loaded2->Rho.pending_collapses.empty());
                        CHECK(count_dcal_kind(*loaded2, geometry::SdfEditKind::CarveSphere) == 3u &&
                              count_dcal_kind(*loaded2, geometry::SdfEditKind::DepositTalus) == 1u);
                    }
                }
            }

            // Verify shift_macro(preserve_state=true) mid-fall bakes conserved DepositTalus instead of dropping shards.
            world::World w_shift = make_marginal_world();
            runtime::InfiniteWorldStreamer st_shift(c_seed, 1u, 16u, 320u);
            st_shift.set_attached_world(&w_shift);
            float slx = 16.384f, sly = 12.4f, slz = 16.384f;
            st_shift.teleport_to_chunk(c_mine_dry.x, c_mine_dry.y, c_mine_dry.z, slx, sly, slz, false);
            st_shift.flush_streaming();
            (void)st_shift.strike_survey_hammer(slx, sly - 0.15f, slz, 0.55f, -0.82f, 0.0f, true, ctrl);
            const auto shr2 = st_shift.strike_survey_hammer(slx, sly - 0.15f, slz, -0.55f, -0.82f, 0.0f, true, ctrl);
            CHECK_MSG(shr2.triggered_collapse && st_shift.active_fracture_cluster_count() == 1u &&
                          w_shift.Rho.pending_collapses.size() == 1u,
                      "6.Z: shift_macro subcase must start with 1 active mid-fall collapse");
            st_shift.shift_macro(1, 0, 0, true);
            CHECK_MSG(st_shift.active_fracture_cluster_count() == 0u && st_shift.baked_talus_count() == 1u &&
                          w_shift.Rho.pending_collapses.empty() &&
                          count_dcal_kind(w_shift, geometry::SdfEditKind::DepositTalus) == 1u,
                      "6.Z: shift_macro(preserve_state=true) must bake falling shards into DepositTalus");
        }
    }

    // 6.AA: v3.3.1 Graphics settings persistence (50%-100% scale + GPU device choice with missing-device fallback)
    {
#ifndef ISLWE_HEADLESS_ONLY
        CHECK(game::clamp_render_scale_pct(-5) == 0u);
        CHECK(game::clamp_render_scale_pct(0) == 0u);
        CHECK(game::clamp_render_scale_pct(25) == 50u);
        CHECK(game::clamp_render_scale_pct(75) == 75u);
        CHECK(game::clamp_render_scale_pct(140) == 100u);
        CHECK(game::render_scale_pct_to_q8(50u, config::QualityTier::High) == 128u);
        CHECK(game::render_scale_pct_to_q8(75u, config::QualityTier::High) == 192u);
        CHECK(game::render_scale_pct_to_q8(100u, config::QualityTier::Low) == 256u);
        CHECK(game::render_scale_pct_to_q8(0u, config::QualityTier::Low) == 172u);
        CHECK(game::render_scale_pct_to_q8(0u, config::QualityTier::High) == 256u);
        CHECK(game::step_render_scale_pct(0u, 1) == 50u && game::step_render_scale_pct(0u, -1) == 100u);
        CHECK(game::step_render_scale_pct(98u, 1) == 100u && game::step_render_scale_pct(100u, 1) == 0u);
        CHECK(game::step_render_scale_pct(52u, -1) == 50u && game::step_render_scale_pct(50u, -1) == 0u);
        CHECK(game::step_render_scale_pct(75u, 1) == 80u && game::step_render_scale_pct(75u, -1) == 70u);

        const std::filesystem::path gs_path = tmp_dir / "graphics_settings_test.json";
        for (std::uint8_t pct : {std::uint8_t{0u}, std::uint8_t{50u}, std::uint8_t{75u}, std::uint8_t{100u}}) {
            game::UserSettings saved{};
            saved.quality_tier = config::QualityTier::Low;
            saved.quality_tier_explicit = true;
            saved.render_scale_pct = pct;
            saved.preferred_gpu =
                (pct == 50u) ? "" : ((pct == 75u) ? "Intel(R) Iris(R) Xe Graphics" : "Missing-eGPU-9999");
            CHECK(game::save_user_settings(gs_path, saved));
            game::UserSettings loaded{};
            CHECK(game::load_user_settings(gs_path, loaded));
            CHECK(loaded.render_scale_pct == pct);
            CHECK(loaded.preferred_gpu == saved.preferred_gpu);

            config::RuleStack gs_rules{};
            game::apply_user_settings_to_rules(loaded, gs_rules);
            CHECK(gs_rules.presentation.render_scale_q8 == game::render_scale_pct_to_q8(pct, config::QualityTier::Low));
        }
        {
            std::ofstream ofs(gs_path, std::ios::binary | std::ios::trunc);
            ofs << R"({"render_scale_pct":25,"preferred_gpu":"  Demo GPU  "})";
            ofs.flush();
            game::UserSettings clamped_low{};
            CHECK(game::load_user_settings(gs_path, clamped_low));
            CHECK(clamped_low.render_scale_pct == 50u);
            CHECK(clamped_low.preferred_gpu == "Demo GPU");
        }
        {
            std::ofstream ofs(gs_path, std::ios::binary | std::ios::trunc);
            ofs << R"({"render_scale_pct":140})";
            ofs.flush();
            game::UserSettings clamped_high{};
            CHECK(game::load_user_settings(gs_path, clamped_high));
            CHECK(clamped_high.render_scale_pct == 100u);
        }
        {
            std::ofstream ofs(gs_path, std::ios::binary | std::ios::trunc);
            ofs << R"({"render_scale_pct":-5})";
            ofs.flush();
            game::UserSettings clamped_zero{};
            CHECK(game::load_user_settings(gs_path, clamped_zero));
            CHECK(clamped_zero.render_scale_pct == 0u);
        }

        const std::vector<std::string> gpus{"Intel(R) Iris(R) Xe Graphics", "NVIDIA GeForce RTX 4070"};
        CHECK(game::cycle_preferred_gpu("", gpus, 1) == "Intel(R) Iris(R) Xe Graphics");
        CHECK(game::cycle_preferred_gpu("Intel(R) Iris(R) Xe Graphics", gpus, 1) == "NVIDIA GeForce RTX 4070");
        CHECK(game::cycle_preferred_gpu("NVIDIA GeForce RTX 4070", gpus, 1).empty());
        CHECK(game::cycle_preferred_gpu("", gpus, -1) == "NVIDIA GeForce RTX 4070");
        CHECK(game::format_gpu_choice_label("", gpus) == "AUTO (BEST)");
        CHECK(game::format_gpu_choice_label("Missing-eGPU-9999", gpus).find("MISSING") != std::string::npos);

        // Pause Menu page 1 row 1 (Resolution Scale) & row 2 (Graphics Device)
        {
            text::GlyphAtlas512 p_atlas;
            render::HudCanvas p_hud(1280u, 720u, &p_atlas);
            game::UserSettings pm_us{};
            pm_us.render_scale_pct = 0u;
            game::PauseMenuState pm{};
            pm.open = true;
            pm.page = 1;
            pm.cursor = 1;
            pm.available_gpus = gpus;
            platform::InputState pin{};
            pin.keys_pressed[platform::Platform::kKeyEnter] = true;
            game::step_and_draw_pause_menu(p_hud, 1280u, 720u, 1.0f, pin, pm_us, pm, gs_path);
            CHECK(pm_us.render_scale_pct == 50u && pm.renderer_dirty);
            pm.cursor = 2;
            game::step_and_draw_pause_menu(p_hud, 1280u, 720u, 1.0f, pin, pm_us, pm, gs_path);
            CHECK(pm_us.preferred_gpu == "Intel(R) Iris(R) Xe Graphics" && pm.gpu_restart_required);
            game::UserSettings pm_reloaded{};
            CHECK(game::load_user_settings(gs_path, pm_reloaded));
            CHECK(pm_reloaded.preferred_gpu == "Intel(R) Iris(R) Xe Graphics");
        }
#endif

        // Device selection with allow_fallback=true vs strict CLI allow_fallback=false
        const std::uint32_t v11 = render::make_vulkan_api_version(1u, 1u, 0u);
        const std::uint32_t v13 = render::make_vulkan_api_version(1u, 3u, 0u);
        const std::vector<render::VulkanPhysicalDeviceCandidate> dev_list = {
            {0u, "Old-VK11-Card", v11, render::VulkanDeviceType::DiscreteGpu, false, true, 0u, 64u, true, false},
            {1u, "Intel(R) Iris(R) Xe Graphics", v13, render::VulkanDeviceType::IntegratedGpu, false, true, 0u, 64u,
             true, true},
            {2u, "NVIDIA GeForce RTX 4070", v13, render::VulkanDeviceType::DiscreteGpu, false, true, 0u, 64u, true,
             true},
            {3u, "Headless-Compute-GPU", v13, render::VulkanDeviceType::DiscreteGpu, false, true, 0u, 64u, false, true},
        };
        const auto s_exact =
            render::select_vulkan_physical_device(dev_list, false, "Intel(R) Iris(R) Xe Graphics", true);
        CHECK(s_exact.ok && s_exact.chosen_index == 1u && !s_exact.used_fallback && s_exact.reason == "saved_name");

        const auto s_miss_fb = render::select_vulkan_physical_device(dev_list, false, "Missing-eGPU-9999", true);
        CHECK(s_miss_fb.ok && s_miss_fb.chosen_index == 2u && s_miss_fb.used_fallback &&
              s_miss_fb.reason == "fallback_best_available");

        const auto s_old_fb = render::select_vulkan_physical_device(dev_list, false, "Old-VK11-Card", true);
        CHECK(s_old_fb.ok && s_old_fb.chosen_index == 2u && s_old_fb.used_fallback &&
              s_old_fb.reason == "fallback_best_available");

        const auto s_noswap_fb = render::select_vulkan_physical_device(dev_list, false, "Headless-Compute-GPU", true);
        CHECK(s_noswap_fb.ok && s_noswap_fb.chosen_index == 2u && s_noswap_fb.used_fallback &&
              s_noswap_fb.reason == "fallback_best_available");

        const auto s_strict_miss = render::select_vulkan_physical_device(dev_list, false, "Missing-eGPU-9999", false);
        CHECK(!s_strict_miss.ok && !s_strict_miss.used_fallback);

        // The device that did not start is not chosen again, unless there is no other
        const auto s_not_again = render::select_vulkan_physical_device(dev_list, false, {}, true, 2u);
        CHECK(s_not_again.ok && s_not_again.chosen_index == 1u);
        const auto s_only_one = render::select_vulkan_physical_device({dev_list[2]}, false, {}, true, 2u);
        CHECK(s_only_one.ok && s_only_one.chosen_index == 2u);

        const std::vector<render::VulkanPhysicalDeviceCandidate> no_elig = {
            {0u, "Old-VK11-Card", v11, render::VulkanDeviceType::DiscreteGpu, false, true, 0u, 64u, true, false},
        };
        const auto s_none_fb = render::select_vulkan_physical_device(no_elig, false, "Missing-eGPU-9999", true);
        CHECK(!s_none_fb.ok && s_none_fb.failure_kind == render::VulkanInitFailureKind::VulkanVersionTooOld);
    }

    // 6.AB: creatures, things and heaps in the save (§4.2, §16.1.3)
    population_in_saves(tmp_dir);
    population_in_play(tmp_dir);
    save_of_3_5_0(tmp_dir);
    moment_in_saves(tmp_dir);
    save_of_3_5_0_goes_on(tmp_dir);
    receipts_count_alike_after_loading();
    replay_goes_as_the_game_did();
    rooms_are_visited_in_the_air_too();
    a_save_between_two_layers_goes_on(tmp_dir);
    a_gate_stays_shut_after_loading(tmp_dir);
    a_save_loads_into_the_running_game(tmp_dir);
    a_fall_of_rock_goes_on(tmp_dir);
    rubble_is_there_when_the_player_digs_on(tmp_dir);
    // The CI job of the 200 seeds takes all of them (islwe_tests --fights)
    fights_go_on(1ull, 4ull, tmp_dir);

    std::filesystem::remove_all(tmp_dir, ec);
}

} // namespace islwe::tests
