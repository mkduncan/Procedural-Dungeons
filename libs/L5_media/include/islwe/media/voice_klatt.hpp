#pragma once

#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::media::voice {

enum class VoiceClaim : std::uint8_t {
    DiagnosticParametricFormant = 0, // Honest disclosure ("VOICE-KLATT-DIAGNOSTIC-v2") (§15.4.1)
};

// Pure-Integer Fixed-Point Unity-DC Klatt Cascade Resonator (ZERO <cmath>) (§15.4.1)
// Public Q16.16 invariant: a_q16 + b1_q16 - r2_q16 == 65536 identically.
// Internal Q28 coefficients + Q24 state eliminate Q16 low-F1 frequency quantization and DC deadband.
struct CascadeResonatorQ16 {
    std::int64_t a_q16{65536};
    std::int64_t b1_q16{0};
    std::int64_t r2_q16{0};
    std::int64_t y1{0};
    std::int64_t y2{0};

    std::int64_t a_q28{1LL << 28};
    std::int64_t b1_q28{0};
    std::int64_t r2_q28{0};
    std::int64_t y1_q24{0};
    std::int64_t y2_q24{0};

    static constexpr std::int64_t mul_q30(std::int64_t a, std::int64_t b) noexcept {
        return floor_div(a * b + (1LL << 29), 1LL << 30);
    }

    static constexpr std::int64_t cos_q30_small(std::int64_t w_q30) noexcept {
        constexpr std::int64_t kQ30 = 1LL << 30;
        const std::int64_t w2 = mul_q30(w_q30, w_q30);
        std::int64_t term = kQ30;
        std::int64_t sum = kQ30;
        constexpr std::array<std::int64_t, 6> kDivs = {2LL, 12LL, 30LL, 56LL, 90LL, 132LL};
        for (std::int64_t d : kDivs) {
            term = -floor_div(mul_q30(term, w2), d);
            sum += term;
        }
        return sum;
    }

    static constexpr std::int64_t exp_neg_q30_small(std::int64_t x_q30) noexcept {
        constexpr std::int64_t kQ30 = 1LL << 30;
        std::int64_t term = kQ30;
        std::int64_t sum = kQ30;
        for (std::int64_t k = 1; k <= 7; ++k) {
            term = -floor_div(mul_q30(term, x_q30), k);
            sum += term;
        }
        return sum;
    }

    void configure(std::int64_t f_hz, std::int64_t bw_hz) noexcept {
        constexpr std::int64_t kPiQ30 = 3373259426LL; // round(pi * 2^30)
        const std::int64_t f_clamped = std::clamp<std::int64_t>(f_hz, 120LL, 10000LL);
        const std::int64_t bw_clamped = std::clamp<std::int64_t>(bw_hz, 50LL, 4000LL);
        const std::int64_t x_q30 = floor_div(kPiQ30 * bw_clamped + 24000LL, 48000LL);
        const std::int64_t w_q30 = floor_div(2LL * kPiQ30 * f_clamped + 24000LL, 48000LL);
        const std::int64_t r_q30 = exp_neg_q30_small(x_q30);
        const std::int64_t c_q30 = cos_q30_small(w_q30);
        r2_q28 = floor_div(mul_q30(r_q30, r_q30) + 2LL, 4LL);
        b1_q28 = floor_div(mul_q30(r_q30, c_q30) + 1LL, 2LL); // 2 * r * cos in Q28
        a_q28 = (1LL << 28) - b1_q28 + r2_q28;

        r2_q16 = floor_div(r2_q28 + 2048LL, 4096LL);
        b1_q16 = floor_div(b1_q28 + 2048LL, 4096LL);
        a_q16 = 65536LL - b1_q16 + r2_q16;
    }

    std::int64_t step(std::int64_t x_q16) noexcept {
        const std::int64_t x_cl = std::clamp<std::int64_t>(x_q16, -(1LL << 24), (1LL << 24));
        const std::int64_t x_q24 = x_cl << 8;
        const std::int64_t num = a_q28 * x_q24 + b1_q28 * y1_q24 - r2_q28 * y2_q24;
        const std::int64_t y_q24 =
            std::clamp<std::int64_t>(floor_div(num + (1LL << 27), 1LL << 28), -(1LL << 32), (1LL << 32));
        y2_q24 = y1_q24;
        y1_q24 = y_q24;
        y2 = y1;
        y1 = floor_div(y_q24 + 128LL, 256LL);
        return y1;
    }

    void reset() noexcept {
        y1 = 0;
        y2 = 0;
        y1_q24 = 0;
        y2_q24 = 0;
    }
};

// Pure-Q16.16 Lip Radiation Stage: y[n] = x[n] - mul_q16(62915, x[n-1]) (1 - 0.96 z^-1) (§15.4.1)
[[nodiscard]] inline std::int64_t klatt_lip_radiation_step(std::int64_t x_q16, std::int64_t& prev_x_q16) noexcept {
    const std::int64_t y = x_q16 - math::mul_q16(62915LL, prev_x_q16);
    prev_x_q16 = x_q16;
    return y;
}

struct FormantTableRow {
    const char* symbol;
    std::int32_t f1_hz;
    std::int32_t b1_hz;
    std::int32_t f2_hz;
    std::int32_t b2_hz;
    std::int32_t f3_hz;
    std::int32_t b3_hz;
    bool is_diphthong;
    const char* diphthong_parts;
};

[[nodiscard]] const std::array<FormantTableRow, 15>& canonical_klatt_formant_table() noexcept;
[[nodiscard]] std::size_t klatt_lexicon_size() noexcept;
[[nodiscard]] std::size_t count_klatt_clauses(std::string_view text_utf8);

struct SpeechPlan {
    VoiceClaim claim{VoiceClaim::DiagnosticParametricFormant};
    std::string claim_tag{"VOICE-KLATT-DIAGNOSTIC-v2"};
    std::string surface_nfc; // Authoritative subtitle source (§15.4.1)
    std::int32_t pitch_hz{125};
    std::size_t clause_count{1};
};

struct SpeechSynthResult {
    SpeechPlan plan{};
    std::vector<float> pcm_mono_48k;
    float max_abs{0.0f};
    std::string subtitle_text; // Always derived directly from plan.surface_nfc
};

// Pure-Q16.16 Unity-DC Klatt Formant Cascade Speech Synthesis (ZERO <cmath>) (§15.4.1)
[[nodiscard]] SpeechSynthResult synthesize_klatt_speech(const WorldKey& key, std::string_view text_utf8,
                                                        std::int32_t pitch_hz = 128, std::uint32_t voice_seed = 0u);

} // namespace islwe::media::voice
