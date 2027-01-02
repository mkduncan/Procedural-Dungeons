#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/job_system.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/upg_backend_v1.h"
#include "islwe/core/utf8_json.hpp"
#include "islwe/math/fixed_point.hpp"
#include "islwe/math/noise.hpp"
#include "islwe/math/predicates.hpp"
#include "islwe/release_support/release_support.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/tables/blue_noise_64.hpp"
#include "islwe/tables/mc_dc_tables.hpp"
#include "islwe/tools/tools_common.hpp"
#include "islwe/world/channels.hpp"

#include <atomic>
#include <bit>
#include <cfenv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <algorithm>
#include <cerrno>
#include <sys/resource.h>
#endif

extern "C" int islwe_test_upg_backend_c11_abi(void);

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

    // 1.1 CRC-32C exact oracle (§3.4.1, §16.4)
    CHECK(crc32c_str("123456789") == 0xE3069283u);
    CHECK(crc32c_str("") == 0x00000000u);

    // 1.2 BLAKE3-256 exact empty oracle + multi-chunk (> 2048 B) + keyed + derive_key (§3.4.2, §16.4)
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

    // Official BLAKE3 multi-chunk, keyed & derive_key known-answer vectors (AP1-E1, AP8-E6)
    CHECK(hex_encode(blake3_hash(make_b3_seq(2048))) ==
          "e776b6028c7cd22a4d0ba182a8bf62205d2ef576467e838ed6f2529b85fba24a");
    auto v2049 = make_b3_seq(2049);
    const auto h2049_a = blake3_hash(v2049);
    CHECK(hex_encode(h2049_a) == "5f4d72f40d7a5f82b15ca2b2e44b1de3c2ef86c426c95c1af0b6879522563030");
    CHECK(hex_encode(blake3_hash(make_b3_seq(3072))) ==
          "b98cb0ff3623be03326b373de6b9095218513e64f1ee2edd2525c7ad1e5cffd2");
    CHECK(hex_encode(blake3_hash(make_b3_seq(4097))) ==
          "9b4052b38f1c5fc8b1f9ff7ac7b27cd242487b3d890d15c96a1c25b8aa0fb995");
    CHECK(hex_encode(blake3_hash(make_b3_seq(10240))) ==
          "dccc225642830d32489c56d1e65478fb790324dc9ebbcc0de9aaa64944e6fe7e");
    CHECK(hex_encode(blake3_hash(make_b3_seq(31745))) ==
          "5c80ce0c3bbe9a6f432a1c6c2ccbde45923d23249386988a30f512d23919eb98");

    {
        std::array<std::uint8_t, 32> test_key{};
        std::memcpy(test_key.data(), "whats the Elvish word for friend", 32u);
        CHECK(hex_encode(blake3_keyed_hash(test_key, {})) ==
              "92b2b75604ed3c761f9d6f62392c8a9227ad0ea3f09573e783f1498a4ed60d26");
        CHECK(hex_encode(blake3_keyed_hash(test_key, v2049)) ==
              "9f29700902f7c86e514ddc4df1e3049f258b2472b6dd5267f61bf13983b78dd5");
        constexpr std::string_view kB3Ctx = "BLAKE3 2019-12-27 16:29:52 test vectors context";
        CHECK(hex_encode(blake3_derive_key(kB3Ctx, {})) ==
              "2cc39783c223154fea8dfb7c1b1660f2ac2dcbd1c1de8277b0b0dd39b7e50d7d");
        CHECK(hex_encode(blake3_derive_key(kB3Ctx, v2049)) ==
              "2ea477c5515cc3dd606512ee72bb3e0e758cfae7232826f35fb98ca1bcbdf273");
    }

    v2049.back() ^= 1u;
    CHECK(blake3_hash(v2049) != h2049_a);

    auto v5121 = make_b3_seq(5121);
    const auto h5121 = blake3_hash(v5121);
    CHECK(h5121 != h2049_a);

    // Pinned derive_world_key, derive_philox_stream & derive_stable_id known-answer vectors (AP1-E2)
    const auto wk = derive_world_key(seed128_from_u64(0x1122334455667788ull, 0x99AABBCCDDEEFF00ull));
    CHECK(hex_encode(wk) == "b8c37da24e4734e72616db50f509064bc97644149169c69afec528f1d79cb195");
    {
        const std::array<std::uint8_t, 5> scope = {'s', 'c', 'o', 'p', 'e'};
        const auto ps = derive_philox_stream_v2(wk, "ISLWE/TEST/STREAM", scope, 7u);
        CHECK(ps.key[0] == 0x2f3c7b24u && ps.key[1] == 0x3e3d540fu);
        CHECK(ps.counter[0] == 0xbfc55019u && ps.counter[1] == 0xf853d700u && ps.counter[2] == 0xde5d1671u &&
              ps.counter[3] == 0x87b64b8eu);
        const auto sid = derive_stable_id_v2(wk, "ISLWE/TEST/STREAM", scope, 7u);
        CHECK(sid.hi == 0xa4b18cda4e7330e2ull && sid.lo == 0xf3359e589fa797adull);
    }
    const auto kh = blake3_keyed_hash(wk, v5121);
    CHECK(kh != h5121);
    const auto dk1 = blake3_derive_key("ISLWE/TEST/A", v5121);
    const auto dk2 = blake3_derive_key("ISLWE/TEST/B", v5121);
    CHECK(dk1 != dk2 && dk1 != h5121);

    // 1.3 Philox-4x32-10 exact oracle (§3.4.3, §16.4)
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

    // 1.4 Fixed-Point Q16.16 Transcendental Oracles (§3.3, §16.4)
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
    {
        // Around the squares of numbers of every length the root neither rounds up nor stays one behind.
        std::uint64_t wrong = 0;
        for (std::uint64_t r = 1ull; r <= UINT32_MAX; r += r / 4'096ull + 1ull) {
            wrong += isqrt64(r * r - 1ull) != r - 1ull;
            wrong += isqrt64(r * r) != r;
            wrong += isqrt64(r * r + 2ull * r) != r;
        }
        CHECK_MSG(wrong == 0ull, "roots of whole numbers: " + std::to_string(wrong) + " wrong");
        static_assert(isqrt64(999'999'999'999ull) == 999'999u && isqrt64(UINT64_MAX) == UINT32_MAX);
    }
    const WideInt128 big_sq = wide_mul_u64(1'000'000'000'000ull, 1'000'000'000'000ull);
    CHECK(isqrt128(big_sq) == 1'000'000'000'000ull);

    // Runtime floor_div / floor_mod invariants on exact negative multiples of powers of 2 and non-powers of 2 (§3.2)
    {
        volatile std::int64_t neg256 = -256LL;
        volatile std::int64_t neg257 = -257LL;
        volatile std::int64_t neg255 = -255LL;
        volatile std::int64_t neg_q28 = -(1LL << 28);
        volatile std::int64_t neg_q16 = -65536LL;
        volatile std::int64_t neg6 = -6LL;
        volatile std::int64_t neg5 = -5LL;
        volatile std::int64_t i64_min = std::numeric_limits<std::int64_t>::min();
        CHECK(floor_div(neg256, 256LL) == -1LL && floor_mod(neg256, 256LL) == 0LL);
        CHECK(floor_div(neg257, 256LL) == -2LL && floor_mod(neg257, 256LL) == 255LL);
        CHECK(floor_div(neg255, 256LL) == -1LL && floor_mod(neg255, 256LL) == 1LL);
        CHECK(floor_div(neg_q28, 1LL << 28) == -1LL && floor_mod(neg_q28, 1LL << 28) == 0LL);
        CHECK(floor_div(neg_q16, 65536LL) == -1LL && floor_mod(neg_q16, 65536LL) == 0LL);
        CHECK(floor_div(neg6, 3LL) == -2LL && floor_mod(neg6, 3LL) == 0LL);
        CHECK(floor_div(neg5, 3LL) == -2LL && floor_mod(neg5, 3LL) == 1LL);
        CHECK(floor_div(i64_min, 256LL) == -(1LL << 55) && floor_mod(i64_min, 256LL) == 0LL);
    }

    // 1.6 Strict UTF-8 Validation & Canonical JSON Sorting (§3.6.2)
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

    // 1.7 QualityTier identity_hash == gameplay_hash invariance (§3.6.2)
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

    // 1.7b Device-based default quality tier selection (Work Item 7)
    CHECK(std::string_view(config::quality_tier_lower_name(config::QualityTier::Low)) == "low");
    CHECK(std::string_view(config::quality_tier_lower_name(config::QualityTier::Medium)) == "medium");
    CHECK(std::string_view(config::quality_tier_lower_name(config::QualityTier::High)) == "high");
    CHECK(std::string_view(config::quality_tier_lower_name(config::QualityTier::Ultra)) == "ultra");
    CHECK(std::string_view(config::device_class_name(config::DeviceClass::Other)) == "other");
    CHECK(std::string_view(config::device_class_name(config::DeviceClass::IntegratedGpu)) == "integrated");
    CHECK(std::string_view(config::device_class_name(config::DeviceClass::DiscreteGpu)) == "discrete");
    CHECK(std::string_view(config::device_class_name(config::DeviceClass::VirtualGpu)) == "virtual");
    CHECK(std::string_view(config::device_class_name(config::DeviceClass::Cpu)) == "cpu");
    CHECK(config::select_quality_tier_for_device(config::QualityTier::High, config::DeviceClass::IntegratedGpu, false,
                                                 false) == config::QualityTier::Low);
    CHECK(config::select_quality_tier_for_device(config::QualityTier::High, config::DeviceClass::Cpu, false, false) ==
          config::QualityTier::Low);
    CHECK(config::select_quality_tier_for_device(config::QualityTier::High, config::DeviceClass::Other, true, false) ==
          config::QualityTier::Low);
    CHECK(config::select_quality_tier_for_device(config::QualityTier::High, config::DeviceClass::DiscreteGpu, false,
                                                 false) == config::QualityTier::High);
    CHECK(config::select_quality_tier_for_device(config::QualityTier::Medium, config::DeviceClass::VirtualGpu, false,
                                                 false) == config::QualityTier::Medium);
    CHECK(config::select_quality_tier_for_device(config::QualityTier::High, config::DeviceClass::IntegratedGpu, false,
                                                 true) == config::QualityTier::High);
    CHECK(config::select_quality_tier_for_device(config::QualityTier::Ultra, config::DeviceClass::Cpu, true, true) ==
          config::QualityTier::Ultra);

    // 1.8 Accessibility, UI Scaling, Flicker Cap & InputBindings JSON Remapping Invariance (§3.6.2, §15.5)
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

    // 1.9 JobSystem Isolation: Exact-Once, Ordered Commit (1/2/4T), Exception Rethrow, CancellationToken, Cap (Part A
    // §2)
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
            js.parallel_for_deterministic(kN,
                                          [&](std::size_t idx) { hits[idx].fetch_add(1, std::memory_order_relaxed); });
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

            // Exception propagation without hanging or std::terminate (uses a lightweight std::exception subclass
            // rather than std::runtime_error to avoid Ubuntu 24.04 libc++abi __libcpp_refstring ASan mismatch).
            struct WorkerTestFault final : std::exception {
                const char* what() const noexcept override { return "intentional_worker_fault"; }
            };
            bool caught = false;
            try {
                js.parallel_for_deterministic(64u, [](std::size_t idx) {
                    if (idx == 19u) throw WorkerTestFault{};
                });
            } catch (const WorkerTestFault& ex) {
                caught = (std::string(ex.what()) == "intentional_worker_fault");
            }
            CHECK_MSG(caught, "JobSystem failed to propagate exception cleanly for workers=" + std::to_string(tc));

            // CancellationToken stops unclaimed indices
            CancellationToken tok;
            tok.request_stop();
            std::atomic<int> ran{0};
            js.parallel_for_deterministic(64u, [&](std::size_t) { ran.fetch_add(1, std::memory_order_relaxed); }, &tok);
            CHECK(ran.load() == 0);
        }

        // Caller completing all items must not block waiting for unstarted queued helper lambdas
        // when worker threads are preempted or occupied (ARM64-10 50435462633 stall fix).
        {
            JobSystem js_busy(2u);
            std::mutex bm;
            std::condition_variable bcv;
            int arrived = 0;
            bool release = false;
            bool pfor_done = false;
            bool timed_out = false;
            for (int w = 0; w < 2; ++w) {
                js_busy.enqueue([&]() {
                    std::unique_lock<std::mutex> lk(bm);
                    ++arrived;
                    bcv.notify_all();
                    bcv.wait(lk, [&]() { return release; });
                });
            }
            {
                std::unique_lock<std::mutex> lk(bm);
                bcv.wait(lk, [&]() { return arrived == 2; });
            }
            std::thread watchdog([&]() {
                std::unique_lock<std::mutex> lk(bm);
                if (!bcv.wait_for(lk, std::chrono::seconds(2), [&]() { return pfor_done; })) {
                    timed_out = true;
                    release = true;
                    bcv.notify_all();
                }
            });
            std::atomic<int> busy_sum{0};
            js_busy.parallel_for_deterministic(
                8u, [&](std::size_t idx) { busy_sum.fetch_add(static_cast<int>(idx), std::memory_order_relaxed); });
            bool completed_while_pinned = false;
            {
                std::lock_guard<std::mutex> lk(bm);
                pfor_done = true;
                completed_while_pinned = !timed_out;
                release = true;
                bcv.notify_all();
            }
            watchdog.join();
            js_busy.wait_idle();
            CHECK_MSG(completed_while_pinned && busy_sum.load() == 28,
                      "JobSystem::parallel_for_deterministic must not stall waiting on unstarted queued helpers");
        }

        {
            const std::thread::id main_id = std::this_thread::get_id();
            std::atomic<bool> ran_on_worker{false};
            std::atomic<bool> worker_low_prio{false};
            bool main_unchanged = false;
#if defined(_WIN32)
            const int main_prio_before = ::GetThreadPriority(::GetCurrentThread());
            JobSystem js_bg(2u, true);
            js_bg.enqueue([&]() {
                ran_on_worker.store(std::this_thread::get_id() != main_id, std::memory_order_relaxed);
                worker_low_prio.store(::GetThreadPriority(::GetCurrentThread()) == THREAD_PRIORITY_BELOW_NORMAL,
                                      std::memory_order_relaxed);
            });
            js_bg.wait_idle();
            main_unchanged = (::GetThreadPriority(::GetCurrentThread()) == main_prio_before);
#elif defined(__linux__)
            errno = 0;
            const int raw_main_before = ::getpriority(PRIO_PROCESS, 0);
            const int main_nice_before = (raw_main_before == -1 && errno != 0) ? 0 : raw_main_before;
            const int expected_nice = std::min(19, main_nice_before + 10);
            JobSystem js_bg(2u, true);
            js_bg.enqueue([&]() {
                ran_on_worker.store(std::this_thread::get_id() != main_id, std::memory_order_relaxed);
                errno = 0;
                const int raw_w = ::getpriority(PRIO_PROCESS, 0);
                const bool ok = !(raw_w == -1 && errno != 0) && (raw_w >= expected_nice);
                worker_low_prio.store(ok, std::memory_order_relaxed);
            });
            js_bg.wait_idle();
            errno = 0;
            const int raw_main_after = ::getpriority(PRIO_PROCESS, 0);
            main_unchanged = !(raw_main_after == -1 && errno != 0) && (raw_main_after == main_nice_before);
#else
            JobSystem js_bg(2u, true);
            js_bg.enqueue([&]() {
                ran_on_worker.store(std::this_thread::get_id() != main_id, std::memory_order_relaxed);
                worker_low_prio.store(true, std::memory_order_relaxed);
            });
            js_bg.wait_idle();
            main_unchanged = true;
#endif
            CHECK_MSG(ran_on_worker.load(std::memory_order_relaxed) &&
                          worker_low_prio.load(std::memory_order_relaxed) && main_unchanged,
                      "JobSystem low_priority_workers must lower worker OS priority without affecting main thread");
        }
    }

    // 1.10 Strict CLI parsing: 128-bit hex & 64-bit decimal seeds, --chunk/--chunk3, invalid numeric rejection (Part A
    // §10, AP2-A2)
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
            const auto a =
                parse_vec({"prog", "--seed", "0x0123456789ABCDEFfedcba9876543210", "--chunk3", "3", "-2", "7"});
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

            // 1.20: Ambiguous unprefixed 32-digit all-decimal string must fail closed; 0x-prefixed succeeds as hex
            const auto a_ambig_dec32 = parse_vec({"prog", "--seed", "12345678901234567890123456789012"});
            CHECK(!a_ambig_dec32.try_get_seed128("seed", 0x1517E2026ull, 42ull).has_value());
            const auto a_prefixed_dec32 = parse_vec({"prog", "--seed", "0x12345678901234567890123456789012"});
            const auto s_prefixed = a_prefixed_dec32.try_get_seed128("seed", 0x1517E2026ull, 42ull);
            CHECK(s_prefixed.has_value() && hex_encode(*s_prefixed) == "12345678901234567890123456789012");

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
        CHECK_MSG(v0 == 0u && c[0] == 9u, "uniform_int(bound=0) must consume 1 Philox block (§3.4.3)");

        // apply_rule_overrides_toml consumes parse_toml & maintains hash separation (AP1-D4)
        const Seed128 ts = seed128_from_u64(42ull, 99ull);
        auto st_r = *config::resolve_rule_stack("default", ts);
        const auto id_before = st_r.identity_hash;
        const auto gp_before = st_r.gameplay_hash;
        const auto pr_before = st_r.presentation_hash;
        CHECK(config::apply_rule_overrides_toml(st_r, "[presentation]\nquality_tier = \"low\"\nlocale = \"ar\"\n")
                  .has_value());
        CHECK(st_r.identity_hash == id_before && st_r.gameplay_hash == gp_before &&
              st_r.presentation_hash != pr_before);
        CHECK(st_r.presentation.quality_tier == config::QualityTier::Low && st_r.presentation.locale == "ar");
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

    // 1.12 Commit K: Exhaustive Foundation Oracles (AP1-E3..E10, AP1-E12, AP1-E15)
    {
        // AP1-E3: 128-bit increment_philox_counter carries & bernoulli_raw exact thresholds
        PhiloxCounter c1{0xFFFFFFFFu, 0u, 0u, 0u};
        increment_philox_counter(c1);
        CHECK(c1 == (PhiloxCounter{0u, 1u, 0u, 0u}));
        PhiloxCounter c2{0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0u};
        increment_philox_counter(c2);
        CHECK(c2 == (PhiloxCounter{0u, 0u, 1u, 0u}));
        PhiloxCounter c3{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u};
        increment_philox_counter(c3);
        CHECK(c3 == (PhiloxCounter{0u, 0u, 0u, 1u}));
        PhiloxCounter c4{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
        increment_philox_counter(c4);
        CHECK(c4 == (PhiloxCounter{0u, 0u, 0u, 0u}));

        // bernoulli_raw exact threshold boundaries: ((uint64(block[0]) * 65535) >> 32) < p_raw (§3.4.3, AP1-E3)
        CHECK(!bernoulli_raw(0u, {0u, 0u, 0u, 0u}));
        CHECK(bernoulli_raw(1u, {0x00010001u, 0u, 0u, 0u}));
        CHECK(!bernoulli_raw(1u, {0x00010002u, 0u, 0u, 0u}));
        CHECK(bernoulli_raw(32768u, {0x80008000u, 0u, 0u, 0u}));
        CHECK(!bernoulli_raw(32768u, {0x80008001u, 0u, 0u, 0u}));
        CHECK(bernoulli_raw(65534u, {0xFFFEFFFEu, 0u, 0u, 0u}));
        CHECK(!bernoulli_raw(65534u, {0xFFFEFFFFu, 0u, 0u, 0u}));
        CHECK(bernoulli_raw(65535u, {0xFFFFFFFFu, 0u, 0u, 0u}));

        // AP1-E4: uniform_int pinned known-answer sequence, exact counter post-state & non-zero Lemire threshold
        {
            const PhiloxKey uk{0x12345678u, 0x9ABCDEF0u};
            PhiloxCounter uc17{0u, 0u, 0u, 0u};
            const std::array<std::uint32_t, 4> exp17 = {15u, 5u, 6u, 10u};
            for (std::uint32_t e : exp17) {
                CHECK(uniform_int(17u, uc17, uk) == e);
            }
            CHECK(uc17 == (PhiloxCounter{4u, 0u, 0u, 0u}));

            // Non-power-of-two bound 0x90000000 has non-zero 64-bit Lemire rejection threshold (0ull - b) % b != 0
            constexpr std::uint32_t kBigBound = 0x90000000u;
            CHECK(((0ull - static_cast<std::uint64_t>(kBigBound)) % static_cast<std::uint64_t>(kBigBound)) != 0ull);
            PhiloxCounter ucb{0u, 0u, 0u, 0u};
            const std::array<std::uint32_t, 4> exp_big = {0x85263a9fu, 0x2ce3dac6u, 0x347e8881u, 0x5ab213a0u};
            for (std::uint32_t e : exp_big) {
                const std::uint32_t v = uniform_int(kBigBound, ucb, uk);
                CHECK(v == e && v < kBigBound);
            }
            CHECK(ucb == (PhiloxCounter{4u, 0u, 0u, 0u}));
        }

        // AP1-E5: Checked arithmetic success values, INT64_MIN boundaries, output untouched on failure
        {
            constexpr std::int64_t kSentinel = 0x13579BDF2468ACE0LL;
            std::int64_t out = kSentinel;
            CHECK(checked_add(1000LL, -250LL, &out) && out == 750LL);
            CHECK(checked_sub(-1000LL, 250LL, &out) && out == -1250LL);
            CHECK(checked_mul(-12345LL, 6789LL, &out) && out == -83810205LL);
            CHECK(checked_neg(-42LL, &out) && out == 42LL);

            out = kSentinel;
            CHECK(!checked_add(std::numeric_limits<std::int64_t>::max(), 1LL, &out) && out == kSentinel);
            CHECK(!checked_add(std::numeric_limits<std::int64_t>::min(), -1LL, &out) && out == kSentinel);
            CHECK(!checked_sub(std::numeric_limits<std::int64_t>::min(), 1LL, &out) && out == kSentinel);
            CHECK(!checked_sub(std::numeric_limits<std::int64_t>::max(), -1LL, &out) && out == kSentinel);
            CHECK(!checked_mul(std::numeric_limits<std::int64_t>::min(), -1LL, &out) && out == kSentinel);
            CHECK(!checked_neg(std::numeric_limits<std::int64_t>::min(), &out) && out == kSentinel);
        }

        // AP1-E6: wide_div_u / wide_div_s / wide_divmod_u, signed wide_mul_i64, isqrt128 edge cases
        {
            // (2^70 + 12345) / (2^35) = 2^35, rem 12345
            const WideInt128 num = wide_add(wide_shl(wide_from_u64(1ull), 70u), wide_from_u64(12345ull));
            const WideInt128 den = wide_shl(wide_from_u64(1ull), 35u);
            const auto dm = wide_divmod_u(num, den);
            CHECK(dm.quotient == den && dm.remainder == wide_from_u64(12345ull));
            CHECK(wide_div_u(num, den) == den);
            CHECK(wide_div_u(num, WideInt128{0, 0}) == (WideInt128{0, 0}));
            CHECK(wide_div_s(wide_neg(num), den) == wide_neg(den));
            CHECK(wide_div_s(wide_neg(num), wide_neg(den)) == den);
            CHECK(wide_div_s(num, WideInt128{0, 0}) == (WideInt128{0, 0}));

            // Any two numbers, long and short ones and those beside a power of two: quotient * den + remainder is num
            std::mt19937_64 draw(20270102u);
            const auto half = [&draw]() -> std::uint64_t {
                const unsigned bits = static_cast<unsigned>(draw() % 64u);
                return draw() % 3u == 0u ? (1ull << bits) + draw() % 3u - 1u : draw() >> bits;
            };
            std::size_t wrong = 0u;
            for (int i = 0; i < 20'000; ++i) {
                const WideInt128 n{half(), draw() % 4u == 0u ? 0u : half()};
                const WideInt128 d{half(), draw() % 4u == 0u ? half() : 0u};
                if (wide_is_zero(d)) continue;
                const auto r = wide_divmod_u(n, d);
                wrong += wide_add(wide_mul(r.quotient, d), r.remainder) != n || wide_cmp_u(r.remainder, d) >= 0;
            }
            CHECK(wrong == 0u);

            // Signed wide_mul_i64(INT64_MIN, INT64_MIN) == +2^126 (lo=0, hi=0x4000000000000000)
            const auto min_sq =
                wide_mul_i64(std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::min());
            CHECK(min_sq.lo == 0ull && min_sq.hi == (1ull << 62));
            const auto neg_prod = wide_mul_i64(std::numeric_limits<std::int64_t>::min(), 2LL);
            CHECK(neg_prod.lo == 0ull && neg_prod.hi == ~0ull);

            // isqrt128 edge cases: 0, 1, 2^64-1, 2^64, 2^126, 2^128-1
            CHECK(isqrt128(WideInt128{0, 0}) == 0ull);
            CHECK(isqrt128(WideInt128{1, 0}) == 1ull);
            CHECK(isqrt128(WideInt128{~0ull, 0ull}) == 4'294'967'295ull);
            CHECK(isqrt128(WideInt128{0ull, 1ull}) == 4'294'967'296ull);
            CHECK(isqrt128(min_sq) == (1ull << 63));
            CHECK(isqrt128(WideInt128{~0ull, ~0ull}) == ~0ull);
        }

        // AP1-E7: mul_q16 negative rounding, exp_q16 exact values, sin_q16 full-domain error sweep (<= 8 LSB)
        {
            CHECK(math::mul_q16(-1LL, 65536LL) == -1LL);
            CHECK(math::mul_q16(-32769LL, 65536LL) == -32769LL);
            CHECK(math::mul_q16(-1LL, 32768LL) == 0LL);  // floor((-32768 + 32768) / 65536) == 0
            CHECK(math::mul_q16(-1LL, 32769LL) == -1LL); // floor((-32769 + 32768) / 65536) == -1
            CHECK(math::exp_q16(0LL) == 65536LL);
            CHECK(std::llabs(math::exp_q16(65536LL) - 178145LL) <= 4LL);
            CHECK(std::llabs(math::exp_q16(-65536LL) - 24109LL) <= 4LL);
            CHECK(math::exp2_q16(-2000000LL) == 0LL);
            CHECK(math::exp2_q16(2000000LL) == 0x7FFFFFFFLL);

            double max_sin_lsb_err = 0.0;
            for (std::int64_t a = -math::kTwoPiQ16; a <= math::kTwoPiQ16; a += 64LL) {
                const double rad = static_cast<double>(a) / 65536.0;
                const double ref_q16 = std::sin(rad) * 65536.0;
                const double err = std::fabs(static_cast<double>(math::sin_q16(a)) - ref_q16);
                if (err > max_sin_lsb_err) max_sin_lsb_err = err;
            }
            CHECK_MSG(max_sin_lsb_err <= 8.0,
                      "sin_q16 max full-domain error exceeded 8.0 LSB: " + std::to_string(max_sin_lsb_err));
        }

        // AP1-E8: All UTF-8 rejection classes & boundary valid code points
        {
            // Valid boundaries: U+0000, U+007F, U+0080, U+07FF, U+0800, U+D7FF, U+E000, U+FFFF, U+10000, U+10FFFF
            CHECK(utf8_is_well_formed(std::string_view("\x00\x7F", 2)));
            CHECK(utf8_is_well_formed("\xC2\x80\xDF\xBF"));
            CHECK(utf8_is_well_formed("\xE0\xA0\x80\xED\x9F\xBF\xEE\x80\x80\xEF\xBF\xBF"));
            CHECK(utf8_is_well_formed("\xF0\x90\x80\x80\xF4\x8F\xBF\xBF"));
            // Rejection classes: overlong 2/3/4-byte, surrogates D800/DFFF, >10FFFF, truncated, stray cont, FE/FF
            CHECK(!utf8_is_well_formed(std::string_view("\xC0\x80", 2)));
            CHECK(!utf8_is_well_formed(std::string_view("\xC1\xBF", 2)));
            CHECK(!utf8_is_well_formed(std::string_view("\xE0\x9F\xBF", 3)));
            CHECK(!utf8_is_well_formed(std::string_view("\xF0\x8F\xBF\xBF", 4)));
            CHECK(!utf8_is_well_formed(std::string_view("\xED\xA0\x80", 3)));     // U+D800
            CHECK(!utf8_is_well_formed(std::string_view("\xED\xBF\xBF", 3)));     // U+DFFF
            CHECK(!utf8_is_well_formed(std::string_view("\xF4\x90\x80\x80", 4))); // U+110000
            CHECK(!utf8_is_well_formed(std::string_view("\xC2", 1)));             // truncated 2-byte
            CHECK(!utf8_is_well_formed(std::string_view("\xE2\x82", 2)));         // truncated 3-byte
            CHECK(!utf8_is_well_formed(std::string_view("\xF0\x90\x80", 3)));     // truncated 4-byte
            CHECK(!utf8_is_well_formed(std::string_view("\x80", 1)));             // stray continuation
            CHECK(!utf8_is_well_formed(std::string_view("\xFE", 1)));             // invalid lead
            CHECK(!utf8_is_well_formed(std::string_view("\xFF", 1)));             // invalid lead
        }

        // AP1-E9: Canonical JSON non-ASCII byte sort, minimal escapes, extreme ints, float & trailing rejection
        {
            JsonValue jo = JsonValue::object();
            jo["\xD8\xA7"] = 1; // Arabic Alef (0xD8 0xA7)
            jo["\xC3\xA9"] = 2; // Latin e-acute (0xC3 0xA9)
            jo["z"] = 3;        // ASCII 'z' (0x7A)
            jo["esc"] = std::string("a\"b\\c\bd\fe\nf\rg\th\x01", 16);
            jo["imin"] = std::numeric_limits<std::int64_t>::min();
            jo["imax"] = std::numeric_limits<std::int64_t>::max();
            const std::string cjson = jo.to_canonical_json();
            const std::size_t pos_z = cjson.find("\"z\":3");
            const std::size_t pos_e = cjson.find("\"\xC3\xA9\":2");
            const std::size_t pos_a = cjson.find("\"\xD8\xA7\":1");
            CHECK(pos_z < pos_e && pos_e < pos_a);
            CHECK(cjson.find(R"("esc":"a\"b\\c\bd\fe\nf\rg\th\u0001")") != std::string::npos);
            const auto reparsed = parse_json(cjson);
            CHECK(reparsed.has_value() && reparsed->to_canonical_json() == cjson);
            if (reparsed) {
                CHECK(reparsed->as_object().at("imin").as_int() == std::numeric_limits<std::int64_t>::min());
                CHECK(reparsed->as_object().at("imax").as_int() == std::numeric_limits<std::int64_t>::max());
            }

            CHECK(!parse_json("1.5").has_value());
            CHECK(!parse_json("1e5").has_value());
            CHECK(!parse_json("{} trailing").has_value());
            CHECK(!parse_json("{\"a\":\"\x01\"}").has_value());
            CHECK(!parse_json("{\"a\":1,\"a\":2}").has_value());
        }

        // AP1-E10: grad_noise3_q16, value_noise3_q16, fbm_gradient_noise3, worley3_q16 values, continuity & derivatives
        {
            const Vec3Mm p0{12'345LL, -6'789LL, 45'678LL};
            const auto gn = math::grad_noise3_q16(wk, 42u, p0, 8'192LL);
            const auto vn = math::value_noise3_q16(wk, 42u, p0, 8'192LL);
            const auto fb = math::fbm_gradient_noise3(wk, 42u, p0, 16'384LL, 4);
            const auto wo = math::worley3_q16(wk, 42u, p0, 8'192LL);
            CHECK(gn.value_q16 >= -92682LL && gn.value_q16 <= 92682LL);
            CHECK(vn >= -65536LL && vn <= 65536LL);
            CHECK(fb >= -92682LL && fb <= 92682LL);
            CHECK(wo.f1_q16 >= 0LL && wo.f2_minus_f1_q16 >= 0LL);

            // A thread remembers the corners of cells. Asked again and in another order, each place has its own values.
            std::size_t other = 0;
            std::array<math::CachedGradNoise3, 3> once;
            math::CachedValueNoise3 once_plain;
            const std::array<std::uint32_t, 3> salts{42u, 54u, 68u};
            const AabbMm all{{-38'000LL, -38'000LL, -38'000LL}, {38'000LL, 38'000LL, 38'000LL}};
            for (std::size_t i = 0; i < 3u; ++i)
                once[i].build(wk, salts[i], 2'048LL, all);
            once_plain.build(wk, 42u, 2'048LL, all);
            for (const std::int64_t stride : {7'919LL, 104'729LL}) {
                for (std::int64_t i = 0; i < 6'000LL; ++i) {
                    const std::int64_t n = (i / 4LL) * stride % 1'500LL; // Four in a row, in one or two cells
                    const Vec3Mm p{n * 2'053LL % 73'000LL - 37'500LL + i % 4LL * 500LL,
                                   n * 3'571LL % 75'000LL - 37'500LL, n * 5'153LL % 75'000LL - 37'500LL};
                    const auto values = math::grad_noise3_values_q16(wk, salts, p, 2'048LL);
                    for (std::size_t k = 0; k < 3u; ++k) {
                        const auto expected = once[k].sample(p), got = math::grad_noise3_q16(wk, salts[k], p, 2'048LL);
                        other += values[k] != expected.value_q16 || got.value_q16 != expected.value_q16 ||
                                 got.dx_q16 != expected.dx_q16 || got.dy_q16 != expected.dy_q16 ||
                                 got.dz_q16 != expected.dz_q16;
                    }
                    other += math::value_noise3_q16(wk, 42u, p, 2'048LL) != once_plain.sample(p);
                }
            }
            const bool has_all = !once[0].grad_vec.empty() && !once[1].grad_vec.empty() && !once[2].grad_vec.empty() &&
                                 !once_plain.corner_q16.empty();
            CHECK_MSG(has_all && other == 0u, "noise of remembered cells: " + std::to_string(other) + " other values");

            // C0 continuity across integer lattice boundary (x = 8191 vs 8192 vs 8193)
            const auto g_l = math::grad_noise3_q16(wk, 42u, Vec3Mm{8'191LL, 2'000LL, 3'000LL}, 8'192LL);
            const auto g_m = math::grad_noise3_q16(wk, 42u, Vec3Mm{8'192LL, 2'000LL, 3'000LL}, 8'192LL);
            const auto g_r = math::grad_noise3_q16(wk, 42u, Vec3Mm{8'193LL, 2'000LL, 3'000LL}, 8'192LL);
            CHECK(std::llabs(g_m.value_q16 - g_l.value_q16) < 64LL && std::llabs(g_r.value_q16 - g_m.value_q16) < 64LL);
            const auto v_l = math::value_noise3_q16(wk, 42u, Vec3Mm{8'191LL, 2'000LL, 3'000LL}, 8'192LL);
            const auto v_m = math::value_noise3_q16(wk, 42u, Vec3Mm{8'192LL, 2'000LL, 3'000LL}, 8'192LL);
            CHECK(std::llabs(v_m - v_l) < 64LL);

            // Finite-difference check of analytical dx_q16 / dy_q16 / dz_q16 derivatives (in cell-normalized units)
            constexpr std::int64_t kWave = 8'192LL;
            constexpr std::int64_t kEps = 64LL; // 64 / 8192 = 1/128 cell
            const auto gxp = math::grad_noise3_q16(wk, 42u, Vec3Mm{p0.x + kEps, p0.y, p0.z}, kWave);
            const auto gxm = math::grad_noise3_q16(wk, 42u, Vec3Mm{p0.x - kEps, p0.y, p0.z}, kWave);
            const auto gyp = math::grad_noise3_q16(wk, 42u, Vec3Mm{p0.x, p0.y + kEps, p0.z}, kWave);
            const auto gym = math::grad_noise3_q16(wk, 42u, Vec3Mm{p0.x, p0.y - kEps, p0.z}, kWave);
            const auto gzp = math::grad_noise3_q16(wk, 42u, Vec3Mm{p0.x, p0.y, p0.z + kEps}, kWave);
            const auto gzm = math::grad_noise3_q16(wk, 42u, Vec3Mm{p0.x, p0.y, p0.z - kEps}, kWave);
            const double fd_x =
                static_cast<double>(gxp.value_q16 - gxm.value_q16) * (static_cast<double>(kWave) / (2.0 * kEps));
            const double fd_y =
                static_cast<double>(gyp.value_q16 - gym.value_q16) * (static_cast<double>(kWave) / (2.0 * kEps));
            const double fd_z =
                static_cast<double>(gzp.value_q16 - gzm.value_q16) * (static_cast<double>(kWave) / (2.0 * kEps));
            CHECK_MSG(std::fabs(fd_x - static_cast<double>(gn.dx_q16)) < 600.0 &&
                          std::fabs(fd_y - static_cast<double>(gn.dy_q16)) < 600.0 &&
                          std::fabs(fd_z - static_cast<double>(gn.dz_q16)) < 600.0,
                      "grad_noise3_q16 analytical derivatives diverged from finite difference");
        }

        // AP1-E12: ScopedDeterministicFp control-word override & restoration (incl. MXCSR FTZ bit 15 + DAZ bit 6)
        {
            const int orig_round = std::fegetround();
            (void)std::fesetround(FE_UPWARD);
            CHECK(!is_deterministic_fp_env_active());
#if defined(_M_X64) || defined(__x86_64__)
            const unsigned int orig_mxcsr = _mm_getcsr();
            _mm_setcsr(orig_mxcsr | (1u << 15) | (1u << 6)); // Enable both FTZ(15) and DAZ(6)
            CHECK(!is_deterministic_fp_env_active());
#elif defined(__aarch64__)
            std::uint64_t orig_fpcr = 0;
            __asm__ volatile("mrs %0, fpcr" : "=r"(orig_fpcr));
            const std::uint64_t fz_fpcr = orig_fpcr | (1ull << 24); // Enable FZ
            __asm__ volatile("msr fpcr, %0" ::"r"(fz_fpcr));
            CHECK(!is_deterministic_fp_env_active());
#endif
            static_assert(std::is_same_v<decltype(ScopedDeterministicFp::prev_round), int>);
            static_assert(std::is_same_v<decltype(ScopedDeterministicFp::prev_arch_fp_ctrl), std::uint32_t>);
            {
                ScopedDeterministicFp guard;
                CHECK(std::fegetround() == FE_TONEAREST);
                CHECK(is_deterministic_fp_env_active());
                volatile float subnormal_in = 1e-40f;
                volatile float subnormal_out = subnormal_in * 1.0f;
                CHECK_MSG(subnormal_out > 0.0f, "ScopedDeterministicFp must preserve IEEE subnormals (no FTZ/DAZ)");
#if defined(_M_X64) || defined(__x86_64__)
                CHECK((_mm_getcsr() & ((1u << 15) | (1u << 6))) == 0u);
#elif defined(__aarch64__)
                std::uint64_t cur_fpcr = 0;
                __asm__ volatile("mrs %0, fpcr" : "=r"(cur_fpcr));
                CHECK((cur_fpcr & ((1ull << 24) | (3ull << 22))) == 0ull);
#endif
            }
            CHECK(std::fegetround() == FE_UPWARD);
#if defined(_M_X64) || defined(__x86_64__)
            CHECK((_mm_getcsr() & ((1u << 15) | (1u << 6))) == ((1u << 15) | (1u << 6)));
            _mm_setcsr(orig_mxcsr);
#elif defined(__aarch64__)
            std::uint64_t after_fpcr = 0;
            __asm__ volatile("mrs %0, fpcr" : "=r"(after_fpcr));
            CHECK((after_fpcr & (1ull << 24)) != 0ull);
            __asm__ volatile("msr fpcr, %0" ::"r"(orig_fpcr));
#endif
            (void)std::fesetround(orig_round);
        }

        // AP1-E15: Full world-hash invariance across all 4 quality tiers & all 3 locales + streamer seed sensitivity
        {
            const Seed128 s_inv = seed128_from_u64(0x1517E2026ull, 42ull);
            Blake3Hash ref_hash{};
            bool have_ref = false;
            for (const auto tier : {config::QualityTier::Low, config::QualityTier::Medium, config::QualityTier::High,
                                    config::QualityTier::Ultra}) {
                for (const std::string_view loc : {"en", "ar", "en-XA"}) {
                    auto r = *config::resolve_rule_stack("default", s_inv);
                    config::apply_quality_tier(r, tier);
                    r.presentation.locale = std::string(loc);
                    config::recompute_hashes(r);
                    world::World wt = world::World::create(s_inv, r);
                    simulation::run_world_genesis(wt, 50u);
                    simulation::step_world_tick(wt, kEnvStepTicks20Hz, nullptr);
                    const auto h = wt.compute_authoritative_hash();
                    if (!have_ref) {
                        ref_hash = h;
                        have_ref = true;
                    } else {
                        CHECK(h == ref_hash);
                    }
                }
            }
            // Seed sensitivity of BOTH authoritative World hash and streamer plan (AP1-E15)
            {
                const Seed128 s_other = seed128_from_u64(0x1517E2026ull, 99999ull);
                auto r_other = *config::resolve_rule_stack("default", s_other);
                world::World wt_other = world::World::create(s_other, r_other);
                simulation::run_world_genesis(wt_other, 50u);
                simulation::step_world_tick(wt_other, kEnvStepTicks20Hz, nullptr);
                CHECK_MSG(wt_other.compute_authoritative_hash() != ref_hash,
                          "AP1-E15: distinct master seeds must produce distinct authoritative world hashes");
            }
            runtime::InfiniteWorldStreamer st_s1(seed128_from_u64(0x1517E2026ull, 42ull), 0u);
            runtime::InfiniteWorldStreamer st_s2(seed128_from_u64(0x1517E2026ull, 99999ull), 0u);
            const auto p1 = st_s1.ensure_plan(3, -1, 4);
            const auto p2 = st_s2.ensure_plan(3, -1, 4);
            CHECK(p1->geo.rock_id != p2->geo.rock_id || p1->archetype != p2->archetype || p1->hub_lx != p2->hub_lx ||
                  p1->portal_n != p2->portal_n);
        }

        // Extended keyboard + mouse + gamepad InputBindings JSON parsing (AP8-A9, A-10)
        {
            const auto jb = config::parse_input_bindings_json(
                R"({"key_forward":"W","mouse_btn_hammer":1,"mouse_btn_look":2,"pad_btn_south":"SPACE","pad_btn_west":"E","pad_btn_rb":"H"})");
            CHECK(jb.has_value() && jb->mouse_btn_hammer == 1u && jb->mouse_btn_look == 2u &&
                  jb->pad_btn_south == 0x20u && jb->pad_btn_west == 'E' && jb->pad_btn_rb == 'H');
            CHECK(!config::parse_input_bindings_json(R"({"mouse_btn_hammer":9})").has_value());
            CHECK(!config::parse_input_bindings_json(R"({"pad_btn_south":999})").has_value());
        }

        // 1.15 V3 Phase 1 Kernel Contracts: 120 kHz, FailureKind/Error, Philox u64 vs v2, bernoulli, WideInt256,
        // sigmoid_u16, atan2_q16 INT64_MIN, StableIdRegistry, JobSystem 64-worker & 2-stage, C11 UPG ABI (§3, §14.5)
        {
            CHECK_MSG(islwe_test_upg_backend_c11_abi() == 0, "ISO C11 UPG_BACKEND_V1_H ABI check failed");

            static_assert(static_cast<std::uint16_t>(FailureKind::None) == 0u);
            static_assert(static_cast<std::uint16_t>(FailureKind::InternalInvariant) == 13u);
            static_assert(kWorldTicksPerSecond == 120'000LL);
            static_assert(kTicksPerMillisecond == 120LL);
            static_assert(kPhysicsStepTicks60Hz == 2'000LL);
            static_assert(kEnvStepTicks20Hz == 6'000LL);
            const Error e{FailureKind::InputValidation, "E_TEST", "msg"};
            CHECK(e.kind == FailureKind::InputValidation && e.code == "E_TEST" && e.message == "msg");

            // atan2_q16 INT64_MIN overflow resistance & sigmoid_u16 / exp2_q16 KATs (§3.3.1)
            CHECK(math::sin_q16(0) == 0LL);
            CHECK(math::sin_q16(34315) == 32768LL);
            CHECK(math::sin_q16(102944) == 65536LL);
            CHECK(math::sin_q16(-102944) == -65536LL);
            CHECK(math::cos_q16(0) == 65536LL);
            CHECK(math::cos_q16(102944) == 0LL);
            CHECK(math::cos_q16(205887) == -65536LL);
            CHECK(math::atan2_q16(0, 0) == 0LL);
            CHECK(math::atan2_q16(65536, 65536) == 51472LL);
            CHECK(math::atan2_q16(32768, 56756) == 34315LL);
            CHECK(math::atan2_q16(0, -100) == 205887LL);
            CHECK(math::atan2_q16(std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::min()) ==
                  -154415LL);
            CHECK(math::atan2_q16(std::numeric_limits<std::int64_t>::min(), 0LL) == -102945LL);
            CHECK(math::atan2_q16(0LL, std::numeric_limits<std::int64_t>::min()) == 205887LL);
            CHECK(math::exp2_q16(-1048576LL) == 0LL);
            CHECK(math::exp2_q16(-65536LL) == 32768LL);
            CHECK(math::exp2_q16(0LL) == 65536LL);
            CHECK(math::exp2_q16(65535LL) == 131071LL);
            CHECK(math::exp2_q16(65536LL) == 131072LL);
            CHECK(math::exp2_q16(131072LL) == 262144LL);
            CHECK(math::exp2_q16(983040LL) == 2147483647LL);
            CHECK(math::sigmoid_u16(0LL) == 32767u);
            CHECK(math::sigmoid_u16(-524288LL) < 300u && math::sigmoid_u16(524288LL) > 65000u);

            // Single-formula canonical bernoulli (§3.4.3)
            const WorldKey wk_k1 = derive_world_key(seed128_from_u64(1ull, 2ull));
            const std::array<std::uint8_t, 4> scope_b{1u, 2u, 3u, 4u};
            const PhiloxStream ps_u64 = derive_philox_stream(wk_k1, "ISLWE/NOISE", scope_b, 42ull);
            const PhiloxStream ps_u32 = derive_philox_stream_v2(wk_k1, "ISLWE/NOISE", scope_b, 42u);
            CHECK_MSG(ps_u64.key != ps_u32.key, "V3 u64 domain key must separate cleanly from V2 u32 key");
            CHECK(derive_stable_id_v2(wk_k1, "ISLWE/TEST", scope_b, 0u) ==
                  derive_stable_id_v2(wk_k1, "ISLWE/TEST", scope_b, 0u));

            const auto blk0 = philox4x32_10(ps_u64.counter, ps_u64.key);
            CHECK(!bernoulli(UnitRatioU16{0u}, blk0));
            CHECK(bernoulli(UnitRatioU16{65535u}, blk0));

            // WideInt256 exact signed arithmetic
            const WideInt256 wpos =
                wide256_mul(wide256_from_i64(1'000'000'000'000LL), wide256_from_i64(2'000'000'000'000LL));
            const WideInt256 wneg = wide256_from_i64(-1LL);
            CHECK(wide256_sign(wpos) == 1 && wide256_sign(wneg) == -1 && wide256_sign(WideInt256{}) == 0);
            const WideInt256 wsum = wide256_sub(wide256_add(wpos, wide256_from_i64(1LL)), wpos);
            CHECK(wide256_sign(wide256_sub(wsum, wide256_from_i64(1LL))) == 0);

            // StableIdRegistry collision-resolution test (§3.1)
            StableIdRegistry id_reg;
            const std::array<std::uint8_t, 16> scope_16b{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
            const StableId base_id = derive_stable_id_v3(wk_k1, "ISLWE/TEST", 7u, scope_16b, 0ull, nullptr);
            CHECK(id_reg.insert_known_digest_for_test(base_id, blake3_hash("different_preimage")));
            const StableId resolved_id = derive_stable_id_v3(wk_k1, "ISLWE/TEST", 7u, scope_16b, 0ull, &id_reg);
            CHECK_MSG(resolved_id != base_id && id_reg.size() == 2u,
                      "StableIdRegistry failed to resolve synthetic StableId collision");

            // JobSystem 64-worker clamp + 2-stage parallel_for_deterministic
            CHECK(JobSystem::kMaxWorkers == 64u);
            JobSystem js_clamped(128u);
            CHECK(js_clamped.worker_count() == 64u);
            JobSystem js_4(4u);
            std::vector<std::int64_t> out_1, out_4;
            js_clamped.parallel_for_deterministic(
                32u, [](std::size_t i) -> std::int64_t { return static_cast<std::int64_t>(i * i + 3u); },
                [&](std::size_t, std::int64_t v) { out_1.push_back(v); });
            js_4.parallel_for_deterministic(
                32u, [](std::size_t i) -> std::int64_t { return static_cast<std::int64_t>(i * i + 3u); },
                [&](std::size_t, std::int64_t v) { out_4.push_back(v); });
            CHECK(out_1.size() == 32u && out_1 == out_4);

            // 1.16 Part 1-2 Conformance: MaturityStage, SpecAmbiguity, DeterminismClass, OperatingProfile,
            // HardwareTier A0-A4, ISLWE_BUILD_DETERMINISM, & islwe_tablegen MC/DC, blue-noise, 72-dir HRTF (§1-§2,
            // §15.2.2)
            static_assert(kCurrentMaturityStage == MaturityStage::SpecificationClosed);
            CHECK(std::string_view(maturity_stage_name(kCurrentMaturityStage)) == "SpecificationClosed");
            CHECK(std::string_view(determinism_class_name(DeterminismClass::AuthoritativeBitStable)) ==
                  "AuthoritativeBitStable");
            CHECK(std::string_view(operating_profile_name(OperatingProfile::ULive)) == "U-LIVE");
            CHECK(std::string_view(operating_profile_name(OperatingProfile::ULab)) == "U-LAB");
            const auto a0 = hardware_tier_budget(HardwareTier::A0);
            const auto a1 = hardware_tier_budget(HardwareTier::A1);
            const auto a2 = hardware_tier_budget(HardwareTier::A2);
            const auto a3 = hardware_tier_budget(HardwareTier::A3);
            static_assert(static_cast<std::uint8_t>(MaturityStage::SpecificationClosed) <
                          static_cast<std::uint8_t>(MaturityStage::ImplementationComplete));
            static_assert(static_cast<std::uint8_t>(MaturityStage::ImplementationComplete) <
                          static_cast<std::uint8_t>(MaturityStage::ConformancePassing));
            static_assert(static_cast<std::uint8_t>(MaturityStage::ConformancePassing) <
                          static_cast<std::uint8_t>(MaturityStage::CommercialAccepted));
            const auto a4 = hardware_tier_budget(HardwareTier::A4);
            CHECK(a0.output_width == 1280u && a0.output_height == 720u && a0.min_scale_q8 == 172u &&
                  a0.max_scale_q8 == 256u && a0.target_hz == 30u && a0.target_frame_us == 33333u &&
                  a0.ram_soft_cap_mib == 4096ull && a0.vram_soft_cap_mib == 1536ull && !a0.has_rt_pipeline &&
                  !a0.has_f3_apic_presentation && a0.max_cached_chunk_meshes == 48u &&
                  a0.max_cached_chunk_plans == 256u);
            CHECK(a1.output_width == 1920u && a1.output_height == 1080u && a1.min_scale_q8 == 172u &&
                  a1.max_scale_q8 == 256u && a1.target_hz == 60u && a1.target_frame_us == 16667u &&
                  a1.ram_soft_cap_mib == 8192ull && a1.vram_soft_cap_mib == 5120ull && !a1.has_rt_pipeline &&
                  !a1.has_f3_apic_presentation && a1.max_cached_chunk_meshes == 96u &&
                  a1.max_cached_chunk_plans == 320u);
            CHECK(a2.output_width == 2560u && a2.output_height == 1440u && a2.min_scale_q8 == 172u &&
                  a2.max_scale_q8 == 256u && a2.target_hz == 60u && a2.target_frame_us == 16667u &&
                  a2.ram_soft_cap_mib == 12288ull && a2.vram_soft_cap_mib == 8192ull && a2.has_rt_pipeline &&
                  a2.has_f3_apic_presentation && a2.max_cached_chunk_meshes == 160u &&
                  a2.max_cached_chunk_plans == 512u);
            CHECK(a3.output_width == 3840u && a3.output_height == 2160u && a3.min_scale_q8 == 128u &&
                  a3.max_scale_q8 == 192u && a3.target_hz == 30u && a3.target_frame_us == 33333u &&
                  a3.ram_soft_cap_mib == 20480ull && a3.vram_soft_cap_mib == 14336ull && a3.has_rt_pipeline &&
                  a3.has_f3_apic_presentation && a3.max_cached_chunk_meshes == 256u &&
                  a3.max_cached_chunk_plans == 768u);
            CHECK(a4.output_width == 3840u && a4.output_height == 2160u && a4.min_scale_q8 == 256u &&
                  a4.max_scale_q8 == 256u && a4.target_hz == 0u && a4.target_frame_us == 0u &&
                  a4.ram_soft_cap_mib == 0ull && a4.vram_soft_cap_mib == 0ull && a4.has_rt_pipeline &&
                  a4.has_f3_apic_presentation && a4.max_cached_chunk_meshes == 256u &&
                  a4.max_cached_chunk_plans == 768u);
            for (const auto& [tname, expected_t] :
                 std::array<std::pair<std::string_view, HardwareTier>, 5>{{{"A0", HardwareTier::A0},
                                                                           {"A1", HardwareTier::A1},
                                                                           {"A2", HardwareTier::A2},
                                                                           {"A3", HardwareTier::A3},
                                                                           {"A4", HardwareTier::A4}}}) {
                const auto parsed_tier = config::parse_hardware_tier(tname);
                CHECK(parsed_tier.has_value() && *parsed_tier == expected_t &&
                      std::string_view(hardware_tier_name(*parsed_tier)) == tname);
            }
            CHECK(!config::parse_hardware_tier("A9").has_value());

            const SpecAmbiguity amb{"ISLWE-MONO-SPEC-3.0 (version 3.0.21)",
                                    "§1.1",
                                    "Test decision",
                                    {"Option A", "Option B"},
                                    {"Hash parity"}};
            const Error amb_err = make_spec_ambiguity_error(amb);
            CHECK(amb_err.kind == FailureKind::SpecAmbiguity);
            const std::string amb_json = spec_ambiguity_to_json(amb).to_canonical_json();
            CHECK(amb_json.find("\"spec_id\":\"ISLWE-MONO-SPEC-3.0 (version 3.0.21)\"") != std::string::npos);
            CHECK(amb_json.find("\"section_anchor\":\"§1.1\"") != std::string::npos);
            CHECK(amb_json.find("\"unresolved_decision\":\"Test decision\"") != std::string::npos);
            CHECK(amb_json.find("\"candidate_interpretations\":[\"Option A\",\"Option B\"]") != std::string::npos);
            CHECK(amb_json.find("\"invariants_at_risk\":[\"Hash parity\"]") != std::string::npos);

            {
                const auto sb_dir = std::filesystem::temp_directory_path() / "islwe_gate1_support_bundle";
                std::filesystem::remove_all(sb_dir);
                release_support::SupportBundleSpec spec_sb{};
                spec_sb.app_name = "islwe_tests";
                spec_sb.build_config = "Determinism";
                spec_sb.diagnostic_note = "gate_1";
                const auto sb_res = release_support::write_support_bundle(sb_dir, spec_sb);
                CHECK(sb_res.has_value());
                if (sb_res) {
                    std::ifstream ifs(*sb_res, std::ios::binary);
                    std::string body((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                    CHECK(body.find("\"maturity_stage\":\"SpecificationClosed\"") != std::string::npos);
                    CHECK(body.find("\"spec_version\":\"3.0.21\"") != std::string::npos);
                    CHECK(release_support::audit_manifest_integrity(*sb_res).ok);
                }
                std::filesystem::remove_all(sb_dir);
            }

            // MC/DC lookup table parity & integrity (§2.3)
            CHECK(tables::kDcMaskMaySplit[0] == 0u && tables::kDcMaskMaySplit[255] == 0u);
            CHECK(tables::kDcMaskMaySplit[0b00001001u] == 1u); // Opposite corners checkerboard on z=0 face
            CHECK(tables::kDcMaskComponentCount[0] == 0u && tables::kDcMaskComponentCount[1] == 1u);
            bool any_mc_nonzero = false;
            for (std::uint8_t b : tables::kMcDcTableBlake3)
                any_mc_nonzero |= (b != 0u);
            CHECK(any_mc_nonzero);

            // 64-sample Owen-scrambled blue noise & 16x16 tile permutation (§2.3)
            std::array<bool, 256> seen_rank{};
            for (std::size_t i = 0; i < 64u; ++i) {
                CHECK(tables::kOwenSobolBlueNoise64F[i][0] >= 0.0f && tables::kOwenSobolBlueNoise64F[i][0] < 1.0f);
                CHECK(tables::kOwenSobolBlueNoise64F[i][1] >= 0.0f && tables::kOwenSobolBlueNoise64F[i][1] < 1.0f);
            }
            for (std::uint8_t r : tables::kBlueNoiseTile16x16) {
                CHECK(!seen_rank[r]);
                seen_rank[r] = true;
            }

            // §15.2.2 72-direction HRTF FIR table & BLAKE3 digest verification
            const auto& hrtf = audio::default_hrtf_table();
            // Right azimuth (+90 deg -> ai=3) on horizon ring (ei=2, -12.5 deg): right ear (ch=1) tau < left ear (ch=0)
            // tau
            const std::size_t dir_right = 2u * 12u + 3u;
            const std::size_t dir_left = 2u * 12u + 9u;
            CHECK(hrtf.itd_samples[dir_right][1] < hrtf.itd_samples[dir_right][0]);
            CHECK(std::fabs(hrtf.itd_samples[dir_right][0] - hrtf.itd_samples[dir_left][1]) < 1e-4f);
            CHECK(std::fabs(hrtf.itd_samples[dir_right][0] - hrtf.itd_samples[dir_right][1]) <= 30.0f);
            double e0 = 0.0;
            for (int n = 0; n < 256; ++n) {
                CHECK(std::isfinite(hrtf.fir[2u * 12u + 0u][0][n]));
                e0 += static_cast<double>(hrtf.fir[2u * 12u + 0u][0][n]) *
                      static_cast<double>(hrtf.fir[2u * 12u + 0u][0][n]);
            }
            CHECK(e0 > 0.5 && e0 < 1.5);
            std::vector<std::uint8_t> hrtf_bytes;
            hrtf_bytes.reserve((72u * 2u * 256u + 72u * 2u) * 4u);
            for (int d = 0; d < 72; ++d)
                for (int ch = 0; ch < 2; ++ch)
                    for (int n = 0; n < 256; ++n)
                        append_u32_le(hrtf_bytes, std::bit_cast<std::uint32_t>(hrtf.fir[d][ch][n]));
            for (int d = 0; d < 72; ++d)
                for (int ch = 0; ch < 2; ++ch)
                    append_u32_le(hrtf_bytes, std::bit_cast<std::uint32_t>(hrtf.itd_samples[d][ch]));
            const auto expected_hrtf_digest = blake3_hash(hrtf_bytes);
            CHECK(std::memcmp(expected_hrtf_digest.data(), hrtf.digest_blake3, 32u) == 0);

#if defined(ISLWE_BUILD_DETERMINISM)
            CHECK(ISLWE_BUILD_DETERMINISM == 1);
            CHECK(is_deterministic_fp_env_active());
#endif
        }

        // 1.17 Part 3 Complete Conformance: FailureKind 0..13, Chronology, Verbatim StableIdV3,
        // JobSystem 2-Stage FP Commit, wide_divmod_s + WideInt128 LE, div_q16 RNE,
        // §3.6.1 Noise Keying, Strict JSON/TOML Bounds, and Config A0-A4 Hardening (§3.1-§3.6)
        {
            // §3.1 FailureKind exhaustive coverage & Result<T>
            static_assert(static_cast<std::uint8_t>(FailureKind::None) == 0u);
            static_assert(static_cast<std::uint8_t>(FailureKind::InputValidation) == 1u);
            static_assert(static_cast<std::uint8_t>(FailureKind::Overflow) == 2u);
            static_assert(static_cast<std::uint8_t>(FailureKind::ParserBound) == 3u);
            static_assert(static_cast<std::uint8_t>(FailureKind::Utf8Invalid) == 4u);
            static_assert(static_cast<std::uint8_t>(FailureKind::SchemaMismatch) == 5u);
            static_assert(static_cast<std::uint8_t>(FailureKind::ChecksumMismatch) == 6u);
            static_assert(static_cast<std::uint8_t>(FailureKind::Cancelled) == 7u);
            static_assert(static_cast<std::uint8_t>(FailureKind::ResourceExhausted) == 8u);
            static_assert(static_cast<std::uint8_t>(FailureKind::UnsatisfiableConstraint) == 9u);
            static_assert(static_cast<std::uint8_t>(FailureKind::StaleSnapshot) == 10u);
            static_assert(static_cast<std::uint8_t>(FailureKind::DeviceLost) == 11u);
            static_assert(static_cast<std::uint8_t>(FailureKind::SpecAmbiguity) == 12u);
            static_assert(static_cast<std::uint8_t>(FailureKind::InternalInvariant) == 13u);
            CHECK(Error{}.kind == FailureKind::InternalInvariant);
            Result<int> r_ok = 7;
            Result<int> r_err = std::unexpected(Error{FailureKind::Overflow, "OVF", "ovf"});
            CHECK(r_ok.has_value() && *r_ok == 7 && !r_err.has_value() && r_err.error().kind == FailureKind::Overflow);

            // §3.1 120 kHz chronology helpers
            const WorldTime t0{120'000LL};
            const WorldDuration d0{kPhysicsStepTicks60Hz};
            const WorldTime t1 = advance_world_time(t0, d0);
            CHECK(t1.ticks == 122'000LL && elapsed_world_duration(t0, t1) == d0);
            const GeologicAgeYears age{250LL};
            const EventId ev_id{StableId{1ull, 2ull}, StableId{3ull, 4ull}, 99ull};
            CHECK(age.years_before_present == 250LL && ev_id.sequence == 99ull);

            // §3.1 Verbatim derive_stable_id_v3 independent BLAKE3 preimage oracle & World::create registry
            {
                const WorldKey wk_v3 = derive_world_key(seed128_from_u64(0x1517E2026ull, 42ull));
                const std::array<std::uint8_t, 16> scope16{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
                const std::string_view tag = "ISLWE/UNIT/IDV3";
                const std::uint16_t kind_u16 = 0x1234u;
                const std::uint64_t ord = 0x0102030405060708ull;
                std::vector<std::uint8_t> pre;
                pre.insert(pre.end(), tag.begin(), tag.end());
                append_u16_le(pre, kind_u16);
                pre.insert(pre.end(), scope16.begin(), scope16.end());
                append_u64_le(pre, ord);
                append_u32_le(pre, 0u);
                const Blake3Hash expected_d = blake3_keyed_hash(wk_v3, pre);
                const StableId expected_sid{decode_u64_le(expected_d.data()), decode_u64_le(expected_d.data() + 8)};
                const StableId actual_sid = derive_stable_id_v3(wk_v3, tag, kind_u16, scope16, ord, nullptr);
                CHECK(actual_sid == expected_sid);

                const auto wr = config::resolve_rule_stack("default", seed128_from_u64(0x1517E2026ull, 42ull));
                CHECK(wr.has_value());
                const world::World ww = world::World::create(seed128_from_u64(0x1517E2026ull, 42ull), *wr);
                CHECK(ww.id_registry.size() >= 2u && ww.id_registry.find_digest(ww.Omega.world_id) != nullptr &&
                      ww.id_registry.find_digest(ww.Omega.branch_id) != nullptr);
            }

            // §3.1 2-stage JobSystem::parallel_for_deterministic FP guard in BOTH eval_fn & commit_fn across 1/2/4/8T
            {
                std::uint64_t ref_sum = 0ull;
                for (std::uint32_t tc : {1u, 2u, 4u, 8u}) {
                    JobSystem js(tc);
                    std::uint64_t sum = 0ull;
                    std::atomic<bool> fp_eval_ok{true};
                    bool fp_commit_ok = true;
                    (void)std::fesetround(FE_TOWARDZERO);
#if defined(_M_X64) || defined(__x86_64__)
                    const unsigned int saved_mxcsr = _mm_getcsr();
                    _mm_setcsr(saved_mxcsr | (1u << 15) | (1u << 6));
#elif defined(__aarch64__)
                    std::uint64_t saved_fpcr = 0;
                    __asm__ volatile("mrs %0, fpcr" : "=r"(saved_fpcr));
                    const std::uint64_t dirty_fpcr = saved_fpcr | (1ull << 24);
                    __asm__ volatile("msr fpcr, %0" ::"r"(dirty_fpcr));
#endif
                    js.parallel_for_deterministic(
                        32u,
                        [&](std::size_t idx) -> std::uint64_t {
                            if (!is_deterministic_fp_env_active()) fp_eval_ok.store(false, std::memory_order_relaxed);
                            return static_cast<std::uint64_t>(idx * 37u + 11u);
                        },
                        [&](std::size_t idx, std::uint64_t v) {
                            if (!is_deterministic_fp_env_active()) fp_commit_ok = false;
                            sum = sum * 1315423911ull + v + static_cast<std::uint64_t>(idx);
                        });
#if defined(_M_X64) || defined(__x86_64__)
                    _mm_setcsr(saved_mxcsr);
#elif defined(__aarch64__)
                    __asm__ volatile("msr fpcr, %0" ::"r"(saved_fpcr));
#endif
                    (void)std::fesetround(FE_TONEAREST);
                    CHECK(fp_eval_ok.load(std::memory_order_relaxed) && fp_commit_ok);
                    if (tc == 1u) {
                        ref_sum = sum;
                    } else {
                        CHECK(sum == ref_sum);
                    }
                }

                // 2.1-R3b: Every enqueue() task on a worker thread must enter/exit under ScopedDeterministicFp.
                // Poison both worker threads of a 2-worker pool behind a rendezvous, then verify both next tasks
                // observe a clean FE_TONEAREST / no-FTZ / no-DAZ / no-FZ environment.
                {
                    JobSystem js_enq(2u);
                    std::mutex b_mtx;
                    std::condition_variable b_cv;
                    int arrived_poison = 0;
                    for (int w = 0; w < 2; ++w) {
                        js_enq.enqueue([&]() {
                            {
                                std::unique_lock<std::mutex> lk(b_mtx);
                                if (++arrived_poison == 2) {
                                    b_cv.notify_all();
                                } else {
                                    b_cv.wait(lk, [&]() { return arrived_poison == 2; });
                                }
                            }
                            (void)std::fesetround(FE_TOWARDZERO);
#if defined(_M_X64) || defined(__x86_64__)
                            _mm_setcsr(_mm_getcsr() | (1u << 15) | (1u << 6));
#elif defined(__aarch64__)
                            std::uint64_t fpcr = 0;
                            __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
                            fpcr |= (1ull << 24);
                            __asm__ volatile("msr fpcr, %0" ::"r"(fpcr));
#endif
                        });
                    }
                    js_enq.wait_idle();
                    int arrived_probe = 0;
                    std::atomic<int> clean_count{0};
                    for (int w = 0; w < 2; ++w) {
                        js_enq.enqueue([&]() {
                            {
                                std::unique_lock<std::mutex> lk(b_mtx);
                                if (++arrived_probe == 2) {
                                    b_cv.notify_all();
                                } else {
                                    b_cv.wait(lk, [&]() { return arrived_probe == 2; });
                                }
                            }
                            if (is_deterministic_fp_env_active()) {
                                clean_count.fetch_add(1, std::memory_order_relaxed);
                            }
                        });
                    }
                    js_enq.wait_idle();
                    CHECK_MSG(clean_count.load(std::memory_order_relaxed) == 2,
                              "2.1-R3b: JobSystem::enqueue task leaked mutated FP state onto next worker task");
                }
            }

            // §3.2 Checked signed i64 wrappers, wide_divmod_s, and 16-byte LE WideInt128 serialization
            {
                std::int64_t out64 = 0;
                CHECK(checked_add_i64(100LL, 23LL, &out64) && out64 == 123LL);
                CHECK(!checked_add_i64(std::numeric_limits<std::int64_t>::max(), 1LL, &out64));
                CHECK(checked_sub_i64(50LL, 80LL, &out64) && out64 == -30LL);
                CHECK(!checked_sub_i64(std::numeric_limits<std::int64_t>::min(), 1LL, &out64));
                CHECK(checked_mul_i64(-12LL, 11LL, &out64) && out64 == -132LL);
                CHECK(!checked_mul_i64(1'000'000'000'000LL, 1'000'000'000LL, &out64));
                CHECK(checked_neg_i64(-99LL, &out64) && out64 == 99LL);
                CHECK(!checked_neg_i64(std::numeric_limits<std::int64_t>::min(), &out64));

                const auto zdiv = wide_divmod_s(wide_from_i64(42LL), wide_from_i64(0LL));
                CHECK(wide_is_zero(zdiv.quotient) && wide_is_zero(zdiv.remainder));

                const WideInt128 big_num = wide_mul_i64(-1'000'000'000'000LL, 3'000'000'000'000LL);
                const WideInt128 big_den = wide_from_i64(700'000'000LL);
                const auto dm_big = wide_divmod_s(big_num, big_den);
                CHECK(wide_add(wide_mul(dm_big.quotient, big_den), dm_big.remainder) == big_num);

                const WideInt128 i128_min{0ull, (1ull << 63)};
                const auto dm_min = wide_divmod_s(i128_min, wide_from_i64(-2LL));
                CHECK(!wide_is_neg(dm_min.quotient) && dm_min.quotient == (WideInt128{0ull, (1ull << 62)}) &&
                      wide_is_zero(dm_min.remainder));

                const WideInt128 w_ser{0x0123456789ABCDEFull, 0xFEDCBA9876543210ull};
                const auto bytes16 = wide128_to_le_bytes(w_ser);
                CHECK(bytes16[0] == 0xEFu && bytes16[7] == 0x01u && bytes16[8] == 0x10u && bytes16[15] == 0xFEu);
                CHECK(wide128_from_le_bytes(bytes16) == w_ser);
            }

            // §3.3 Single UnitRatioU16 type, mul_q16 slow path, and round-to-nearest-even div_q16
            {
                static_assert(std::is_same_v<islwe::UnitRatioU16, islwe::math::UnitRatioU16>);
                CHECK(std::abs(islwe::UnitRatioU16{65535u}.to_double() - 1.0) < 1e-12);
                // Slow path where |a|, |b| > 2^30 (e.g. 2^31 * 2^16 = 2^47 Q16 product = 2^31)
                const std::int64_t a_big = (1LL << 31);
                const std::int64_t b_big = 131072LL; // 2.0 in Q16.16
                CHECK(math::mul_q16(a_big, b_big) == (1LL << 32));
                // Round-to-nearest-even ties on div_q16((a << 16) / b):
                // 0.5 ULP with even quotient -> rounds to 0; 1.5 ULP with odd quotient -> rounds to 2
                CHECK(math::div_q16(1LL, 2LL * 65536LL) == 0LL);
                CHECK(math::div_q16(3LL, 2LL * 65536LL) == 2LL);
                CHECK(math::div_q16(-1LL, 2LL * 65536LL) == 0LL);
                CHECK(math::div_q16(-3LL, 2LL * 65536LL) == -2LL);
                CHECK(math::div_q16(3LL * 65536LL, 2LL * 65536LL) == 98304LL);
                CHECK(math::div_q16(100LL, 0LL) == 0x7FFFFFFFLL && math::div_q16(-100LL, 0LL) == -0x7FFFFFFFLL);
            }

            // §3.6.1 Noise keying via full 32B WorldKey + "ISLWE/NOISE"
            {
                WorldKey wk_a = derive_world_key(seed128_from_u64(777ull, 888ull));
                WorldKey wk_b = wk_a;
                wk_b[31] ^= 0x80u; // Flip ONLY high byte outside [0..7]
                const Vec3Mm p{12'345LL, -6'789LL, 43'210LL};
                const auto ga = math::grad_noise3_q16(wk_a, 13u, p, 32'768LL);
                const auto gb = math::grad_noise3_q16(wk_b, 13u, p, 32'768LL);
                const auto va = math::value_noise3_q16(wk_a, 13u, p, 32'768LL);
                const auto vb = math::value_noise3_q16(wk_b, 13u, p, 32'768LL);
                const auto fa = math::fbm_gradient_noise3(wk_a, 13u, p, 65'536LL, 4);
                const auto fb = math::fbm_gradient_noise3(wk_b, 13u, p, 65'536LL, 4);
                const auto wa = math::worley3_q16(wk_a, 13u, p, 32'768LL);
                const auto wb = math::worley3_q16(wk_b, 13u, p, 32'768LL);
                CHECK(ga.value_q16 != gb.value_q16 || ga.dx_q16 != gb.dx_q16);
                CHECK(va != vb);
                CHECK(fa != fb);
                CHECK(wa.cell_hash != wb.cell_hash || wa.f1_q16 != wb.f1_q16);

                // 3.6-R5: Independent 27-neighbor [-1,+1]^3 Worley oracle verifying [8192, 57344] jitter,
                // isqrt64(best1_sq), positive f2_minus_f1_q16, cell_hash == h[3], and strict neighbor-cell win.
                const std::int64_t w_cell = 65'536LL;
                const PhiloxKey w_pk = derive_philox_stream(wk_a, "ISLWE/NOISE", {}, 29ull).key;
                bool saw_neighbor_win = false;
                bool saw_pos_f2_minus_f1 = false;
                bool oracle_all_ok = true;
                for (const Vec3Mm wp :
                     {Vec3Mm{1'000, 2'000, 3'000}, Vec3Mm{64'000, 1'000, 64'000}, Vec3Mm{-1'000, -1'000, -1'000},
                      Vec3Mm{32'768, 32'768, 32'768}, Vec3Mm{65'535, 65'535, 65'535}, Vec3Mm{0, 0, 0}}) {
                    const std::int64_t cx = floor_div(wp.x, w_cell);
                    const std::int64_t cy = floor_div(wp.y, w_cell);
                    const std::int64_t cz = floor_div(wp.z, w_cell);
                    const std::int64_t fx = floor_mod(wp.x, w_cell);
                    const std::int64_t fy = floor_mod(wp.y, w_cell);
                    const std::int64_t fz = floor_mod(wp.z, w_cell);
                    std::uint64_t b1 = ~0ull;
                    std::uint64_t b2 = ~0ull;
                    std::uint32_t bh = 0u;
                    int win_dx = 0, win_dy = 0, win_dz = 0;
                    for (int dz = -1; dz <= 1; ++dz) {
                        for (int dy = -1; dy <= 1; ++dy) {
                            for (int dx = -1; dx <= 1; ++dx) {
                                const auto h = math::detail::noise_lattice_hash(w_pk, cx + dx, cy + dy, cz + dz);
                                const std::int64_t jx =
                                    8192LL + static_cast<std::int64_t>((h[0] >> 16) * 49152ull / 65536ull);
                                const std::int64_t jy =
                                    8192LL + static_cast<std::int64_t>((h[1] >> 16) * 49152ull / 65536ull);
                                const std::int64_t jz =
                                    8192LL + static_cast<std::int64_t>((h[2] >> 16) * 49152ull / 65536ull);
                                if (jx < 8192LL || jx > 57344LL || jy < 8192LL || jy > 57344LL || jz < 8192LL ||
                                    jz > 57344LL) {
                                    oracle_all_ok = false;
                                }
                                const std::int64_t ddx = static_cast<std::int64_t>(dx) * 65536LL + jx - fx;
                                const std::int64_t ddy = static_cast<std::int64_t>(dy) * 65536LL + jy - fy;
                                const std::int64_t ddz = static_cast<std::int64_t>(dz) * 65536LL + jz - fz;
                                const std::uint64_t dsq = static_cast<std::uint64_t>(ddx * ddx) +
                                                          static_cast<std::uint64_t>(ddy * ddy) +
                                                          static_cast<std::uint64_t>(ddz * ddz);
                                if (dsq < b1) {
                                    b2 = b1;
                                    b1 = dsq;
                                    bh = h[3];
                                    win_dx = dx;
                                    win_dy = dy;
                                    win_dz = dz;
                                } else if (dsq < b2) {
                                    b2 = dsq;
                                }
                            }
                        }
                    }
                    const std::int64_t ef1 = static_cast<std::int64_t>(isqrt64(b1));
                    const std::int64_t ef2 = static_cast<std::int64_t>(isqrt64(b2));
                    const auto got = math::worley3_q16(wk_a, 29u, wp, w_cell);
                    if (got.f1_q16 != ef1 || got.f2_minus_f1_q16 != (ef2 - ef1) || got.cell_hash != bh) {
                        oracle_all_ok = false;
                    }
                    if (win_dx != 0 || win_dy != 0 || win_dz != 0) saw_neighbor_win = true;
                    if (got.f2_minus_f1_q16 > 0LL) saw_pos_f2_minus_f1 = true;
                }
                CHECK_MSG(oracle_all_ok, "3.6-R5: worley3_q16 diverged from 27-neighbor oracle");
                CHECK_MSG(saw_neighbor_win, "3.6-R5: expected at least one probe to pick a strict neighbor cell");
                CHECK_MSG(saw_pos_f2_minus_f1, "3.6-R5: expected positive f2_minus_f1_q16");
            }

            // §3.6.2 Strict ParserLimits, malformed UTF-8 / unpaired surrogates, '/' non-escaping, strict TOML
            {
                ParserLimits lim{};
                CHECK(lim.max_file_bytes == (16ull << 30) && lim.max_record_raw_bytes == (64u << 20) &&
                      lim.max_tx_raw_bytes == (256u << 20) && lim.max_decompression_ratio == 64u &&
                      lim.max_directory_entries == 262'144u);

                ParserLimits tight{};
                tight.max_json_depth = 2u;
                tight.max_json_bytes = 24u;
                const auto d_err = parse_json("{\"a\":{\"b\":{\"c\":1}}}", tight);
                CHECK(!d_err.has_value() && d_err.error().kind == FailureKind::ParserBound);
                const auto b_err = parse_json("{\"long_key_exceeding_bytes\":1}", tight);
                CHECK(!b_err.has_value() && b_err.error().kind == FailureKind::ParserBound);

                const std::string bad_utf8("\xF4\x90\x80\x80", 4); // > U+10FFFF
                const auto u1 = parse_json("\"" + bad_utf8 + "\"");
                CHECK(!u1.has_value() && u1.error().kind == FailureKind::Utf8Invalid);
                const auto u2 = parse_json("\"\\uD800\"");
                CHECK(!u2.has_value() && u2.error().kind == FailureKind::Utf8Invalid);
                const auto u3 = parse_json("{\"x\":1.5}");
                CHECK(!u3.has_value() && u3.error().kind == FailureKind::SchemaMismatch);

                JsonValue j_slash = JsonValue::object();
                j_slash["path"] = "a/b";
                CHECK(j_slash.to_canonical_json() == "{\"path\":\"a/b\"}");

                CHECK(!parse_toml("[sec]\na = 1\na = 2\n").has_value());
                const auto t_esc = parse_toml("[presentation]\nlocale = \"en\"\naudio_device = \"hw\\\"0\\\"\"\n");
                CHECK(t_esc.has_value() && t_esc->at("presentation.audio_device").as_string() == "hw\"0\"");
                CHECK(!parse_toml("[presentation]\nlocale = \"bad\\q\"\n").has_value());
            }

            // §3.6.2 Disjoint hashes across A0..A4 hardware tiers / upscaler / audio_device & strict TOML overrides
            {
                const Seed128 ts3 = seed128_from_u64(42ull, 99ull);
                auto st = *config::resolve_rule_stack("default", ts3);
                CHECK(st.identity.generator_epoch == 4u);
                const auto id0 = st.identity_hash;
                const auto gp0 = st.gameplay_hash;
                const auto pr0 = st.presentation_hash;

                for (HardwareTier ht :
                     {HardwareTier::A0, HardwareTier::A1, HardwareTier::A2, HardwareTier::A3, HardwareTier::A4}) {
                    const auto b = hardware_tier_budget(ht);
                    config::apply_hardware_tier(st, ht);
                    CHECK(st.identity_hash == id0 && st.gameplay_hash == gp0);
                    CHECK(st.presentation.hardware_tier == ht &&
                          st.presentation.max_cached_chunk_meshes == b.max_cached_chunk_meshes &&
                          st.presentation.max_cached_chunk_plans == b.max_cached_chunk_plans &&
                          st.presentation.render_scale_q8 ==
                              ((ht == HardwareTier::A3) ? b.min_scale_q8 : b.max_scale_q8));
                }
                CHECK(st.presentation_hash != pr0);

                const auto pr_before = st.presentation_hash;
                CHECK(config::apply_rule_overrides_toml(
                          st, "[presentation]\nupscaler = \"fsr\"\naudio_device = \"sdl3_null\"\nrender_scale_q8 = "
                              "200\n")
                          .has_value());
                CHECK(st.identity_hash == id0 && st.gameplay_hash == gp0 && st.presentation_hash != pr_before);
                CHECK(st.presentation.upscaler == "fsr" && st.presentation.audio_device == "sdl3_null" &&
                      st.presentation.render_scale_q8 == 200u);

                // Strict fail-closed TOML rejections
                CHECK(!config::apply_rule_overrides_toml(st, "[presentation]\nunknown_key = 1\n").has_value());
                CHECK(!config::apply_rule_overrides_toml(st, "[presentation]\nlocale = \"de\"\n").has_value());
                CHECK(!config::apply_rule_overrides_toml(st, "[presentation]\nhardware_tier = \"A9\"\n").has_value());
                CHECK(!config::apply_rule_overrides_toml(st, "[presentation]\nupscaler = \"magic\"\n").has_value());
                CHECK(!config::apply_rule_overrides_toml(st, "[identity]\nhistory_years = \"bad\"\n").has_value());
            }

            // §16.4 Gate 1: Exact 256-bit orient3d_mm predicate + SoS tie-break inside Gate 1
            {
                constexpr std::int64_t kHuge = 1'000'000'000'000'000LL; // 10^15 mm (> 2^49, exceeds double exactness)
                const Vec3Mm oa{0LL, 0LL, 0LL};
                const Vec3Mm ob{kHuge, 0LL, 0LL};
                const Vec3Mm oc{0LL, kHuge, 0LL};
                CHECK(math::orient3d_mm(oa, ob, oc, Vec3Mm{kHuge / 2LL, kHuge / 2LL, 1LL}) == 1);
                CHECK(math::orient3d_mm(oa, ob, oc, Vec3Mm{kHuge / 2LL, kHuge / 2LL, -1LL}) == -1);
                CHECK(math::orient3d_mm(oa, ob, oc, Vec3Mm{kHuge / 2LL, kHuge / 2LL, 0LL}) == 0);

                // Near-coplanar point where double arithmetic underflows catastrophic cancellation:
                const Vec3Mm q0{0LL, 0LL, 0LL};
                const Vec3Mm q1{100'000'000LL, 1LL, 0LL};
                const Vec3Mm q2{0LL, 100'000'000LL, 0LL};
                const Vec3Mm q3_pos{100'000'000LL, 100'000'000LL, 1LL};
                const Vec3Mm q3_cop{100'000'000LL, 100'000'000LL, 0LL};
                CHECK(math::orient3d_mm(q0, q1, q2, q3_pos) == 1);
                CHECK(math::orient3d_mm(q0, q1, q2, q3_cop) == 0);

                const StableId s0{101ull, 0ull}, s1{202ull, 0ull}, s2{303ull, 0ull}, s3{404ull, 0ull};
                const int sos_ab =
                    math::orient3d_sos_mm(oa, s0, ob, s1, oc, s2, Vec3Mm{kHuge / 2LL, kHuge / 2LL, 0LL}, s3);
                const int sos_ba =
                    math::orient3d_sos_mm(ob, s1, oa, s0, oc, s2, Vec3Mm{kHuge / 2LL, kHuge / 2LL, 0LL}, s3);
                CHECK(sos_ab != 0 && sos_ab == -sos_ba);
            }
        }
    }
}

} // namespace islwe::tests
