#include "test_harness.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/job_system.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"
#include "islwe/math/fixed_point.hpp"
#include "islwe/tools/tools_common.hpp"

#include <atomic>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace islwe::tests {

// =============================================================================
// GATE 1: Cryptographic, PRNG, Fixed-Point Transcendentals, UTF-8, JSON, Config
// =============================================================================
void gate_1_crypto_math_config() {
    std::cout << "[Gate 1] Cryptographic, PRNG & Fixed-Point Transcendental Oracles...\n";

    // 1.0 CMake-derived semantic version consistency (§2.3)
    CHECK(!kEngineVersion.empty());
    CHECK(kEngineVersion == (std::to_string(kEngineVersionMajor) + "." + std::to_string(kEngineVersionMinor) + "." +
                             std::to_string(kEngineVersionPatch)));

    // 1.1 CRC-32C exact oracle (§3.4.1, §20.1)
    CHECK(crc32c_str("123456789") == 0xE3069283u);
    CHECK(crc32c_str("") == 0x00000000u);

    // 1.2 BLAKE3-256 exact empty oracle + multi-chunk (> 2048 B) + keyed + derive_key (§3.4.2, §20.1)
    CHECK(hex_encode(blake3_hash("")) == "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262");

    // Official BLAKE3 sequential input vectors (byte[i] = i % 251)
    auto make_b3_seq = [](std::size_t n) {
        std::vector<std::uint8_t> v(n);
        for (std::size_t i = 0; i < n; ++i)
            v[i] = static_cast<std::uint8_t>(i % 251u);
        return v;
    };
    const auto h1 = blake3_hash(make_b3_seq(1));
    CHECK(hex_encode(h1) == "2d3adedff11b61f14c886e35afa036736dcd87a74d27b5c1510225d0f592e213");
    const auto h1024 = blake3_hash(make_b3_seq(1024));
    CHECK(hex_encode(h1024) == "42214739f095a406f3fc83deb889744ac00df831c10daa55189b5d121c855af7");
    const auto h1025 = blake3_hash(make_b3_seq(1025));
    CHECK(hex_encode(h1025) == "d00278ae47eb27b34faecf67b4fe263f82d5412916c1ffd97c8cb7fb814b8444");

    auto v2049 = make_b3_seq(2049);
    const auto h2049_a = blake3_hash(v2049);
    const auto h2049_b = blake3_hash(v2049);
    CHECK(h2049_a == h2049_b);
    v2049.back() ^= 1u;
    CHECK(blake3_hash(v2049) != h2049_a);

    auto v5121 = make_b3_seq(5121);
    const auto h5121 = blake3_hash(v5121);
    CHECK(h5121 != h2049_a);

    // Keyed hash & derive_key domain separation
    const auto wk = derive_world_key(seed128_from_u64(0x1122334455667788ull, 0x99AABBCCDDEEFF00ull));
    const auto kh = blake3_keyed_hash(wk, v5121);
    CHECK(kh != h5121);
    const auto dk1 = blake3_derive_key("ISLWE/TEST/A", v5121);
    const auto dk2 = blake3_derive_key("ISLWE/TEST/B", v5121);
    CHECK(dk1 != dk2 && dk1 != h5121);

    // 1.3 Philox-4x32-10 exact oracle (§3.5, §20.1)
    const auto ph = philox4x32_10(PhiloxCounter{0, 0, 0, 0}, PhiloxKey{0, 0});
    CHECK(ph[0] == 0x6627E8D5u);
    CHECK(ph[1] == 0xE169C58Du);
    CHECK(ph[2] == 0xBC57AC4Cu);
    CHECK(ph[3] == 0x9B00DBD8u);

    PhiloxCounter pc{0, 0, 0, 0};
    const PhiloxKey pk{0x12345678u, 0x9ABCDEF0u};
    for (int i = 0; i < 64; ++i) {
        const std::uint32_t u = uniform_int(17u, pc, pk);
        CHECK(u < 17u);
    }
    CHECK(!bernoulli_raw(0u, ph));
    CHECK(bernoulli_raw(65535u, ph));

    // 1.4 Fixed-Point Q16.16 Transcendental Oracles (§3.3, §20.1)
    CHECK(math::sin_q16(0) == 0);
    CHECK(math::sin_q16(34315) == 32768);
    CHECK(math::sin_q16(102944) == 65536);
    CHECK(math::cos_q16(0) == 65536);
    CHECK(math::cos_q16(102944) == 0);
    CHECK(math::cos_q16(205887) == -65536);

    CHECK(math::atan2_q16(65536, 65536) == 51472);
    CHECK(math::atan2_q16(32768, 56756) == 34315);
    CHECK(math::atan2_q16(0, -100) == 205887);
    CHECK(math::atan2_q16(std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::min()) ==
          -154415);

    CHECK(math::exp2_q16(0) == 65536);
    CHECK(math::exp2_q16(65535) == 131071);
    CHECK(math::exp2_q16(65536) == 131072);
    CHECK(math::exp2_q16(-65536) == 32768);
    CHECK(math::exp2_q16(131072) == 262144);

    // 1.5 Checked Arithmetic, WideInt128 & Exact Integer Square Roots
    std::int64_t tmp = 0;
    CHECK(!checked_add(std::numeric_limits<std::int64_t>::max(), 1LL, &tmp));
    CHECK(!checked_sub(std::numeric_limits<std::int64_t>::min(), 1LL, &tmp));
    CHECK(!checked_mul(std::numeric_limits<std::int64_t>::max(), 2LL, &tmp));
    CHECK(isqrt64(0ull) == 0ull);
    CHECK(isqrt64(1'000'000'000'000ull) == 1'000'000ull);
    CHECK(isqrt64(UINT64_MAX) == 4'294'967'295ull);
    const WideInt128 big_sq = wide_mul_u64(1'000'000'000'000ull, 1'000'000'000'000ull);
    CHECK(isqrt128(big_sq) == 1'000'000'000'000ull);

    // 1.6 Strict UTF-8 Validation & Canonical JSON Sorting (§3.8)
    CHECK(utf8_is_well_formed("ISLWE Subterranean 123"));
    CHECK(utf8_is_well_formed("\xD8\xA7\xD9\x84\xD9\x83\xD9\x87\xD9\x81")); // Arabic
    const std::string bad_surrogate("\xED\xA0\x80", 3);
    const std::string bad_overlong("\xC0\xAF", 2);
    CHECK(!utf8_is_well_formed(bad_surrogate));
    CHECK(!utf8_is_well_formed(bad_overlong));

    JsonValue j = JsonValue::object();
    j["zebra"] = 1;
    j["alpha"] = "hello";
    j["middle"] = true;
    const std::string canon = j.to_canonical_json();
    CHECK(canon == "{\"alpha\":\"hello\",\"middle\":true,\"zebra\":1}");
    const auto parsed = parse_json(canon);
    CHECK(parsed.has_value() && parsed->to_canonical_json() == canon);

    // 1.7 QualityTier identity_hash == gameplay_hash invariance (§3.8)
    const auto rs_res = config::resolve_rule_stack("default", seed128_from_u64(42, 99));
    CHECK(rs_res.has_value());
    auto rs = *rs_res;
    const auto id_h0 = rs.identity_hash;
    const auto gp_h0 = rs.gameplay_hash;
    const auto pr_h0 = rs.presentation_hash;
    config::apply_quality_tier(rs, config::QualityTier::Low);
    CHECK(rs.identity_hash == id_h0);
    CHECK(rs.gameplay_hash == gp_h0);
    CHECK(rs.presentation_hash != pr_h0);
    config::apply_quality_tier(rs, config::QualityTier::Ultra);
    CHECK(rs.identity_hash == id_h0);
    CHECK(rs.gameplay_hash == gp_h0);

    // 1.8 Accessibility, UI Scaling, Flicker Cap & InputBindings JSON Remapping Invariance (§3.8, §19.3)
    const auto pr_ultra = rs.presentation_hash;
    const auto parsed_bind = config::parse_input_bindings_json(
        R"({"key_forward":"I","key_jump":"SPACE","key_sprint":"SHIFT","toggle_crouch":true,"toggle_sprint":true,"mouse_sensitivity_q8":320})");
    CHECK(parsed_bind.has_value());
    CHECK(parsed_bind->key_forward == 'I' && parsed_bind->key_jump == 0x20 && parsed_bind->toggle_crouch &&
          parsed_bind->toggle_sprint);
    CHECK(!config::parse_input_bindings_json(R"({"key_forward":999})").has_value());

    rs.presentation.bindings = *parsed_bind;
    rs.presentation.ui_scale_q8 = 448u;      // 1.75x UI scale
    rs.presentation.locale = "ar";           // Arabic RTL locale
    rs.presentation.flicker_cap_u16 = 2621u; // 4.0% <= 8.0% photophobia cap
    config::recompute_hashes(rs);
    CHECK(rs.identity_hash == id_h0);
    CHECK(rs.gameplay_hash == gp_h0);
    CHECK(rs.presentation_hash != pr_ultra);

    // 1.9 JobSystem Isolation: Exact-Once, Ordered Commit (1/2/4T), Exception Rethrow, CancellationToken, Cap (Part A §2)
    {
        JobSystem capped(999u);
        CHECK(capped.worker_count() == JobSystem::kMaxWorkers);

        std::vector<std::uint64_t> ref_commit_order;
        std::uint64_t ref_accum = 0;
        for (std::uint32_t tc : {1u, 2u, 4u}) {
            JobSystem js(tc);
            CHECK(js.worker_count() == tc);

            // Exact-once execution across 512 items
            constexpr std::size_t kN = 512u;
            std::vector<std::atomic<int>> hits(kN);
            for (auto& h : hits)
                h.store(0, std::memory_order_relaxed);
            js.parallel_for_deterministic(kN, [&](std::size_t idx) { hits[idx].fetch_add(1, std::memory_order_relaxed); });
            bool exact_once = true;
            for (std::size_t i = 0; i < kN; ++i) {
                if (hits[i].load(std::memory_order_relaxed) != 1) {
                    exact_once = false;
                    break;
                }
            }
            CHECK_MSG(exact_once, "JobSystem exact-once failed for workers=" + std::to_string(tc));

            // Ordered commit callback invariance across 1/2/4 workers
            std::vector<std::uint64_t> order;
            order.reserve(128u);
            std::uint64_t accum = 0x9E3779B97F4A7C15ull;
            js.parallel_for_deterministic_commit(
                128u,
                [](std::size_t idx) -> std::uint64_t {
                    return static_cast<std::uint64_t>(idx) * 2654435761ull + 17ull;
                },
                [&](std::size_t idx, std::uint64_t val) {
                    order.push_back(static_cast<std::uint64_t>(idx));
                    accum = (accum * 1315423911ull) ^ val;
                });
            CHECK(order.size() == 128u && order.front() == 0u && order.back() == 127u);
            if (tc == 1u) {
                ref_commit_order = order;
                ref_accum = accum;
            } else {
                CHECK(order == ref_commit_order);
                CHECK(accum == ref_accum);
            }

            // Exception propagation without hanging or std::terminate
            bool caught = false;
            try {
                js.parallel_for_deterministic(64u, [](std::size_t idx) {
                    if (idx == 19u) throw std::runtime_error("intentional_worker_fault");
                });
            } catch (const std::runtime_error& ex) {
                caught = (std::string(ex.what()) == "intentional_worker_fault");
            }
            CHECK_MSG(caught, "JobSystem failed to propagate exception cleanly for workers=" + std::to_string(tc));

            // CancellationToken stops unclaimed indices
            CancellationToken tok;
            tok.request_stop();
            std::atomic<int> ran{0};
            js.parallel_for_deterministic(
                64u, [&](std::size_t) { ran.fetch_add(1, std::memory_order_relaxed); }, &tok);
            CHECK(ran.load() == 0);
        }
    }

    // 1.10 Strict CLI parsing: 128-bit hex & 64-bit decimal seeds, --chunk/--chunk3, invalid numeric rejection (Part A §9, AP2-A2)
    {
        auto parse_vec = [](std::vector<std::string> toks) {
            std::vector<char*> argv;
            argv.reserve(toks.size());
            for (auto& s : toks)
                argv.push_back(s.data());
            return tools::CliArgs::parse(static_cast<int>(argv.size()), argv.data());
        };

        // Full 128-bit hex seed (with and without 0x prefix)
        {
            const auto a = parse_vec({"prog", "--seed", "0x0123456789ABCDEFfedcba9876543210", "--chunk3", "3", "-2", "7"});
            const auto s = a.try_get_seed128("seed", 0x1517E2026ull, 42ull);
            CHECK(s.has_value());
            CHECK(hex_encode(*s) == "0123456789abcdeffedcba9876543210");
            const auto c = a.try_get_chunk();
            CHECK(c.has_value() && c->x == 3 && c->y == -2 && c->z == 7);
        }
        {
            const auto a = parse_vec({"prog", "--seed", "0000000000000001000000000000002a", "--chunk", "-5", "11"});
            const auto s = a.try_get_seed128("seed", 0x1517E2026ull, 42ull);
            CHECK(s.has_value() && hex_encode(*s) == "0000000000000001000000000000002a");
            const auto c = a.try_get_chunk();
            CHECK(c.has_value() && c->x == -5 && c->y == 0 && c->z == 11);
        }
        // Compact 0x hex seed (<= 16 hex digits) preserves default_hi domain prefix
        {
            const auto a = parse_vec({"prog", "--seed", "0x2a"});
            const auto s = a.try_get_seed128("seed", 0x1517E2026ull, 99ull);
            CHECK(s.has_value() && *s == seed128_from_u64(0x1517E2026ull, 42ull));
        }
        // 64-bit decimal seed compatibility
        {
            const auto a = parse_vec({"prog", "--seed", "777", "--cx", "1", "--cy", "-1", "--cz", "2"});
            const auto s = a.try_get_seed128("seed", 0x1517E2026ull, 42ull);
            CHECK(s.has_value() && *s == seed128_from_u64(0x1517E2026ull, 777ull));
            const auto c = a.try_get_chunk();
            CHECK(c.has_value() && c->x == 1 && c->y == -1 && c->z == 2);
        }
        // Hostile / malformed numeric CLI options must fail closed (never silently fall back)
        {
            const auto a_bad_seed = parse_vec({"prog", "--seed", "abc"});
            CHECK(!a_bad_seed.try_get_seed128("seed", 0x1517E2026ull, 42ull).has_value());

            const auto a_neg_seed = parse_vec({"prog", "--seed", "-1"});
            CHECK(!a_neg_seed.try_get_seed128("seed", 0x1517E2026ull, 42ull).has_value());

            const auto a_bad_hex = parse_vec({"prog", "--seed", "0x1234ZZZZ"});
            CHECK(!a_bad_hex.try_get_seed128("seed", 0x1517E2026ull, 42ull).has_value());

            const auto a_long_hex = parse_vec({"prog", "--seed", "0x0123456789abcdef0123456789abcdef0"});
            CHECK(!a_long_hex.try_get_seed128("seed", 0x1517E2026ull, 42ull).has_value());

            const auto a_bad_i64 = parse_vec({"prog", "--ticks", "12xyz"});
            CHECK(!a_bad_i64.try_get_i64("ticks", 20).has_value());

            const auto a_bad_f64 = parse_vec({"prog", "--ui-scale", "NaN"});
            CHECK(!a_bad_f64.try_get_f64("ui-scale", 1.0).has_value());

            const auto a_bad_inf = parse_vec({"prog", "--ui-scale", "inf"});
            CHECK(!a_bad_inf.try_get_f64("ui-scale", 1.0).has_value());

            const auto a_bad_chunk = parse_vec({"prog", "--chunk", "1"});
            CHECK(!a_bad_chunk.try_get_chunk().has_value());
        }
    }

    // 1.11 Commit G: uniform_int bound==1 counter advance (AP1-B8), TOML overrides (AP1-D4) & Part 3 math helpers
    {
        PhiloxCounter c{7u, 0u, 0u, 0u};
        const PhiloxKey k{0x12345678u, 0x9ABCDEF0u};
        const std::uint32_t v1 = uniform_int(1u, c, k);
        CHECK_MSG(v1 == 0u && c[0] == 8u, "uniform_int(bound=1) must consume 1 Philox block (AP1-B8)");
        const std::uint32_t v0 = uniform_int(0u, c, k);
        CHECK(v0 == 0u && c[0] == 8u);

        // apply_rule_overrides_toml consumes parse_toml & maintains hash separation (AP1-D4)
        const Seed128 ts = seed128_from_u64(42ull, 99ull);
        auto st_r = *config::resolve_rule_stack("default", ts);
        const auto id_before = st_r.identity_hash;
        const auto gp_before = st_r.gameplay_hash;
        const auto pr_before = st_r.presentation_hash;
        CHECK(config::apply_rule_overrides_toml(
                  st_r, "[presentation]\nquality_tier = \"low\"\nlocale = \"de\"\n")
                  .has_value());
        CHECK(st_r.identity_hash == id_before && st_r.gameplay_hash == gp_before && st_r.presentation_hash != pr_before);
        CHECK(st_r.presentation.quality_tier == config::QualityTier::Low && st_r.presentation.locale == "de");
        CHECK(config::apply_rule_overrides_toml(
                  st_r, "[identity]\ngeothermal_bias_mK_per_m = 12\n[gameplay]\ngas_emission_scale_u16 = 49152\n")
                  .has_value());
        CHECK(st_r.identity.geothermal_bias_mK_per_m == 12 && st_r.gameplay.gas_emission_scale_u16 == 49152);
        CHECK(st_r.identity_hash != id_before && st_r.gameplay_hash != gp_before);

        // Part 3 helper sanity checks: checked_neg, sqrt_q16, FixedRatioQ16_16, UnitRatioU16, normalize_world_position
        std::int64_t neg_out = 0;
        CHECK(checked_neg(12345LL, &neg_out) && neg_out == -12345LL);
        CHECK(!checked_neg(std::numeric_limits<std::int64_t>::min(), &neg_out));
        const std::int64_t sq4 = math::sqrt_q16(4LL * math::kOneQ16);
        CHECK(std::llabs(sq4 - 2LL * math::kOneQ16) <= 2LL);
        CHECK(math::FixedRatioQ16_16::from_int(3).raw == 3LL * math::kOneQ16);
        CHECK(!math::bernoulli(math::UnitRatioU16{0}, {0u, 0u, 0u, 0u}));
        CHECK(math::bernoulli(math::UnitRatioU16{65535}, {0xFFFFFFFFu, 0u, 0u, 0u}));
        WorldPosition wp_raw{};
        wp_raw.local_mm.x = kCellExtentMm + 500;
        const auto wp_norm = normalize_world_position(wp_raw);
        CHECK(wp_norm.has_value() && wp_norm->cell.x == 1 && wp_norm->local_mm.x == 500);
        ChunkCoord3D orig_c{1, 0, -2};
        std::int64_t rlx = kChunkExtentMm + 1'234;
        std::int64_t rly = -500;
        std::int64_t rlz = 2 * kChunkExtentMm + 77;
        const auto rr = rebase_origin_mm(orig_c, rlx, rly, rlz);
        CHECK(rr.rebased && rr.delta_chunk.x == 1 && rr.delta_chunk.y == -1 && rr.delta_chunk.z == 2);
        CHECK(orig_c.x == 2 && orig_c.y == -1 && orig_c.z == 0);
        CHECK(rlx == 1'234 && rly == kChunkExtentMm - 500 && rlz == 77);
    }
}

} // namespace islwe::tests
