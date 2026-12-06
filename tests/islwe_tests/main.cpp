#include "infinite_world.hpp"

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/job_system.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"
#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/hydrology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/geometry/sparse_volume.hpp"
#include "islwe/geometry/surface_nets.hpp"
#include "islwe/math/fixed_point.hpp"
#include "islwe/math/noise.hpp"
#include "islwe/math/predicates.hpp"
#include "islwe/media/audio_synth.hpp"
#include "islwe/media/geometry_assets.hpp"
#include "islwe/media/materials.hpp"
#include "islwe/media/voice_klatt.hpp"
#include "islwe/navigation/navigation.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/persistence/lz_block.hpp"
#include "islwe/physics/physics.hpp"
#ifndef ISLWE_HEADLESS_ONLY
#include "islwe/render/renderer.hpp"
#include "islwe/ui/immediate_deck.hpp"
#endif
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/text/text_shaper.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/mod_sandbox.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace {

int g_assertions = 0;
int g_failures = 0;

void check_impl(bool cond, const char* expr, int line, const std::string& detail = {}) {
    ++g_assertions;
    if (!cond) {
        ++g_failures;
        std::cerr << "[FAIL] line " << line << ": " << expr;
        if (!detail.empty()) std::cerr << " (" << detail << ")";
        std::cerr << "\n";
    }
}

#define CHECK(expr) check_impl(static_cast<bool>(expr), #expr, __LINE__)
#define CHECK_MSG(expr, msg) check_impl(static_cast<bool>(expr), #expr, __LINE__, (msg))

using namespace islwe;

// =============================================================================
// GATE 1: Cryptographic, PRNG, Fixed-Point Transcendentals, UTF-8, JSON, Config
// =============================================================================
void gate_1_crypto_math_config() {
    std::cout << "[Gate 1] Cryptographic, PRNG & Fixed-Point Transcendental Oracles...\n";

    // 1.1 CRC-32C exact oracle (§3.4.1, §20.1)
    CHECK(crc32c_str("123456789") == 0xE3069283u);
    CHECK(crc32c_str("") == 0x00000000u);

    // 1.2 BLAKE3-256 exact empty oracle + multi-chunk (> 2048 B) + keyed + derive_key (§3.4.2, §20.1)
    CHECK(hex_encode(blake3_hash("")) ==
          "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262");

    // Official BLAKE3 sequential input vectors (byte[i] = i % 251)
    auto make_b3_seq = [](std::size_t n) {
        std::vector<std::uint8_t> v(n);
        for (std::size_t i = 0; i < n; ++i) v[i] = static_cast<std::uint8_t>(i % 251u);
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
    CHECK(math::atan2_q16(std::numeric_limits<std::int64_t>::min(),
                          std::numeric_limits<std::int64_t>::min()) == -154415);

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
    CHECK(parsed_bind->key_forward == 'I' && parsed_bind->key_jump == 0x20 && parsed_bind->toggle_crouch && parsed_bind->toggle_sprint);
    CHECK(!config::parse_input_bindings_json(R"({"key_forward":999})").has_value());

    rs.presentation.bindings = *parsed_bind;
    rs.presentation.ui_scale_q8 = 448u;     // 1.75x UI scale
    rs.presentation.locale = "ar";          // Arabic RTL locale
    rs.presentation.flicker_cap_u16 = 2621u;// 4.0% <= 8.0% photophobia cap
    config::recompute_hashes(rs);
    CHECK(rs.identity_hash == id_h0);
    CHECK(rs.gameplay_hash == gp_h0);
    CHECK(rs.presentation_hash != pr_ultra);
}

// =============================================================================
// GATE 2: Power-of-Two 3D Spatial Hierarchy & Exact 256-Bit Predicates
// =============================================================================
void gate_2_spatial_and_predicates() {
    std::cout << "[Gate 2] Power-of-Two 3D Spatial Hierarchy & Exact 256-Bit Predicates...\n";

    static_assert(kMacroExtentMm == 32768LL * kChunkExtentMm);
    static_assert(kCellExtentMm == 2 * kChunkExtentMm);
    static_assert(kChunkExtentMm == 32 * kSurfaceNetCellMm);
    static_assert(kChunkExtentMm == 16 * kBrickExtentMm);
    static_assert(kBrickExtentMm == 16 * kBrickVoxelMm);

    // Negative floor_div / floor_mod carry-borrow
    CHECK(floor_div(-1LL, 65536LL) == -1LL);
    CHECK(floor_mod(-1LL, 65536LL) == 65535LL);
    CHECK(floor_div(-65536LL, 65536LL) == -1LL);
    CHECK(floor_mod(-65536LL, 65536LL) == 0LL);

    // WorldPosition carry-borrow across MacroCoord boundary
    WorldPosition origin{};
    const auto step_neg = offset_world_position(origin, Vec3Mm{-1, -1, -1});
    CHECK(step_neg.has_value());
    CHECK(step_neg->macro == (MacroCoord{-1, -1, -1}));
    CHECK(step_neg->cell == (CellCoord{kCellsPerMacroAxis - 1, kCellsPerMacroAxis - 1, kCellsPerMacroAxis - 1}));
    CHECK(step_neg->local_mm == (LocalMillimeters{kCellExtentMm - 1, kCellExtentMm - 1, kCellExtentMm - 1}));
    const auto back = offset_world_position(*step_neg, Vec3Mm{1, 1, 1});
    CHECK(back.has_value() && *back == origin);

    // Exact integer chunk_to_world_center for negative vertical chunk cy = -3
    const auto c_neg = chunk_to_world_center(MacroCoord{0, 0, 0}, ChunkCoord3D{0, -3, -1});
    CHECK(c_neg.has_value());
    Vec3Mm c_mm{};
    CHECK(world_position_to_mm(*c_neg, &c_mm));
    CHECK(c_mm.x == 16'384LL);
    CHECK(c_mm.y == -3LL * kChunkExtentMm + 16'384LL);
    CHECK(c_mm.z == -1LL * kChunkExtentMm + 16'384LL);

    // 3D (X, Y, Z) floating-origin rebasing
    ChunkCoord3D oc{0, 0, 0};
    double lx = 34.0, ly = -2.5, lz = -33.0;
    const auto reb = rebase_origin(oc, lx, ly, lz);
    CHECK(reb.rebased);
    CHECK(oc == (ChunkCoord3D{1, -1, -2}));
    CHECK(lx >= 0.0 && lx < 32.768);
    CHECK(ly >= 0.0 && ly < 32.768);
    CHECK(lz >= 0.0 && lz < 32.768);

    // Exact orient2d_mm & 256-bit orient3d_mm (including huge coordinates breaking IEEE double!)
    CHECK(math::orient2d_mm(0, 0, 10, 0, 5, 5) == 1);
    CHECK(math::orient2d_mm(0, 0, 10, 0, 5, -5) == -1);
    CHECK(math::orient2d_mm(0, 0, 10, 0, 5, 0) == 0);

    // Adversarial huge-coordinate nearly-coplanar test (double has only 53 bits, loses 1 mm perturbation at 10^15!)
    const std::int64_t B = 1'000'000'000'000LL; // 10^12 mm (det ~ 10^36 -> needs > 120 bits!)
    const Vec3Mm a{0, 0, 0};
    const Vec3Mm b{B, 0, 0};
    const Vec3Mm c{0, B, 0};
    CHECK(math::orient3d_mm(a, b, c, Vec3Mm{B / 2, B / 2, 1}) == 1);
    CHECK(math::orient3d_mm(a, b, c, Vec3Mm{B / 2, B / 2, -1}) == -1);
    CHECK(math::orient3d_mm(a, b, c, Vec3Mm{B / 2, B / 2, 0}) == 0);
}

// =============================================================================
// GATE 3: True 3D Volumetric SDF, 6-Face Surface Nets & Proven Z^3 Portal Lattice
// =============================================================================
void gate_3_sdf_surfacenets_portal_lattice() {
    std::cout << "[Gate 3] True 3D Volumetric SDF, 6-Face Surface Nets & Z^3 Portal Lattice...\n";

    // 3.1 SdfGraph AABB pruning & SweepSegFrame precomputation
    geometry::SdfGraph g;
    const auto s1 = g.add_sphere(Vec3Mm{0, 0, 0}, 3000);
    const auto s2 = g.add_sphere(Vec3Mm{50'000, 0, 0}, 3000);
    const auto s3 = g.add_sphere(Vec3Mm{100'000, 50'000, 0}, 3000);
    const std::array<Vec3Mm, 3> pts = {Vec3Mm{0, 0, 0}, Vec3Mm{4000, 1000, 0}, Vec3Mm{8000, 1000, 3000}};
    const std::array<std::int32_t, 3> rads = {2000, 2200, 2000};
    const auto sw = g.add_sweep(pts, rads, geometry::PassageProfile::Keyhole, true, -1000);
    CHECK(g.sweep_frame_count() == 8u); // 2 cubic B-spline segments * 4 precomputed Bishop sub-frames (§4.2)
    auto u = g.add_union(g.add_union(s1, s2), g.add_union(s3, sw));
    std::uint64_t pruned = 0;
    const std::int64_t d_near_s1 = g.evaluate_mm(u, Vec3Mm{100, 0, 0}, nullptr, &pruned);
    CHECK(d_near_s1 < 0);
    CHECK(pruned > 0); // Far spheres pruned via AABB lower bound!

    // 3.2 SparseChunkVolume zero-alloc unmodified bricks + CarveSphere edit delta
    geometry::SparseChunkVolume vol;
    CHECK(vol.materialized_brick_count() == 0u);
    geometry::SdfEditDelta ed{};
    ed.kind = geometry::SdfEditKind::CarveSphere;
    ed.local_center_mm = Vec3Mm{5000, 5000, 5000};
    ed.radius_mm = 600;
    vol.apply_edit(ed, [](Vec3Mm) { return 4000LL; });
    CHECK(vol.materialized_brick_count() >= 1u && vol.materialized_brick_count() <= 8u);
    CHECK(vol.sample_mm(Vec3Mm{5000, 5000, 5000}, 4000LL) < 0);
    CHECK(vol.sample_mm(Vec3Mm{28000, 28000, 28000}, 4000LL) == 4000LL);

    // 3.3 True 3D Volumetric SDF at negative depths cy = -1, -3, -10 & vertical shaft (0,0,0)<->(0,-1,0)
    const Seed128 seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
    runtime::InfiniteWorldStreamer streamer(seed, 0u);

    for (std::int64_t cy : {std::int64_t{-1}, std::int64_t{-3}, std::int64_t{-10}}) {
        const auto plan = streamer.ensure_plan(0, cy, 0);
        // Walkable interior above floor_y must be open void (d < -2.0 m); below floor must be solid (d > 0)
        const std::int64_t hub_x_mm = static_cast<std::int64_t>(std::llround(plan->hub_cx * 1000.0));
        const std::int64_t hub_z_mm = static_cast<std::int64_t>(std::llround(plan->hub_cz * 1000.0));
        const std::int64_t open_y_mm = static_cast<std::int64_t>(std::llround((plan->floor_y + 2.5f) * 1000.0));
        const std::int64_t solid_y_mm = static_cast<std::int64_t>(std::llround((plan->floor_y - 2.0f) * 1000.0));
        const float d_open = streamer.eval_world_sdf_global_mm(Vec3Mm{hub_x_mm, open_y_mm, hub_z_mm});
        const float d_solid = streamer.eval_world_sdf_global_mm(Vec3Mm{hub_x_mm, solid_y_mm, hub_z_mm});
        CHECK_MSG(d_open < -1.5f, "cy=" + std::to_string(cy) + " d_open=" + std::to_string(d_open));
        CHECK_MSG(d_solid > 0.5f, "cy=" + std::to_string(cy) + " d_solid=" + std::to_string(d_solid));
    }

    // Verify vertical shaft punches cleanly through y = 0 between (0,0,0) and (0,-1,0)
    const auto p000 = streamer.ensure_plan(0, 0, 0);
    CHECK(p000->portal_down);
    const auto pd = generation::speleogenesis::compute_shared_portal_3d(streamer.world_key(), 0, 0, 0, 1);
    CHECK(pd.open);
    // Walk down along shaft axis from y = +12m down through y = 0m to y = -18m: must stay strictly open void!
    for (int ym = -16; ym <= 12; ym += 2) {
        const float d_shaft = streamer.eval_world_sdf_global_mm(
            Vec3Mm{pd.offset_u_mm, static_cast<std::int64_t>(ym) * 1000LL, pd.offset_v_mm});
        CHECK_MSG(d_shaft < -0.5f, "shaft blocked at y=" + std::to_string(ym) + " d=" + std::to_string(d_shaft));
    }

    // 3.4 Extract 3D neighbor chunks (0,0,0), (1,0,0), (0,-1,0), (0,0,1) & assert ZERO boundary cracks (< 1e-6 m)!
    auto extract_raw_sn = [&](ChunkCoord3D c) {
        const Vec3Mm origin_mm{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
        std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> nb{};
        int idx = 0;
        for (std::int64_t dz = -1; dz <= 1; ++dz)
            for (std::int64_t dy = -1; dy <= 1; ++dy)
                for (std::int64_t dx = -1; dx <= 1; ++dx)
                    nb[static_cast<std::size_t>(idx++)] = streamer.ensure_plan(c.x + dx, c.y + dy, c.z + dz);

        return geometry::extract_chunk_surface(c, origin_mm, 0u, [&](Vec3Mm g_mm) -> float {
            return streamer.eval_world_sdf_3d(static_cast<double>(g_mm.x) * 0.001,
                                              static_cast<double>(g_mm.y) * 0.001,
                                              static_cast<double>(g_mm.z) * 0.001, nb);
        });
    };

    const auto m000 = extract_raw_sn(ChunkCoord3D{0, 0, 0});
    const auto m100 = extract_raw_sn(ChunkCoord3D{1, 0, 0});
    const auto m0m10 = extract_raw_sn(ChunkCoord3D{0, -1, 0});
    const auto m001 = extract_raw_sn(ChunkCoord3D{0, 0, 1});

    CHECK(!m000.vertices.empty() && !m000.indices.empty());
    CHECK(!m100.vertices.empty() && !m0m10.vertices.empty() && !m001.vertices.empty());

    // Verify unit-length smooth normals on all extracted vertices
    for (const auto& v : m000.vertices) {
        const float nl = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
        CHECK(std::fabs(nl - 1.0f) < 1e-3f);
        CHECK(v.ao >= 0.179f && v.ao <= 1.001f);
    }

    // Check boundary vertex seam match (< 1e-6 m) across +X, -Y, +Z!
    // Shared halo cell on +X seam: in A=(0,0,0), x in [31.744, 32.768] (cell x=32);
    // in B=(1,0,0), x in [-1.024, 0.0] (cell x=0), whose global x = 32.768 + b.x.
    auto check_seam = [&](const geometry::SurfaceNetMesh& a, const geometry::SurfaceNetMesh& b,
                          int axis, double b_shift_m, const char* label) {
        constexpr double kChunkM = 32.768;
        int matched = 0;
        double worst_err = 0.0;
        for (const auto& va : a.vertices) {
            const double ga[3] = {
                static_cast<double>(std::llround(static_cast<double>(va.x) * 1000.0)) * 0.001,
                static_cast<double>(std::llround(static_cast<double>(va.y) * 1000.0)) * 0.001,
                static_cast<double>(std::llround(static_cast<double>(va.z) * 1000.0)) * 0.001
            };
            const double coord = ga[axis];
            // Select vertices inside the 1-cell halo slab adjacent to B
            const bool on_seam = (b_shift_m > 0.0)
                ? (coord >= kChunkM - 1.0241 && coord <= kChunkM + 0.0001)
                : (coord >= -1.0241 && coord <= 0.0001);
            // Keep strictly interior on the other two axes [0, 32.768]
            bool inside_other = true;
            for (int k = 0; k < 3; ++k) {
                if (k != axis && (ga[k] < 0.0 || ga[k] > kChunkM)) inside_other = false;
            }
            if (!on_seam || !inside_other) continue;

            double best_d = 1e9;
            for (const auto& vb : b.vertices) {
                double gb[3] = {
                    static_cast<double>(std::llround(static_cast<double>(vb.x) * 1000.0)) * 0.001,
                    static_cast<double>(std::llround(static_cast<double>(vb.y) * 1000.0)) * 0.001,
                    static_cast<double>(std::llround(static_cast<double>(vb.z) * 1000.0)) * 0.001
                };
                gb[axis] += b_shift_m;
                const double dx = ga[0] - gb[0];
                const double dy = ga[1] - gb[1];
                const double dz = ga[2] - gb[2];
                const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d < best_d) best_d = d;
            }
            worst_err = std::max(worst_err, best_d);
            ++matched;
        }
        CHECK_MSG(matched > 0, std::string(label) + " seam had 0 shared vertices");
        CHECK_MSG(worst_err < 1e-6, std::string(label) + " worst seam crack=" + std::to_string(worst_err));
    };

    const auto m00m1 = extract_raw_sn(ChunkCoord3D{0, 0, -1});
    check_seam(m000, m100,  0, +32.768, "+X seam (0,0,0)<->(1,0,0)");
    check_seam(m000, m0m10, 1, -32.768, "-Y seam (0,0,0)<->(0,-1,0)");
    check_seam(m000, m001,  2, +32.768, "+Z seam (0,0,0)<->(0,0,1)");
    check_seam(m000, m00m1, 2, -32.768, "-Z seam (0,0,0)<->(0,0,-1)");

    // 3.5 Proven Z^3 Spanning Portal Lattice BFS Gate (§7.3, §20.1 Gate 3)
    {
        std::set<ChunkCoord3D> visited;
        std::queue<ChunkCoord3D> q;
        q.push(ChunkCoord3D{0, 0, 0});
        visited.insert(ChunkCoord3D{0, 0, 0});
        while (!q.empty()) {
            const ChunkCoord3D c = q.front();
            q.pop();
            auto try_step = [&](ChunkCoord3D nxt, std::int64_t ix, std::int64_t iy, std::int64_t iz, int axis) {
                if (nxt.x < -6 || nxt.x > 6 || nxt.y < -6 || nxt.y > 6 || nxt.z < -6 || nxt.z > 6) return;
                if (visited.count(nxt)) return;
                if (generation::speleogenesis::is_forced_spanning_portal_3d(ix, iy, iz, axis)) {
                    visited.insert(nxt);
                    q.push(nxt);
                }
            };
            try_step({c.x - 1, c.y, c.z}, c.x, c.y, c.z, 0);
            try_step({c.x + 1, c.y, c.z}, c.x + 1, c.y, c.z, 0);
            try_step({c.x, c.y - 1, c.z}, c.x, c.y, c.z, 1);
            try_step({c.x, c.y + 1, c.z}, c.x, c.y + 1, c.z, 1);
            try_step({c.x, c.y, c.z - 1}, c.x, c.y, c.z, 2);
            try_step({c.x, c.y, c.z + 1}, c.x, c.y, c.z + 1, 2);
        }
        int reached_5 = 0;
        for (int z = -5; z <= 5; ++z)
            for (int y = -5; y <= 5; ++y)
                for (int x = -5; x <= 5; ++x)
                    if (visited.count(ChunkCoord3D{x, y, z})) ++reached_5;
        CHECK_MSG(reached_5 == 1331, "3D BFS reached " + std::to_string(reached_5) + "/1331");

        // Every horizontal plane cy in [-5, 5] (both even & odd!) reaches 121/121 via horizontal portals ONLY!
        for (int cy = -5; cy <= 5; ++cy) {
            std::set<std::pair<int, int>> hv;
            std::queue<std::pair<int, int>> hq;
            hq.push({0, 0});
            hv.insert({0, 0});
            while (!hq.empty()) {
                const auto [x, z] = hq.front();
                hq.pop();
                auto try_h = [&](int nx, int nz, int ix, int iz, int axis) {
                    if (nx < -6 || nx > 6 || nz < -6 || nz > 6) return;
                    if (hv.count({nx, nz})) return;
                    if (generation::speleogenesis::is_forced_spanning_portal_3d(ix, cy, iz, axis)) {
                        hv.insert({nx, nz});
                        hq.push({nx, nz});
                    }
                };
                try_h(x - 1, z, x, z, 0);
                try_h(x + 1, z, x + 1, z, 0);
                try_h(x, z - 1, x, z, 2);
                try_h(x, z + 1, x, z + 1, 2);
            }
            int reached_plane = 0;
            for (int z = -5; z <= 5; ++z)
                for (int x = -5; x <= 5; ++x)
                    if (hv.count({x, z})) ++reached_plane;
            CHECK_MSG(reached_plane == 121, "plane cy=" + std::to_string(cy) + " reached " + std::to_string(reached_plane) + "/121");
        }
    }

    // 3.6 Walkable Helical Spiral Ramp Z-Level Interconnection Verification
    {
        const auto p_up = streamer.ensure_plan(0, 0, 0);
        const auto p_dn = streamer.ensure_plan(0, -1, 0);
        CHECK(!p_up->spiral_ramps.empty());
        CHECK(!p_dn->spiral_ramps.empty());
        auto check_ramp_walkable = [&](const runtime::ChunkPlan& plan, const char* tag) {
            int checked_segs = 0;
            for (const auto& ramp : plan.spiral_ramps) {
                const float mx = 0.5f * (ramp.ax + ramp.bx);
                const float mz = 0.5f * (ramp.az + ramp.bz);
                const float mfl = 0.5f * (ramp.floor_a + ramp.floor_b);
                const float d_head = streamer.eval_world_sdf_global_mm(Vec3Mm{
                    static_cast<std::int64_t>(std::llround(mx * 1000.0)),
                    static_cast<std::int64_t>(std::llround((mfl + 1.50f) * 1000.0)),
                    static_cast<std::int64_t>(std::llround(mz * 1000.0))});
                const float d_floor = streamer.eval_world_sdf_global_mm(Vec3Mm{
                    static_cast<std::int64_t>(std::llround(mx * 1000.0)),
                    static_cast<std::int64_t>(std::llround((mfl - 0.85f) * 1000.0)),
                    static_cast<std::int64_t>(std::llround(mz * 1000.0))});
                CHECK_MSG(d_head < -0.45f, std::string(tag) + " ramp headroom blocked d=" + std::to_string(d_head));
                CHECK_MSG(d_floor > 0.05f, std::string(tag) + " ramp floor missing d=" + std::to_string(d_floor));
                ++checked_segs;
            }
            CHECK(checked_segs >= 4);
        };
        check_ramp_walkable(*p_up, "upper(0,0,0)");
        check_ramp_walkable(*p_dn, "lower(0,-1,0)");
    }

    // 3.7 Grounded First-Person Fall-Through Open Vertical Drop Shaft (0,0,0) -> (0,-1,0)
    {
        runtime::InfiniteWorldStreamer phys_stream(seed, 1u);
        float px = 16.384f, py = 12.4f, pz = 16.384f;
        phys_stream.teleport_to_chunk(0, 0, 0, px, py, pz, true);
        runtime::FpsControllerState ctrl{};
        ctrl.free_fly = false;

        // Stand on solid chamber floor first -> must settle grounded in (0,0,0)
        for (int i = 0; i < 16; ++i) {
            phys_stream.step_fps_controller(px, py, pz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.025f);
            phys_stream.update_player(px, py, pz, ctrl.vx, ctrl.vy, ctrl.vz, false);
        }
        CHECK_MSG(ctrl.grounded, "Spawned player failed to ground on (0,0,0) chamber floor");
        const ChunkCoord3D expected_start{0, 0, 0};
        CHECK(phys_stream.origin_chunk() == expected_start);

        // Step over open drop shaft -> gravity must drop player smoothly across y=0 into (0,-1,0) and land on floor!
        const auto p_top = phys_stream.ensure_plan(0, 0, 0);
        px = p_top->down_shaft_x;
        pz = p_top->down_shaft_z;
        float max_fall_speed = 0.0f;
        float max_impact = 0.0f;
        bool crossed_to_minus1 = false;
        for (int i = 0; i < 240; ++i) {
            phys_stream.step_fps_controller(px, py, pz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.025f);
            phys_stream.update_player(px, py, pz, ctrl.vx, ctrl.vy, ctrl.vz, false);
            max_fall_speed = std::max(max_fall_speed, -ctrl.vy);
            if (ctrl.landed_this_frame) max_impact = std::max(max_impact, ctrl.impact_speed_mps);
            if (phys_stream.origin_chunk().y == -1) crossed_to_minus1 = true;
        }
        CHECK_MSG(max_fall_speed > 10.0f, "Player did not free-fall down drop shaft; max_fall_speed=" + std::to_string(max_fall_speed));
        CHECK_MSG(crossed_to_minus1, "Player never crossed y=0 into chunk cy=-1");
        const ChunkCoord3D expected_land{0, -1, 0};
        CHECK_MSG(phys_stream.origin_chunk() == expected_land,
                  "Expected landing in (0,-1,0), got cy=" + std::to_string(phys_stream.origin_chunk().y));
        CHECK_MSG(ctrl.grounded, "Player did not land grounded on (0,-1,0) floor");
        CHECK_MSG(max_impact > 8.0f, "Expected hard fall impact, got " + std::to_string(max_impact));
    }

    // 3.8 Multi-Tier Hierarchical LOD (LOD0 / LOD1 / LOD2) Complexity & Active Render Stats
    {
        const auto m_lod0 = streamer.build_chunk_mesh(0, 0, 0, 0u);
        const auto m_lod1 = streamer.build_chunk_mesh(0, 0, 0, 1u);
        const auto m_lod2 = streamer.build_chunk_mesh(0, 0, 0, 2u);
        CHECK_MSG(m_lod0.vertices.size() > m_lod1.vertices.size(),
                  "LOD0 verts=" + std::to_string(m_lod0.vertices.size()) + " vs LOD1=" + std::to_string(m_lod1.vertices.size()));
        CHECK_MSG(m_lod1.vertices.size() > m_lod2.vertices.size(),
                  "LOD1 verts=" + std::to_string(m_lod1.vertices.size()) + " vs LOD2=" + std::to_string(m_lod2.vertices.size()));
        CHECK_MSG(!m_lod2.vertices.empty() && !m_lod2.indices.empty(), "LOD2 mesh empty");

        runtime::InfiniteWorldStreamer lod_stream(seed, 1u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        lod_stream.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        std::vector<render::GpuPresentationVertex> rv;
        std::vector<std::uint32_t> ri;
        render::SceneLightsUbo rl{};
        lod_stream.build_render_scene(1.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, rv, ri, rl);
        const auto ls = lod_stream.last_lod_stats();
        CHECK_MSG(ls.lod0_chunks >= 27u, "Expected >=27 LOD0 chunks, got " + std::to_string(ls.lod0_chunks));
        CHECK_MSG(ls.lod1_chunks >= 12u, "Expected >=12 LOD1 chunks, got " + std::to_string(ls.lod1_chunks));
        CHECK_MSG(ls.lod2_chunks >= 4u,  "Expected >=4 LOD2 chunks, got "  + std::to_string(ls.lod2_chunks));
        CHECK_MSG(ls.total_triangles > 10000u, "Expected >10000 rendered triangles, got " + std::to_string(ls.total_triangles));
#if defined(ISLWE_SANITIZED_BUILD)
        constexpr float kLod0MeshBudgetMs = 1500.0f;
#elif defined(NDEBUG)
        constexpr float kLod0MeshBudgetMs = 85.0f;
#else
        constexpr float kLod0MeshBudgetMs = 220.0f;
#endif
        CHECK_MSG(ls.last_lod0_mesh_ms > 0.0f && ls.last_lod0_mesh_ms < kLod0MeshBudgetMs,
                  "LOD0 chunk meshing exceeded budget: " + std::to_string(ls.last_lod0_mesh_ms) + " ms");

        // 3.9 Frontier Bulkhead Sealing (0 Open Portals to Empty Void) & Multi-LOD Shoreline-Welded Water
        const auto plan_000_cap = streamer.ensure_plan(0, 0, 0);
        if (plan_000_cap->portal_w) CHECK(!m_lod0.frontier_caps[0].indices.empty());
        if (plan_000_cap->portal_e) CHECK(!m_lod0.frontier_caps[1].indices.empty());
        if (plan_000_cap->portal_down) CHECK(!m_lod0.frontier_caps[2].indices.empty());
        if (plan_000_cap->portal_up) CHECK(!m_lod0.frontier_caps[3].indices.empty());
        if (plan_000_cap->portal_n) CHECK(!m_lod0.frontier_caps[4].indices.empty());
        if (plan_000_cap->portal_s) CHECK(!m_lod0.frontier_caps[5].indices.empty());

        runtime::InfiniteWorldStreamer tight_stream(seed, 1u, 1u, 64u);
        float tx = 16.384f, ty = 12.4f, tz = 16.384f;
        tight_stream.teleport_to_chunk(0, 0, 0, tx, ty, tz, true);
        std::vector<render::GpuPresentationVertex> tv;
        std::vector<std::uint32_t> ti;
        render::SceneLightsUbo tl{};
        tight_stream.build_render_scene(1.0f, tx, ty, tz, 0.0f, 0.0f, 0.0f, 0.0f, tv, ti, tl);
        CHECK_MSG(ti.size() > m_lod0.indices.size(),
                  "Tight 1-chunk cache failed to emit frontier bulkhead caps for unloaded neighbor portals");

        // Multi-LOD shoreline-welded water & drop-shaft rimstone weir impoundment in FloodedGrotto (0,-1,0)
        const auto w_lod0 = streamer.build_chunk_mesh(0, -1, 0, 0u);
        const auto w_lod1 = streamer.build_chunk_mesh(0, -1, 0, 1u);
        const auto w_lod2 = streamer.build_chunk_mesh(0, -1, 0, 2u);
        CHECK(!w_lod0.water_vertices.empty() && !w_lod0.water_indices.empty());
        CHECK(!w_lod1.water_vertices.empty() && !w_lod1.water_indices.empty());
        CHECK(!w_lod2.water_vertices.empty() && !w_lod2.water_indices.empty());
    }

    // 3.10 Solid 3D Prop Collisions, Shaft Ladder Climbing, Water Plunge Drag, Buoyant Swim & Submerged Dive
    {
        runtime::InfiniteWorldStreamer sim_stream(seed, 1u);
        float px = 16.384f, py = 12.4f, pz = 16.384f;
        sim_stream.teleport_to_chunk(0, 0, 0, px, py, pz, true);
        const auto p0 = sim_stream.ensure_plan(0, 0, 0);
        CHECK(!p0->prop_colliders.empty());

        // Find a tall carved stone pillar inside (0,0,0) and prove collision SDF is solid (> 0) & blocks player!
        const runtime::SolidCollider3f* solid_col = nullptr;
        for (const auto& col : p0->prop_colliders) {
            if (!col.climbable && !col.is_gate && col.hy > 1.2f && col.hx > 0.35f) {
                solid_col = &col;
                break;
            }
        }
        CHECK(solid_col != nullptr);
        if (solid_col != nullptr) {
            const float d_rock = sim_stream.eval_local_sdf(solid_col->cx, p0->floor_y + 1.0f, solid_col->cz);
            const float d_coll = sim_stream.eval_local_collision_sdf(solid_col->cx, p0->floor_y + 1.0f, solid_col->cz);
            CHECK_MSG(d_rock < -0.2f, "Expected pillar center to sit in open chamber air");
            CHECK_MSG(d_coll > 0.15f, "Expected pillar center to be solid in collision SDF, got " + std::to_string(d_coll));

            runtime::FpsControllerState c_prop{};
            float cx = solid_col->cx - (solid_col->hx + 1.25f);
            float cy = p0->floor_y + c_prop.eye_height_m;
            float cz = solid_col->cz;
            for (int i = 0; i < 45; ++i) {
                sim_stream.step_fps_controller(cx, cy, cz, c_prop, 1.0f, 0.0f, 0.0f, false, false, false, false, 0.025f);
            }
            const float dist_after = std::hypot(cx - solid_col->cx, cz - solid_col->cz);
            CHECK_MSG(dist_after >= solid_col->hx + c_prop.radius_m - 0.10f,
                      "Player walked inside solid prop! dist_after=" + std::to_string(dist_after));
        }

        // Verify iron shaft ladder climbing in (0,0,0)
        if (p0->portal_down) {
            runtime::FpsControllerState c_lad{};
            float lx_c = p0->down_shaft_x + (p0->down_shaft_r - 0.22f);
            float ly_c = p0->floor_y - 2.2f + c_lad.eye_height_m;
            float lz_c = p0->down_shaft_z;
            const float y_start = ly_c;
            bool climbed = false;
            for (int i = 0; i < 30; ++i) {
                sim_stream.step_fps_controller(lx_c, ly_c, lz_c, c_lad, 1.0f, 0.0f, 0.0f, false, true, false, false, 0.025f, 0.45f);
                if (c_lad.climbing) climbed = true;
            }
            CHECK_MSG(climbed && ly_c > y_start + 0.5f, "Shaft ladder failed to engage climbing ascent");
        }

        // Verify buoyant Swim & SubmergedDive O2 consumption in FloodedGrotto (0,-1,0) deep basin
        sim_stream.teleport_to_chunk(0, -1, 0, px, py, pz, true);
        const auto pf = sim_stream.ensure_plan(0, -1, 0);
        CHECK(pf->has_water);
        const float local_wy = pf->water_y - (-1.0f * 32.768f);
        // Pick a deep basin point inside the grotto bowl away from any shaft shoal or weir
        float bx = pf->hub_cx, bz = pf->hub_cz;
        for (int a = 0; a < 8; ++a) {
            const float ang = static_cast<float>(a) * 0.785398f;
            const float tx_b = pf->hub_cx + std::cos(ang) * 3.8f;
            const float tz_b = pf->hub_cz + std::sin(ang) * 3.8f;
            const bool near_up = pf->portal_up && (std::hypot(tx_b - pf->up_shaft_x, tz_b - pf->up_shaft_z) < pf->up_shaft_r + 2.2f);
            const bool near_dn = pf->portal_down && (std::hypot(tx_b - pf->down_shaft_x, tz_b - pf->down_shaft_z) < pf->down_shaft_r + 3.0f);
            if (!near_up && !near_dn) { bx = tx_b; bz = tz_b; break; }
        }
        float by = local_wy + 2.8f;
        runtime::FpsControllerState c_water{};
        bool saw_plunge = false, saw_swim = false, saw_dive = false;
        for (int i = 0; i < 60; ++i) {
            sim_stream.step_fps_controller(bx, by, bz, c_water, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.025f);
            if (c_water.entered_water_this_frame) saw_plunge = true;
            if (c_water.swimming) saw_swim = true;
        }
        CHECK_MSG(saw_plunge && saw_swim, "Expected water plunge + Archimedes swimming in deep FloodedGrotto basin");

        // Now crouch + pitch downward to engage SubmergedDive and consume breath O2!
        const float o2_before = c_water.breath_o2_s;
        for (int i = 0; i < 40; ++i) {
            sim_stream.step_fps_controller(bx, by, bz, c_water, 0.0f, -1.0f, 0.0f, false, false, true, false, 0.025f, -0.85f);
            if (c_water.diving) saw_dive = true;
        }
        CHECK_MSG(saw_dive && c_water.breath_o2_s < o2_before - 0.3f, "SubmergedDive failed to engage or consume O2");
    }

    // 3.11 Live 3D NPCs, Sensory AI, Portcullis Lever, Minecart, Sluice Capstan & Live Hammer Excavation
    {
        runtime::InfiniteWorldStreamer live_stream(seed, 1u);
        float px = 16.384f, py = 12.4f, pz = 16.384f;
        live_stream.teleport_to_chunk(0, 0, 0, px, py, pz, true);
        const auto p0 = live_stream.ensure_plan(0, 0, 0);
        CHECK(live_stream.active_entity_count() >= 3u);

        // 1. Speak with Warden-Surveyor Torvath at (hub_cx + 2.6, floor_y, hub_cz - 2.4)
        {
            const float npc_x = p0->hub_cx + 2.6f;
            const float npc_y = p0->floor_y + 0.85f;
            const float npc_z = p0->hub_cz - 2.4f;
            const float cam_x = npc_x - 1.8f, cam_y = npc_y, cam_z = npc_z;
            const std::string pr = live_stream.peek_interaction_prompt(cam_x, cam_y, cam_z, 1.0f, 0.0f, 0.0f);
            CHECK_MSG(pr.find("[E]") != std::string::npos, "Missing NPC interaction prompt, got: " + pr);
            runtime::FpsControllerState ictrl{};
            const auto ir = live_stream.try_interact(cam_x, cam_y, cam_z, 1.0f, 0.0f, 0.0f, &ictrl);
            CHECK(ir.triggered && !ir.klatt_speech_text.empty());
        }

        // 2. Collect Surveyor's Parchment Map at (hub_cx + 3.4, floor_y + 0.52, hub_cz - 3.2)
        {
            const float mx = p0->hub_cx + 3.4f, my = p0->floor_y + 0.82f, mz = p0->hub_cz - 3.2f;
            runtime::FpsControllerState ictrl{};
            const auto ir = live_stream.try_interact(mx - 1.5f, my, mz, 1.0f, 0.0f, 0.0f, &ictrl);
            CHECK(ir.triggered && ir.item_collected && ictrl.collected_maps == 1u);
        }

        // 3. Push Riveted Ore Minecart in DelverMine (1,0,0)
        live_stream.teleport_to_chunk(1, 0, 0, px, py, pz, true);
        const auto p_mine = live_stream.ensure_plan(1, 0, 0);
        {
            float rail_gx = p_mine->hub_cx;
            if (p_mine->portal_down && std::fabs(rail_gx - p_mine->down_shaft_x) < p_mine->down_shaft_r + 1.4f) {
                rail_gx = p_mine->down_shaft_x + ((p_mine->hub_cx >= p_mine->down_shaft_x) ? (p_mine->down_shaft_r + 1.5f) : -(p_mine->down_shaft_r + 1.5f));
            }
            const float cx_l = (rail_gx - 32.768f);
            const float cy_l = p_mine->floor_y + 0.90f;
            const float cz_l = p_mine->hub_cz - 1.8f;
            runtime::FpsControllerState ictrl{};
            const auto ir = live_stream.try_interact(cx_l, cy_l, cz_l + 1.8f, 0.0f, 0.0f, -1.0f, &ictrl);
            CHECK_MSG(ir.triggered && ir.minecart_pushed, "Failed to push riveted minecart in (1,0,0)");
            live_stream.step_living_entities(cx_l, cy_l, cz_l + 1.8f, ictrl, 0.05f);
        }

        // 4. Turn Cast-Iron Hydraulic Sluice Capstan in FloodedGrotto (0,-1,0)
        live_stream.teleport_to_chunk(0, -1, 0, px, py, pz, true);
        const auto p_fl = live_stream.ensure_plan(0, -1, 0);
        {
            const float w_before = live_stream.effective_chunk_water_y(*p_fl);
            const float sx_l = p_fl->hub_cx - 5.4f;
            const float sz_l = p_fl->hub_cz - 4.8f;
            const float sy_l = (p_fl->water_y - (-32.768f)) + 0.70f;
            runtime::FpsControllerState ictrl{};
            const auto ir = live_stream.try_interact(sx_l + 1.6f, sy_l, sz_l, -1.0f, 0.0f, 0.0f, &ictrl);
            CHECK_MSG(ir.triggered && ir.water_changed, "Failed to operate hydraulic sluice capstan");
            for (int sw_i = 0; sw_i < 32; ++sw_i) {
                live_stream.step_living_entities(sx_l + 1.6f, sy_l, sz_l, ictrl, 0.05f);
            }
            const float w_after = live_stream.effective_chunk_water_y(*p_fl);
            CHECK(std::fabs(w_after - w_before) > 0.35f);
        }

        // 5. Live 128 mm Survey Hammer Excavation & Thrown Magnesium Flare
        live_stream.teleport_to_chunk(0, 0, 0, px, py, pz, true);
        {
            // March diagonally NE (between cardinal portals) until within 1.5 m of solid chamber wall, then excavate!
            const float dx_w = 0.70710678f, dz_w = -0.70710678f;
            float hx = p0->hub_cx, hy = p0->floor_y + 1.5f, hz = p0->hub_cz;
            for (int s = 0; s < 45; ++s) {
                if (live_stream.eval_local_sdf(hx + dx_w * 1.4f, hy, hz + dz_w * 1.4f) > 0.05f) break;
                hx += dx_w * 0.35f;
                hz += dz_w * 0.35f;
            }
            const float d_pre = live_stream.eval_local_sdf(hx + dx_w * 1.4f, hy, hz + dz_w * 1.4f);
            runtime::FpsControllerState hctrl{};
            const auto hr = live_stream.strike_survey_hammer(hx, hy, hz, dx_w, 0.0f, dz_w, true, hctrl);
            CHECK_MSG(hr.hit_rock && hr.carved_voxel, "Survey hammer failed to excavate chamber rock wall");
            const float d_post = live_stream.eval_local_sdf(hx + dx_w * 1.4f, hy, hz + dz_w * 1.4f);
            CHECK_MSG(d_post < d_pre - 0.15f, "SparseChunkVolume SDF did not decrease after live excavation");

            live_stream.throw_flare_or_stone(px, py, pz, 0.0f, 0.15f, -1.0f, true);
            float imp = 0.0f;
            for (int i = 0; i < 25; ++i) {
                live_stream.step_living_entities(px, py, pz, hctrl, 0.03f, &imp, nullptr);
            }
            CHECK(live_stream.place_chalk_blaze(hx, hy, hz, dx_w, 0.0f, dz_w, 0u));
        }

        // 3.12 Flooded-Hole 3D Waterfall Continuity, Hostile Predators & Combat, Flora, Secret Vault, Piton & Transit
        {
            // A. Scan for a flooded chunk with an open downward drop hole (has_water && portal_down) and prove
            //    seamless 3D waterfall curtain plunging across the -Y seam into the receiving chamber below!
            bool found_flooded_hole = false;
            for (std::int64_t wy_c = -1; wy_c >= -3 && !found_flooded_hole; --wy_c) {
                for (std::int64_t wz_c = -3; wz_c <= 3 && !found_flooded_hole; ++wz_c) {
                    for (std::int64_t wx_c = -3; wx_c <= 3 && !found_flooded_hole; ++wx_c) {
                        const auto wp = live_stream.ensure_plan(wx_c, wy_c, wz_c);
                        if (wp->has_water && wp->portal_down) {
                            found_flooded_hole = true;
                            const auto m_top = live_stream.build_chunk_mesh(wx_c, wy_c, wz_c, 0u);
                            const auto m_bot = live_stream.build_chunk_mesh(wx_c, wy_c - 1, wz_c, 0u);
                            CHECK(!m_top.water_vertices.empty() && !m_top.water_indices.empty());
                            CHECK(!m_bot.water_vertices.empty() && !m_bot.water_indices.empty());
                            float min_wy_top = 100.0f;
                            for (const auto& wv : m_top.water_vertices) min_wy_top = std::min(min_wy_top, wv.y);
                            float max_wy_bot = -100.0f;
                            for (const auto& wv : m_bot.water_vertices) max_wy_bot = std::max(max_wy_bot, wv.y);
                            CHECK_MSG(min_wy_top <= -0.25f,
                                      "Flooded hole missing plunging 3D waterfall curtain! min_wy_top=" + std::to_string(min_wy_top));
                            CHECK_MSG(max_wy_bot >= 32.7f,
                                      "Lower chunk below flooded hole missing incoming 3D waterfall column! max_wy_bot=" + std::to_string(max_wy_bot));
                        }
                    }
                }
            }
            CHECK_MSG(found_flooded_hole, "Expected at least one chunk with (has_water && portal_down) in [-3,3]x[-3,-1]x[-3,3]");

            // B. Hostile Predator (Blind Echo Stalker) melee combat & Bioluminescent Flora harvest in (0, 0, -1)
            {
                runtime::InfiniteWorldStreamer pred_stream(seed, 0u);
                float ppx = 16.384f, ppy = 12.4f, ppz = 16.384f;
                pred_stream.teleport_to_chunk(0, 0, -1, ppx, ppy, ppz, true);
                const auto p_nc = pred_stream.ensure_plan(0, 0, -1);

                const float fl_lx = p_nc->hub_cx - 5.8f;
                const float fl_lz = (p_nc->hub_cz - (-32.768f)) - 4.6f;
                const float fl_ly = p_nc->floor_y + 0.55f;
                runtime::FpsControllerState fctrl{};
                const auto ir_fl = pred_stream.try_interact(fl_lx + 1.4f, fl_ly, fl_lz, -1.0f, 0.0f, 0.0f, &fctrl);
                CHECK_MSG(ir_fl.triggered && ir_fl.item_collected && fctrl.collected_flora == 1u,
                          "Failed to harvest Bioluminescent Glow-Fungus Grove in (0,0,-1)");

                const float st_lx = p_nc->hub_cx - 1.6f;
                const float st_lz = (p_nc->hub_cz - (-32.768f)) - 1.4f;
                const float st_ly = p_nc->floor_y + 0.72f;
                runtime::FpsControllerState cctrl{};
                bool hit_any = false, defeated = false;
                for (int h_idx = 0; h_idx < 3; ++h_idx) {
                    const float step_in = static_cast<float>(h_idx) * 0.85f;
                    const auto hr_e = pred_stream.strike_survey_hammer(st_lx + 1.7f - step_in, st_ly, st_lz, -1.0f, 0.0f, 0.0f, false, cctrl);
                    if (hr_e.hit_enemy) hit_any = true;
                    if (hr_e.defeated_enemy) defeated = true;
                }
                CHECK_MSG(hit_any && defeated && cctrl.defeated_predators >= 1u,
                          "Survey hammer melee failed to hit/defeat Echo Stalker in (0,0,-1)");
            }

            // C. Concealed SecretHollowVault (< 1.8m acoustic hollow-wall probe + live excavation breach) in (0,0,0)
            live_stream.teleport_to_chunk(0, 0, 0, px, py, pz, true);
            const auto p_sv = live_stream.ensure_plan(0, 0, 0);
            CHECK_MSG(p_sv->has_secret_vault, "AncientDungeon (0,0,0) missing SecretHollowVault");
            if (p_sv->has_secret_vault) {
                const float ddx = p_sv->secret_vault_x - p_sv->hub_cx;
                const float ddz = p_sv->secret_vault_z - p_sv->hub_cz;
                float dir_x = 0.0f, dir_z = 0.0f;
                float probe_x = p_sv->secret_vault_x, probe_z = p_sv->secret_vault_z;
                if (std::fabs(ddx) > std::fabs(ddz)) {
                    dir_x = (ddx > 0.0f) ? 1.0f : -1.0f;
                    probe_x = p_sv->hub_cx + dir_x * (p_sv->hub_rx * 0.78f - 1.15f);
                } else {
                    dir_z = (ddz > 0.0f) ? 1.0f : -1.0f;
                    probe_z = p_sv->hub_cz + dir_z * (p_sv->hub_rz * 0.78f - 1.15f);
                }
                const float probe_y = p_sv->floor_y + 1.55f;
                runtime::FpsControllerState vctrl{};
                const auto hr_probe = live_stream.strike_survey_hammer(probe_x, probe_y, probe_z, dir_x, 0.0f, dir_z, false, vctrl);
                CHECK_MSG(hr_probe.hit_rock && hr_probe.hollow_behind && hr_probe.wall_thickness_m < 1.8f,
                          "Acoustic hammer tap failed to detect thin hollow wall in front of SecretHollowVault! report=" + hr_probe.report);

                // Breach the 0.88m ashlar wall into the concealed treasure room!
                (void)live_stream.strike_survey_hammer(probe_x, probe_y, probe_z, dir_x, 0.0f, dir_z, true, vctrl);
                (void)live_stream.strike_survey_hammer(probe_x + dir_x * 0.65f, probe_y, probe_z + dir_z * 0.65f, dir_x, 0.0f, dir_z, true, vctrl);
                const float mid_wall_x = p_sv->hub_cx + dir_x * ((dir_x != 0.0f) ? (p_sv->hub_rx * 0.78f + 0.44f) : ddx);
                const float mid_wall_z = p_sv->hub_cz + dir_z * ((dir_z != 0.0f) ? (p_sv->hub_rz * 0.78f + 0.44f) : ddz);
                const float d_breach = live_stream.eval_local_sdf(mid_wall_x, probe_y, mid_wall_z);
                CHECK_MSG(d_breach < -0.05f, "Excavating thin wall did not open breach into SecretHollowVault! d=" + std::to_string(d_breach));

                // D. Anchor steel piton + taut guideline cord & inspect gyroscopic survey transit!
                const float rev_x = (dir_x != 0.0f) ? -dir_x : 0.0f;
                const float rev_z = (dir_z != 0.0f) ? -dir_z : 0.0f;
                const float wall_opp_x = p_sv->hub_cx + rev_x * (p_sv->hub_rx * 0.78f - 1.2f);
                const float wall_opp_z = p_sv->hub_cz + rev_z * (p_sv->hub_rz * 0.78f - 1.2f);
                CHECK(live_stream.anchor_guideline_piton(wall_opp_x, probe_y, wall_opp_z, rev_x, 0.0f, rev_z));
                const std::string transit_str = live_stream.inspect_survey_transit(p_sv->hub_cx, probe_y, p_sv->hub_cz, 0.5f, 0.0f);
                CHECK(transit_str.find("[TRANSIT]") != std::string::npos && transit_str.find("SF") != std::string::npos);
                const auto env_s = live_stream.sample_local_environment(p_sv->hub_cx, probe_y, p_sv->hub_cz, vctrl, 0.0f);
                CHECK(env_s.o2_pct > 18.0f && env_s.safety_factor > 0.5f);
            }
        }

        // 3.13 Smooth Non-Jumpy A* NPC Kinematics, Player Death/Respawn, & Epistemic Checkpoint Breadcrumb/Beacon
        {
            // A. Prove NPCs, Predators & Fauna NEVER teleport/snap position or yaw even under rapid footstep/alert transitions!
            runtime::InfiniteWorldStreamer nav_stream(seed, 0u);
            float npx = 16.384f, npy = 12.4f, npz = 16.384f;
            nav_stream.teleport_to_chunk(0, 0, 0, npx, npy, npz, true);
            (void)nav_stream.ensure_plan(0, 0, -1); // Include EchoStalker in (0,0,-1)

            auto snap0 = nav_stream.snapshot_entities();
            float max_npc_jump = 0.0f;
            float max_npc_dyaw = 0.0f;
            float total_npc_travel = 0.0f;
            runtime::FpsControllerState nctrl{};

            for (int step_k = 0; step_k < 160; ++step_k) {
                // Deliberately alternate loud footsteps & player distance across the alert threshold!
                nctrl.footstep_this_frame = ((step_k % 3) == 0);
                nctrl.vx = nctrl.footstep_this_frame ? 4.2f : 0.0f;
                const float test_cam_x = (step_k < 50) ? 24.5f : ((step_k < 95) ? 18.2f : 25.0f);
                nav_stream.step_living_entities(test_cam_x, npy, 15.0f, nctrl, 0.025f);
                auto snap1 = nav_stream.snapshot_entities();
                for (std::size_t ei = 0; ei < snap0.size() && ei < snap1.size(); ++ei) {
                    if (snap0[ei].id != snap1[ei].id || !snap1[ei].active) continue;
                    if (snap1[ei].kind == runtime::InteractiveKind::NpcExplorer ||
                        snap1[ei].kind == runtime::InteractiveKind::HostilePredator ||
                        snap1[ei].kind == runtime::InteractiveKind::FaunaCreature) {
                        const float d_step = std::sqrt(
                            (snap1[ei].gx - snap0[ei].gx) * (snap1[ei].gx - snap0[ei].gx) +
                            (snap1[ei].gy - snap0[ei].gy) * (snap1[ei].gy - snap0[ei].gy) +
                            (snap1[ei].gz - snap0[ei].gz) * (snap1[ei].gz - snap0[ei].gz));
                        const float dyaw = std::fabs(std::atan2(std::sin(snap1[ei].yaw - snap0[ei].yaw),
                                                                std::cos(snap1[ei].yaw - snap0[ei].yaw)));
                        if (snap1[ei].kind != runtime::InteractiveKind::FaunaCreature) {
                            max_npc_jump = std::max(max_npc_jump, d_step);
                            max_npc_dyaw = std::max(max_npc_dyaw, dyaw);
                        }
                        if (snap1[ei].kind == runtime::InteractiveKind::NpcExplorer &&
                            snap1[ei].home_chunk == ChunkCoord3D{0, 0, 0}) {
                            total_npc_travel += d_step;
                        }
                    }
                }
                snap0 = std::move(snap1);
            }
            CHECK_MSG(max_npc_jump < 0.20f, "NPC/Predator position jumped discontinuously! max_npc_jump=" + std::to_string(max_npc_jump));
            CHECK_MSG(max_npc_dyaw < 0.25f, "NPC/Predator yaw snapped discontinuously! max_npc_dyaw=" + std::to_string(max_npc_dyaw));
            CHECK_MSG(total_npc_travel > 0.85f, "NPC failed to walk smoothly along A* patrol! travel=" + std::to_string(total_npc_travel));

            // B. Epistemic Checkpoint Breadcrumb & Explored-Only Return Beacon + C. Lethal Health & Checkpoint Respawn!
            runtime::InfiniteWorldStreamer bc_stream(seed, 0u);
            float bx = 16.384f, by = 12.4f, bz = 16.384f;
            bc_stream.teleport_to_chunk(0, 0, 0, bx, by, bz, true);
            const auto p0_bc = bc_stream.ensure_plan(0, 0, 0);
            bx = p0_bc->portal_n_u - 0.5f;
            bz = 11.8f;
            by = p0_bc->floor_y + 1.68f;
            runtime::FpsControllerState bctrl{};
            const float bc_start_x = bx, bc_start_z = bz;

            // Place Checkpoint Breadcrumb at (bc_start_x, by, bc_start_z)
            const auto bc_res = bc_stream.place_checkpoint_breadcrumb(bx, by, bz, bctrl, 0.0f);
            CHECK(bc_res.placed && bc_stream.has_checkpoint_breadcrumb());

            // Epistemic Honesty Test: Teleport to distant UNEXPLORED chunk (3, 0, 3) without walking there!
            // Activating the Beacon MUST NOT fabricate a path through unexplored solid rock!
            float ux = 16.384f, uy = 12.4f, uz = 16.384f;
            bc_stream.teleport_to_chunk(3, 0, 3, ux, uy, uz, true);
            const auto bs_unexplored = bc_stream.set_breadcrumb_beacon_active(true, ux, uy, uz, bctrl, 0.0f);
            CHECK_MSG(!bs_unexplored.path_found && bc_stream.active_beacon_waypoint_count() == 0u,
                      "Beacon cheated across unexplored space from (3,0,3) to (0,0,0)!");
            (void)bc_stream.set_breadcrumb_beacon_active(false, ux, uy, uz, bctrl, 0.0f);

            // Return to Breadcrumb in (0,0,0) and physically walk North down the vaulted stone gallery!
            bc_stream.teleport_to_chunk(0, 0, 0, bx, by, bz, true);
            bx = bc_start_x; bz = bc_start_z; by = p0_bc->floor_y + 1.68f;
            for (int step_w = 0; step_w < 80; ++step_w) {
                const float wx = (step_w < 40) ? 0.25f : -0.20f;
                const float wz = -1.0f;
                bc_stream.step_fps_controller(bx, by, bz, bctrl, wx, wz, 0.0f, false, false, false, false, 0.025f, 0.0f, 0.0f);
            }
            const float walked_dist = std::hypot(bx - bc_start_x, bz - bc_start_z);
            CHECK_MSG(walked_dist > 4.5f, "Player walk test did not move far enough: " + std::to_string(walked_dist));

            const auto bs_explored = bc_stream.set_breadcrumb_beacon_active(true, bx, by, bz, bctrl, 2.4f);
            CHECK_MSG(bs_explored.active && bs_explored.path_found && bs_explored.waypoint_count >= 5u && bs_explored.path_length_m >= 4.0f,
                      "Beacon failed to compute glowing return path over explored space! msg=" + bs_explored.message);

            // Verify 3D Waystone + Glowing Chevron Trail emit geometry & guide lights in build_render_scene!
            std::vector<render::GpuPresentationVertex> r_verts;
            std::vector<std::uint32_t> r_idx;
            render::SceneLightsUbo r_lights{};
            bc_stream.build_render_scene(1.5f, bx, by, bz, 0.0f, 0.0f, 0.0f, 0.0f, r_verts, r_idx, r_lights);
            CHECK(!r_verts.empty() && r_lights.meta[0] >= 3.0f);

            // C. Inflict lethal damage -> verify death state -> step collapse timer -> verify automatic Checkpoint Respawn!
            bc_stream.apply_player_damage(bctrl, 140.0f, "Lethal fall test");
            CHECK(bctrl.is_dead && bctrl.just_died_this_frame && bctrl.health_hp == 0.0f && bctrl.death_count == 1u);
            bool saw_respawn_flag = false;
            for (int d_step = 0; d_step < 75; ++d_step) {
                bc_stream.step_fps_controller(bx, by, bz, bctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.025f);
                if (bctrl.just_respawned_this_frame) saw_respawn_flag = true;
            }
            const float respawn_err = std::hypot(bx - bc_start_x, bz - bc_start_z);
            CHECK_MSG(!bctrl.is_dead && saw_respawn_flag && bctrl.health_hp == 100.0f && respawn_err < 0.25f,
                      "Player failed to respawn at Checkpoint Breadcrumb! respawn_err=" + std::to_string(respawn_err));

            // D. Operable Counterweight Hoist Cage Lift in (2, 0, 3) DelverMine vertical shaft (§9.2.2)
            {
                runtime::InfiniteWorldStreamer h_stream(seed, 0u);
                float hx = 16.384f, hy = 12.4f, hz = 16.384f;
                h_stream.teleport_to_chunk(2, 0, 3, hx, hy, hz, true);
                const auto p4 = h_stream.ensure_plan(2, 0, 3);
                CHECK(p4->archetype == runtime::ChunkArchetype::DelverMine && p4->portal_down);
                const float h_lx = (p4->down_shaft_x - 2.0f * 32.768f) + 2.1f;
                const float h_lz = (p4->down_shaft_z - 3.0f * 32.768f);
                const float h_ly = p4->floor_y + 1.68f;
                runtime::FpsControllerState hctrl{};
                const auto hir = h_stream.try_interact(h_lx, h_ly, h_lz, -1.0f, -0.1f, 0.0f, &hctrl);
                CHECK(hir.triggered && hir.kind == runtime::InteractiveKind::HoistLift && hir.gate_toggled);
                for (int s = 0; s < 35; ++s) {
                    h_stream.step_living_entities(h_lx, h_ly, h_lz, hctrl, 0.025f);
                }
                float hoist_drop = 0.0f;
                for (const auto& e : h_stream.snapshot_entities()) {
                    if (e.kind == runtime::InteractiveKind::HoistLift && e.home_chunk == ChunkCoord3D{2, 0, 3}) {
                        hoist_drop = p4->floor_y - e.gy;
                    }
                }
                CHECK_MSG(hoist_drop > 2.2f, "HoistLift failed to descend smoothly down shaft! drop=" + std::to_string(hoist_drop));
            }

            // E. Telegraphed Stone Pressure Plate Trap in (0, 0, -1): Crouch-Safe, Standing-Triggered & Piton-Wedgeable (§9.1.3)
            {
                runtime::InfiniteWorldStreamer t_stream(seed, 0u);
                float tx = 16.384f, ty = 12.4f, tz = 16.384f;
                t_stream.teleport_to_chunk(0, 0, -1, tx, ty, tz, true);
                const auto pm1 = t_stream.ensure_plan(0, 0, -1);
                const float trap_lx = pm1->hub_cx - 2.8f;
                const float trap_lz = (pm1->hub_cz - (-1.0f * 32.768f)) + 3.6f;
                const float trap_ly = pm1->floor_y + 1.12f;
                runtime::FpsControllerState tctrl{};
                tctrl.crouching = true;
                tctrl.eye_height_m = 1.12f;
                runtime::LivingWorldAudioEvents tev{};
                t_stream.step_living_entities(trap_lx, trap_ly, trap_lz, tctrl, 0.025f, nullptr, nullptr, &tev);
                CHECK(!tev.trap_triggered && tctrl.health_hp == 100.0f); // Crouching sneaks safely across!

                tctrl.crouching = false;
                tctrl.eye_height_m = 1.68f;
                t_stream.step_living_entities(trap_lx, pm1->floor_y + 1.68f, trap_lz, tctrl, 0.025f, nullptr, nullptr, &tev);
                CHECK(tev.trap_triggered && tctrl.health_hp < 85.0f); // Standing weight triggers dart trap!

                const auto dis = t_stream.try_interact(trap_lx, pm1->floor_y + 1.68f, trap_lz - 1.2f, 0.0f, -0.65f, 0.76f, &tctrl);
                CHECK(dis.triggered && dis.kind == runtime::InteractiveKind::PressureTrap);
                tctrl.health_hp = 100.0f;
                tev = {};
                t_stream.step_living_entities(trap_lx, pm1->floor_y + 1.68f, trap_lz, tctrl, 0.05f, nullptr, nullptr, &tev);
                CHECK(!tev.trap_triggered && tctrl.health_hp == 100.0f); // Permanently wedged flush!
            }

            // F. Continuous Sluice Surge Wave & G. Hoek-Brown Over-Mining Roof Collapse (§8.1.4, §8.3.1)
            {
                runtime::InfiniteWorldStreamer m_stream(seed, 0u);
                float mx = 16.384f, my = 12.4f, mz = 16.384f;
                m_stream.teleport_to_chunk(0, -1, 0, mx, my, mz, true);
                const auto pgrotto = m_stream.ensure_plan(0, -1, 0);
                const float base_wy = m_stream.effective_chunk_water_y(*pgrotto);
                const float sl_lx = pgrotto->hub_cx - 5.4f;
                const float sl_lz = pgrotto->hub_cz - 4.8f;
                const float sl_ly = (pgrotto->floor_y - (-32.768f)) + 1.68f;
                runtime::FpsControllerState mctrl{};
                const auto sir = m_stream.try_interact(sl_lx, sl_ly - 0.5f, sl_lz - 1.2f, 0.0f, -0.3f, 0.95f, &mctrl);
                CHECK(sir.triggered && sir.kind == runtime::InteractiveKind::SluiceWheel);
                m_stream.step_living_entities(sl_lx, sl_ly, sl_lz, mctrl, 0.05f);
                const float mid_wy = m_stream.effective_chunk_water_y(*pgrotto);
                CHECK(mid_wy > base_wy + 0.005f && mid_wy < base_wy + 0.40f); // Smooth progressive surge wave!

                // Over-excavate rock wall in (1, 0, 0) until Hoek-Brown SF drops < 1.0 -> triggers roof breakout & talus!
                m_stream.teleport_to_chunk(1, 0, 0, mx, my, mz, true);
                const auto pmine = m_stream.ensure_plan(1, 0, 0);
                bool saw_collapse = false;
                for (int b = 0; b < 10 && !saw_collapse; ++b) {
                    const float ang = static_cast<float>(b) * 0.42f;
                    const float dx_b = std::cos(ang) * 0.55f, dz_b = std::sin(ang) * 0.55f;
                    const auto hr = m_stream.strike_survey_hammer(
                        pmine->hub_cx - 32.768f, pmine->floor_y + 1.55f, pmine->hub_cz,
                        dx_b, -0.82f, dz_b, true, mctrl);
                    if (hr.triggered_collapse) saw_collapse = true;
                }
                CHECK_MSG(saw_collapse, "Repeated over-excavation failed to trigger Hoek-Brown roof breakout & talus mound!");
            }

            // H. Adversarial Live XPBD Hanging Lantern Swing, Stacked Crates, River Current Drag, Thermoregulation & Timber Shoring (§8.1.4, §8.3, §11.3)
            {
                runtime::InfiniteWorldStreamer p_stream(seed, 0u);
                float p_lx = 16.384f, p_ly = 12.4f, p_lz = 16.384f;
                p_stream.teleport_to_chunk(0, 0, 0, p_lx, p_ly, p_lz, true);
                const auto props0 = p_stream.snapshot_physics_props();
                const runtime::LivePhysicsProp* lamp_ptr = nullptr;
                int crate_cnt = 0;
                for (const auto& pp : props0) {
                    if (pp.home_chunk == ChunkCoord3D{0, 0, 0}) {
                        if (pp.kind == runtime::PhysicsPropKind::HangingLantern) lamp_ptr = &pp;
                        else if (pp.kind == runtime::PhysicsPropKind::SupplyCrate) ++crate_cnt;
                    }
                }
                CHECK_MSG(lamp_ptr != nullptr && lamp_ptr->has_tether && crate_cnt >= 2,
                          "Chunk (0,0,0) failed to spawn XPBD HangingLantern + 2 stacked SupplyCrates!");

                if (lamp_ptr) {
                    const Vec3Mm orig_pos = lamp_ptr->body.pos_mm;
                    const float l_lx = static_cast<float>(orig_pos.x) * 0.001f;
                    const float l_ly = static_cast<float>(orig_pos.y) * 0.001f;
                    const float l_lz = static_cast<float>(orig_pos.z) * 0.001f;
                    runtime::FpsControllerState pctrl{};
                    const auto h_res = p_stream.strike_survey_hammer(
                        l_lx, l_ly - 0.1f, l_lz + 1.45f, 0.0f, 0.06f, -1.0f, false, pctrl);
                    CHECK_MSG(h_res.hit_prop, "Survey hammer failed to strike XPBD HangingLantern: " + h_res.report);

                    for (int s = 0; s < 16; ++s) {
                        p_stream.step_living_entities(l_lx, l_ly - 1.2f, l_lz + 2.0f, pctrl, 0.025f);
                    }
                    Vec3Mm swung_pos = orig_pos;
                    Vec3Mm anch_mm{};
                    std::int32_t rest_mm = 1350;
                    for (const auto& pp : p_stream.snapshot_physics_props()) {
                        if (pp.body.id == lamp_ptr->body.id) {
                            swung_pos = pp.body.pos_mm;
                            anch_mm = pp.tether.world_anchor_mm;
                            rest_mm = pp.tether.rest_length_mm;
                            break;
                        }
                    }
                    const double disp_mm = std::hypot(static_cast<double>(swung_pos.x - orig_pos.x),
                                                      static_cast<double>(swung_pos.z - orig_pos.z));
                    const double chain_d = std::sqrt(
                        static_cast<double>((swung_pos.x - anch_mm.x) * (swung_pos.x - anch_mm.x)) +
                        static_cast<double>((swung_pos.y - anch_mm.y) * (swung_pos.y - anch_mm.y)) +
                        static_cast<double>((swung_pos.z - anch_mm.z) * (swung_pos.z - anch_mm.z)));
                    CHECK_MSG(disp_mm > 65.0 && chain_d <= static_cast<double>(rest_mm) + 25.0,
                              "XPBD HangingLantern failed pendulum constraint! disp_mm=" + std::to_string(disp_mm) +
                              " chain_d=" + std::to_string(chain_d));
                }

                // Constructive Timber Shoring (+0.60 Hoek-Brown SF)
                runtime::FpsControllerState sctrl{};
                const float sf_before = p_stream.sample_local_environment(p_lx, p_ly, p_lz, sctrl, 0.0f).safety_factor;
                std::string sh_status;
                CHECK_MSG(p_stream.erect_timber_shoring(p_lx, p_ly, p_lz, 0.0f, -1.0f, &sh_status),
                          "Failed to erect timber shoring: " + sh_status);
                const float sf_after = p_stream.sample_local_environment(p_lx, p_ly, p_lz, sctrl, 0.0f).safety_factor;
                CHECK(p_stream.shoring_post_count(ChunkCoord3D{0, 0, 0}) == 1u);
                CHECK_MSG(sf_after >= sf_before + 0.55f, "Timber shoring failed to increase Hoek-Brown SF!");

                // Hydrodynamic Mill-River Current Drag in SubterraneanSettlement (0, 0, 1)
                p_stream.teleport_to_chunk(0, 0, 1, p_lx, p_ly, p_lz, true);
                const auto pset = p_stream.ensure_plan(0, 0, 1);
                float rx_l = pset->hub_cx - 4.8f; // Upstream West of arched bridge
                float rz_l = pset->hub_cz - 32.768f;
                float ry_l = (pset->water_y - 0.65f) + 1.68f;
                runtime::FpsControllerState rctrl{};
                for (int s = 0; s < 20; ++s) {
                    p_stream.step_fps_controller(rx_l, ry_l, rz_l, rctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.025f);
                }
                CHECK_MSG(rctrl.in_water && rctrl.vx > 0.06f && rctrl.wetness > 30.0f && rctrl.body_temp_c < 37.0f,
                          "Settlement millrace failed to apply Eastward hydrodynamic drag & cold-water thermoregulation! vx=" +
                          std::to_string(rctrl.vx) + " wet=" + std::to_string(rctrl.wetness));

                // Radiant Brazier Drying & Re-Warming in (0, 0, 0)
                const float chilled_temp = rctrl.body_temp_c;
                const float soaked_wet = rctrl.wetness;
                p_stream.teleport_to_chunk(0, 0, 0, p_lx, p_ly, p_lz, true);
                const auto p0_warm = p_stream.ensure_plan(0, 0, 0);
                float wx_l = p0_warm->hub_cx - 2.6f; // Next to lit dungeon brazier at (-3.4, -3.2)
                float wz_l = p0_warm->hub_cz - 2.6f;
                float wy_l = p0_warm->floor_y + 1.68f;
                for (int s = 0; s < 40; ++s) {
                    p_stream.step_fps_controller(wx_l, wy_l, wz_l, rctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.05f);
                }
                CHECK_MSG(rctrl.wetness < soaked_wet - 5.0f && rctrl.body_temp_c > chilled_temp,
                          "Radiant brazier failed to dry clothing & warm core body temperature!");
            }
        }
    }

    // 3.15 Surface Nets Closed 2-Manifold Topology, Non-Degenerate Triangles & Cross-Thread Mesh Identity
    {
        auto enclosed_sphere_sdf = [](Vec3Mm g_mm) -> float {
            const float dx = static_cast<float>(g_mm.x - 16'384LL) * 0.001f;
            const float dy = static_cast<float>(g_mm.y - 16'384LL) * 0.001f;
            const float dz = static_cast<float>(g_mm.z - 16'384LL) * 0.001f;
            return std::sqrt(dx * dx + dy * dy + dz * dz) - 7.5f;
        };

        for (std::uint8_t lod : {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{2}}) {
            const auto sm = geometry::extract_chunk_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, lod, enclosed_sphere_sdf);
            CHECK(!sm.vertices.empty() && !sm.indices.empty() && (sm.indices.size() % 3u) == 0u);

            bool all_finite_unit = true;
            for (const auto& v : sm.vertices) {
                const float nl = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
                if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) ||
                    !std::isfinite(nl) || std::fabs(nl - 1.0f) > 1e-3f) {
                    all_finite_unit = false;
                    break;
                }
            }
            CHECK_MSG(all_finite_unit, "Non-finite vertex or non-unit normal at LOD" + std::to_string(lod));

            bool no_degenerate_tris = true;
            std::map<std::pair<std::uint32_t, std::uint32_t>, int> half_edges;
            for (std::size_t t = 0; t + 2u < sm.indices.size(); t += 3u) {
                const std::uint32_t i0 = sm.indices[t + 0u];
                const std::uint32_t i1 = sm.indices[t + 1u];
                const std::uint32_t i2 = sm.indices[t + 2u];
                if (i0 == i1 || i1 == i2 || i2 == i0 ||
                    i0 >= sm.vertices.size() || i1 >= sm.vertices.size() || i2 >= sm.vertices.size()) {
                    no_degenerate_tris = false;
                    break;
                }
                const auto& a = sm.vertices[i0];
                const auto& b = sm.vertices[i1];
                const auto& c = sm.vertices[i2];
                const float e1x = b.x - a.x, e1y = b.y - a.y, e1z = b.z - a.z;
                const float e2x = c.x - a.x, e2y = c.y - a.y, e2z = c.z - a.z;
                const float cx = e1y * e2z - e1z * e2y;
                const float cy = e1z * e2x - e1x * e2z;
                const float cz = e1x * e2y - e1y * e2x;
                const float area2 = std::sqrt(cx * cx + cy * cy + cz * cz);
                if (!std::isfinite(area2) || area2 <= 1e-6f) {
                    no_degenerate_tris = false;
                    break;
                }
                if (lod == 0u) {
                    ++half_edges[{i0, i1}];
                    ++half_edges[{i1, i2}];
                    ++half_edges[{i2, i0}];
                }
            }
            CHECK_MSG(no_degenerate_tris, "Degenerate triangle detected at LOD" + std::to_string(lod));

            if (lod == 0u) {
                bool closed_manifold = !half_edges.empty();
                for (const auto& [he, cnt] : half_edges) {
                    auto twin = half_edges.find({he.second, he.first});
                    if (cnt != 1 || twin == half_edges.end() || twin->second != 1) {
                        closed_manifold = false;
                        break;
                    }
                }
                CHECK_MSG(closed_manifold, "Enclosed LOD0 Surface Nets sphere failed closed 2-manifold half-edge pairing");
            }
        }

        // Cross-thread determinism for full chunk mesh extraction (1 thread vs 4 threads), including SubterraneanSettlement (0,0,1)!
        runtime::InfiniteWorldStreamer st1(seed, 1u);
        runtime::InfiniteWorldStreamer st4(seed, 4u);
        for (const ChunkCoord3D cc : {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, 0, -1}, ChunkCoord3D{0, 0, 1}}) {
            for (std::uint8_t lod : {std::uint8_t{0}, std::uint8_t{1}}) {
                const auto m1 = st1.build_chunk_mesh(cc.x, cc.y, cc.z, lod);
                const auto m4 = st4.build_chunk_mesh(cc.x, cc.y, cc.z, lod);
                CHECK(m1.vertices.size() == m4.vertices.size() && !m1.vertices.empty());
                CHECK(m1.indices == m4.indices);
                CHECK(std::memcmp(m1.vertices.data(), m4.vertices.data(),
                                  m1.vertices.size() * sizeof(render::GpuPresentationVertex)) == 0);
                CHECK(m1.water_vertices.size() == m4.water_vertices.size());
                CHECK(m1.water_indices == m4.water_indices);
                if (!m1.water_vertices.empty()) {
                    CHECK(std::memcmp(m1.water_vertices.data(), m4.water_vertices.data(),
                                      m1.water_vertices.size() * sizeof(render::GpuPresentationVertex)) == 0);
                }
            }
        }

        // 3.16 SubterraneanSettlement (0,0,1) Architectural Districts, Non-Degeneracy & Parabolic Bridge Walkability (§9.3)
        const auto p_settle = st1.ensure_plan(0, 0, 1);
        CHECK(p_settle->archetype == runtime::ChunkArchetype::SubterraneanSettlement);
        CHECK(p_settle->has_settlement && !p_settle->settlement.plots.empty());
        CHECK(p_settle->settlement.hydraulics.has_arched_bridge);
        CHECK(p_settle->settlement.hydraulics.bridge_perpendicular_to_river);
        CHECK(p_settle->settlement.hydraulics.bridge_approach_clearance_mm >= 3200);
        CHECK(p_settle->settlement.hydraulics.has_inverted_u_siphon);
        CHECK(p_settle->settlement.hydraulics.has_undershot_waterwheel);

        const auto m_settle = st1.build_chunk_mesh(0, 0, 1, 0u);
        CHECK(!m_settle.vertices.empty() && !m_settle.water_vertices.empty());
        bool settle_tris_valid = true;
        for (std::size_t t = 0; t + 2u < m_settle.indices.size(); t += 3u) {
            const auto& va = m_settle.vertices[m_settle.indices[t + 0u]];
            const auto& vb = m_settle.vertices[m_settle.indices[t + 1u]];
            const auto& vc = m_settle.vertices[m_settle.indices[t + 2u]];
            const float e1x = vb.x - va.x, e1y = vb.y - va.y, e1z = vb.z - va.z;
            const float e2x = vc.x - va.x, e2y = vc.y - va.y, e2z = vc.z - va.z;
            const float cx_n = e1y * e2z - e1z * e2y;
            const float cy_n = e1z * e2x - e1x * e2z;
            const float cz_n = e1x * e2y - e1y * e2x;
            const float area2 = std::sqrt(cx_n * cx_n + cy_n * cy_n + cz_n * cz_n);
            if (!std::isfinite(area2) || area2 <= 1e-6f) {
                settle_tris_valid = false;
                break;
            }
        }
        CHECK_MSG(settle_tris_valid, "SubterraneanSettlement (0,0,1) mesh emitted a degenerate triangle");

        // Walk North-to-South across the Parabolic Arched Stone Bridge over the flowing river in (0,0,1):
        // player must climb the arch crown smoothly and stay completely dry above the river channel!
        runtime::InfiniteWorldStreamer br_stream(seed, 0u);
        float br_x = 16.384f, br_y = 12.4f, br_z = 16.384f;
        br_stream.teleport_to_chunk(0, 0, 1, br_x, br_y, br_z, true);
        br_x = p_settle->hub_cx;
        br_z = (p_settle->hub_cz - 32.768f) - 4.4f;
        br_y = p_settle->floor_y + 1.68f;
        runtime::FpsControllerState br_ctrl{};
        float peak_eye_y = br_y;
        bool stayed_dry = true;
        for (int s = 0; s < 90; ++s) {
            br_stream.step_fps_controller(br_x, br_y, br_z, br_ctrl, 0.0f, 1.0f, 0.0f, false, false, false, false, 0.025f);
            peak_eye_y = std::max(peak_eye_y, br_y);
            if (br_ctrl.swimming || br_ctrl.diving) stayed_dry = false;
        }
        CHECK_MSG(stayed_dry && br_z > (p_settle->hub_cz - 32.768f) + 3.6f && peak_eye_y > p_settle->floor_y + 1.68f + 0.35f,
                  "Player failed to cross Parabolic Arched Stone Bridge dry! br_z=" + std::to_string(br_z) + " peak_y=" + std::to_string(peak_eye_y));
    }
}

// =============================================================================
// GATE 4: Geology, Speleogenesis, Hydrology, 3-Zone Gas, Hoek-Brown, Dungeons, Physics, Nav
// =============================================================================
void gate_4_geology_hydro_gas_structure_dungeons() {
    std::cout << "[Gate 4] Causal Geology, Caves, Surge Hydrology, 3-Zone Gas, Hoek-Brown & Dungeons...\n";

    const Seed128 seed = seed128_from_u64(0x1020304050607080ull, 0xA1B2C3D4E5F60718ull);
    const auto wk = derive_world_key(seed);
    generation::geology::GeologyContext gctx{};
    gctx.world_key = wk;

    // 4.1 All 12 RockUnits & 6 DepthRegimes
    const auto& rocks = generation::geology::rock_unit_catalog();
    CHECK(rocks.size() == 12u);
    for (std::uint8_t id = 1; id <= 12; ++id) {
        CHECK(generation::geology::rock_unit_by_id(id).id == id);
    }
    CHECK(generation::geology::depth_regime_from_y_mm(50'000LL) == generation::geology::DepthRegime::EpikarstVadose);
    CHECK(generation::geology::depth_regime_from_y_mm(-300'000LL) == generation::geology::DepthRegime::EpiphreaticKarstCoal);
    CHECK(generation::geology::depth_regime_from_y_mm(-1'000'000LL) == generation::geology::DepthRegime::DeepPhreaticHypogene);
    CHECK(generation::geology::depth_regime_from_y_mm(-2'500'000LL) == generation::geology::DepthRegime::MesothermalSkarn);
    CHECK(generation::geology::depth_regime_from_y_mm(-5'500'000LL) == generation::geology::DepthRegime::CratonicRadiolytic);
    CHECK(generation::geology::depth_regime_from_y_mm(-8'500'000LL) == generation::geology::DepthRegime::AbyssalUltramafic);

    // Verify intrusion aureole, dipping fault, and magnetite compass deflection exist across crust scan
    bool found_intr = false, found_aureole = false, found_fault = false, found_mag = false;
    for (std::int64_t cy = -90; cy <= 0; cy += 15) {
        for (std::int64_t cz = -12; cz <= 12; cz += 3) {
            for (std::int64_t cx = -12; cx <= 12; cx += 3) {
                const auto wp = chunk_to_world_center(MacroCoord{0, 0, 0}, ChunkCoord3D{cx, cy, cz});
                const auto gs = generation::geology::sample_geology(gctx, *wp);
                if (gs.intrusion.is_intrusion) found_intr = true;
                if (gs.intrusion.in_contact_aureole) found_aureole = true;
                if (gs.fault.in_damage_zone) found_fault = true;
                if (gs.magnetic_deflection_mdeg != 0) found_mag = true;
            }
        }
    }
    CHECK(found_intr && found_aureole);
    CHECK(found_fault);
    CHECK(found_mag);

    // 4.2 Piezometric Vadose -> Keyhole -> Phreatic transition across W(x, z)
    WorldPosition wp_ref{};
    const std::int64_t wt_y = generation::speleogenesis::sample_water_table_y_mm(gctx, wp_ref);
    generation::geology::GeologySample lim_geo{};
    lim_geo.rock_id = 2; // Soluble limestone
    lim_geo.effective_gsi = 72;
    auto wp_above = *offset_world_position(wp_ref, Vec3Mm{0, wt_y + 20'000LL, 0});
    auto wp_at    = *offset_world_position(wp_ref, Vec3Mm{0, wt_y, 0});
    auto wp_below = *offset_world_position(wp_ref, Vec3Mm{0, wt_y - 20'000LL, 0});
    CHECK(generation::speleogenesis::sample_cave(gctx, wp_above, lim_geo).process == generation::speleogenesis::CaveProcess::VadoseKarst);
    CHECK(generation::speleogenesis::sample_cave(gctx, wp_at,    lim_geo).process == generation::speleogenesis::CaveProcess::EpiphreaticKeyhole);
    CHECK(generation::speleogenesis::sample_cave(gctx, wp_below, lim_geo).process == generation::speleogenesis::CaveProcess::PhreaticConduit);

    // 4.3 Exact Millilitre Conservation in HydroGraph + FlashFloodGrid Surge + AMD
    auto rs = *config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, rs);
    w.Hcal.chambers.clear();
    w.Hcal.conduits.clear();
    generation::geology::GeologySample sulf_geo{};
    sulf_geo.rock_id = 2;
    sulf_geo.ore.amd_reactive = true;
    sulf_geo.ore.emits_ch4 = true;

    auto ch0 = generation::hydrology::make_hydro_chamber(wk, ChunkCoord3D{0, 0, 0}, 10'000, 18'000, 5000, 49152, false, sulf_geo);
    auto ch1 = generation::hydrology::make_hydro_chamber(wk, ChunkCoord3D{1, 0, 0}, 2'000,  10'000, 5000, 8192,  true,  sulf_geo);
    ch0.exposes_sulfide = true;
    ch1.exposes_sulfide = true;
    w.Hcal.chambers.push_back(ch0);
    w.Hcal.chambers.push_back(ch1);
    world::HydroConduitEdge edge{};
    edge.node_a = 0; edge.node_b = 1;
    edge.crest_y_mm = 11'000;
    edge.conductance = 500;
    edge.aperture_u16 = 65535;
    w.Hcal.conduits.push_back(edge);

    const std::int64_t initial_water_mL = simulation::total_hydro_water_mL(w);
    CHECK(initial_water_mL > 0);
    for (int i = 0; i < 20; ++i) simulation::step_hydrology(w, 50);
    CHECK(simulation::total_hydro_water_mL(w) == initial_water_mL);

    CHECK(simulation::inject_flash_flood_surge(w, 0u, ChunkCoord3D{0, 0, 0}, 16, 16, 250'000LL, 1u));
    CHECK(simulation::total_hydro_water_mL(w) == initial_water_mL);
    for (int i = 0; i < 30; ++i) simulation::step_flash_flood_grids(w, 50);
    CHECK(simulation::total_hydro_water_mL(w) == initial_water_mL);

    // Multi-chunk coupled FlashFloodGrid boundary spillover (0,0,0) -> (0,0,1) + Hydrodynamic Surge Drag (§8.1.4)
    {
        const ChunkCoord3D c000{0, 0, 0};
        const ChunkCoord3D c001{0, 0, 1};
        auto& g0 = simulation::enable_coupled_surge_grid(w, c000, 1u);
        auto& nb_grid = simulation::enable_coupled_surge_grid(w, c001, 1u);
        // Gently southward-graded subterranean gallery floor sloping from (0,0,0) down into (0,0,1)
        for (int z = 0; z < 32; ++z) {
            for (int x = 0; x < 32; ++x) {
                g0.floor_mm[static_cast<std::size_t>(z * 32 + x)]      = 2'000 - z * 40;
                nb_grid.floor_mm[static_cast<std::size_t>(z * 32 + x)] = 680 - z * 20;
            }
        }
        w.Hcal.chambers[0].water_mL += 600'000LL;
        const std::int64_t mc_water_mL = simulation::total_hydro_water_mL(w);
        CHECK(simulation::inject_flash_flood_surge(w, 0u, c000, 16, 31, 500'000LL, 1u));
        CHECK(simulation::total_hydro_water_mL(w) == mc_water_mL);
        simulation::step_flash_flood_grids(w, 50);
        CHECK(simulation::total_hydro_water_mL(w) == mc_water_mL); // Exact 1 mL conservation across chunk seam!
        CHECK_MSG(w.Hcal.surge_grids[c001].water_mL[0u * 32u + 16u] > 0,
                  "Surge failed to spill across +Z chunk boundary into (0,0,1)");
        const Vec3Mm drag_f = simulation::compute_surge_drag_force_mN(
            w.Hcal.surge_grids[c000], 16, 31, Vec3Mm{0, 0, 0}, 5000);
        CHECK_MSG(drag_f.z > 0, "Expected positive +Z hydrodynamic surge drag force, got " + std::to_string(drag_f.z));
    }

    // Acid Mine Drainage lowers pH & corrodes iron
    const std::int32_t ph_before = w.Hcal.chambers[0].pH_q8;
    world::StructuralSpan iron_span{};
    iron_span.chunk = ChunkCoord3D{0, 0, 0};
    w.Rho.spans.push_back(iron_span);
    for (int i = 0; i < 60; ++i) simulation::step_acid_mine_drainage(w, 1000);
    CHECK(w.Hcal.chambers[0].pH_q8 < ph_before);
    CHECK(w.Rho.spans[0].iron_corrosion_u16 > 0);

    // 4.4 3-Zone Buoyancy Stratification (quiescent) + Turbulent Draft Mixing, Safety Lamp & Firedamp Deflagration
    w.Hcal.conduits.clear(); // Quiescent chamber: verify pure buoyancy stratification without turbulent mixing!
    auto& gc = w.Hcal.chambers[0];
    gc.gas_umol[0][static_cast<int>(world::GasSpecies::CO2)] = 10'000;
    gc.gas_umol[1][static_cast<int>(world::GasSpecies::CO2)] = 80'000;
    gc.gas_umol[2][static_cast<int>(world::GasSpecies::CO2)] = 10'000;
    gc.gas_umol[0][static_cast<int>(world::GasSpecies::CH4)] = 10'000;
    gc.gas_umol[1][static_cast<int>(world::GasSpecies::CH4)] = 80'000;
    gc.gas_umol[2][static_cast<int>(world::GasSpecies::CH4)] = 10'000;
    const std::int64_t co2_tot_before = gc.gas_umol[0][2] + gc.gas_umol[1][2] + gc.gas_umol[2][2];
    const std::int64_t co2_z0_before = gc.gas_umol[0][static_cast<int>(world::GasSpecies::CO2)];
    const std::int64_t ch4_z2_before = gc.gas_umol[2][static_cast<int>(world::GasSpecies::CH4)];
    for (int i = 0; i < 20; ++i) simulation::step_three_zone_gases_and_wind(w, 250);
    CHECK(gc.gas_umol[0][static_cast<int>(world::GasSpecies::CO2)] > co2_z0_before); // CO2 sinks to floor sump
    CHECK(gc.gas_umol[2][static_cast<int>(world::GasSpecies::CH4)] > ch4_z2_before); // CH4 rises to dome crown
    CHECK((gc.gas_umol[0][2] + gc.gas_umol[1][2] + gc.gas_umol[2][2]) == co2_tot_before); // Exact umol conservation!

    // Safety lamp thresholds
    world::HydroChamberNode lamp_ch{};
    lamp_ch.gas_umol[1] = {760'000, 209'000, 6'000, 25'000, 0, 0, 0, 0}; // 2.5% CH4, 20.9% O2
    auto lr_halo = simulation::evaluate_safety_lamp(lamp_ch, 1u);
    CHECK(lr_halo.methane_halo_q16 > 0 && !lr_halo.flame_dim_red && !lr_halo.explosive_envelope);

    lamp_ch.gas_umol[1] = {840'000, 150'000, 10'000, 0, 0, 0, 0, 0}; // 15.0% O2 -> dim red
    auto lr_dim = simulation::evaluate_safety_lamp(lamp_ch, 1u);
    CHECK(lr_dim.flame_dim_red && !lr_dim.flame_extinguished);

    lamp_ch.gas_umol[1] = {880'000, 110'000, 10'000, 0, 0, 0, 0, 0}; // 11.0% O2 -> extinguished
    auto lr_ext = simulation::evaluate_safety_lamp(lamp_ch, 1u);
    CHECK(lr_ext.flame_extinguished);

    // Shielded Davy lamp must NOT detonate 8% CH4; unshielded open flame MUST trigger firedamp deflagration!
    w.Hcal.chambers[1].gas_umol[2] = {720'000, 200'000, 0, 80'000, 0, 0, 0, 0}; // 8.0% CH4 in Zone 2
    w.Rho.fires.clear();
    world::ActiveFire shielded{};
    shielded.chamber_index = 1; shielded.gas_zone = 2; shielded.fuel_g = 500;
    shielded.shielded_safety_lamp = true; shielded.active = true;
    w.Rho.fires.push_back(shielded);
    auto rep_shielded = simulation::step_fire_and_deflagration(w, 50);
    CHECK(rep_shielded.firedamp_deflagrations == 0u);

    w.Rho.fires[0].shielded_safety_lamp = false;
    auto rep_boom = simulation::step_fire_and_deflagration(w, 50);
    CHECK(rep_boom.firedamp_deflagrations == 1u);

    // Multi-chamber wind gas & spore/smoke advection across conduits with exact umol conservation (§8.2.4)
    {
        world::World w_wind = world::World::create(seed, rs);
        w_wind.Hcal.chambers.clear();
        w_wind.Hcal.conduits.clear();
        world::HydroChamberNode ca{}, cb{};
        ca.capacity_mL = 2'000'000LL; cb.capacity_mL = 2'000'000LL;
        ca.pressure_Pa = 104'500;     cb.pressure_Pa = 101'325;
        ca.gas_umol[1] = {750'000, 200'000, 10'000, 0, 0, 0, 0, 90'000}; // SmokeSpores tracer in chamber A
        cb.gas_umol[1] = {780'000, 209'000, 11'000, 0, 0, 0, 0, 0};
        w_wind.Hcal.chambers.push_back(ca);
        w_wind.Hcal.chambers.push_back(cb);
        world::HydroConduitEdge c_edge{};
        c_edge.node_a = 0; c_edge.node_b = 1; c_edge.air_conductance = 600;
        w_wind.Hcal.conduits.push_back(c_edge);
        auto sum_species = [&](std::size_t sp) -> std::int64_t {
            std::int64_t s = 0;
            for (const auto& ch : w_wind.Hcal.chambers)
                for (int z = 0; z < 3; ++z) s += ch.gas_umol[z][sp];
            return s;
        };
        const std::int64_t smoke_tot_0 = sum_species(static_cast<std::size_t>(world::GasSpecies::SmokeSpores));
        for (int i = 0; i < 10; ++i) simulation::step_three_zone_gases_and_wind(w_wind, 100);
        const std::int64_t smoke_in_b = w_wind.Hcal.chambers[1].gas_umol[0][7] +
                                        w_wind.Hcal.chambers[1].gas_umol[1][7] +
                                        w_wind.Hcal.chambers[1].gas_umol[2][7];
        CHECK_MSG(smoke_in_b > 0, "Multi-chamber wind failed to advect SmokeSpores into downstream chamber");
        CHECK(sum_species(static_cast<std::size_t>(world::GasSpecies::SmokeSpores)) == smoke_tot_0);
    }

    // 4.5 Hoek-Brown Safety Factor (SF < 1.0 thin wide shale; SF > 2.0 thick limestone; deep rockburst)
    world::StructuralSpan weak_shale{};
    weak_shale.rock_unit_id = 3; // Shale
    weak_shale.gsi = 34; weak_shale.sigma_ci_mpa = 22; weak_shale.density_kg_m3 = 2450;
    weak_shale.span_mm = 18'000; weak_shale.arch_thickness_mm = 600; weak_shale.depth_m = 450;
    const std::int64_t sf_weak = simulation::structure::compute_hoek_brown_sf_q16(weak_shale);
    CHECK_MSG(sf_weak < math::kOneQ16, "weak shale SF_q16=" + std::to_string(sf_weak));

    world::StructuralSpan strong_lime{};
    strong_lime.rock_unit_id = 2; // Limestone
    strong_lime.gsi = 78; strong_lime.sigma_ci_mpa = 95; strong_lime.density_kg_m3 = 2650;
    strong_lime.span_mm = 5'000; strong_lime.arch_thickness_mm = 3'500; strong_lime.depth_m = 120;
    const std::int64_t sf_strong = simulation::structure::compute_hoek_brown_sf_q16(strong_lime);
    CHECK_MSG(sf_strong > 2 * math::kOneQ16, "strong limestone SF_q16=" + std::to_string(sf_strong));

    world::StructuralSpan deep_granite{};
    deep_granite.rock_unit_id = 1; // Brittle granite
    deep_granite.gsi = 80; deep_granite.sigma_ci_mpa = 150; deep_granite.density_kg_m3 = 2700;
    deep_granite.depth_m = 3600; // sigma_theta = 2.4 * 2700 * 9.81 * 3600 = 228 MPa > 0.45 * 150 = 67.5 MPa!
    CHECK(simulation::structure::check_deep_rockburst_risk(deep_granite));

    // 4.6 100% State-Space Non-Softlock Dungeon Verification + Adversarial Negative Softlock Detection
    for (int i = 0; i < 6; ++i) {
        const AabbMm bounds{{0, 0, 0}, {32'768, 32'768, 32'768}};
        auto dp = generation::constructed::generate_dungeon(wk, ChunkCoord3D{i, -i, 0}, bounds);
        CHECK(dp.verified_no_softlock);
        CHECK(generation::constructed::verify_no_softlock_states(dp));
        // Adversarial injection: gate the first edge behind an unplaced key bit 3 -> MUST FAIL verification!
        dp.edges[0].gated = true;
        dp.edges[0].gate_bit = 3;
        CHECK(!generation::constructed::verify_no_softlock_states(dp));
    }

    // Historical mine optimization + Settlement
    const auto mine = generation::constructed::plan_mine(gctx, ChunkCoord3D{1, 0, 0}, wp_ref);
    CHECK(!mine.blocks.empty());
    world::SpatialAnchorChannel anchors{};
    const auto settle = generation::constructed::plan_settlement(wk, ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, world::CultureId::Delver, anchors);
    CHECK(!settle.plots.empty());

    // 4.7 6-Mode Millimetre Physics & 2-Tier 3D A* Navigation
    physics::CharacterBody body{};
    body.pos = QuantizedWorldPoint{16'384, 10'000, 16'384};
    auto flat_floor_sdf = [](Vec3Mm p) -> std::int64_t {
        return 10'000LL - p.y; // y < 10000 is solid (>0), y > 10000 is void (<0)
    };
    physics::MoveInput crawl_in{};
    crawl_in.want_crawl = true;
    physics::EnvironmentProbe env{};
    physics::PhysicsWorld::move_character(body, crawl_in, env, flat_floor_sdf, 50);
    CHECK(body.mode == physics::LocomotionMode::Crawl);
    CHECK(body.height_mm == 680);
    CHECK(body.breathing_gas_zone == 0u); // Floor Sump Zone 0!

    // SubmergedDive drains pulmonary O2; calm dive stays clear, kicking near sediment triggers silt-out!
    physics::MoveInput dive_in{};
    dive_in.want_dive = true;
    dive_in.wish_dir_x_q16 = 65536;
    env.water_y_mm = 16'000;
    env.over_sediment_floor = true;
    const std::int32_t o2_before = body.pulmonary_o2_ms;
    physics::PhysicsWorld::move_character(body, dive_in, env, flat_floor_sdf, 500);
    CHECK(body.mode == physics::LocomotionMode::SubmergedDive);
    CHECK(body.pulmonary_o2_ms < o2_before);
    CHECK(body.silt_turbidity_q16 == 0); // Calm dive does not kick up silt!
    dive_in.jump_or_kick = true;
    physics::PhysicsWorld::move_character(body, dive_in, env, flat_floor_sdf, 500);
    CHECK(body.silt_plume_triggered && body.silt_turbidity_q16 == 121'242); // Frantic kick triggers silt-out!

    // Survey hammer hollow-wall detection (< 1.8 m thin slab separating two voids)
    auto thin_wall_sdf = [](Vec3Mm p) -> std::int64_t {
        // Wall spans x in [3000, 3850] (thickness 850 mm < 1800 mm!)
        if (p.x < 3000) return p.x - 3000;
        if (p.x > 3850) return 3850 - p.x;
        return std::min(p.x - 3000, 3850 - p.x);
    };
    const auto echo_res = physics::PhysicsWorld::survey_hammer_echolocation_probe(
        Vec3Mm{0, 0, 0}, Vec3Mm{65536, 0, 0}, thin_wall_sdf, 12'000);
    CHECK(echo_res.hit_surface);
    CHECK(echo_res.hollow_behind_wall);
    CHECK(echo_res.drumminess_pitch_ratio < 0.99f);

    // 2-tier 3D A* Navigation across forced spanning portal lattice & local 512 mm voxel A*
    const auto portal_pred = [](ChunkCoord3D from, int axis, int dir) -> std::uint8_t {
        const std::int64_t ix = from.x + ((axis == 0 && dir > 0) ? 1 : 0);
        const std::int64_t iy = from.y + ((axis == 1 && dir > 0) ? 1 : 0);
        const std::int64_t iz = from.z + ((axis == 2 && dir > 0) ? 1 : 0);
        if (!generation::speleogenesis::is_forced_spanning_portal_3d(ix, iy, iz, axis)) return 0u;
        return (axis == 1) ? static_cast<std::uint8_t>(world::TraversalCapability::Climb)
                           : static_cast<std::uint8_t>(world::TraversalCapability::Walk);
    };
    const std::uint8_t cap_walk  = static_cast<std::uint8_t>(world::TraversalCapability::Walk);
    const std::uint8_t cap_climb = static_cast<std::uint8_t>(world::TraversalCapability::Climb);
    const std::uint8_t cap_swim  = static_cast<std::uint8_t>(world::TraversalCapability::Swim);
    const std::uint8_t cap_dive  = static_cast<std::uint8_t>(world::TraversalCapability::Dive);
    const std::uint8_t cap_fly   = static_cast<std::uint8_t>(world::TraversalCapability::Fly);

    const auto mpath = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{2, -1, 2}, cap_walk | cap_climb, portal_pred, 8);
    CHECK(mpath.found && mpath.chunks.size() >= 5u);
    CHECK(mpath.chunks.front() == (ChunkCoord3D{0, 0, 0}) && mpath.chunks.back() == (ChunkCoord3D{2, -1, 2}));

    // Deterministic repeatability of macro A*
    const auto mpath_repeat = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{2, -1, 2}, cap_walk | cap_climb, portal_pred, 8);
    CHECK(mpath_repeat.found && mpath_repeat.chunks == mpath.chunks && mpath_repeat.total_cost == mpath.total_cost);

    // Start == Goal trivial macro path & null predicate guard
    const auto mpath_same = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{1, -1, 0}, ChunkCoord3D{1, -1, 0}, cap_walk, portal_pred, 4);
    CHECK(mpath_same.found && mpath_same.chunks.size() == 1u && mpath_same.total_cost == 0);
    const auto mpath_null = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, cap_walk, nullptr, 4);
    CHECK(!mpath_null.found);

    // Capability filtering: Walk-only agent cannot traverse Climb-gated vertical shaft; radius bound rejects far goal
    const auto mpath_no_climb = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, -1, 0}, cap_walk, portal_pred, 8);
    CHECK(!mpath_no_climb.found);
    const auto mpath_climb_ok = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, -1, 0}, cap_walk | cap_climb, portal_pred, 8);
    CHECK(mpath_climb_ok.found && mpath_climb_ok.chunks.size() == 2u && mpath_climb_ok.total_cost == 14);
    const auto mpath_oob = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{4, 0, 0}, cap_walk | cap_climb, portal_pred, 2);
    CHECK(!mpath_oob.found);

    // Tier 2 local 3D voxel A* (512 mm cells): wall-with-doorway detour, blocked room, underwater dive, vertical climb
    auto room_with_wall_sdf = [](Vec3Mm p) -> std::int64_t {
        // Open box x in [0, 8000], y in [0, 4000], z in [0, 8000]
        if (p.x <= 256 || p.x >= 7744 || p.y <= 0 || p.y >= 3800 || p.z <= 256 || p.z >= 7744) {
            return 1000LL;
        }
        // Solid dividing wall at x in [3500, 4500] except doorway at z in [5000, 6800]
        if (p.x >= 3500 && p.x <= 4500 && (p.z < 5000 || p.z > 6800)) {
            return 800LL;
        }
        return -1000LL;
    };
    const auto lpath_same = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1200, 768, 1200}, Vec3Mm{1300, 768, 1300}, cap_walk, room_with_wall_sdf);
    CHECK(lpath_same.found && lpath_same.waypoints_mm.size() == 1u);

    const auto lpath_detour = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{6000, 768, 1500}, cap_walk, room_with_wall_sdf);
    CHECK(lpath_detour.found && lpath_detour.waypoints_mm.size() >= 10u);
    bool passed_doorway = false;
    bool all_open_void = true;
    for (const auto& wp : lpath_detour.waypoints_mm) {
        if (room_with_wall_sdf(wp) >= -200LL) all_open_void = false;
        if (wp.x >= 3500 && wp.x <= 4500 && wp.z >= 5000 && wp.z <= 6800) passed_doorway = true;
    }
    CHECK(all_open_void && passed_doorway);

    // Completely sealed wall with no doorway must fail cleanly
    auto sealed_wall_sdf = [](Vec3Mm p) -> std::int64_t {
        if (p.x <= 256 || p.x >= 7744 || p.y <= 0 || p.y >= 3800 || p.z <= 256 || p.z >= 7744) return 1000LL;
        if (p.x >= 3500 && p.x <= 4500) return 800LL;
        return -1000LL;
    };
    const auto lpath_blocked = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{6000, 768, 1500}, cap_walk, sealed_wall_sdf, -1'000'000LL, 512u);
    CHECK(!lpath_blocked.found);

    // Submerged siphon conduit: water at y = 2500 mm, corridor at y = 768 mm (< water - 500 mm)
    const auto lpath_no_dive = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 5600}, Vec3Mm{6000, 768, 5600}, cap_walk | cap_swim, room_with_wall_sdf, 2500LL, 1024u);
    CHECK(!lpath_no_dive.found);
    const auto lpath_dive_ok = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 5600}, Vec3Mm{6000, 768, 5600}, cap_walk | cap_swim | cap_dive, room_with_wall_sdf, 2500LL, 1024u);
    CHECK(lpath_dive_ok.found && lpath_dive_ok.waypoints_mm.size() >= 8u);

    // Open vertical chimney ascent: Walk-only cannot climb mid-air, Climb and Fly succeed
    auto open_chimney_sdf = [](Vec3Mm p) -> std::int64_t {
        if (p.x <= 0 || p.x >= 3000 || p.z <= 0 || p.z >= 3000 || p.y <= 0 || p.y >= 6000) return 1000LL;
        return -1000LL;
    };
    const auto lpath_no_climb = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{1500, 4096, 1500}, cap_walk, open_chimney_sdf, -1'000'000LL, 1024u);
    CHECK(!lpath_no_climb.found);
    const auto lpath_climb_local = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{1500, 4096, 1500}, cap_walk | cap_climb, open_chimney_sdf, -1'000'000LL, 1024u);
    CHECK(lpath_climb_local.found && lpath_climb_local.waypoints_mm.size() >= 6u);
    const auto lpath_fly_local = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{1500, 4096, 1500}, cap_fly, open_chimney_sdf, -1'000'000LL, 1024u);
    CHECK(lpath_fly_local.found && lpath_fly_local.waypoints_mm.size() >= 6u);

    // 4.8 Millimetre Multi-Body Rigid-Body Stacking, XPBD Rope/Cable Tension & Telegraphed Combat State Machine (§11.2, §11.3)
    {
        // A. Two 500 mm stone crates dropped onto flat SDF floor y = 10,000 mm -> exact vertical stacking equilibrium!
        std::array<physics::RigidBodyMm, 2> stack_boxes{};
        stack_boxes[0].id = 0;
        stack_boxes[0].shape = physics::RigidShapeKind::Box;
        stack_boxes[0].pos_mm = Vec3Mm{0, 10'380, 0};
        stack_boxes[0].half_extents_mm = Vec3Mm{250, 250, 250};
        stack_boxes[0].mass_g = 12'000;
        stack_boxes[0].restitution_u16 = 0;

        stack_boxes[1].id = 1;
        stack_boxes[1].shape = physics::RigidShapeKind::Box;
        stack_boxes[1].pos_mm = Vec3Mm{0, 11'050, 0};
        stack_boxes[1].half_extents_mm = Vec3Mm{250, 250, 250};
        stack_boxes[1].mass_g = 8'000;
        stack_boxes[1].restitution_u16 = 0;

        std::span<physics::XpbdDistanceConstraintMm> no_constraints{};
        for (int s = 0; s < 60; ++s) {
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(stack_boxes, no_constraints, flat_floor_sdf, 25);
        }
        CHECK_MSG(stack_boxes[0].grounded && std::llabs(stack_boxes[0].pos_mm.y - 10'250LL) <= 8LL,
                  "Lower crate y=" + std::to_string(stack_boxes[0].pos_mm.y));
        CHECK_MSG(stack_boxes[1].grounded && std::llabs(stack_boxes[1].pos_mm.y - 10'750LL) <= 12LL,
                  "Stacked upper crate y=" + std::to_string(stack_boxes[1].pos_mm.y));

        // B. Unilateral XPBD piton rope: slack when dist < rest_length_mm, taut & load-bearing at rest_length_mm!
        std::array<physics::RigidBodyMm, 1> load{};
        load[0].id = 0;
        load[0].shape = physics::RigidShapeKind::Sphere;
        load[0].pos_mm = Vec3Mm{0, 14'200, 0}; // 800 mm below anchor (slack!)
        load[0].half_extents_mm = Vec3Mm{200, 200, 200};
        load[0].mass_g = 10'000;

        std::array<physics::XpbdDistanceConstraintMm, 1> rope{};
        rope[0].body_a = 0;
        rope[0].anchor_to_world = true;
        rope[0].world_anchor_mm = Vec3Mm{0, 15'000, 0};
        rope[0].rest_length_mm = 2'000;
        rope[0].compliance_mm_per_kN = 0;
        rope[0].unilateral_rope = true;

        physics::PhysicsWorld::step_rigid_bodies_and_constraints(load, rope, nullptr, 20);
        CHECK_MSG(rope[0].tension_mN == 0, "Slack unilateral rope reported non-zero tension!");

        // Now hang load directly at 2,000 mm below piton anchor under gravity -> XPBD rope arrests fall & holds T ~= m*g (~98,100 mN)!
        load[0].pos_mm = Vec3Mm{0, 13'000, 0};
        load[0].vel_mm_s = Vec3Mm{0, -600, 0};
        for (int s = 0; s < 20; ++s) {
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(load, rope, nullptr, 20);
        }
        const std::int64_t rdx = load[0].pos_mm.x - rope[0].world_anchor_mm.x;
        const std::int64_t rdy = load[0].pos_mm.y - rope[0].world_anchor_mm.y;
        const std::int64_t rdz = load[0].pos_mm.z - rope[0].world_anchor_mm.z;
        const std::int64_t rope_dist = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(rdx * rdx + rdy * rdy + rdz * rdz)));
        CHECK_MSG(rope_dist <= 2'005LL && rope[0].tension_mN > 80'000LL,
                  "XPBD rope failed to arrest hanging load! dist=" + std::to_string(rope_dist) + " tension_mN=" + std::to_string(rope[0].tension_mN));

        // C. Telegraphed CombatSwingState Windup -> ActiveArc -> Recovery -> Idle
        physics::CombatSwingState swing{};
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{100}, true);
        CHECK(swing.phase == physics::CombatPhase::Windup);
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{290}, false);
        CHECK(swing.phase == physics::CombatPhase::ActiveArc);
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{420}, false);
        CHECK(swing.phase == physics::CombatPhase::Recovery);
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{670}, false);
        CHECK(swing.phase == physics::CombatPhase::Idle);
    }
}

// =============================================================================
// GATE 5: 12-Species Ecology, 18-Good / 12-Recipe Gram Balance, Epistemic, R0<->R4
// =============================================================================
void gate_5_ecology_economy_epistemic_realization() {
    std::cout << "[Gate 5] 12-Species Ecology, 18-Good/12-Recipe Gram Balance & Epistemic Separation...\n";

    const Seed128 seed = seed128_from_u64(0x55AA55AA11223344ull, 0x77889900AABBCCDDull);
    const auto rs = *config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, rs);
    simulation::run_world_genesis(w, 250u);

    CHECK(!w.Theta.events.empty());
    CHECK(!w.Theta.artifacts.empty());
    CHECK(simulation::verify_single_custodian_artifacts(w));

    // 5.1 12-Species Sunlight-Free Ecology
    CHECK(simulation::species_catalog().size() == 12u);
    for (int i = 0; i < 40; ++i) simulation::step_ecology(w, 1000);
    for (const auto& [cc, reg] : w.Lambda.regions) {
        (void)cc;
        for (std::int64_t b : reg.biomass_mg) CHECK(b >= 0);
    }

    // 5.2 Exact Integer Gram Equality across ALL 12 Recipes + Live execute_recipe Conservation!
    CHECK(simulation::goods_catalog().size() == 18u);
    const auto& recipes = simulation::recipes_catalog();
    CHECK(recipes.size() == 12u);
    for (const auto& r : recipes) {
        std::int64_t in_g = 0, out_g = 0;
        const bool ok = simulation::verify_recipe_gram_balance(r, &in_g, &out_g);
        CHECK_MSG(ok && in_g == out_g && in_g > 0,
                  std::string(r.recipe_id) + " in=" + std::to_string(in_g) + " out=" + std::to_string(out_g));
    }

    // Live execution conservation test across all 12 recipes
    CHECK(!w.Xi.holds.empty());
    auto& hold = w.Xi.holds[0];
    for (std::size_t g = 0; g < 18u; ++g) hold.goods_units[g] = 100;
    auto total_system_mass_g = [&]() -> std::int64_t {
        std::int64_t m = w.Hcal.conserved_vapor_sink_mL + w.Hcal.conserved_co2_sink_g;
        const auto& goods = simulation::goods_catalog();
        for (std::size_t g = 0; g < 18u; ++g) {
            m += hold.goods_units[g] * goods[g].unit_mass_g;
        }
        return m;
    };
    const std::int64_t mass_before = total_system_mass_g();
    for (std::uint8_t rid = 0; rid < 12u; ++rid) {
        CHECK(simulation::execute_recipe(w, 0u, rid));
        CHECK_MSG(total_system_mass_g() == mass_before, "mass drift after recipe " + std::to_string(rid));
    }

    // 5.3 Single-custodian artifact invariance across R0 <-> R4 transitions
    const ChunkCoord3D reg_c{0, 0, 0};
    simulation::transition_region_tier(w, reg_c, world::RealizationTier::R4);
    CHECK(simulation::verify_single_custodian_artifacts(w));
    simulation::transition_region_tier(w, reg_c, world::RealizationTier::R2);
    CHECK(simulation::verify_single_custodian_artifacts(w));
    simulation::transition_region_tier(w, reg_c, world::RealizationTier::R0);
    CHECK(simulation::verify_single_custodian_artifacts(w));

    // 5.4 Overdue Expedition Rescue Dispatch
    world::ExpeditionCharter overdue{};
    overdue.charter_id = StableId{9001, 1};
    overdue.hold_id = hold.hold_id;
    overdue.filed_route = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, -1, 0}, ChunkCoord3D{1, -1, 0}};
    overdue.departed_at = WorldTime{0};
    overdue.expected_return = WorldTime{1000};
    overdue.grace_ticks = 500;
    overdue.trapped = true;
    w.Sigma.expeditions.push_back(overdue);
    w.Omega.now.ticks = 5000; // Past expected_return + grace_ticks!
    const std::uint32_t rescues = simulation::step_expeditions_and_rescues(w);
    CHECK(rescues >= 1u);

    // 5.5 Tri-Modal Sensory AI (Zero Omniscience: lantern doused -> 0 m sight)
    simulation::SensoryQuery dark_q{};
    dark_q.observer_is_blind_troglomorph = false;
    dark_q.target_illuminance_millilux = 0; // Pitch black!
    dark_q.distance_mm = 2000;
    dark_q.emitted_sound_db = 10;
    const auto dark_res = simulation::evaluate_sensory_detection(dark_q);
    CHECK(!dark_res.detected_by_sight && dark_res.max_sight_range_mm == 0);

    simulation::SensoryQuery blind_q = dark_q;
    blind_q.observer_is_blind_troglomorph = true;
    blind_q.emitted_sound_db = 58;
    const auto blind_res = simulation::evaluate_sensory_detection(blind_q);
    CHECK(!blind_res.detected_by_sight && blind_res.detected_by_hearing);

    // 5.6 Strict Epistemic Separation (Kappa != Theta)
    const ObjectId npc_id{777, 1};
    auto& ak = w.Kappa.agent_knowledge[npc_id];
    ak.agent_id = npc_id;
    ak.visited_chunks = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}};
    ak.beliefs.push_back(world::BeliefRecord{
        w.Theta.artifacts[0].artifact_id, ChunkCoord3D{1, 0, 0}, "Artifact still in old vault", 50000, WorldTime{100}, true
    });
    // Objective Theta moves artifact to (5, -2, 3), while NPC's Kappa stays stale!
    w.Theta.artifacts[0].current_chunk = ChunkCoord3D{5, -2, 3};
    const auto map_item = simulation::author_npc_parchment_map(w, npc_id);
    CHECK(map_item.contains_outdated_drift);
    CHECK(map_item.known_chunks.size() == 2u);

    // 5.7 Cryptographically Signed Deterministic Session Replay V2 (ISLWE-REPLAY-V2) & Tamper Rejection (§10.5, §18)
    {
        const Seed128 rseed = seed128_from_u64(0x9988776655443322ull, 0x1122334455667788ull);
        const auto rrules = *config::resolve_rule_stack("default", rseed);
        world::World rw = world::World::create(rseed, rrules);
        simulation::run_world_genesis(rw, rrules.identity.history_years);

        simulation::ClockSession recorder(simulation::ClockDriverKind::RealTime, 50);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "craft", 0, 0, 0, 0, {}, ""});
        recorder.advance_real_time(rw, 150);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "sluice", 0, 32768, 0, 0, {}, ""});
        recorder.advance_real_time(rw, 150);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "excavate", 16000, 12000, 16000, 800, ChunkCoord3D{0, 0, 0}, ""});
        recorder.advance_real_time(rw, 100);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "blaze", 16384, 11200, 15000, 0, ChunkCoord3D{0, 0, 0}, "GAS"});
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "player_state", 16384, 12320, 15200, (92LL << 16) | (1LL << 8), ChunkCoord3D{0, 0, 0}, ""});
        recorder.advance_real_time(rw, 200);

        simulation::ReplaySession sess{};
        sess.master_seed = rseed;
        sess.preset_id = "default";
        sess.history_years = rrules.identity.history_years;
        sess.fixed_step_ms = 50;
        sess.end_tick = rw.Omega.now;
        sess.identity_hash = rrules.identity_hash;
        sess.gameplay_hash = rrules.gameplay_hash;
        sess.expected_final_hash = rw.compute_authoritative_hash();
        sess.commands = recorder.recorded_log();

        Blake3Hash sig{};
        const std::string signed_json = sess.to_canonical_json_signed(&sig);
        const auto parsed_sess = simulation::ReplaySession::from_json_verified(signed_json);
        CHECK(parsed_sess.has_value());
        const auto vr = simulation::run_verified_replay(*parsed_sess);
        CHECK(vr.ok && vr.commands_applied == 5u && vr.actual_final_hash == sess.expected_final_hash);

        // Adversarial tamper test: alter payload without updating session_blake3 -> MUST reject with ChecksumFailure!
        std::string tampered = signed_json;
        const auto pos = tampered.find("\"GAS\"");
        CHECK(pos != std::string::npos);
        tampered[pos + 1] = 'X';
        const auto bad_parse = simulation::ReplaySession::from_json_verified(tampered);
        CHECK(!bad_parse.has_value() && bad_parse.error().kind == FailureKind::ChecksumFailure);

        // Rule-hash mismatch rejection: corrupt identity_hash and re-sign -> run_verified_replay MUST fail closed!
        simulation::ReplaySession mismatched = sess;
        mismatched.identity_hash[0] ^= 0xFFu;
        const auto vr_mismatch = simulation::run_verified_replay(mismatched);
        CHECK(!vr_mismatch.ok);
    }
}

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
    // Flip 1 bit in CRC trailer -> MUST fail checksum!
    fcomp.back() ^= 0x01u;
    CHECK(!persistence::framed_lz_block_decompress(fcomp, payload.size()).has_value());
    // Ratio bomb test: claim 10 MiB raw from 10-byte compressed buffer -> MUST fail ParserBoundFailure!
    ParserLimits strict_lim{};
    strict_lim.max_decompression_ratio = 8u;
    const auto bomb = persistence::lz_block_decompress(comp, 10'000'000u, strict_lim);
    CHECK(!bomb.has_value() && bomb.error().kind == FailureKind::ParserBoundFailure);

    // 6.2 7-Phase Crash Recovery across fault_after_phase = 1..6 + drop_derivable_caches + compact()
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
                // Phase 5/6 wrote valid superblock -> reverse-scan must recover gen1 + 1 and new delta!
                CHECK(rep.recovered_via_reverse_scan);
                CHECK(rep.active_generation == gen1 + 1);
                const auto live_segs = reopened->read_all_live_segments();
                CHECK(live_segs.has_value());
                bool found_delta = false;
                if (live_segs) {
                    for (const auto& ls : *live_segs) {
                        if (ls.entry.segment_type == static_cast<std::uint32_t>(persistence::SegmentTypeV2::DeltaArchive) &&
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

        // Corrupt Slot A's (gen 3) superblock record on disk -> open_existing must fall back cleanly to Slot B (gen 2)!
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

        // Corrupt Slot A's (gen 3) directory record -> validation rejects gen 3 and falls back to Slot B (gen 2)!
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

        // Corrupt a live segment payload byte -> read_all_live_segments rejects with ChecksumFailure!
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

        // Header-only container with non-zero reserved byte must be rejected!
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

    // Drop derivable caches + compact() preserve world_checkpoint_hash bit-identically!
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
        {"mod.b", 5,  {}, {}},
        {"mod.a", 5,  {}, {}},
    };
    world::sort_mod_packages_deterministic(mods);
    CHECK(mods[0].package_id_utf8 == "mod.a" && mods[1].package_id_utf8 == "mod.b" && mods[2].package_id_utf8 == "mod.z");
}

// =============================================================================
// GATE 7: 24+ 3D Subjects, 12 PBR Maps, Sabine FDN Audio, Q16.16 Klatt TTS, Bidi
// =============================================================================
void gate_7_media_audio_klatt_bidi() {
    std::cout << "[Gate 7] Procedural 3D Subjects, 12 PBR Maps, Sabine FDN, Q16.16 Klatt TTS & Bidi...\n";

    const auto wk = derive_world_key(seed128_from_u64(0x77777777ull, 0x88888888ull));

    // 7.1 All canonical 3D subject recipes (>= 26)
    const auto& recipes = media::geometry::canonical_subject_recipes();
    CHECK(recipes.size() >= 26u);
    for (const auto& r : recipes) {
        const auto m = media::geometry::compile_subject_mesh(wk, r.family, r.subject_id);
        CHECK_MSG(m.has_value(), std::string(r.subject_id) + " failed");
        if (m.has_value()) {
            CHECK(!m->vertices.empty() && !m->indices.empty());
            CHECK_MSG(m->verify_bone_weight_sums(), std::string(r.subject_id) + " bone weights != 65535");
            if (r.subject_id == "item.lantern" || r.subject_id == "item.miners_safety_lamp" ||
                r.subject_id == "material.crystal" || r.subject_id == "species.snare_glowworm" ||
                (r.family == media::geometry::AssetFamily::Plant && r.subject_id.empty())) {
                CHECK_MSG(m->max_emissive >= 0.35f, std::string(r.subject_id) + " max_emissive=" + std::to_string(m->max_emissive));
            }
        }
    }

    // 7.2 All 12 Coupled PBR Material Classes
    for (std::uint8_t c = 0; c < static_cast<std::uint8_t>(media::materials::MaterialClass::Count); ++c) {
        const auto mc = static_cast<media::materials::MaterialClass>(c);
        const auto pbr = media::materials::synthesize_pbr_material(wk, mc, 64u);
        CHECK(pbr.albedo_ao_rgba8.size() == 64u * 64u * 4u);
        CHECK(pbr.normal_rough_metal_rgba8.size() == 64u * 64u * 4u);
        if (mc == media::materials::MaterialClass::Metal) {
            CHECK(pbr.mean_metallic > 0.65f);
        }
    }

    // 7.3 Hollow-Wall Drumminess Shift, Waveguide, Minnaert, 7 NHPP Ambiences, 3 DP Cultures
    const auto tap_hollow = media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap, 0.85f);
    const auto tap_solid  = media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap, 4.00f);
    CHECK(media::audio::verify_pcm_finite_clamped(tap_hollow.pcm_mono));
    CHECK(tap_hollow.fundamental_hz < tap_solid.fundamental_hz * 0.75f);

    CHECK(media::audio::verify_pcm_finite_clamped(media::audio::synthesize_waveguide(wk, 18.0f)));
    CHECK(media::audio::verify_pcm_finite_clamped(media::audio::synthesize_water(wk, 2.2f)));
    for (int f = 0; f < static_cast<int>(media::audio::AmbienceFamily::Count); ++f) {
        const auto amb = media::audio::synthesize_nhpp_ambience(wk, static_cast<media::audio::AmbienceFamily>(f), 300u);
        CHECK(media::audio::verify_pcm_finite_clamped(amb));
    }

    const auto euc = media::audio::bjorklund_euclidean_rhythm(5, 8);
    CHECK(euc.size() == 8u);
    CHECK(std::count(euc.begin(), euc.end(), true) == 5);
    for (auto cult : {media::audio::MusicCulture::Delver, media::audio::MusicCulture::Deepfolk, media::audio::MusicCulture::PluckedChamber}) {
        const auto ph = media::audio::compose_cultural_music(wk, cult, WorldTime{1000}, 1u, 32768, 16384, 600u);
        CHECK(!ph.midi_notes.empty() && media::audio::verify_pcm_finite_clamped(ph.pcm_stereo));
    }

    // 7.4 Sabine 8-Line Hadamard FDN Stability + Echolocation Delay Tap
    audio::Mixer mixer;
    mixer.configure_cavern_acoustics(2400.0f, 1100.0f, 0.08f);
    CHECK(mixer.current_rt60() >= 0.14f && mixer.current_rt60() <= 4.80f);
    mixer.trigger_echolocation_reflection(17.15f);
    CHECK(std::fabs(mixer.last_echo_delay_s() - 0.10f) < 0.005f);
    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, tap_hollow.pcm_mono, 0.9f, 0.4f);

    std::array<float, audio::kMixerBlockFrames * 2u> stereo{};
    float peak = 0.0f;
    for (int b = 0; b < 300; ++b) {
        mixer.render_block(stereo);
        for (float s : stereo) {
            CHECK(std::isfinite(s) && std::fabs(s) <= 1.0001f);
            peak = std::max(peak, std::fabs(s));
        }
    }
    CHECK(peak > 1e-3f);

    // 7.5 Pure-Q16.16 Klatt Speech Synthesis Intelligibility & Non-Repetitive Generative Music (§14.3, §14.4)
    const auto sp = media::voice::synthesize_klatt_speech(wk, "Hold the lamp high. Listen to the water echo.", 122);
    CHECK(sp.plan.claim_tag == "VOICE-KLATT-DIAGNOSTIC-v2");
    CHECK(sp.subtitle_text == sp.plan.surface_nfc);
    CHECK(sp.max_abs > 0.15f);
    CHECK(media::audio::verify_pcm_finite_clamped(sp.pcm_mono_48k));
    {
        // Prove legible upper-formant (F2/F3 > 1 kHz) energy & multi-syllable envelope modulation!
        double sum_sq = 0.0, diff_sq = 0.0;
        for (std::size_t i = 1; i < sp.pcm_mono_48k.size(); ++i) {
            const double x = sp.pcm_mono_48k[i];
            const double dx = sp.pcm_mono_48k[i] - sp.pcm_mono_48k[i - 1];
            sum_sq += x * x;
            diff_sq += dx * dx;
        }
        const double hf_ratio = std::sqrt(diff_sq / std::max(sum_sq, 1e-12));
        CHECK_MSG(hf_ratio > 0.12 && hf_ratio < 1.35,
                  "Klatt speech lacks balanced F2/F3 formant intelligibility! hf_ratio=" + std::to_string(hf_ratio));

        // Prove front vowel ("see", F2 ~ 2290 Hz) has substantially higher F2 centroid than back vowel ("saw", F2 ~ 840 Hz)!
        auto hf_metric = [&](std::string_view word) -> double {
            const auto w_sp = media::voice::synthesize_klatt_speech(wk, word, 120);
            double s2 = 0.0, d2 = 0.0;
            for (std::size_t i = 1; i < w_sp.pcm_mono_48k.size(); ++i) {
                const double v = w_sp.pcm_mono_48k[i];
                const double dv = v - w_sp.pcm_mono_48k[i - 1];
                s2 += v * v;
                d2 += dv * dv;
            }
            return std::sqrt(d2 / std::max(s2, 1e-12));
        };
        const double hf_see = hf_metric("see");
        const double hf_saw = hf_metric("saw");
        CHECK_MSG(hf_see > hf_saw * 1.22,
                  "Front vs back vowel F2 distinction too weak: hf_see=" + std::to_string(hf_see) + " hf_saw=" + std::to_string(hf_saw));

        // Prove connected non-robotic speech: continuous voiced phrase ("Hold the warm glow") has ZERO >24ms dead-silent word chops!
        const auto sp_conn = media::voice::synthesize_klatt_speech(wk, "Hold the warm glow", 118);
        std::size_t max_zero_run = 0, cur_zero_run = 0;
        const std::size_t trim = std::min<std::size_t>(2400u, sp_conn.pcm_mono_48k.size() / 5u);
        for (std::size_t k = trim; k + trim < sp_conn.pcm_mono_48k.size(); ++k) {
            if (std::fabs(sp_conn.pcm_mono_48k[k]) < 0.004f) {
                ++cur_zero_run;
                max_zero_run = std::max(max_zero_run, cur_zero_run);
            } else {
                cur_zero_run = 0;
            }
        }
        CHECK_MSG(max_zero_run < 1150u, "Connected speech still contains robotic inter-word dead silence! max_zero_run=" + std::to_string(max_zero_run));

        // Prove generative music evolves non-repetitively across consecutive section_ids!
        const auto m0 = media::audio::compose_cultural_music(wk, media::audio::MusicCulture::PluckedChamber, WorldTime{1000}, 0u, 28000, 8192, 1800u);
        const auto m1 = media::audio::compose_cultural_music(wk, media::audio::MusicCulture::PluckedChamber, WorldTime{1000}, 1u, 28000, 8192, 1800u);
        CHECK(m0.midi_notes != m1.midi_notes && m0.pcm_stereo != m1.pcm_stereo);

        // Adversarial Prosody & Allophony Verification (§14.4):
        // 1. Intervocalic alveolar tap [ɾ] on "water" has ZERO >14ms voiceless stop silence!
        const auto sp_water = media::voice::synthesize_klatt_speech(wk, "water", 120);
        std::size_t w_zero_max = 0, w_zero_cur = 0;
        const std::size_t w_trim = sp_water.pcm_mono_48k.size() / 5u;
        for (std::size_t k = w_trim; k + w_trim < sp_water.pcm_mono_48k.size(); ++k) {
            if (std::fabs(sp_water.pcm_mono_48k[k]) < 0.004f) {
                ++w_zero_cur;
                w_zero_max = std::max(w_zero_max, w_zero_cur);
            } else {
                w_zero_cur = 0;
            }
        }
        CHECK_MSG(w_zero_max < 650u, "Intervocalic tap in 'water' had robotic stop silence! w_zero_max=" + std::to_string(w_zero_max));

        // 2. Iambic lexical stress ("below" = B IH0 L OW1): 2nd half (stressed OW1) has greater RMS energy than unstressed 1st half!
        const auto sp_below = media::voice::synthesize_klatt_speech(wk, "below", 120);
        CHECK(sp_below.pcm_mono_48k.size() > 4000u);
        const std::size_t mid_b = sp_below.pcm_mono_48k.size() * 38u / 100u;
        double e_syl1 = 0.0, e_syl2 = 0.0;
        for (std::size_t k = 480u; k < mid_b; ++k) {
            e_syl1 += static_cast<double>(sp_below.pcm_mono_48k[k]) * sp_below.pcm_mono_48k[k];
        }
        for (std::size_t k = mid_b; k + 480u < sp_below.pcm_mono_48k.size(); ++k) {
            e_syl2 += static_cast<double>(sp_below.pcm_mono_48k[k]) * sp_below.pcm_mono_48k[k];
        }
        const double rms1 = std::sqrt(e_syl1 / std::max<std::size_t>(1u, mid_b - 480u));
        const double rms2 = std::sqrt(e_syl2 / std::max<std::size_t>(1u, sp_below.pcm_mono_48k.size() - 480u - mid_b));
        CHECK_MSG(rms2 > rms1 * 1.08, "Iambic word 'below' misplaced stress onto prefix syllable! rms1=" + std::to_string(rms1) + " rms2=" + std::to_string(rms2));

        // 3. ToBI Interrogative Rise ('?') vs Declarative Cadence Fall ('.'): measure autocorrelation F0 on final nuclear vowel!
        auto estimate_tail_f0_hz = [](const std::vector<float>& pcm) -> double {
            if (pcm.size() < 4800u) return 0.0;
            const std::size_t win = 1920u; // 40 ms window inside final stressed syllable
            const std::size_t start = pcm.size() - 2800u;
            double best_corr = -1e30;
            std::size_t best_lag = 400u;
            for (std::size_t lag = 180u; lag <= 640u; ++lag) { // 75 Hz .. 266 Hz
                double corr = 0.0, n0 = 0.0, n1 = 0.0;
                for (std::size_t i = 0; i < win; ++i) {
                    const double a = pcm[start + i];
                    const double b = pcm[start + i - lag];
                    corr += a * b;
                    n0 += a * a;
                    n1 += b * b;
                }
                const double norm_c = corr / std::sqrt(std::max(n0 * n1, 1e-12));
                if (norm_c > best_corr) {
                    best_corr = norm_c;
                    best_lag = lag;
                }
            }
            return 48000.0 / static_cast<double>(best_lag);
        };
        const auto sp_decl = media::voice::synthesize_klatt_speech(wk, "The cavern air is clear.", 125);
        const auto sp_ques = media::voice::synthesize_klatt_speech(wk, "Is the cavern air clear?", 125);
        const double f0_decl_tail = estimate_tail_f0_hz(sp_decl.pcm_mono_48k);
        const double f0_ques_tail = estimate_tail_f0_hz(sp_ques.pcm_mono_48k);
        CHECK_MSG(f0_ques_tail > f0_decl_tail * 1.15,
                  "Yes/No question failed to produce rising ToBI H-H% intonation! f0_ques=" +
                  std::to_string(f0_ques_tail) + " f0_decl=" + std::to_string(f0_decl_tail));

        // 4. Pinna Rear-Hemisphere Spectral Cueing (cos(az) < 0 attenuates high frequencies relative to front az = 0)
        auto render_azimuth_hf = [&](float az_rad) -> double {
            audio::Mixer pmix;
            pmix.set_bus_gain(audio::BusId::Ambience, 0.0f);
            pmix.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, sp_water.pcm_mono_48k, 0.9f, az_rad, 16000.0f);
            double s2 = 0.0, d2 = 0.0;
            std::array<float, audio::kMixerBlockFrames * 2u> blk{};
            float prev = 0.0f;
            for (int b = 0; b < 40; ++b) {
                pmix.render_block(blk);
                for (std::size_t i = 0; i < audio::kMixerBlockFrames; ++i) {
                    const float m = 0.5f * (blk[i * 2u + 0u] + blk[i * 2u + 1u]);
                    const float dm = m - prev;
                    prev = m;
                    s2 += static_cast<double>(m) * m;
                    d2 += static_cast<double>(dm) * dm;
                }
            }
            return std::sqrt(d2 / std::max(s2, 1e-12));
        };
        const double hf_front = render_azimuth_hf(0.0f);
        const double hf_rear  = render_azimuth_hf(3.14159f);
        CHECK_MSG(hf_rear < hf_front * 0.92,
                  "Pinna rear-hemisphere spectral cueing failed! hf_front=" + std::to_string(hf_front) + " hf_rear=" + std::to_string(hf_rear));
    }

    // 7.6 Shaped Bidi + Contextual Arabic + LamAlef + 512x512 R8_UNORM Glyph Atlas (§14.5)
    text::GlyphAtlas512 atlas;
    const auto g_en = atlas.shape_and_layout_utf8("ISLWE DEPTH -42m");
    const auto g_xa = atlas.shape_and_layout_utf8(text::localize_string("en-XA", "ui.new_world"));
    // Arabic with Lam+Alef ligature (U+0644 U+0627 = "\xD9\x84\xD8\xA7") and embedded digits 123
    const std::string ar_str = "\xD8\xA7\xD9\x84\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85 123"; // "السلام 123"
    const auto g_ar = atlas.shape_and_layout_utf8(ar_str);
    CHECK(!g_en.empty() && !g_xa.empty() && !g_ar.empty());

    bool found_lam_alef = false;
    std::string digit_order;
    for (const auto& gl : g_ar) {
        if (gl.is_lam_alef) found_lam_alef = true;
        if (gl.codepoint >= U'0' && gl.codepoint <= U'9') digit_order.push_back(static_cast<char>(gl.codepoint));
    }
    CHECK(found_lam_alef);
    CHECK_MSG(digit_order == "123", "embedded digits visual order=" + digit_order);

    int nonzero_px = 0;
    for (std::uint8_t px : atlas.r8_pixels()) if (px > 0) ++nonzero_px;
    CHECK(nonzero_px > 500);
}

#ifndef ISLWE_HEADLESS_ONLY
// =============================================================================
// GATE 8: Live Vulkan 1.3 GGX PBR + 6-Face Cubemap Shadow Screenshot Gate (>= 8 .bmp)
// =============================================================================
struct BmpStats {
    bool valid_header{false};
    double mean_luma{0.0};
    double stddev_luma{0.0};
    std::vector<std::uint8_t> rgb;
};

BmpStats inspect_bmp_file(const std::filesystem::path& path, std::uint32_t expected_w, std::uint32_t expected_h) {
    BmpStats st{};
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return st;
    std::array<std::uint8_t, 54> hdr{};
    ifs.read(reinterpret_cast<char*>(hdr.data()), 54);
    if (!ifs) return st;
    const std::uint32_t w = decode_u32_le(hdr.data() + 18);
    const std::uint32_t h = decode_u32_le(hdr.data() + 22);
    const std::uint16_t bpp = decode_u16_le(hdr.data() + 28);
    if (hdr[0] != 'B' || hdr[1] != 'M' || w != expected_w || h != expected_h || bpp != 24u) return st;

    const std::uint32_t stride = ((w * 3u) + 3u) & ~3u;
    std::vector<std::uint8_t> raw(static_cast<std::size_t>(stride) * h);
    ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    if (!ifs) return st;

    st.valid_header = true;
    st.rgb.resize(static_cast<std::size_t>(w) * h * 3u);
    double sum = 0.0, sum2 = 0.0;
    const std::size_t npix = static_cast<std::size_t>(w) * h;
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint8_t* row = raw.data() + static_cast<std::size_t>(y) * stride;
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint8_t b = row[x * 3u + 0u];
            const std::uint8_t g = row[x * 3u + 1u];
            const std::uint8_t r = row[x * 3u + 2u];
            const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * 3u;
            st.rgb[idx + 0] = r; st.rgb[idx + 1] = g; st.rgb[idx + 2] = b;
            const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            sum += lum;
            sum2 += lum * lum;
        }
    }
    st.mean_luma = sum / static_cast<double>(npix);
    const double var = std::max(0.0, (sum2 / static_cast<double>(npix)) - st.mean_luma * st.mean_luma);
    st.stddev_luma = std::sqrt(var);
    return st;
}

void gate_8_vulkan_shadowed_ggx_screenshots(const std::filesystem::path& capture_dir, bool keep_captures) {
    std::cout << "[Gate 8] Live Vulkan 1.3 GGX PBR + 6-Face Cubemap Shadow Screenshot Verification...\n";

    constexpr std::uint32_t kW = 1280u, kH = 720u;
    render::VulkanRenderer vk;
    render::RendererInitOptions opts{};
    opts.width = kW;
    opts.height = kH;
    opts.offscreen = true;
    opts.shadow_cubemap_size = 512u;
    const Status init_st = vk.init(opts);
    CHECK_MSG(init_st.ok(), init_st.message);
    if (!init_st.ok()) return;

    std::cout << "  GPU: " << vk.telemetry().gpu_name
              << " (dynamicRendering=" << (vk.telemetry().dynamic_rendering ? "true" : "false")
              << ", sync2=" << (vk.telemetry().synchronization2 ? "true" : "false") << ")\n";
    constexpr std::uint32_t kVulkan13Version = (1u << 22) | (3u << 12);
    if (vk.telemetry().api_version >= kVulkan13Version) {
        CHECK(vk.telemetry().dynamic_rendering);
        CHECK(vk.telemetry().synchronization2);
    }

    text::GlyphAtlas512 atlas;
    // Pre-warm Latin, en-XA, and Arabic glyphs before uploading atlas
    (void)atlas.shape_and_layout_utf8("ISLWE CHUNK (0,0,0) DEPTH -12m LANTERN SHADOWS + &");
    (void)atlas.shape_and_layout_utf8(text::localize_string("ar", "ui.new_world"));
    (void)atlas.shape_and_layout_utf8(text::localize_string("en-XA", "ui.new_world"));
    CHECK(vk.upload_glyph_atlas(atlas).ok());

    const Seed128 seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
    runtime::InfiniteWorldStreamer streamer(seed, 0u);

    std::error_code ec;
    std::filesystem::create_directories(capture_dir, ec);

    auto render_chunk_shot = [&](const char* filename,
                                 ChunkCoord3D c,
                                 float shade_mode,
                                 bool shadows,
                                 float ch4_halo,
                                 const std::string& hud_title) -> BmpStats {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, true);
        // Back camera slightly off-center while guaranteeing camera stays strictly inside open void!
        float cam_x = lx - 1.2f;
        float cam_y = ly + 0.55f;
        float cam_z = lz + 5.6f;
        for (int pull = 0; pull < 8; ++pull) {
            if (streamer.eval_local_sdf(cam_x, cam_y, cam_z) < -0.55f) break;
            cam_x = lx + (cam_x - lx) * 0.72f;
            cam_y = ly + (cam_y - ly) * 0.72f;
            cam_z = lz + (cam_z - lz) * 0.72f;
        }
        const float tgt_x = lx + 0.4f;
        const float tgt_y = ly + 0.15f;
        const float tgt_z = lz - 4.2f;

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, ch4_halo, 0.0f, 0.0f, shade_mode,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count);
        CHECK(!fr.world_vertices.empty() && !fr.world_indices.empty());

        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        // Offset lantern slightly to the side of camera so shadows cast visibly behind pillars!
        fr.push.light_pos_radius = {cam_x + 2.2f, cam_y + 0.4f, cam_z - 1.6f, 18.0f};
        fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.022f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.46f, shade_mode};
        fr.render_shadows = shadows;

        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 700.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 700.0f, 44.0f, 2.0f, 0.85f, 0.65f, 0.28f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.4f, hud_title, 0.96f, 0.92f, 0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();

        CHECK(vk.render_frame(fr).ok());
        const auto out_path = capture_dir / filename;
        CHECK(vk.capture_screenshot_bmp(out_path).ok());
        const auto st = inspect_bmp_file(out_path, kW, kH);
        CHECK_MSG(st.valid_header, std::string(filename) + " invalid BMP header");
        CHECK_MSG(st.mean_luma > 4.0, std::string(filename) + " too dark mean_luma=" + std::to_string(st.mean_luma));
        CHECK_MSG(st.stddev_luma > 6.0, std::string(filename) + " flat image stddev=" + std::to_string(st.stddev_luma));
        return st;
    };

    // 1..8: Multi-chunk, multi-depth, multi-mode subterranean captures + Shadow ON vs OFF proof!
    const auto shot_lit    = render_chunk_shot("01_chunk_0_0_0_ancient_dungeon_lit.bmp",  {0, 0, 0},  0.0f, true,  0.0f,  "CHUNK (0,0,0) | ANCIENT DUNGEON | GGX + 6-FACE SHADOWS");
    const auto shot_noshad = render_chunk_shot("01b_chunk_0_0_0_no_shadows.bmp",          {0, 0, 0},  0.0f, false, 0.0f,  "CHUNK (0,0,0) | SHADOWS OFF COMPARE");
    // Prove 6-face cubemap shadows actively occlude light (pixel delta between shadows ON vs OFF!)
    std::uint64_t diff_pixels = 0;
    for (std::size_t i = 0; i + 2 < shot_lit.rgb.size() && i + 2 < shot_noshad.rgb.size(); i += 3) {
        const int dr = std::abs(static_cast<int>(shot_lit.rgb[i]) - static_cast<int>(shot_noshad.rgb[i]));
        const int dg = std::abs(static_cast<int>(shot_lit.rgb[i + 1]) - static_cast<int>(shot_noshad.rgb[i + 1]));
        const int db = std::abs(static_cast<int>(shot_lit.rgb[i + 2]) - static_cast<int>(shot_noshad.rgb[i + 2]));
        if (dr + dg + db > 12) ++diff_pixels;
    }
    CHECK_MSG(diff_pixels > 5000u, "Shadow cubemap diff_pixels=" + std::to_string(diff_pixels));
    std::filesystem::remove(capture_dir / "01b_chunk_0_0_0_no_shadows.bmp", ec);

    (void)render_chunk_shot("02_chunk_0_0_0_normals.bmp",           {0, 0, 0},  1.0f, true, 0.0f,  "CHUNK (0,0,0) | SMOOTH ANALYTICAL NORMALS");
    (void)render_chunk_shot("03_chunk_0_0_0_albedo.bmp",            {0, 0, 0},  2.0f, true, 0.0f,  "CHUNK (0,0,0) | LINEAR ALBEDO");
    (void)render_chunk_shot("04_chunk_0_0_0_depth.bmp",             {0, 0, 0},  3.0f, true, 0.0f,  "CHUNK (0,0,0) | EXPONENTIAL DEPTH");
    (void)render_chunk_shot("05_chunk_1_0_0_delver_mine.bmp",       {1, 0, 0},  0.0f, true, 0.35f, "CHUNK (1,0,0) | DELVER MINE | CH4 HALO 2.5%");
    (void)render_chunk_shot("06_chunk_neg1_0_0_crystal_rift.bmp",   {-1, 0, 0}, 0.0f, true, 0.0f,  "CHUNK (-1,0,0) | CRYSTAL RIFT");
    (void)render_chunk_shot("07_chunk_0_neg1_0_flooded_grotto.bmp", {0, -1, 0}, 0.0f, true, 0.0f,  "CHUNK (0,-1,0) | DEPTH -33m | FLOODED GROTTO");
    (void)render_chunk_shot("08_chunk_0_neg3_0_deep_cavern.bmp",    {0, -3, 0}, 0.0f, true, 0.0f,  "CHUNK (0,-3,0) | DEPTH -98m | DEEP CAVERN");

    // 10: Hierarchical 3-Tier LOD Visualization (LOD0 Emerald / LOD1 Amber / LOD2 Azure) down multi-chunk corridor
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto pn = generation::speleogenesis::compute_shared_portal_3d(streamer.world_key(), 0, 0, 0, 2);
        const float cam_x = static_cast<float>(pn.offset_u_mm) * 0.001f;
        const float cam_y = 13.0f;
        const float cam_z = 22.0f;
        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 4.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights);
        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, cam_x, cam_y - 0.3f, cam_z - 28.0f, 0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 1.4f, cam_y + 0.4f, cam_z - 2.0f, 24.0f};
        fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.014f};
        fr.push.key_color_shade = {1.00f, 0.82f, 0.56f, 4.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 780.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 780.0f, 44.0f, 2.0f, 0.30f, 0.88f, 0.55f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.35f, "HIERARCHICAL LOD TIERS | EMERALD=LOD0  AMBER=LOD1  AZURE=LOD2", 0.94f, 0.96f, 0.92f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p10 = capture_dir / "10_lod_tiers_visualization.bmp";
        CHECK(vk.capture_screenshot_bmp(p10).ok());
        const auto st10 = inspect_bmp_file(p10, kW, kH);
        CHECK(st10.valid_header && st10.mean_luma > 4.0 && st10.stddev_luma > 6.0);
    }

    // 11: Open Vertical Drop Shaft & Walkable Helical Spiral Ramp Descent into (0,-1,0)
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto p0 = streamer.ensure_plan(0, 0, 0);
        // Position camera on the chamber side of the drop shaft rim, looking down into the open drop pit!
        const float dx_to_hub = p0->hub_cx - p0->down_shaft_x;
        const float dz_to_hub = p0->hub_cz - p0->down_shaft_z;
        const float dl = std::max(std::sqrt(dx_to_hub * dx_to_hub + dz_to_hub * dz_to_hub), 0.1f);
        float cam_x = p0->down_shaft_x + (dx_to_hub / dl) * (p0->down_shaft_r + 2.6f);
        float cam_z = p0->down_shaft_z + (dz_to_hub / dl) * (p0->down_shaft_r + 2.6f);
        float cam_y = p0->floor_y + 2.65f;
        if (streamer.eval_local_sdf(cam_x, cam_y, cam_z) >= -0.35f) {
            cam_x = lx; cam_y = ly + 0.5f; cam_z = lz;
        }
        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights);
        const auto proj = render::make_vulkan_perspective(1.12f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z,
                                               p0->down_shaft_x, p0->floor_y - 7.5f, p0->down_shaft_z,
                                               0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {p0->down_shaft_x, p0->floor_y + 1.8f, p0->down_shaft_z, 24.0f};
        fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.018f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.46f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 760.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 760.0f, 44.0f, 2.0f, 0.85f, 0.65f, 0.28f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.35f, "OPEN DROP SHAFT + WALKABLE SPIRAL RAMP | (0,0,0) TO (0,-1,0)", 0.96f, 0.92f, 0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p11 = capture_dir / "11_vertical_shaft_and_spiral_ramp.bmp";
        CHECK(vk.capture_screenshot_bmp(p11).ok());
        const auto st11 = inspect_bmp_file(p11, kW, kH);
        CHECK(st11.valid_header && st11.mean_luma > 4.0 && st11.stddev_luma > 6.0);
    }

    // 12: Live 3D NPC Warden-Surveyor + Sanctum Map Dais + 1st-Person Davy Safety Lamp & Survey Hammer
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto p0 = streamer.ensure_plan(0, 0, 0);
        const float cam_x = p0->hub_cx + 1.2f;
        const float cam_y = p0->floor_y + 1.68f;
        const float cam_z = p0->hub_cz + 0.6f;
        const float tgt_x = p0->hub_cx + 2.9f;
        const float tgt_y = p0->floor_y + 1.05f;
        const float tgt_z = p0->hub_cz - 2.6f;
        const float yaw_12 = std::atan2(tgt_x - cam_x, -(tgt_z - cam_z));
        const float pitch_12 = -0.14f;
        runtime::FpsControllerState vm_ctrl{};
        vm_ctrl.lantern_lit = true;

        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count, &mvp, &vm_ctrl, yaw_12, pitch_12);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 0.3f, cam_y - 0.15f, cam_z - 0.3f, 20.0f};
        fr.push.fog_color_density = {0.008f, 0.012f, 0.018f, 0.020f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.48f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 830.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 830.0f, 44.0f, 2.0f, 0.90f, 0.70f, 0.32f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.32f, "LIVE 3D WARDEN NPC + MAP DAIS + 1ST-PERSON DAVY LAMP + HAMMER", 0.96f, 0.92f, 0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p12 = capture_dir / "12_npc_and_first_person_tools.bmp";
        CHECK(vk.capture_screenshot_bmp(p12).ok());
        const auto st12 = inspect_bmp_file(p12, kW, kH);
        CHECK(st12.valid_header && st12.mean_luma > 4.0 && st12.stddev_luma > 6.0);
    }

    // 13: Delver Mine (1,0,0) — Riveted Iron Minecart on Steel Haulage Rails + Master Delver NPC
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(1, 0, 0, lx, ly, lz, true);
        const auto pm = streamer.ensure_plan(1, 0, 0);
        const float cam_x = (pm->hub_cx - 32.768f) + 1.6f;
        const float cam_y = pm->floor_y + 1.68f;
        const float cam_z = pm->hub_cz + 2.4f;
        const float tgt_x = (pm->hub_cx - 32.768f) - 1.2f;
        const float tgt_y = pm->floor_y + 0.85f;
        const float tgt_z = pm->hub_cz - 2.2f;
        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.18f, 0.0f, 0.0f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x, cam_y + 0.2f, cam_z, 20.0f};
        fr.push.fog_color_density = {0.008f, 0.011f, 0.018f, 0.022f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.48f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 800.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 800.0f, 44.0f, 2.0f, 0.90f, 0.70f, 0.32f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.32f, "DELVER MINE (1,0,0) | OPERABLE MINECART + MASTER DELVER NPC", 0.96f, 0.92f, 0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p13 = capture_dir / "13_delver_mine_cart_and_npc.bmp";
        CHECK(vk.capture_screenshot_bmp(p13).ok());
        const auto st13 = inspect_bmp_file(p13, kW, kH);
        CHECK(st13.valid_header && st13.mean_luma > 4.0 && st13.stddev_luma > 6.0);
    }

    // 14: Underwater Beer-Lambert Siphon Dive Optics + Caustics + Blind Cavefish in FloodedGrotto (0,-1,0)
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, -1, 0, lx, ly, lz, true);
        const auto pf = streamer.ensure_plan(0, -1, 0);
        const float local_wy = pf->water_y - (-32.768f);
        const float cam_x = pf->hub_cx - 2.2f;
        const float cam_y = local_wy - 0.62f; // Submerged below water_y!
        const float cam_z = pf->hub_cz + 3.2f;
        const float tgt_x = pf->hub_cx + 1.6f;
        const float tgt_y = local_wy - 0.30f;
        const float tgt_z = pf->hub_cz - 1.5f;
        const auto proj = render::make_vulkan_perspective(1.12f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 128.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.12f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 0.4f, cam_y + 0.3f, cam_z - 0.4f, 16.0f};
        fr.push.fog_color_density = {0.015f, 0.085f, 0.095f, 0.095f};
        fr.push.key_color_shade = {0.58f, 0.92f, 0.88f, 0.0f};
        fr.render_shadows = false;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.03f, 0.10f, 0.12f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.25f, 0.88f, 0.85f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.30f, "SUBMERGED SIPHON DIVE | BEER-LAMBERT OPTICS + CAUSTICS + CAVEFISH", 0.82f, 0.98f, 0.96f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p14 = capture_dir / "14_underwater_siphon_dive_optics.bmp";
        CHECK(vk.capture_screenshot_bmp(p14).ok());
        const auto st14 = inspect_bmp_file(p14, kW, kH);
        CHECK(st14.valid_header && st14.mean_luma > 3.0 && st14.stddev_luma > 4.0);
    }

    // 15: Hostile Blind Chitinous Echo Stalker + Bioluminescent Glow-Fungus Grove + Mycelial Webs in (0, 0, -1)
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, -1, lx, ly, lz, true);
        const auto pnc = streamer.ensure_plan(0, 0, -1);
        const float st_x = pnc->hub_cx - 1.6f;
        const float st_z = (pnc->hub_cz - (-32.768f)) - 1.4f;
        const float cam_x = st_x + 2.15f;
        const float cam_y = pnc->floor_y + 1.48f;
        const float cam_z = st_z + 2.05f;
        const float tgt_x = st_x - 0.55f;
        const float tgt_y = pnc->floor_y + 0.55f;
        const float tgt_z = st_z - 0.50f;
        const auto proj = render::make_vulkan_perspective(1.08f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x - 0.3f, cam_y + 0.25f, cam_z - 0.3f, 20.0f};
        fr.push.fog_color_density = {0.008f, 0.012f, 0.018f, 0.020f};
        fr.push.key_color_shade = {1.00f, 0.80f, 0.52f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.22f, 0.92f, 0.72f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.30f, "HOSTILE ECHO STALKER + BIOLUMINESCENT FLORA + VAULT BATS (0,0,-1)", 0.92f, 0.98f, 0.94f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p15 = capture_dir / "15_echo_stalker_and_biolum_flora.bmp";
        CHECK(vk.capture_screenshot_bmp(p15).ok());
        const auto st15 = inspect_bmp_file(p15, kW, kH);
        CHECK(st15.valid_header && st15.mean_luma > 4.0 && st15.stddev_luma > 6.0);
    }

    // 16: Flooded Hole Seamless Rimstone Collar + Plunging 3D Waterfall Curtain (Zero Water Gaps!)
    {
        std::int64_t fcx = 0, fcy = -1, fcz = 0;
        for (std::int64_t wy_c = -1; wy_c >= -3; --wy_c) {
            bool done = false;
            for (std::int64_t wz_c = -3; wz_c <= 3 && !done; ++wz_c) {
                for (std::int64_t wx_c = -3; wx_c <= 3 && !done; ++wx_c) {
                    const auto wp = streamer.ensure_plan(wx_c, wy_c, wz_c);
                    if (wp->has_water && wp->portal_down) {
                        fcx = wx_c; fcy = wy_c; fcz = wz_c;
                        done = true;
                    }
                }
            }
            if (done) break;
        }
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(fcx, fcy, fcz, lx, ly, lz, true);
        const auto pfh = streamer.ensure_plan(fcx, fcy, fcz);
        const float ox = static_cast<float>(fcx) * 32.768f;
        const float oy = static_cast<float>(fcy) * 32.768f;
        const float oz = static_cast<float>(fcz) * 32.768f;
        const float sx_l = pfh->down_shaft_x - ox;
        const float sz_l = pfh->down_shaft_z - oz;
        const float wy_l = pfh->water_y - oy;
        const float dx_h = (pfh->hub_cx - ox) - sx_l;
        const float dz_h = (pfh->hub_cz - oz) - sz_l;
        const float dl = std::max(std::hypot(dx_h, dz_h), 0.1f);
        float cam_x = sx_l + (dx_h / dl) * (pfh->down_shaft_r + 2.55f);
        float cam_z = sz_l + (dz_h / dl) * (pfh->down_shaft_r + 2.55f);
        float cam_y = wy_l + 2.35f;
        if (streamer.eval_local_sdf(cam_x, cam_y, cam_z) >= -0.35f) {
            cam_x = lx; cam_y = ly + 0.6f; cam_z = lz;
        }
        const auto proj = render::make_vulkan_perspective(1.12f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, sx_l, wy_l - 3.6f, sz_l, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {sx_l + (dx_h / dl) * 0.8f, wy_l + 1.8f, sz_l + (dz_h / dl) * 0.8f, 22.0f};
        fr.push.fog_color_density = {0.006f, 0.012f, 0.016f, 0.018f};
        fr.push.key_color_shade = {0.96f, 0.84f, 0.62f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.04f, 0.08f, 0.12f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.30f, 0.88f, 0.92f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.30f, "FLOODED DROP SHAFT | RADIAL WATER COLLAR + 3D PLUNGING WATERFALL", 0.92f, 0.98f, 1.0f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p16 = capture_dir / "16_flooded_hole_3d_waterfall.bmp";
        CHECK(vk.capture_screenshot_bmp(p16).ok());
        const auto st16 = inspect_bmp_file(p16, kW, kH);
        CHECK(st16.valid_header && st16.mean_luma > 4.0 && st16.stddev_luma > 6.0);
    }

    // 17: Epistemic Checkpoint Breadcrumb Waystone + Glowing Directional Chevron Return Path Trail!
    {
        runtime::InfiniteWorldStreamer bc_vis(seed, 0u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        bc_vis.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto p0v = bc_vis.ensure_plan(0, 0, 0);
        const float bc_x = p0v->portal_n_u - 0.25f;
        const float bc_z = 11.8f;
        lx = bc_x;
        lz = bc_z;
        ly = p0v->floor_y + 1.68f;
        runtime::FpsControllerState vctrl{};
        (void)bc_vis.place_checkpoint_breadcrumb(lx, ly, lz, vctrl, 0.0f);
        for (int s = 0; s < 75; ++s) {
            const float wx = (s < 38) ? 0.28f : -0.22f;
            const float wz = -1.0f;
            bc_vis.step_fps_controller(lx, ly, lz, vctrl, wx, wz, 0.0f, false, false, false, false, 0.025f, 0.0f, 0.0f);
        }
        (void)bc_vis.set_breadcrumb_beacon_active(true, lx, ly, lz, vctrl, 3.14f);

        const float cam_x = lx + 0.30f;
        const float cam_y = p0v->floor_y + 1.62f;
        const float cam_z = lz - 0.65f;
        const float tgt_x = bc_x;
        const float tgt_y = p0v->floor_y + 0.52f;
        const float tgt_z = bc_z;
        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        bc_vis.build_render_scene(2.4f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                  fr.world_vertices, fr.world_indices, fr.lights,
                                  &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x, cam_y + 0.2f, cam_z, 18.5f};
        fr.push.fog_color_density = {0.007f, 0.011f, 0.017f, 0.020f};
        fr.push.key_color_shade = {0.95f, 0.78f, 0.50f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 860.0f, 44.0f, 0.04f, 0.08f, 0.11f, 0.84f);
        hud.add_rect_outline(18.0f, 16.0f, 860.0f, 44.0f, 2.0f, 0.30f, 0.94f, 0.80f, 0.92f);
        hud.add_text(30.0f, 28.0f, 1.28f, "CHECKPOINT BREADCRUMB WAYSTONE + EXPLORED-ONLY GLOWING BEACON PATH", 0.90f, 1.0f, 0.96f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p17 = capture_dir / "17_breadcrumb_beacon_glowing_path.bmp";
        CHECK(vk.capture_screenshot_bmp(p17).ok());
        const auto st17 = inspect_bmp_file(p17, kW, kH);
        CHECK(st17.valid_header && st17.mean_luma > 4.0 && st17.stddev_luma > 6.0);
    }

    // 18: DelverMine Vertical Hoist Cage Lift + Graded Forged-Steel Haulage Rails & Timber Shoring in (2, 0, 3)!
    {
        runtime::InfiniteWorldStreamer hoist_vis(seed, 0u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        hoist_vis.teleport_to_chunk(2, 0, 3, lx, ly, lz, true);
        const auto p4 = hoist_vis.ensure_plan(2, 0, 3);
        const float hsx = p4->down_shaft_x - 2.0f * 32.768f;
        const float hsz = p4->down_shaft_z - 3.0f * 32.768f;
        const float cam_x = hsx - 3.8f;
        const float cam_y = p4->floor_y + 1.85f;
        const float cam_z = hsz - 3.6f;
        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, hsx, p4->floor_y + 0.95f, hsz, 0.0f, 1.0f, 0.0f);
        const auto vp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        hoist_vis.build_render_scene(2.8f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                     fr.world_vertices, fr.world_indices, fr.lights,
                                     &fr.shadow_index_count, &vp);
        fr.push.mvp = vp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x, cam_y + 0.25f, cam_z, 19.0f};
        fr.push.fog_color_density = {0.010f, 0.013f, 0.019f, 0.022f};
        fr.push.key_color_shade = {1.00f, 0.80f, 0.50f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.05f, 0.06f, 0.09f, 0.84f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.92f, 0.68f, 0.32f, 0.92f);
        hud.add_text(30.0f, 28.0f, 1.25f, "DELVER MINE (2,0,3) | COUNTERWEIGHT HOIST CAGE LIFT & TIMBER SHORING", 0.98f, 0.90f, 0.72f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p18 = capture_dir / "18_mine_hoist_cage_and_rails.bmp";
        CHECK(vk.capture_screenshot_bmp(p18).ok());
        const auto st18 = inspect_bmp_file(p18, kW, kH);
        CHECK(st18.valid_header && st18.mean_luma > 3.5 && st18.stddev_luma > 5.0);
    }

    // 19: Subterranean Settlement (0, 0, 1) — Parabolic Arched Stone Bridge, Flowing River, Rotating Undershot Waterwheel & Forge (§9.3) + Live Offscreen Resize!
    {
        runtime::InfiniteWorldStreamer set_vis(seed, 0u);
        float sx = 16.384f, sy = 12.4f, sz = 16.384f;
        set_vis.teleport_to_chunk(0, 0, 1, sx, sy, sz, true);
        const auto ps = set_vis.ensure_plan(0, 0, 1);
        const float cam_x = ps->hub_cx - 2.1f;
        const float cam_y = ps->floor_y + 2.55f;
        const float cam_z = (ps->hub_cz - 32.768f) - 5.2f;
        const float tgt_x = ps->hub_cx + 3.0f;
        const float tgt_y = ps->floor_y + 1.15f;
        const float tgt_z = (ps->hub_cz - 32.768f) + 2.2f;

        // Verify live VulkanRenderer::resize(960, 540) -> render -> resize(1280, 720) cleanly recreates attachments!
        CHECK(vk.resize(960u, 540u).ok());
        CHECK(vk.telemetry().width == 960u && vk.telemetry().height == 540u);
        {
            const auto proj_sm = render::make_vulkan_perspective(1.10f, 960.0f / 540.0f, 0.08f, 256.0f);
            const auto view_sm = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
            const auto vp_sm = render::mul_mat4(proj_sm, view_sm);
            render::RenderFrameDesc fr_sm{};
            set_vis.build_render_scene(3.1f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                       fr_sm.world_vertices, fr_sm.world_indices, fr_sm.lights,
                                       &fr_sm.shadow_index_count, &vp_sm);
            fr_sm.push.mvp = vp_sm;
            fr_sm.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
            fr_sm.push.light_pos_radius = {cam_x + 0.5f, cam_y + 0.3f, cam_z + 0.5f, 20.0f};
            fr_sm.push.fog_color_density = {0.010f, 0.014f, 0.020f, 0.018f};
            fr_sm.push.key_color_shade = {1.00f, 0.82f, 0.54f, 0.0f};
            fr_sm.render_shadows = true;
            CHECK(vk.render_frame(fr_sm).ok());
        }
        CHECK(vk.resize(kW, kH).ok());
        CHECK(vk.telemetry().width == kW && vk.telemetry().height == kH);

        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto vp = render::mul_mat4(proj, view);
        render::RenderFrameDesc fr{};
        set_vis.build_render_scene(3.4f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                   fr.world_vertices, fr.world_indices, fr.lights,
                                   &fr.shadow_index_count, &vp);
        fr.push.mvp = vp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 0.6f, cam_y + 0.3f, cam_z + 0.6f, 22.0f};
        fr.push.fog_color_density = {0.010f, 0.014f, 0.020f, 0.016f};
        fr.push.key_color_shade = {1.00f, 0.82f, 0.54f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 880.0f, 44.0f, 0.05f, 0.06f, 0.09f, 0.84f);
        hud.add_rect_outline(18.0f, 16.0f, 880.0f, 44.0f, 2.0f, 0.96f, 0.78f, 0.36f, 0.92f);
        hud.add_text(30.0f, 28.0f, 1.25f, "SUBTERRANEAN SETTLEMENT (0,0,1) | PARABOLIC ARCHED BRIDGE & WATERWHEEL FORGE", 0.98f, 0.92f, 0.74f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p19 = capture_dir / "19_subterranean_settlement_0_0_1.bmp";
        CHECK(vk.capture_screenshot_bmp(p19).ok());
        const auto st19 = inspect_bmp_file(p19, kW, kH);
        CHECK(st19.valid_header && st19.mean_luma > 4.0 && st19.stddev_luma > 6.0);
    }

    // 9: Procedural 3D Asset PBR Studio Turntable (UV mode) + ImmediateDeck + Arabic & en-XA Bidi HUD
    {
        const auto wk = derive_world_key(seed);
        const auto pbr = media::materials::synthesize_pbr_material(wk, media::materials::MaterialClass::Metal, 128u);
        CHECK(vk.upload_pbr_textures(pbr.width, pbr.height, pbr.albedo_ao_rgba8.data(), pbr.normal_rough_metal_rgba8.data()).ok());
        const auto subj_res = media::geometry::compile_subject_mesh(wk, media::geometry::AssetFamily::Manufactured, "item.miners_safety_lamp");
        CHECK(subj_res.has_value());
        const auto& subj = *subj_res;

        render::RenderFrameDesc fr{};
        fr.world_vertices.reserve(subj.vertices.size());
        for (const auto& v : subj.vertices) {
            const float x = static_cast<float>(v.p.x) * 0.001f;
            const float y = static_cast<float>(v.p.y) * 0.001f;
            const float z = static_cast<float>(v.p.z) * 0.001f;
            const float nx = static_cast<float>(v.nx_q16) / 65536.0f;
            const float ny = static_cast<float>(v.ny_q16) / 65536.0f;
            const float nz = static_cast<float>(v.nz_q16) / 65536.0f;
            const float u = static_cast<float>(v.u_q16) / 65536.0f;
            const float vv = static_cast<float>(v.v_q16) / 65536.0f;
            fr.world_vertices.push_back({x, y, z, nx, ny, nz, u, vv, v.r, v.g, v.b, 1.0f});
        }
        fr.world_indices = subj.indices;

        const auto proj = render::make_vulkan_perspective(0.85f, static_cast<float>(kW) / static_cast<float>(kH), 0.05f, 40.0f);
        const auto view = render::make_look_at(0.75f, 0.52f, 1.15f, 0.0f, 0.22f, 0.0f, 0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {0.75f, 0.52f, 1.15f, 0.0f}; // w=0.0 => UV-mode coupled PBR textures!
        fr.push.light_pos_radius = {1.4f, 1.6f, 1.2f, 12.0f};
        fr.push.fog_color_density = {0.02f, 0.025f, 0.035f, 0.01f};
        fr.push.key_color_shade = {1.15f, 0.98f, 0.82f, 0.0f};
        fr.lights.meta = {2.0f, 1.0f, -10.0f, 3.0f};
        fr.lights.pos_rad[0] = {-1.8f, 0.9f, 1.0f, 10.0f};
        fr.lights.col_int[0] = {0.35f, 0.68f, 1.00f, 1.8f};
        fr.lights.pos_rad[1] = {0.0f, 1.2f, -1.6f, 10.0f};
        fr.lights.col_int[1] = {1.00f, 0.65f, 0.25f, 2.0f};
        fr.render_shadows = true;

        render::HudCanvas hud(kW, kH, &atlas);
        ui::ImmediateDeck deck;
        deck.begin_frame(&hud, 0.0f, 0.0f, false, false);
        deck.begin_panel("PBR ASSET STUDIO & BIDI PROOF", 20.0f, 20.0f, 460.0f, 210.0f);
        const std::vector<std::string_view> tabs = {"Universe", "Assets", "TTS/UX"};
        (void)deck.tab_bar(tabs, 1);
        hud.add_text(34.0f, 102.0f, 1.35f, "EN: DAVY SAFETY LANTERN (UV PBR)", 0.95f, 0.92f, 0.85f, 1.0f);
        hud.add_text(34.0f, 134.0f, 1.35f, text::localize_string("en-XA", "ui.new_world"), 0.85f, 0.95f, 0.72f, 1.0f);
        hud.add_text(34.0f, 166.0f, 1.45f, text::localize_string("ar", "ui.new_world"), 0.98f, 0.84f, 0.48f, 1.0f);
        deck.end_panel();
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();

        CHECK(vk.render_frame(fr).ok());
        const auto p9 = capture_dir / "09_asset_pbr_turntable_arabic_hud.bmp";
        CHECK(vk.capture_screenshot_bmp(p9).ok());
        const auto st9 = inspect_bmp_file(p9, kW, kH);
        CHECK(st9.valid_header && st9.mean_luma > 3.0 && st9.stddev_luma > 5.0);

        // Export & verify both Natural Offline OS Voice and Pure-Q16.16 Klatt Voice .wav clips!
        const auto sp_nat = audio::synthesize_speech_48k(
            wk, "Master Delver here. Safety lamp is steady, and the cavern air is clear and breathable.", 118, 1u, true);
        const auto sp_klt = audio::synthesize_speech_48k(
            wk, "Master Delver here. Safety lamp is steady, and the cavern air is clear and breathable.", 118, 1u, false);
        CHECK(!sp_nat.pcm_mono_48k.empty() && media::audio::verify_pcm_finite_clamped(sp_nat.pcm_mono_48k));
        CHECK(!sp_klt.pcm_mono_48k.empty() && !sp_klt.used_natural_os_voice);
        if (keep_captures) {
            CHECK(audio::write_wav_mono_48k(capture_dir / "tts_natural_os.wav", sp_nat.pcm_mono_48k));
            CHECK(audio::write_wav_mono_48k(capture_dir / "tts_klatt_q16.wav", sp_klt.pcm_mono_48k));

            // End-to-end In-Game Mixer + Ambience + Prior Hammer Echo + Binaural ITD + Sabine Cavern Reverb Proof!
            audio::Mixer live_mix;
            live_mix.configure_cavern_acoustics(1950.0f, 860.0f, 0.065f);
            live_mix.trigger_echolocation_reflection(3.2f); // Previously caused permanent Dalek comb flanging!
            auto air_bed = media::audio::synthesize_nhpp_ambience(wk, media::audio::AmbienceFamily::Airflow, 4500u, 90u);
            live_mix.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, std::move(air_bed), 0.12f, 0.0f, 9000.0f, true);
            live_mix.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, sp_nat.pcm_mono_48k, 0.94f, -0.35f, 16500.0f, false);

            const std::size_t n_blocks = (sp_nat.pcm_mono_48k.size() / audio::kMixerBlockFrames) + 28u;
            std::vector<float> mixed_left;
            mixed_left.reserve(n_blocks * audio::kMixerBlockFrames);
            std::array<float, audio::kMixerBlockFrames * 2u> blk{};
            for (std::size_t bi = 0; bi < n_blocks; ++bi) {
                live_mix.render_block(blk);
                for (std::size_t f = 0; f < audio::kMixerBlockFrames; ++f) {
                    mixed_left.push_back(blk[f * 2u]);
                }
            }
            CHECK(audio::write_wav_mono_48k(capture_dir / "tts_cavern_reverb_mix.wav", mixed_left));
        }
    }

    vk.shutdown();
    if (!keep_captures) {
        std::filesystem::remove_all(capture_dir, ec);
    }
}
#endif // !ISLWE_HEADLESS_ONLY

} // namespace

int main(int argc, char** argv) {
    ScopedDeterministicFp fp_guard;
    std::filesystem::path capture_dir = std::filesystem::temp_directory_path() / "islwe_vk_screenshots";
    bool keep_captures = false;
    bool skip_gpu = false;
    std::set<int> selected_gates;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            std::cout << "islwe_tests " << kEngineVersion << "\n"
                      << "Usage: islwe_tests [--gate <1..8>] [--capture-dir <dir>] [--skip-gpu]\n";
            return 0;
        }
        if (arg == "--version" || arg == "-V") {
            std::cout << "islwe_tests " << kEngineVersion << "\n";
            return 0;
        }
        if (arg == "--skip-gpu") {
            skip_gpu = true;
        } else if (arg == "--capture-dir" && i + 1 < argc) {
            capture_dir = argv[++i];
            keep_captures = true;
        } else if (arg == "--gate" && i + 1 < argc) {
            const int g = std::atoi(argv[++i]);
            if (g < 1 || g > 8) {
                std::cerr << "Invalid --gate value (expected 1..8): " << g << "\n";
                return 2;
            }
            selected_gates.insert(g);
        }
    }

    auto should_run = [&](int gate_num) -> bool {
        return selected_gates.empty() || selected_gates.contains(gate_num);
    };

    auto run_gate = [&](int gate_num, const char* gate_name, auto&& fn) {
        if (!should_run(gate_num)) return;
        const int a0 = g_assertions;
        const int f0 = g_failures;
        fn();
        const int a_run = g_assertions - a0;
        const int f_run = g_failures - f0;
        std::cout << "  -> Gate " << gate_num << " (" << gate_name << "): "
                  << (a_run - f_run) << "/" << a_run << " assertions passed ("
                  << f_run << " failures)\n";
    };

    run_gate(1, "crypto_math_config", gate_1_crypto_math_config);
    run_gate(2, "spatial_and_predicates", gate_2_spatial_and_predicates);
    run_gate(3, "sdf_surfacenets_portal_lattice", gate_3_sdf_surfacenets_portal_lattice);
    run_gate(4, "geology_hydro_gas_structure_dungeons", gate_4_geology_hydro_gas_structure_dungeons);
    run_gate(5, "ecology_economy_epistemic_realization", gate_5_ecology_economy_epistemic_realization);
    run_gate(6, "persistence_crash_recovery_sandbox", gate_6_persistence_crash_recovery_sandbox);
    run_gate(7, "media_audio_klatt_bidi", gate_7_media_audio_klatt_bidi);
#ifndef ISLWE_HEADLESS_ONLY
    if (should_run(8)) {
        if (!skip_gpu) {
            run_gate(8, "vulkan_shadowed_ggx_screenshots", [&]() {
                gate_8_vulkan_shadowed_ggx_screenshots(capture_dir, keep_captures);
            });
        } else {
            std::cout << "[Gate 8] Skipped (--skip-gpu)\n";
        }
    }
#else
    (void)capture_dir;
    (void)keep_captures;
    (void)skip_gpu;
    if (should_run(8)) {
        if (!selected_gates.empty()) {
            std::cerr << "[Gate 8] Unavailable in ISLWE_HEADLESS_ONLY build.\n";
            return 2;
        }
        std::cout << "[Gate 8] Skipped (ISLWE_HEADLESS_ONLY build)\n";
    }
#endif

    std::cout << "\n========================================\n"
              << "ISLWE Verification Suite: " << (g_assertions - g_failures) << "/" << g_assertions
              << " assertions passed (" << g_failures << " failures)\n"
              << "========================================\n";
    return (g_failures == 0) ? 0 : 1;
}
