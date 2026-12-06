#include "islwe/media/audio_synth.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace islwe::media::audio {

namespace {

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kFs = static_cast<float>(kSampleRateHz);

struct FastPrng {
    PhiloxKey key{};
    PhiloxCounter ctr{};
    std::array<std::uint32_t, 4> buf{};
    int idx{4};

    FastPrng(const WorldKey& wk, std::string_view tag, std::uint32_t ord) {
        std::uint8_t s[4];
        encode_u32_le(s, ord);
        auto st = derive_philox_stream(wk, tag, s, ord);
        key = st.key;
        ctr = st.counter;
    }
    std::uint32_t next_u32() noexcept {
        if (idx >= 4) {
            buf = philox4x32_10(ctr, key);
            increment_philox_counter(ctr);
            idx = 0;
        }
        return buf[static_cast<std::size_t>(idx++)];
    }
    float next_unit() noexcept {
        return static_cast<float>(next_u32() >> 8) / 16777216.0f;
    }
    float next_signed() noexcept {
        return (static_cast<float>(next_u32() >> 8) / 8388608.0f) - 1.0f;
    }
};

void normalize_and_clamp(std::vector<float>& pcm, float target_peak = 0.85f) noexcept {
    float peak = 0.0f;
    for (float& s : pcm) {
        if (!std::isfinite(s)) s = 0.0f;
        peak = std::max(peak, std::fabs(s));
    }
    if (peak > target_peak && peak > 1e-6f) {
        const float g = target_peak / peak;
        for (float& s : pcm) s = std::clamp(s * g, -1.0f, 1.0f);
    } else {
        for (float& s : pcm) s = std::clamp(s, -1.0f, 1.0f);
    }
}

void apply_loop_crossfade(std::vector<float>& pcm, std::size_t fade_frames = 1024u) {
    if (pcm.size() < fade_frames * 2u) return;
    const std::size_t n = pcm.size();
    for (std::size_t i = 0; i < fade_frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(fade_frames);
        pcm[i] = pcm[i] * t + pcm[n - fade_frames + i] * (1.0f - t);
    }
    pcm.resize(n - fade_frames);
}

// Physical Karplus-Strong / waveguide plucked string synthesizer for lush subterranean chamber music
void add_plucked_string(std::vector<float>& stereo,
                        std::size_t start_frame,
                        std::size_t max_dur_frames,
                        float freq_hz,
                        float gain,
                        float pan,
                        float brightness,
                        FastPrng& rng)
{
    const std::size_t total_frames = stereo.size() / 2u;
    if (start_frame >= total_frames || freq_hz < 28.0f) return;
    const std::size_t end_frame = std::min(total_frames, start_frame + max_dur_frames);
    const std::size_t delay_len = static_cast<std::size_t>(std::clamp(static_cast<int>(std::llround(kFs / freq_hz)), 16, 2048));

    std::vector<float> line(delay_len, 0.0f);
    float lp_init = 0.0f;
    for (std::size_t i = 0; i < delay_len; ++i) {
        const float w = std::sin(3.14159265f * static_cast<float>(i) / static_cast<float>(delay_len));
        lp_init = 0.45f * lp_init + 0.55f * rng.next_signed();
        line[i] = lp_init * w;
    }

    std::size_t ptr = 0;
    float prev = 0.0f;
    const float damp = std::clamp(0.992f + brightness * 0.0065f, 0.985f, 0.9988f);
    const float mix_a = std::clamp(0.55f + brightness * 0.32f, 0.50f, 0.90f);
    const float g_l = gain * std::sqrt(std::clamp(1.0f - pan, 0.0f, 1.0f));
    const float g_r = gain * std::sqrt(std::clamp(pan, 0.0f, 1.0f));

    for (std::size_t f = start_frame; f < end_frame; ++f) {
        const float cur = line[ptr];
        const float filt = damp * (mix_a * cur + (1.0f - mix_a) * prev);
        prev = cur;
        line[ptr] = filt;
        ptr = (ptr + 1u) % delay_len;

        const float env_in = std::min(1.0f, static_cast<float>(f - start_frame) / 64.0f);
        const float env_out = std::min(1.0f, static_cast<float>(end_frame - f) / 512.0f);
        const float s = cur * env_in * env_out;
        stereo[f * 2u + 0u] += s * g_l;
        stereo[f * 2u + 1u] += s * g_r;
    }
}

} // namespace

ModalSynthResult synthesize_modal(const WorldKey& key,
                                  ModalPreset preset,
                                  float wall_thickness_m,
                                  std::uint32_t duration_ms,
                                  std::uint32_t seed_ordinal)
{
    const std::size_t n = std::max<std::size_t>(128u, (static_cast<std::size_t>(duration_ms) * kSampleRateHz) / 1000u);
    ModalSynthResult res{};
    res.pcm_mono.assign(n, 0.0f);

    float wave_speed_c = 3800.0f; // sqrt(E/rho)
    float length_L = 4.2f;
    float eta = 0.025f;
    float transient_mix = 0.35f;
    float transient_lp = 0.55f;

    switch (preset) {
    case ModalPreset::StoneFootstep:
        wave_speed_c = 3400.0f; length_L = 6.2f; eta = 0.062f;
        transient_mix = 0.65f; transient_lp = 0.78f;
        break;
    case ModalPreset::IronClank:
        wave_speed_c = 5100.0f; length_L = 3.2f; eta = 0.008f;
        transient_mix = 0.42f; transient_lp = 0.25f;
        break;
    case ModalPreset::CrystalChime:
        wave_speed_c = 5700.0f; length_L = 1.6f; eta = 0.003f;
        transient_mix = 0.18f; transient_lp = 0.15f;
        break;
    case ModalPreset::RockStressMicroPop:
        wave_speed_c = 4200.0f; length_L = 1.9f; eta = 0.035f;
        transient_mix = 0.72f; transient_lp = 0.40f;
        break;
    case ModalPreset::HollowWallHammerTap:
        wave_speed_c = 3700.0f; length_L = 3.8f; eta = 0.024f;
        transient_mix = 0.48f; transient_lp = 0.45f;
        break;
    }

    // Hollow-Wall Drumminess coupling (§14.1):
    // When solid stone thickness t_wall < 1.8m, scale f1 by max(0.42, t_wall / 1.8) and damping eta by 0.55x.
    float hollow_freq_scale = 1.0f;
    if (wall_thickness_m < 1.8f) {
        hollow_freq_scale = std::max(0.42f, wall_thickness_m / 1.8f);
        eta *= 0.55f;
    }

    // Subtle ±6% per-seed pitch micro-variation when seed_ordinal > 0 so footsteps/impacts never machine-gun.
    FastPrng rng(key, "ISLWE/AUDIO/MODAL", seed_ordinal + static_cast<std::uint32_t>(preset) * 97u);
    const float seed_detune = (seed_ordinal == 0u) ? 1.0f : (0.94f + 0.12f * rng.next_unit());
    const float base_f = (wave_speed_c / (2.0f * length_L)) * hollow_freq_scale * seed_detune;
    res.fundamental_hz = std::min(0.45f * kFs, base_f * std::sqrt(1.0f + 0.018f));

    // Add realistic physical contact crunch / grit transient in first 8 ms
    float grit_lp = 0.0f;
    const std::size_t trans_samples = std::min<std::size_t>(n, 420u);
    for (std::size_t i = 0; i < trans_samples; ++i) {
        const float env_t = std::exp(-static_cast<float>(i) / 95.0f);
        grit_lp = transient_lp * grit_lp + (1.0f - transient_lp) * rng.next_signed();
        res.pcm_mono[i] += transient_mix * env_t * grit_lp;
    }

    for (int m = 1; m <= 12; ++m) {
        const float mf = static_cast<float>(m);
        const float inharm = (preset == ModalPreset::StoneFootstep) ? (1.0f + 0.07f * rng.next_signed()) : 1.0f;
        const float fm = std::min(0.45f * kFs, base_f * mf * inharm * std::sqrt(1.0f + 0.018f * mf * mf));
        const float alpha_m = 3.14159265f * fm * eta * (1.0f + 0.16f * mf);
        const float amp = (0.65f + 0.35f * rng.next_unit()) / (mf * 0.88f);
        const float w = kTwoPi * fm / kFs;
        const float ph0 = rng.next_unit() * 0.35f;
        const float decay = std::exp(-alpha_m / kFs);
        float env = amp;
        for (std::size_t i = 0; i < n; ++i) {
            const float atk = std::min(1.0f, static_cast<float>(i + 1u) / 24.0f);
            res.pcm_mono[i] += atk * env * std::sin(w * static_cast<float>(i) + ph0);
            env *= decay;
        }
    }
    normalize_and_clamp(res.pcm_mono, 0.88f);
    return res;
}

std::vector<float> synthesize_waveguide(const WorldKey& key,
                                        float shaft_length_m,
                                        std::uint32_t duration_ms,
                                        std::uint32_t seed_ordinal)
{
    const std::size_t n = std::max<std::size_t>(256u, (static_cast<std::size_t>(duration_ms) * kSampleRateHz) / 1000u);
    const std::size_t N = static_cast<std::size_t>(std::clamp(
        static_cast<int>(std::floor((2.0f * std::max(0.2f, shaft_length_m) * kFs) / 343.0f)), 16, 8192));

    std::vector<float> fwd(N, 0.0f), bwd(N, 0.0f);
    std::vector<float> out(n, 0.0f);
    FastPrng rng(key, "ISLWE/AUDIO/WAVEGUIDE", seed_ordinal);

    std::size_t ptr = 0;
    float prev_end = 0.0f;
    float prev_top = 0.0f;
    float breath_lp = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        breath_lp = 0.94f * breath_lp + 0.06f * rng.next_signed();
        const float impulse = (i < 128u) ? (rng.next_signed() * (1.0f - static_cast<float>(i) / 128.0f)) : 0.0f;
        const float cont = (duration_ms > 1500u) ? (breath_lp * 0.035f) : 0.0f;
        const float excite = impulse + cont;
        const float end_sample = fwd[ptr];
        const float top_sample = bwd[ptr];
        // Reflection filter R(z) = -0.94 * (0.7 + 0.3 z^-1) (§14.1)
        const float refl_end = -0.94f * (0.7f * end_sample + 0.3f * prev_end);
        const float refl_top = -0.94f * (0.7f * top_sample + 0.3f * prev_top);
        prev_end = end_sample;
        prev_top = top_sample;
        fwd[ptr] = excite + refl_top * 0.92f;
        bwd[ptr] = refl_end;
        out[i] = std::clamp(fwd[ptr] + bwd[ptr], -2.0f, 2.0f);
        ptr = (ptr + 1u) % N;
    }
    normalize_and_clamp(out, 0.82f);
    return out;
}

std::vector<float> synthesize_water(const WorldKey& key,
                                    float bubble_radius_mm,
                                    std::uint32_t duration_ms,
                                    std::uint32_t seed_ordinal)
{
    const std::size_t n = std::max<std::size_t>(256u, (static_cast<std::size_t>(duration_ms) * kSampleRateHz) / 1000u);
    std::vector<float> out(n, 0.0f);
    FastPrng rng(key, "ISLWE/AUDIO/WATER", seed_ordinal);

    // Multi-band pink/brown stream turbulence with slow natural karst surge modulation
    float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kFs;
        const float swell = 0.72f + 0.28f * std::sin(kTwoPi * 0.37f * t) * std::cos(kTwoPi * 0.19f * t + 1.1f);
        const float white = rng.next_signed();
        b0 = 0.9975f * b0 + white * 0.025f;
        b1 = 0.986f * b1 + white * 0.030f;
        b2 = 0.945f * b2 + white * 0.044f;
        out[i] = (b0 + b1 + b2) * 0.26f * swell;
    }

    // Poisson-timed upward-chirping Minnaert air bubbles f_b = 3.26 / r_b (3260 / r_mm Hz) (§14.1)
    const float r_mm = std::clamp(bubble_radius_mm, 0.8f, 5.5f);
    const int base_bubbles = std::clamp(static_cast<int>(duration_ms / 160u), 3, 48);
    const int num_bubbles = base_bubbles + static_cast<int>(rng.next_u32() % 4u);
    for (int b = 0; b < num_bubbles; ++b) {
        const float rb = std::clamp(r_mm * (0.55f + 0.95f * rng.next_unit()), 0.85f, 5.5f);
        const float f0 = 3260.0f / rb;
        const std::size_t start = static_cast<std::size_t>(rng.next_unit() * static_cast<float>(n - std::min<std::size_t>(n / 2u, 2400u)));
        const std::size_t blen = std::min<std::size_t>(n - start, 3800u);
        const float amp = 0.32f + 0.48f * rng.next_unit();
        float phase = 0.0f;
        for (std::size_t k = 0; k < blen; ++k) {
            const float t = static_cast<float>(k) / kFs;
            const float ft = std::min(0.42f * kFs, f0 * (1.0f + 3.8f * t));
            phase += kTwoPi * ft / kFs;
            const float env = std::exp(-t * 42.0f) * (1.0f - std::exp(-t * 850.0f));
            out[start + k] += amp * env * std::sin(phase);
        }
    }
    normalize_and_clamp(out, 0.85f);
    return out;
}

std::vector<float> synthesize_wind(const WorldKey& key, float draft_speed_mps, std::uint32_t duration_ms, std::uint32_t seed_ordinal) {
    const std::size_t n = std::max<std::size_t>(256u, (static_cast<std::size_t>(duration_ms) * kSampleRateHz) / 1000u);
    std::vector<float> out(n, 0.0f);
    FastPrng rng(key, "ISLWE/AUDIO/WIND", seed_ordinal);

    // 3-cavity Helmholtz bandpass resonators with slow gusting frequency wander
    const float spd = std::clamp(draft_speed_mps, 0.5f, 25.0f);
    const float base_freqs[3] = {92.0f + spd * 11.0f, 215.0f + spd * 18.0f, 460.0f + spd * 28.0f};
    float y1[3]{}, y2[3]{};
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kFs;
        const float gust = 0.65f + 0.35f * std::sin(kTwoPi * 0.23f * t + 0.7f) * std::sin(kTwoPi * 0.11f * t + 2.1f);
        const float x = rng.next_signed() * 0.055f * gust;
        float sum = 0.0f;
        for (int c = 0; c < 3; ++c) {
            const float r = 0.9968f;
            const float fm = base_freqs[c] * (1.0f + 0.06f * std::sin(kTwoPi * (0.17f + 0.09f * static_cast<float>(c)) * t));
            const float w = kTwoPi * fm / kFs;
            const float y = x + 2.0f * r * std::cos(w) * y1[c] - r * r * y2[c];
            y2[c] = y1[c];
            y1[c] = y;
            sum += y * (0.52f / static_cast<float>(c + 1));
        }
        out[i] = sum;
    }
    normalize_and_clamp(out, 0.76f);
    return out;
}

std::vector<float> synthesize_fire(const WorldKey& key, float intensity, std::uint32_t duration_ms, std::uint32_t seed_ordinal) {
    const std::size_t n = std::max<std::size_t>(256u, (static_cast<std::size_t>(duration_ms) * kSampleRateHz) / 1000u);
    std::vector<float> out(n, 0.0f);
    FastPrng rng(key, "ISLWE/AUDIO/FIRE", seed_ordinal);
    float lp = 0.0f, roar = 0.0f, crackle_env = 0.0f;
    const float inten = std::clamp(intensity, 0.1f, 2.0f);
    for (std::size_t i = 0; i < n; ++i) {
        const float w = rng.next_signed();
        roar = 0.992f * roar + 0.008f * w;
        lp = 0.93f * lp + 0.07f * w;
        if ((rng.next_u32() & 2047u) == 0u) crackle_env = 0.8f + 0.6f * rng.next_unit();
        crackle_env *= 0.985f;
        out[i] = (roar * 2.4f + lp * 0.65f + crackle_env * w * 1.1f) * inten;
    }
    normalize_and_clamp(out, 0.84f);
    return out;
}

std::vector<float> synthesize_scrape(const WorldKey& key, float velocity_mps, std::uint32_t duration_ms, std::uint32_t seed_ordinal) {
    const std::size_t n = std::max<std::size_t>(256u, (static_cast<std::size_t>(duration_ms) * kSampleRateHz) / 1000u);
    std::vector<float> out(n, 0.0f);
    FastPrng rng(key, "ISLWE/AUDIO/SCRAPE", seed_ordinal);
    float y1 = 0.0f, y2 = 0.0f, rumble = 0.0f;
    const float spd = std::clamp(velocity_mps, 0.2f, 6.0f);
    const float f0 = 260.0f + spd * 145.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kFs;
        const float w = rng.next_signed();
        rumble = 0.985f * rumble + 0.015f * w;
        // Rail joint clack-clack + wheel flange stick-slip resonance
        const float joint = (std::fmod(t * spd * 1.6f, 1.0f) < 0.06f) ? 1.0f : 0.22f;
        const float w0 = kTwoPi * (f0 * (1.0f + 0.04f * std::sin(t * 19.0f))) / kFs;
        const float y = w * joint * 0.18f + 1.91f * std::cos(w0) * y1 - 0.935f * y2;
        y2 = y1; y1 = y;
        out[i] = y + rumble * 1.8f;
    }
    normalize_and_clamp(out, 0.82f);
    return out;
}

std::vector<float> synthesize_organic(const WorldKey& key, std::uint8_t species_idx, std::uint32_t duration_ms, std::uint32_t seed_ordinal) {
    const std::size_t n = std::max<std::size_t>(256u, (static_cast<std::size_t>(duration_ms) * kSampleRateHz) / 1000u);
    std::vector<float> out(n, 0.0f);
    FastPrng rng(key, "ISLWE/AUDIO/ORGANIC", seed_ordinal + static_cast<std::uint32_t>(species_idx) * 31u);
    const std::uint8_t sp = static_cast<std::uint8_t>(species_idx % 12u);

    if (sp == 5u) {
        // Cave Cricket: 3-pulse rhythmic wing-rasp stridulation chirp (~3.9 kHz)
        const float f_carrier = 3850.0f + 220.0f * rng.next_signed();
        for (std::size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / kFs;
            const float pulse_pos = std::fmod(t * 14.0f, 1.0f);
            const float syllable = (pulse_pos < 0.52f && t < 0.28f) ? std::sin(3.14159265f * pulse_pos / 0.52f) : 0.0f;
            const float tooth = 0.65f + 0.35f * std::sin(kTwoPi * 68.0f * t);
            out[i] = syllable * tooth * std::sin(kTwoPi * f_carrier * t);
        }
    } else if (sp == 10u) {
        // Cave Bat: Downward-sweeping FM biosonar click train (8.2 kHz -> 2.8 kHz)
        float phase = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / kFs;
            const float c_pos = std::fmod(t * 11.0f, 1.0f);
            if (c_pos < 0.14f) {
                const float u = c_pos / 0.14f;
                const float freq = 8200.0f - 5400.0f * u;
                phase += kTwoPi * freq / kFs;
                const float env = std::sin(3.14159265f * u);
                out[i] = env * std::sin(phase);
            }
        }
    } else if (sp == 11u) {
        // EchoStalker (Apex Blind Predator): Chitinous mandible rattle + eerie hollow formant groan mimic.
        float phase1 = 0.0f, phase2 = 0.0f, lp = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / kFs;
            const float groan_f1 = 290.0f - 75.0f * std::sin(kTwoPi * 2.1f * t);
            const float groan_f2 = 920.0f + 240.0f * std::cos(kTwoPi * 3.4f * t);
            phase1 += kTwoPi * groan_f1 / kFs;
            phase2 += kTwoPi * groan_f2 / kFs;
            const float env = std::sin(3.14159265f * static_cast<float>(i) / static_cast<float>(n));
            // Sharp mandible chitter clicks at ~24 Hz
            const float click_pos = std::fmod(t * 23.0f, 1.0f);
            lp = 0.65f * lp + 0.35f * rng.next_signed();
            const float chitter = (click_pos < 0.12f) ? (lp * std::exp(-click_pos * 35.0f) * 1.4f) : 0.0f;
            out[i] = env * (0.48f * std::sin(phase1 + 0.8f * std::sin(phase1 * 2.0f)) +
                            0.26f * std::sin(phase2) + chitter);
        }
    } else {
        // Bioluminescent shimmer / mycelial vibration hum / aquatic flutter
        const float carrier = 520.0f + static_cast<float>(sp) * 240.0f;
        const float mod_f = 18.0f + static_cast<float>(sp % 5u) * 14.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / kFs;
            const float env = std::sin(3.14159265f * static_cast<float>(i) / static_cast<float>(n));
            out[i] = env * (0.65f * std::sin(kTwoPi * carrier * t + 1.6f * std::sin(kTwoPi * mod_f * t)) +
                            0.35f * std::sin(kTwoPi * carrier * 1.498f * t));
        }
    }
    normalize_and_clamp(out, 0.78f);
    return out;
}

std::vector<float> synthesize_nhpp_ambience(const WorldKey& key,
                                            AmbienceFamily family,
                                            std::uint32_t duration_ms,
                                            std::uint32_t seed_ordinal)
{
    const std::uint32_t pad_ms = duration_ms + 30u; // Room for 1024-frame click-free crossfade
    std::vector<float> buf;
    switch (family) {
    case AmbienceFamily::Hydrology:  buf = synthesize_water(key, 2.4f, pad_ms, seed_ordinal); break;
    case AmbienceFamily::Airflow:    buf = synthesize_wind(key, 4.2f, pad_ms, seed_ordinal); break;
    case AmbienceFamily::Ecology:    buf = synthesize_organic(key, 5u, pad_ms, seed_ordinal); break;
    case AmbienceFamily::Settlement: buf = synthesize_modal(key, ModalPreset::IronClank, 4.0f, pad_ms, seed_ordinal).pcm_mono; break;
    case AmbienceFamily::Machinery:  buf = synthesize_scrape(key, 1.4f, pad_ms, seed_ordinal); break;
    case AmbienceFamily::Fire:       buf = synthesize_fire(key, 0.9f, pad_ms, seed_ordinal); break;
    case AmbienceFamily::Geology:    buf = synthesize_waveguide(key, 14.0f, pad_ms, seed_ordinal); break;
    default:                         buf = synthesize_wind(key, 2.0f, pad_ms, seed_ordinal); break;
    }
    apply_loop_crossfade(buf, 1024u);
    normalize_and_clamp(buf, 0.72f);
    return buf;
}

std::vector<bool> bjorklund_euclidean_rhythm(int pulses, int steps) {
    steps = std::max(1, steps);
    pulses = std::clamp(pulses, 0, steps);
    std::vector<bool> pat(static_cast<std::size_t>(steps), false);
    if (pulses == 0) return pat;
    int bucket = 0;
    for (int i = 0; i < steps; ++i) {
        bucket += pulses;
        if (bucket >= steps) {
            bucket -= steps;
            pat[static_cast<std::size_t>(i)] = true;
        }
    }
    return pat;
}

MusicPhrase compose_cultural_music(const WorldKey& key,
                                   MusicCulture culture,
                                   WorldTime now,
                                   std::uint32_t section_id,
                                   std::int32_t tension_q16,
                                   std::int32_t danger_q16,
                                   std::uint32_t duration_ms)
{
    MusicPhrase phrase{};
    phrase.culture = culture;

    // Cultural modal scales across 2 octaves (§14.3):
    // Delver: 4/4 Dorian above D3 (MIDI 50)
    // Deepfolk: 5/4 Phrygian above E3 (MIDI 52) with Bjorklund E(k,n)
    // PluckedChamber: 3/4 Aeolian above A2 (MIDI 45)
    std::array<int, 10> scale{};
    int root_midi = 50;
    int bar_steps = 8;
    int bar_pulses = 5;
    float brightness = 0.45f;

    if (culture == MusicCulture::Delver) {
        root_midi = 50; // D3 Dorian
        scale = {0, 2, 3, 5, 7, 9, 10, 12, 14, 15};
        bar_steps = 8;
        bar_pulses = (danger_q16 > 32768) ? 6 : 5;
        brightness = 0.42f;
    } else if (culture == MusicCulture::Deepfolk) {
        root_midi = 52; // E3 Phrygian
        scale = {0, 1, 3, 5, 7, 8, 10, 12, 13, 15};
        bar_steps = 10; // 5/4
        bar_pulses = (tension_q16 > 32768) ? 7 : 5;
        brightness = 0.68f;
    } else {
        root_midi = 45; // A2 Aeolian
        scale = {0, 2, 3, 5, 7, 8, 10, 12, 14, 15};
        bar_steps = 6; // 3/4
        bar_pulses = (danger_q16 > 32768) ? 5 : 4;
        brightness = 0.54f;
    }

    // Scale phrase step count naturally with duration_ms so 8-14s sections evolve richly without rushing or dragging.
    const int num_bars = std::clamp(static_cast<int>(duration_ms / 2400u), 1, 6);
    const int steps = bar_steps * num_bars;
    const auto base_euc = bjorklund_euclidean_rhythm(bar_pulses, bar_steps);
    phrase.rhythm_pulses.resize(static_cast<std::size_t>(steps), false);

    FastPrng rng(key, "ISLWE/AUDIO/MUSIC", section_id * 7919u + static_cast<std::uint32_t>(now.ticks / 2000LL));
    for (int b = 0; b < num_bars; ++b) {
        const int rot = static_cast<int>(rng.next_u32() % static_cast<std::uint32_t>(bar_steps));
        for (int s = 0; s < bar_steps; ++s) {
            bool on = base_euc[static_cast<std::size_t>((s + rot) % bar_steps)];
            // Leave gentle breathing rests at phrase cadences when danger is low
            if (danger_q16 < 24000 && b == num_bars - 1 && s >= bar_steps - 2) on = (s == bar_steps - 2);
            phrase.rhythm_pulses[static_cast<std::size_t>(b) * static_cast<std::size_t>(bar_steps) + static_cast<std::size_t>(s)] = on;
        }
    }

    // Dynamic Programming voice-leading solver over 10 scale degrees (1.5 octaves)
    constexpr int kDegs = 10;
    std::vector<int> target_deg(static_cast<std::size_t>(steps), 0);
    for (int t = 0; t < steps; ++t) {
        // Gentle melodic arch across the phrase
        const float arch = std::sin(3.14159265f * static_cast<float>(t) / static_cast<float>(std::max(1, steps - 1)));
        const int center = static_cast<int>(arch * 4.5f) + static_cast<int>(rng.next_u32() % 5u);
        target_deg[static_cast<std::size_t>(t)] = std::clamp(center, 0, kDegs - 1);
    }
    target_deg[0] = (section_id % 2u == 0u) ? 0 : 4;
    target_deg[static_cast<std::size_t>(steps - 1)] = (section_id % 3u == 2u) ? 0 : 2;

    std::vector<std::array<int, kDegs>> dp(static_cast<std::size_t>(steps));
    std::vector<std::array<int, kDegs>> back(static_cast<std::size_t>(steps));
    for (int d = 0; d < kDegs; ++d) {
        dp[0][static_cast<std::size_t>(d)] = std::abs(d - target_deg[0]) * 10;
        back[0][static_cast<std::size_t>(d)] = 0;
    }
    for (int t = 1; t < steps; ++t) {
        for (int d = 0; d < kDegs; ++d) {
            int best_cost = 1'000'000;
            int best_prev = 0;
            for (int p = 0; p < kDegs; ++p) {
                const int leap = std::abs(d - p);
                const int repeat_pen = (leap == 0) ? 6 : 0;
                const int leap_pen = (leap <= 2) ? (leap * 3) : (leap * (tension_q16 > 32768 ? 5 : 9));
                const int cost = dp[static_cast<std::size_t>(t - 1)][static_cast<std::size_t>(p)]
                               + leap_pen + repeat_pen + std::abs(d - target_deg[static_cast<std::size_t>(t)]) * 4;
                if (cost < best_cost) {
                    best_cost = cost;
                    best_prev = p;
                }
            }
            dp[static_cast<std::size_t>(t)][static_cast<std::size_t>(d)] = best_cost;
            back[static_cast<std::size_t>(t)][static_cast<std::size_t>(d)] = best_prev;
        }
    }

    int cur_d = 0;
    int best_final = 1'000'000;
    for (int d = 0; d < kDegs; ++d) {
        if (dp[static_cast<std::size_t>(steps - 1)][static_cast<std::size_t>(d)] < best_final) {
            best_final = dp[static_cast<std::size_t>(steps - 1)][static_cast<std::size_t>(d)];
            cur_d = d;
        }
    }
    phrase.midi_notes.resize(static_cast<std::size_t>(steps));
    for (int t = steps - 1; t >= 0; --t) {
        phrase.midi_notes[static_cast<std::size_t>(t)] = root_midi + scale[static_cast<std::size_t>(cur_d)];
        cur_d = back[static_cast<std::size_t>(t)][static_cast<std::size_t>(cur_d)];
    }

    const std::size_t total_frames = std::max<std::size_t>(512u, (static_cast<std::size_t>(duration_ms) * kSampleRateHz) / 1000u);
    phrase.pcm_stereo.assign(total_frames * 2u, 0.0f);
    const std::size_t step_frames = std::max<std::size_t>(1u, total_frames / static_cast<std::size_t>(steps));
    const float drone_hz = 440.0f * std::pow(2.0f, static_cast<float>(root_midi - 12 - 69) / 12.0f);
    const float fifth_hz = drone_hz * 1.498307f;

    // 1. Warm bowed subterranean cello / hurdy-gurdy pedal drone + crystalline shimmer pad
    const std::size_t fade_f = std::min<std::size_t>(total_frames / 6u, 4800u);
    for (std::size_t f = 0; f < total_frames; ++f) {
        const float t = static_cast<float>(f) / kFs;
        float master_env = 1.0f;
        if (fade_f > 0u && f < fade_f) master_env = static_cast<float>(f) / static_cast<float>(fade_f);
        else if (fade_f > 0u && total_frames - f < fade_f) master_env = static_cast<float>(total_frames - f) / static_cast<float>(fade_f);

        const float breath = 0.72f + 0.28f * std::sin(kTwoPi * 0.16f * t + static_cast<float>(section_id));
        const float det = 1.0f + 0.0022f * std::sin(kTwoPi * 0.41f * t);
        const float l_drone = breath * (0.11f * std::sin(kTwoPi * drone_hz * t) +
                                        0.055f * std::sin(kTwoPi * drone_hz * 2.0f * det * t) +
                                        0.045f * std::sin(kTwoPi * fifth_hz * t));
        const float r_drone = breath * (0.11f * std::sin(kTwoPi * drone_hz * det * t + 0.5f) +
                                        0.055f * std::sin(kTwoPi * drone_hz * 2.0f * t - 0.3f) +
                                        0.045f * std::sin(kTwoPi * fifth_hz * det * t + 0.7f));
        phrase.pcm_stereo[f * 2u + 0u] = l_drone * master_env;
        phrase.pcm_stereo[f * 2u + 1u] = r_drone * master_env;
    }

    // 2. Physical Karplus-Strong plucked lute/dulcimer voice-led melody + fifth/octave counterpoint + soft frame-drum
    for (int st = 0; st < steps; ++st) {
        const std::size_t start_f = static_cast<std::size_t>(st) * step_frames;
        // Subterranean frame-drum heartbeat on bar downbeats (intensifies under danger)
        if ((st % bar_steps) == 0 || (danger_q16 > 32768 && (st % (bar_steps / 2)) == 0)) {
            const std::size_t drum_len = std::min<std::size_t>(total_frames - start_f, 9600u);
            const float drum_gain = (danger_q16 > 32768) ? 0.26f : 0.14f;
            float d_ph = 0.0f;
            for (std::size_t k = 0; k < drum_len; ++k) {
                const float kt = static_cast<float>(k) / kFs;
                const float df = (58.0f + 42.0f * std::exp(-kt * 28.0f));
                d_ph += kTwoPi * df / kFs;
                const float de = drum_gain * std::exp(-kt * 9.5f) * std::min(1.0f, kt * 250.0f);
                const float ds = de * std::sin(d_ph);
                phrase.pcm_stereo[(start_f + k) * 2u + 0u] += ds;
                phrase.pcm_stereo[(start_f + k) * 2u + 1u] += ds;
            }
        }

        if (!phrase.rhythm_pulses[static_cast<std::size_t>(st)]) continue;

        const int midi = phrase.midi_notes[static_cast<std::size_t>(st)];
        const float note_hz = 440.0f * std::pow(2.0f, static_cast<float>(midi - 69) / 12.0f);
        const float pan = 0.28f + 0.44f * static_cast<float>((st * 3 + static_cast<int>(section_id)) % 5) / 4.0f;
        const std::size_t ring_frames = std::min<std::size_t>(step_frames * 3u, 48000u);
        add_plucked_string(phrase.pcm_stereo, start_f, ring_frames, note_hz, 0.42f, pan, brightness, rng);

        // Gentle consonant counterpoint pluck on strong beats + Deepfolk crystalline bell overtones.
        if ((st % (bar_steps / 2)) == 0) {
            const float harm_hz = note_hz * ((culture == MusicCulture::Deepfolk) ? 2.0f : 0.5f);
            add_plucked_string(phrase.pcm_stereo, start_f + std::min<std::size_t>(360u, step_frames / 4u),
                               ring_frames, harm_hz, 0.22f, 1.0f - pan, brightness * 0.85f, rng);
            if (culture == MusicCulture::Deepfolk && (st % bar_steps) == 0) {
                const std::size_t bell_len = std::min<std::size_t>(total_frames - start_f, 24000u);
                const float bell_f1 = std::min(0.42f * kFs, note_hz * 3.0f);
                const float bell_f2 = std::min(0.44f * kFs, note_hz * 5.42f); // Natural selenite crystal chime partial
                for (std::size_t k = 0; k < bell_len; ++k) {
                    const float kt = static_cast<float>(k) / kFs;
                    const float be = 0.085f * std::exp(-kt * 2.8f) * std::min(1.0f, kt * 180.0f);
                    const float bs = be * (0.72f * std::sin(kTwoPi * bell_f1 * kt) + 0.28f * std::sin(kTwoPi * bell_f2 * kt));
                    phrase.pcm_stereo[(start_f + k) * 2u + 0u] += bs * (1.0f - pan * 0.5f);
                    phrase.pcm_stereo[(start_f + k) * 2u + 1u] += bs * (0.5f + pan * 0.5f);
                }
            }
        }
    }

    for (float& s : phrase.pcm_stereo) {
        // Warm analog tape saturation so polyphonic plucks never harsh-clip
        s = std::clamp(s / (1.0f + 0.35f * std::fabs(s)) * 1.18f, -0.95f, 0.95f);
    }
    return phrase;
}

bool verify_pcm_finite_clamped(const std::vector<float>& pcm) noexcept {
    if (pcm.empty()) return false;
    for (float s : pcm) {
        if (!std::isfinite(s) || s < -1.0f || s > 1.0f) return false;
    }
    return true;
}

} // namespace islwe::media::audio
