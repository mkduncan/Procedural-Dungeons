#include "islwe/audio/audio_engine.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <audioclient.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#pragma warning(push, 0)
#include <sapi.h>
#pragma warning(pop)
#elif defined(ISLWE_HAS_ALSA)
#include <alsa/asoundlib.h>
#include <cerrno>
#endif

namespace islwe::audio {

PortalDiffractionResult compute_portal_diffraction(float source_db, float path_distance_m, int portal_bends,
                                                   int closed_doors) noexcept {
    const float d = std::max(1.0f, path_distance_m);
    const int bends = std::max(0, portal_bends);
    const int doors = std::max(0, closed_doors);
    PortalDiffractionResult r{};
    r.level_db =
        source_db - 20.0f * std::log10(d) - 4.5f * static_cast<float>(bends) - 18.0f * static_cast<float>(doors);
    const float atten_db = r.level_db - source_db;
    r.linear_gain = std::clamp(std::pow(10.0f, atten_db / 20.0f), 0.0f, 1.0f);
    r.lowpass_cutoff_hz =
        std::clamp(18'000.0f * std::pow(2.0f, -0.65f * static_cast<float>(bends + doors * 2)), 350.0f, 18'000.0f);
    return r;
}

FdnReverb::FdnReverb() {
    for (std::size_t k = 0; k < 8; ++k) {
        lines_[k].assign(kPrimeDelays[k], 0.0f);
    }
    calibrate_sabine(1200.0f, 820.0f, 0.08f);
}

float FdnReverb::calibrate_sabine(float volume_m3, float surface_area_m2, float mean_absorption) noexcept {
    const float denom = std::max(1.0f, surface_area_m2 * std::clamp(mean_absorption, 0.02f, 0.95f));
    rt60_s_ = std::clamp((0.161f * std::max(1.0f, volume_m3)) / denom, 0.14f, 4.80f);
    damp_coeff_ = std::clamp(0.10f + mean_absorption * 1.4f, 0.08f, 0.65f);
    for (std::size_t k = 0; k < 8; ++k) {
        const float exp_arg =
            (-3.0f * static_cast<float>(kPrimeDelays[k])) / (static_cast<float>(kAudioSampleRate) * rt60_s_);
        // 10^x = exp(x * ln(10)) evaluated in Q16.16 for cross-compiler determinism
        const std::int64_t x_q16 =
            static_cast<std::int64_t>(std::floor(static_cast<double>(exp_arg) * 2.302585092994045684 * 65536.0 + 0.5));
        const float g = static_cast<float>(math::exp_q16(x_q16)) / 65536.0f;
        gains_[k] = std::clamp(g, 0.05f, 0.992f);
    }
    return rt60_s_;
}

void FdnReverb::set_wet_mix(float wet) noexcept {
    wet_mix_ = std::clamp(wet, 0.0f, 1.0f);
}

void FdnReverb::set_damping(float damp) noexcept {
    damp_coeff_ = std::clamp(damp, 0.0f, 0.95f);
}

void FdnReverb::set_uniform_line_gains(float gain) noexcept {
    const float g = std::clamp(gain, 0.0f, 1.0f);
    gains_.fill(g);
}

void FdnReverb::apply_walsh_hadamard_8(std::array<float, 8>& x) noexcept {
    constexpr float kInvSqrt8 = 0.35355339059327376f;
    float t0, t1;
    for (int i = 0; i < 8; i += 2) {
        t0 = x[static_cast<std::size_t>(i)] + x[static_cast<std::size_t>(i + 1)];
        t1 = x[static_cast<std::size_t>(i)] - x[static_cast<std::size_t>(i + 1)];
        x[static_cast<std::size_t>(i)] = t0;
        x[static_cast<std::size_t>(i + 1)] = t1;
    }
    for (int i = 0; i < 8; i += 4) {
        t0 = x[static_cast<std::size_t>(i)] + x[static_cast<std::size_t>(i + 2)];
        t1 = x[static_cast<std::size_t>(i)] - x[static_cast<std::size_t>(i + 2)];
        x[static_cast<std::size_t>(i)] = t0;
        x[static_cast<std::size_t>(i + 2)] = t1;
        t0 = x[static_cast<std::size_t>(i + 1)] + x[static_cast<std::size_t>(i + 3)];
        t1 = x[static_cast<std::size_t>(i + 1)] - x[static_cast<std::size_t>(i + 3)];
        x[static_cast<std::size_t>(i + 1)] = t0;
        x[static_cast<std::size_t>(i + 3)] = t1;
    }
    for (int i = 0; i < 4; ++i) {
        t0 = x[static_cast<std::size_t>(i)] + x[static_cast<std::size_t>(i + 4)];
        t1 = x[static_cast<std::size_t>(i)] - x[static_cast<std::size_t>(i + 4)];
        x[static_cast<std::size_t>(i)] = t0;
        x[static_cast<std::size_t>(i + 4)] = t1;
    }
    for (float& v : x) {
        v *= kInvSqrt8;
    }
}

void FdnReverb::clear() noexcept {
    for (std::size_t k = 0; k < 8; ++k) {
        std::fill(lines_[k].begin(), lines_[k].end(), 0.0f);
        idx_[k] = 0;
        lp_state_[k] = 0.0f;
    }
}

void FdnReverb::process_stereo_inplace(float* interleaved_lr, std::size_t frames) noexcept {
    // Orthogonal normalized 8-point Walsh-Hadamard transform (1/sqrt(8) * H_8) (§14.2)
    for (std::size_t n = 0; n < frames; ++n) {
        const float in_l = interleaved_lr[n * 2u + 0u];
        const float in_r = interleaved_lr[n * 2u + 1u];

        std::array<float, 8> x{};
        for (std::size_t k = 0; k < 8; ++k) {
            const float raw = lines_[k][idx_[k]];
            // One-pole high-frequency rock-wall absorption filter
            lp_state_[k] = lp_state_[k] + (1.0f - damp_coeff_) * (raw - lp_state_[k]);
            x[k] = lp_state_[k] * gains_[k];
        }

        apply_walsh_hadamard_8(x);

        float wet_l = 0.0f, wet_r = 0.0f;
        for (std::size_t k = 0; k < 8; ++k) {
            const float fb = x[k];
            const float inject = ((k & 1u) == 0u) ? in_l : in_r;
            lines_[k][idx_[k]] = std::clamp(inject * 0.25f + fb, -2.0f, 2.0f);
            idx_[k] = (idx_[k] + 1u) % kPrimeDelays[k];
            if ((k & 1u) == 0u)
                wet_l += fb;
            else
                wet_r += fb;
        }

        interleaved_lr[n * 2u + 0u] = std::clamp(in_l * (1.0f - wet_mix_ * 0.4f) + wet_l * wet_mix_, -1.0f, 1.0f);
        interleaved_lr[n * 2u + 1u] = std::clamp(in_r * (1.0f - wet_mix_ * 0.4f) + wet_r * wet_mix_, -1.0f, 1.0f);
    }
}

void EarlyReflections::calibrate(float volume_m3, float surface_area_m2, float mean_absorption) noexcept {
    // Derive chamber mean free path l_mfp = clamp(4*V / S, 1.8, 28.0) m -> physical early reflection delays (§14.2).
    const float mfp_m = std::clamp((4.0f * std::max(4.0f, volume_m3)) / std::max(12.0f, surface_area_m2), 1.8f, 28.0f);
    const float base_samp = (mfp_m / 343.0f) * static_cast<float>(kAudioSampleRate);
    static constexpr std::array<float, 6> kTapMults = {0.42f, 0.59f, 0.78f, 1.03f, 1.31f, 1.67f};
    const float refl = std::sqrt(std::clamp(1.0f - mean_absorption, 0.15f, 0.96f));
    for (std::size_t k = 0; k < 6u; ++k) {
        tap_delays[k] = static_cast<std::size_t>(std::clamp(static_cast<int>(std::llround(base_samp * kTapMults[k])),
                                                            96, static_cast<int>(kRingSize - 32u)));
        tap_gains[k] = refl * (0.30f - 0.032f * static_cast<float>(k));
    }
    damp = std::clamp(0.18f + mean_absorption * 1.15f, 0.16f, 0.68f);
}

void EarlyReflections::clear() noexcept {
    ring_l.fill(0.0f);
    ring_r.fill(0.0f);
    write_pos = 0;
    lp_l = 0.0f;
    lp_r = 0.0f;
}

void EarlyReflections::process_block(const float* in_lr, float* early_out_lr, std::size_t frames) noexcept {
    for (std::size_t n = 0; n < frames; ++n) {
        ring_l[write_pos] = in_lr[n * 2u + 0u];
        ring_r[write_pos] = in_lr[n * 2u + 1u];

        // Cross-coupled lateral & floor/vault image-source reflections for 3D stereo chamber width
        const float e0 = ring_l[(write_pos + kRingSize - tap_delays[0]) & kRingMask] * tap_gains[0];
        const float e1 = ring_r[(write_pos + kRingSize - tap_delays[1]) & kRingMask] * tap_gains[1];
        const float e2 = ring_r[(write_pos + kRingSize - tap_delays[2]) & kRingMask] * tap_gains[2];
        const float e3 = ring_l[(write_pos + kRingSize - tap_delays[3]) & kRingMask] * tap_gains[3];
        const float e4 = ring_l[(write_pos + kRingSize - tap_delays[4]) & kRingMask] * tap_gains[4];
        const float e5 = ring_r[(write_pos + kRingSize - tap_delays[5]) & kRingMask] * tap_gains[5];

        const float raw_l = e0 + e2 * 0.85f - e4 * 0.70f;
        const float raw_r = e1 + e3 * 0.85f - e5 * 0.70f;
        lp_l += (1.0f - damp) * (raw_l - lp_l);
        lp_r += (1.0f - damp) * (raw_r - lp_r);

        early_out_lr[n * 2u + 0u] = lp_l;
        early_out_lr[n * 2u + 1u] = lp_r;
        write_pos = (write_pos + 1u) & kRingMask;
    }
}

void EchoTapState::configure(float ray_distance_m, float gain) {
    // tau_echo = 2 * d_ray / 343.0 s (§14.2) with finite 1.15s acoustic decay (never comb-flanges dialogue)
    const float delay_s = std::clamp((2.0f * std::max(0.5f, ray_distance_m)) / 343.0f, 0.004f, 1.5f);
    delay_frames = static_cast<std::size_t>(std::llround(delay_s * static_cast<float>(kAudioSampleRate)));
    if (ring.size() < delay_frames + 16u) {
        ring.assign(delay_frames + 64u, 0.0f);
        write_pos = 0;
    } else {
        std::fill(ring.begin(), ring.end(), 0.0f);
        write_pos = 0;
    }
    feedback_gain = std::clamp(gain, 0.0f, 0.72f);
    total_decay_frames = static_cast<std::size_t>(kAudioSampleRate * 1.15f);
    remaining_frames = total_decay_frames;
    enabled = true;
}

float EchoTapState::process(float in_sample) noexcept {
    if (!enabled || ring.empty() || delay_frames == 0 || remaining_frames == 0) {
        enabled = false;
        return in_sample;
    }
    const float env =
        static_cast<float>(remaining_frames) / static_cast<float>(std::max<std::size_t>(1u, total_decay_frames));
    --remaining_frames;
    if (remaining_frames == 0) enabled = false;
    const std::size_t read_pos = (write_pos + ring.size() - delay_frames) % ring.size();
    const float tap = ring[read_pos] * env;
    ring[write_pos] = std::clamp(in_sample + tap * (feedback_gain * 0.30f), -2.0f, 2.0f);
    write_pos = (write_pos + 1u) % ring.size();
    return std::clamp(in_sample + tap * feedback_gain, -1.0f, 1.0f);
}

Mixer::Mixer() = default;

void Mixer::set_bus_gain(BusId bus, float gain) noexcept {
    std::lock_guard<std::mutex> lk(mutex_);
    bus_gains_[static_cast<std::size_t>(bus)] = std::clamp(gain, 0.0f, 2.0f);
}

float Mixer::bus_gain(BusId bus) const noexcept {
    std::lock_guard<std::mutex> lk(mutex_);
    return bus_gains_[static_cast<std::size_t>(bus)];
}

std::size_t Mixer::acquire_voice_slot_locked(VoicePriority prio) const noexcept {
    // Priority stealing: Dialogue > Sfx > Ambient (§14.2)
    for (std::size_t i = 0; i < kMaxVoices; ++i) {
        if (!voices_[i].active) return i;
    }
    std::size_t slot = kMaxVoices;
    VoicePriority lowest = prio;
    for (std::size_t i = 0; i < kMaxVoices; ++i) {
        if (static_cast<int>(voices_[i].priority) <= static_cast<int>(lowest)) {
            lowest = voices_[i].priority;
            slot = i;
        }
    }
    return slot;
}

VoiceHandle Mixer::play_mono(BusId bus, VoicePriority prio, std::vector<float> pcm_mono, float gain, float azimuth_rad,
                             float lowpass_cutoff_hz, bool loop) {
    std::lock_guard<std::mutex> lk(mutex_);
    if (pcm_mono.empty()) return {};

    const std::size_t slot = acquire_voice_slot_locked(prio);
    if (slot == kMaxVoices) return {};

    auto& v = voices_[slot];
    v = ActiveVoice{};
    v.id = next_voice_id_++;
    v.bus = bus;
    v.priority = prio;
    v.pcm = std::move(pcm_mono);
    v.stereo = false;
    v.loop = loop;
    v.gain = std::clamp(gain, 0.0f, 2.0f);
    v.azimuth_rad = azimuth_rad;
    v.lowpass_cutoff_hz = std::clamp(lowpass_cutoff_hz, 300.0f, 20'000.0f);
    v.active = true;
    return VoiceHandle{v.id};
}

VoiceHandle Mixer::play_stereo(BusId bus, VoicePriority prio, std::vector<float> pcm_stereo, float gain, bool loop) {
    std::lock_guard<std::mutex> lk(mutex_);
    if (pcm_stereo.size() < 2u) return {};
    const std::size_t slot = acquire_voice_slot_locked(prio);
    if (slot == kMaxVoices) return {};
    auto& v = voices_[slot];
    v = ActiveVoice{};
    v.id = next_voice_id_++;
    v.bus = bus;
    v.priority = prio;
    v.pcm = std::move(pcm_stereo);
    v.stereo = true;
    v.loop = loop;
    v.gain = std::clamp(gain, 0.0f, 2.0f);
    v.active = true;
    return VoiceHandle{v.id};
}

void Mixer::stop_all() {
    std::lock_guard<std::mutex> lk(mutex_);
    for (auto& v : voices_)
        v.active = false;
    early_reflections_.clear();
    reverb_.clear();
}

void Mixer::configure_cavern_acoustics(float volume_m3, float surface_area_m2, float mean_absorption) {
    std::lock_guard<std::mutex> lk(mutex_);
    early_reflections_.calibrate(volume_m3, surface_area_m2, mean_absorption);
    reverb_.calibrate_sabine(volume_m3, surface_area_m2, mean_absorption);
}

void Mixer::trigger_echolocation_reflection(float ray_distance_m) {
    std::lock_guard<std::mutex> lk(mutex_);
    last_echo_delay_s_ = (2.0f * std::max(0.5f, ray_distance_m)) / 343.0f;
    echo_tap_.configure(ray_distance_m, 0.58f);
}

void Mixer::render_block(std::array<float, kMixerBlockFrames * 2u>& out_stereo) {
    std::lock_guard<std::mutex> lk(mutex_);
    out_stereo.fill(0.0f);
    std::array<float, kMixerBlockFrames * 2u> wet_bus{};
    std::array<float, kMixerBlockFrames * 2u> sfx_echo_bus{};

    for (auto& v : voices_) {
        if (!v.active || v.pcm.empty()) continue;
        const float bg = bus_gains_[static_cast<std::size_t>(v.bus)] * v.gain;
        const std::size_t total_frames = v.stereo ? (v.pcm.size() / 2u) : v.pcm.size();
        if (total_frames == 0) {
            v.active = false;
            continue;
        }

        // One-pole low-pass occlusion + head/pinna rear-hemisphere diffraction shadow (c/D_head ~ 1.65 kHz behind
        // listener)
        const std::int64_t az_q16 =
            static_cast<std::int64_t>(std::floor(static_cast<double>(v.azimuth_rad) * 65536.0 + 0.5));
        const float cos_az = static_cast<float>(math::cos_q16(az_q16)) / 65536.0f;
        const float u_front = std::clamp(0.5f + 0.5f * cos_az, 0.0f, 1.0f);
        const float pinna_cap_hz =
            (v.stereo || v.bus == BusId::Music) ? 20'000.0f : (1'650.0f + 18'350.0f * (u_front * u_front));
        const float eff_cutoff = std::clamp(std::min(v.lowpass_cutoff_hz, pinna_cap_hz), 300.0f, 20'000.0f);
        const float rc = 1.0f / (6.2831853f * eff_cutoff);
        const float dt = 1.0f / static_cast<float>(kAudioSampleRate);
        const float alpha = dt / (rc + dt);

        // Per-voice binaural ITD (up to +/-30 samples, zero inter-voice crosstalk) and constant-power head-shadow ILD
        const float sin_az = static_cast<float>(math::sin_q16(az_q16)) / 65536.0f;
        const int itd_samples =
            std::clamp(static_cast<int>(std::floor(0.00062f * static_cast<float>(kAudioSampleRate) * sin_az)), -30, 30);
        const float pan01 = std::clamp(0.5f + 0.5f * sin_az, 0.0f, 1.0f);
        const std::int64_t pan_rad_q16 =
            static_cast<std::int64_t>(std::floor(static_cast<double>(pan01) * 102943.726 + 0.5));
        const float gain_l = static_cast<float>(math::cos_q16(pan_rad_q16)) / 65536.0f;
        const float gain_r = static_cast<float>(math::sin_q16(pan_rad_q16)) / 65536.0f;

        for (std::size_t i = 0; i < kMixerBlockFrames; ++i) {
            if (v.cursor_frame >= total_frames) {
                if (v.loop)
                    v.cursor_frame = 0;
                else {
                    v.active = false;
                    break;
                }
            }
            float sl = 0.0f, sr = 0.0f;
            if (v.stereo) {
                sl = v.pcm[v.cursor_frame * 2u + 0u];
                sr = v.pcm[v.cursor_frame * 2u + 1u];
            } else {
                const float m = v.pcm[v.cursor_frame];
                v.itd_ring_l[v.itd_pos] = m;
                v.itd_ring_r[v.itd_pos] = m;
                const std::size_t dl = (itd_samples > 0) ? static_cast<std::size_t>(itd_samples) : 0u;
                const std::size_t dr = (itd_samples < 0) ? static_cast<std::size_t>(-itd_samples) : 0u;
                sl = v.itd_ring_l[(v.itd_pos + 64u - dl) & 63u] * gain_l;
                sr = v.itd_ring_r[(v.itd_pos + 64u - dr) & 63u] * gain_r;
                v.itd_pos = (v.itd_pos + 1u) & 63u;
            }
            ++v.cursor_frame;

            v.lp_state_l += alpha * (sl - v.lp_state_l);
            v.lp_state_r += alpha * (sr - v.lp_state_r);

            const float fl = v.lp_state_l * bg;
            const float fr = v.lp_state_r * bg;

            if (v.bus == BusId::Dialogue) {
                // Crisp dry foreground speech + 38% cavern FDN reverb send for natural chamber presence.
                out_stereo[i * 2u + 0u] += fl * 0.78f;
                out_stereo[i * 2u + 1u] += fr * 0.78f;
                wet_bus[i * 2u + 0u] += fl * 0.38f;
                wet_bus[i * 2u + 1u] += fr * 0.38f;
            } else if (v.bus == BusId::Sfx) {
                sfx_echo_bus[i * 2u + 0u] += fl;
                sfx_echo_bus[i * 2u + 1u] += fr;
            } else if (v.bus == BusId::Ambience) {
                wet_bus[i * 2u + 0u] += fl;
                wet_bus[i * 2u + 1u] += fr;
            } else {
                out_stereo[i * 2u + 0u] += fl;
                out_stereo[i * 2u + 1u] += fr;
            }
        }
    }

    // Apply hammer-tap echolocation reflection strictly to SFX impulses, then merge into Sabine FDN cavern reverb.
    for (std::size_t i = 0; i < kMixerBlockFrames; ++i) {
        float sl = sfx_echo_bus[i * 2u + 0u];
        float sr = sfx_echo_bus[i * 2u + 1u];
        if (echo_tap_.enabled) {
            const float m = 0.5f * (sl + sr);
            const float e = echo_tap_.process(m) - m;
            sl += e * 0.70f;
            sr += e * 0.70f;
        }
        wet_bus[i * 2u + 0u] += sl;
        wet_bus[i * 2u + 1u] += sr;
    }
    // Compute 6-tap discrete early lateral cavern reflections before diffuse Sabine FDN tail.
    std::array<float, kMixerBlockFrames * 2u> early_bus{};
    early_reflections_.process_block(wet_bus.data(), early_bus.data(), kMixerBlockFrames);
    for (std::size_t i = 0; i < kMixerBlockFrames * 2u; ++i) {
        wet_bus[i] += early_bus[i] * 0.35f; // Early reflections also seed diffuse late reverberation.
    }
    reverb_.process_stereo_inplace(wet_bus.data(), kMixerBlockFrames);

    const float master = bus_gains_[static_cast<std::size_t>(BusId::Master)];
    float preclamp_peak = 0.0f;
    for (std::size_t i = 0; i < kMixerBlockFrames; ++i) {
        const float raw_l = (out_stereo[i * 2u + 0u] + early_bus[i * 2u + 0u] * 0.52f + wet_bus[i * 2u + 0u]) * master;
        const float raw_r = (out_stereo[i * 2u + 1u] + early_bus[i * 2u + 1u] * 0.52f + wet_bus[i * 2u + 1u]) * master;
        if (std::isfinite(raw_l)) preclamp_peak = std::max(preclamp_peak, std::fabs(raw_l));
        if (std::isfinite(raw_r)) preclamp_peak = std::max(preclamp_peak, std::fabs(raw_r));
        const float l = output_clamp_enabled_ ? std::clamp(raw_l, -1.0f, 1.0f) : raw_l;
        const float r = output_clamp_enabled_ ? std::clamp(raw_r, -1.0f, 1.0f) : raw_r;
        out_stereo[i * 2u + 0u] = std::isfinite(l) ? l : 0.0f;
        out_stereo[i * 2u + 1u] = std::isfinite(r) ? r : 0.0f;

        scope_l_[scope_pos_] = out_stereo[i * 2u + 0u];
        scope_r_[scope_pos_] = out_stereo[i * 2u + 1u];
        scope_pos_ = (scope_pos_ + 1u) & 511u;
    }
    last_preclamp_peak_ = preclamp_peak;
}

std::array<std::size_t, 6> Mixer::early_reflection_delays() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return early_reflections_.tap_delays;
}

std::array<float, 8> Mixer::reverb_line_gains() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return reverb_.line_gains();
}

void Mixer::set_output_clamp_enabled(bool enabled) noexcept {
    std::lock_guard<std::mutex> lk(mutex_);
    output_clamp_enabled_ = enabled;
}

float Mixer::last_preclamp_peak() const noexcept {
    std::lock_guard<std::mutex> lk(mutex_);
    return last_preclamp_peak_;
}

void Mixer::copy_oscilloscope(std::vector<float>& left_out, std::vector<float>& right_out) const {
    std::lock_guard<std::mutex> lk(mutex_);
    left_out.resize(512u);
    right_out.resize(512u);
    for (std::size_t i = 0; i < 512u; ++i) {
        const std::size_t idx = (scope_pos_ + i) & 511u;
        left_out[i] = scope_l_[idx];
        right_out[i] = scope_r_[idx];
    }
}

std::size_t Mixer::active_voice_count() const {
    std::lock_guard<std::mutex> lk(mutex_);
    std::size_t cnt = 0;
    for (const auto& v : voices_)
        if (v.active) ++cnt;
    return cnt;
}

AudioDevice::~AudioDevice() {
    stop();
}

std::string AudioDevice::backend_name() const {
    std::lock_guard<std::mutex> lk(state_mtx_);
    return backend_name_;
}

bool AudioDevice::start(Mixer* mixer, bool allow_hardware) {
    stop();
    mixer_ = mixer;
    ring_.assign(kRingFloats, 0.0f);
    write_idx_.store(0, std::memory_order_relaxed);
    read_idx_.store(0, std::memory_order_relaxed);
    underflows_.store(0, std::memory_order_relaxed);
    running_.store(true, std::memory_order_release);
    hardware_active_.store(false, std::memory_order_relaxed);
    hw_thread_alive_.store(false, std::memory_order_relaxed);
    silent_frame_rem_us_ = 0u;
    last_silent_pump_us_ = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        backend_name_ = "SilentSoftware";
    }

    // Pre-fill initial 100 ms queue without advancing silent clock
    if (mixer_ && !ring_.empty()) {
        std::array<float, kMixerBlockFrames * 2u> blk{};
        while (queued_bytes() < kTargetQueuedBytes) {
            const std::size_t w = write_idx_.load(std::memory_order_relaxed);
            const std::size_t r = read_idx_.load(std::memory_order_acquire);
            if (kRingFloats - (w - r) < blk.size()) break;
            mixer_->render_block(blk);
            for (std::size_t i = 0; i < blk.size(); ++i)
                ring_[(w + i) & kRingMask] = blk[i];
            write_idx_.store(w + blk.size(), std::memory_order_release);
        }
    }
    // Anchor silent wall clock AFTER initial pre-fill so debug/contended pre-fill time does not look elapsed (D15)
    last_silent_pump_us_ = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());

    if (allow_hardware) {
#ifdef _WIN32
        hw_thread_alive_.store(true, std::memory_order_release);
        hw_thread_ = std::thread([this]() { hardware_thread_main(); });
#elif defined(ISLWE_HAS_ALSA)
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            backend_name_ = "POSIX-SilentSoftware";
        }
        hw_thread_alive_.store(true, std::memory_order_release);
        hw_thread_ = std::thread([this]() { hardware_thread_main(); });
#else
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            backend_name_ = "POSIX-SilentSoftware";
        }
#endif
    }
    return true;
}

void AudioDevice::stop() {
    running_.store(false, std::memory_order_release);
    if (hw_thread_.joinable()) {
        hw_thread_.join();
    }
    hw_thread_alive_.store(false, std::memory_order_relaxed);
    hardware_active_.store(false, std::memory_order_relaxed);
}

std::size_t AudioDevice::queued_bytes() const noexcept {
    const std::size_t w = write_idx_.load(std::memory_order_acquire);
    const std::size_t r = read_idx_.load(std::memory_order_acquire);
    const std::size_t floats_avail = (w - r);
    return floats_avail * sizeof(float);
}

std::size_t AudioDevice::pump(std::uint64_t simulated_elapsed_us) {
    if (!mixer_ || ring_.empty()) return 0u;

    // Hardware-free silent clock consumer: advance read_idx_ at exact 48 kHz so voices, reverb, and scope
    // progress continuously on cardless / offscreen hosts (§17.2, AP7-A5)
    if (running_.load(std::memory_order_acquire) && !hw_thread_alive_.load(std::memory_order_acquire)) {
        std::uint64_t elapsed_us = simulated_elapsed_us;
        if (elapsed_us == 0u) {
            const std::uint64_t now_us =
                static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                               std::chrono::steady_clock::now().time_since_epoch())
                                               .count());
            elapsed_us =
                (now_us > last_silent_pump_us_) ? std::min<std::uint64_t>(now_us - last_silent_pump_us_, 250'000u) : 0u;
            last_silent_pump_us_ = now_us;
        } else {
            last_silent_pump_us_ += elapsed_us;
        }
        const std::uint64_t total_scaled =
            silent_frame_rem_us_ + elapsed_us * static_cast<std::uint64_t>(kAudioSampleRate);
        const std::uint64_t consume_frames = total_scaled / 1'000'000u;
        silent_frame_rem_us_ = total_scaled % 1'000'000u;
        if (consume_frames > 0u) {
            std::size_t remaining_floats = static_cast<std::size_t>(consume_frames) * 2u;
            // Detect buffer starvation in silent mode if elapsed audio exceeds queued ring contents (§17.2, 3.T)
            const std::size_t initial_avail =
                write_idx_.load(std::memory_order_acquire) - read_idx_.load(std::memory_order_relaxed);
            if (remaining_floats > initial_avail) {
                underflows_.fetch_add(1u, std::memory_order_relaxed);
            }
            std::array<float, kMixerBlockFrames * 2u> blk{};
            std::size_t total_blocks = 0u;
            while (remaining_floats > 0u) {
                const std::size_t w = write_idx_.load(std::memory_order_acquire);
                const std::size_t r = read_idx_.load(std::memory_order_relaxed);
                const std::size_t avail = w - r;
                const std::size_t step = std::min(avail, remaining_floats);
                if (step > 0u) {
                    read_idx_.store(r + step, std::memory_order_release);
                    remaining_floats -= step;
                }
                while (queued_bytes() < kTargetQueuedBytes) {
                    const std::size_t w2 = write_idx_.load(std::memory_order_relaxed);
                    const std::size_t r2 = read_idx_.load(std::memory_order_acquire);
                    if (kRingFloats - (w2 - r2) < blk.size()) break;
                    mixer_->render_block(blk);
                    for (std::size_t i = 0; i < blk.size(); ++i)
                        ring_[(w2 + i) & kRingMask] = blk[i];
                    write_idx_.store(w2 + blk.size(), std::memory_order_release);
                    ++total_blocks;
                }
                if (step == 0u &&
                    write_idx_.load(std::memory_order_acquire) == read_idx_.load(std::memory_order_acquire)) {
                    break;
                }
            }
            return total_blocks;
        }
    }

    std::size_t blocks = 0u;
    std::array<float, kMixerBlockFrames * 2u> blk{};

    while (queued_bytes() < kTargetQueuedBytes) {
        const std::size_t w = write_idx_.load(std::memory_order_relaxed);
        const std::size_t r = read_idx_.load(std::memory_order_acquire);
        const std::size_t free_floats = kRingFloats - (w - r);
        if (free_floats < blk.size()) break;

        mixer_->render_block(blk);
        for (std::size_t i = 0; i < blk.size(); ++i) {
            ring_[(w + i) & kRingMask] = blk[i];
        }
        write_idx_.store(w + blk.size(), std::memory_order_release);
        ++blocks;
    }
    return blocks;
}

void AudioDevice::hardware_thread_main() {
#ifdef _WIN32
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool com_init = SUCCEEDED(hr);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioRenderClient* render_client = nullptr;

    auto cleanup = [&]() {
        if (client) {
            client->Stop();
            client->Release();
        }
        if (render_client) render_client->Release();
        if (device) device->Release();
        if (enumerator) enumerator->Release();
        if (com_init) CoUninitialize();
        hardware_active_.store(false, std::memory_order_release);
        hw_thread_alive_.store(false, std::memory_order_release);
    };

    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                          reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) {
        cleanup();
        return;
    }

    hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    if (FAILED(hr) || !device) {
        cleanup();
        return;
    }

    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
    if (FAILED(hr) || !client) {
        cleanup();
        return;
    }

    WAVEFORMATEXTENSIBLE wf{};
    wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wf.Format.nChannels = 2;
    wf.Format.nSamplesPerSec = kAudioSampleRate;
    wf.Format.wBitsPerSample = 32;
    wf.Format.nBlockAlign = 8;
    wf.Format.nAvgBytesPerSec = kAudioSampleRate * 8;
    wf.Format.cbSize = 22;
    wf.Samples.wValidBitsPerSample = 32;
    wf.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    wf.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;

    const REFERENCE_TIME buf_duration = 1'000'000; // 100 ms
    const DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, buf_duration, 0, &wf.Format, nullptr);
    if (FAILED(hr)) {
        cleanup();
        return;
    }

    UINT32 buffer_frames = 0;
    hr = client->GetBufferSize(&buffer_frames);
    if (FAILED(hr) || buffer_frames == 0) {
        cleanup();
        return;
    }

    hr = client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render_client));
    if (FAILED(hr) || !render_client) {
        cleanup();
        return;
    }

    hr = client->Start();
    if (FAILED(hr)) {
        cleanup();
        return;
    }

    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        backend_name_ = "WASAPI-Float32-48kHz";
    }
    hardware_active_.store(true, std::memory_order_release);

    while (running_.load(std::memory_order_acquire)) {
        UINT32 padding = 0;
        if (FAILED(client->GetCurrentPadding(&padding))) break;
        const UINT32 avail_frames = (buffer_frames > padding) ? (buffer_frames - padding) : 0u;
        if (avail_frames > 0u) {
            BYTE* dst = nullptr;
            if (SUCCEEDED(render_client->GetBuffer(avail_frames, &dst)) && dst) {
                auto* out = reinterpret_cast<float*>(dst);
                const std::size_t need_floats = static_cast<std::size_t>(avail_frames) * 2u;
                const std::size_t w = write_idx_.load(std::memory_order_acquire);
                std::size_t r = read_idx_.load(std::memory_order_relaxed);
                const std::size_t have_floats = w - r;
                const std::size_t copy_n = std::min(need_floats, have_floats);
                for (std::size_t i = 0; i < copy_n; ++i) {
                    out[i] = ring_[(r + i) & kRingMask];
                }
                if (copy_n < need_floats) {
                    std::memset(out + copy_n, 0, (need_floats - copy_n) * sizeof(float));
                    underflows_.fetch_add(1, std::memory_order_relaxed);
                }
                read_idx_.store(r + copy_n, std::memory_order_release);
                render_client->ReleaseBuffer(avail_frames, 0);
            }
        }
        Sleep(5);
    }

    hardware_active_.store(false, std::memory_order_release);
    cleanup();
#elif defined(ISLWE_HAS_ALSA)
    // Non-blocking ALSA 48,000 Hz 2-channel interleaved SND_PCM_FORMAT_FLOAT_LE output (§17.2)
    // Supports ISLWE_ALSA_DEVICE override (e.g. "null" in CI); gracefully falls back on cardless hosts.
    const char* env_dev = std::getenv("ISLWE_ALSA_DEVICE");
    const char* alsa_dev = (env_dev && env_dev[0] != '\0') ? env_dev : "default";
    snd_pcm_t* pcm = nullptr;
    if (snd_pcm_open(&pcm, alsa_dev, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) < 0 || !pcm) {
        hw_thread_alive_.store(false, std::memory_order_release);
        return;
    }
    if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_FLOAT_LE, SND_PCM_ACCESS_RW_INTERLEAVED, 2u, kAudioSampleRate, 1,
                           100'000u) < 0) {
        snd_pcm_close(pcm);
        hw_thread_alive_.store(false, std::memory_order_release);
        return;
    }

    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        backend_name_ = std::string("ALSA-Float32-48kHz (") + alsa_dev + ")";
    }
    hardware_active_.store(true, std::memory_order_release);

    std::vector<float> staging(2048u * 2u, 0.0f);
    while (running_.load(std::memory_order_acquire)) {
        snd_pcm_sframes_t avail = snd_pcm_avail_update(pcm);
        if (avail < 0) {
            avail = snd_pcm_recover(pcm, static_cast<int>(avail), 1);
            if (avail < 0) break;
            avail = snd_pcm_avail_update(pcm);
        }
        if (avail > 0) {
            const std::size_t frames_to_write = std::min<std::size_t>(static_cast<std::size_t>(avail), 2048u);
            const std::size_t need_floats = frames_to_write * 2u;
            const std::size_t w = write_idx_.load(std::memory_order_acquire);
            const std::size_t r = read_idx_.load(std::memory_order_relaxed);
            const std::size_t have_floats = w - r;
            const std::size_t copy_n = std::min(need_floats, have_floats);
            for (std::size_t i = 0; i < copy_n; ++i) {
                staging[i] = ring_[(r + i) & kRingMask];
            }
            if (copy_n < need_floats) {
                std::memset(staging.data() + copy_n, 0, (need_floats - copy_n) * sizeof(float));
                underflows_.fetch_add(1, std::memory_order_relaxed);
            }
            const snd_pcm_sframes_t written =
                snd_pcm_writei(pcm, staging.data(), static_cast<snd_pcm_uframes_t>(frames_to_write));
            if (written > 0) {
                const std::size_t consumed_floats = std::min(copy_n, static_cast<std::size_t>(written) * 2u);
                read_idx_.store(r + consumed_floats, std::memory_order_release);
            } else if (written < 0 && written != -EAGAIN) {
                (void)snd_pcm_recover(pcm, static_cast<int>(written), 1);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    hardware_active_.store(false, std::memory_order_release);
    hw_thread_alive_.store(false, std::memory_order_release);
    snd_pcm_close(pcm);
#endif
}

namespace {

#ifdef _WIN32
// Studio-grade 48 kHz vocal chest-resonance warmth + dynamic sibilance de-esser (SAPI5 speech polish)
void polish_vocal_presence_48k(std::vector<float>& pcm) noexcept {
    if (pcm.size() < 64u) return;
    float chest_lp = 0.0f;
    float sib_lp = 0.0f;
    float sib_env = 0.0f;
    float peak = 0.01f;
    for (float& s : pcm) {
        chest_lp += 0.0225f * (s - chest_lp); // ~175 Hz warm vocal chest body
        sib_lp += 0.4600f * (s - sib_lp);     // Split >4.8 kHz sibilance band
        const float hi = s - sib_lp;
        const float abs_hi = std::fabs(hi);
        sib_env = (abs_hi > sib_env) ? (sib_env + 0.25f * (abs_hi - sib_env)) : (sib_env * 0.996f);
        // Smoothly tame harsh synthetic sibilance peaks while keeping crisp consonant clarity
        const float de_ess = (sib_env > 0.14f) ? (0.14f / (sib_env + 0.02f)) : 1.0f;
        s = sib_lp + hi * std::clamp(de_ess, 0.48f, 1.0f) + chest_lp * 0.18f;
        peak = std::max(peak, std::fabs(s));
    }
    const float norm = (peak > 0.90f) ? (0.89f / peak) : 1.0f;
    for (float& s : pcm) {
        s = std::clamp(s * norm, -0.98f, 0.98f);
    }
}

void append_xml_escaped(std::string& out, std::string_view s) {
    for (char ch : s) {
        if (ch == '&')
            out += "&amp;";
        else if (ch == '<')
            out += "&lt;";
        else if (ch == '>')
            out += "&gt;";
        else if (ch == '"')
            out += "&quot;";
        else if (ch == '\'')
            out += "&apos;";
        else
            out.push_back(ch);
    }
}

bool is_unstressed_short_word(std::string_view w) noexcept {
    static constexpr std::string_view kShort[] = {"a",    "an", "and",  "are", "as",   "at",  "be",  "by", "for",
                                                  "from", "in", "into", "is",  "it",   "of",  "on",  "or", "that",
                                                  "the",  "to", "up",   "was", "with", "you", "your"};
    for (auto sw : kShort) {
        if (w.size() == sw.size()) {
            bool eq = true;
            for (std::size_t i = 0; i < sw.size(); ++i) {
                char c = w[i];
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
                if (c != sw[i]) {
                    eq = false;
                    break;
                }
            }
            if (eq) return true;
        }
    }
    return false;
}

// Builds expressive multi-clause SAPI5 prosody markup with natural breath pauses,
// focal-word emphasis, comma continuation rises, question lifts, and sentence-final cadences.
std::string build_expressive_sapi_xml(std::string_view text_utf8, std::int32_t pitch_hz) {
    const int base_pitch = std::clamp((static_cast<int>(pitch_hz) - 126) / 7, -8, 8);
    const int base_rate = (pitch_hz < 100) ? -1 : 0;

    std::string xml;
    xml.reserve(text_utf8.size() * 2u + 256u);

    std::size_t pos = 0;
    std::size_t clause_num = 0;
    while (pos < text_utf8.size()) {
        while (pos < text_utf8.size() && text_utf8[pos] == ' ')
            ++pos;
        if (pos >= text_utf8.size()) break;

        std::size_t end = pos;
        char punct = '.';
        bool has_punct = false;
        while (end < text_utf8.size()) {
            const char ch = text_utf8[end];
            if (ch == ',' || ch == ';' || ch == ':' || ch == '.' || ch == '!' || ch == '?') {
                punct = ch;
                has_punct = true;
                break;
            }
            if (ch == '-' && end > pos && end + 1 < text_utf8.size() && text_utf8[end - 1] == ' ' &&
                text_utf8[end + 1] == ' ') {
                punct = ',';
                has_punct = true;
                break;
            }
            ++end;
        }

        const std::string_view clause_txt = text_utf8.substr(pos, end - pos);
        pos = has_punct ? (end + 1u) : end;

        // Split clause into space-delimited words for natural nuclear-accent & cadence shaping
        std::vector<std::string_view> words;
        std::size_t wi = 0;
        while (wi < clause_txt.size()) {
            while (wi < clause_txt.size() && clause_txt[wi] == ' ')
                ++wi;
            if (wi >= clause_txt.size()) break;
            std::size_t wj = wi;
            while (wj < clause_txt.size() && clause_txt[wj] != ' ')
                ++wj;
            words.push_back(clause_txt.substr(wi, wj - wi));
            wi = wj;
        }
        if (words.empty()) continue;

        const bool is_excl = (punct == '!');
        const bool is_ques = (punct == '?');
        const bool is_cont = (punct == ',' || punct == ';' || punct == ':');

        const int cl_rate = std::clamp(base_rate + (is_excl ? 1 : 0), -4, 4);
        const int cl_pitch = std::clamp(base_pitch + (is_excl ? 2 : (clause_num == 0 ? 1 : 0)), -10, 10);
        const int cl_vol = is_excl ? 98 : 92;

        // Identify primary content focus word near the middle of the clause (never on function words)
        std::size_t focus_idx = words.size();
        if (words.size() >= 4u) {
            for (std::size_t k = 1; k + 1 < words.size(); ++k) {
                if (!is_unstressed_short_word(words[k]) && words[k].size() >= 4u) {
                    focus_idx = k;
                    break;
                }
            }
        }

        char tag_open[128];
        std::snprintf(tag_open, sizeof(tag_open), "<volume level='%d'><rate absspeed='%d'><pitch middle='%d'>", cl_vol,
                      cl_rate, cl_pitch);
        xml += tag_open;

        for (std::size_t k = 0; k < words.size(); ++k) {
            if (k > 0) xml.push_back(' ');
            const bool is_last = (k + 1u == words.size());
            if (is_last && words.size() >= 2u) {
                const int end_delta = is_ques ? +3 : (is_cont ? +1 : -2);
                char ptag[48];
                std::snprintf(ptag, sizeof(ptag), "<pitch middle='%+d'>", end_delta);
                xml += ptag;
                append_xml_escaped(xml, words[k]);
                if (has_punct) xml.push_back(punct);
                xml += "</pitch>";
            } else if (k == focus_idx) {
                xml += "<emph>";
                append_xml_escaped(xml, words[k]);
                xml += "</emph>";
            } else {
                append_xml_escaped(xml, words[k]);
                if (is_last && has_punct) xml.push_back(punct);
            }
        }

        xml += "</pitch></rate></volume>";
        if (has_punct && pos < text_utf8.size()) {
            xml += is_cont ? "<silence msec='75'/> " : "<silence msec='135'/> ";
        }
        ++clause_num;
    }
    return xml;
}

// Selects the highest-clarity installed Windows OneCore / SAPI5 voice matching speaker pitch & persona
void select_best_sapi_voice(ISpVoice* voice, std::int32_t pitch_hz, std::uint32_t voice_seed) {
    if (!voice) return;
    const bool want_female = (pitch_hz >= 136);

    static constexpr const wchar_t* kCategories[2] = {
        L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices", SPCAT_VOICES};

    std::vector<ISpObjectToken*> matching_gender;
    std::vector<ISpObjectToken*> any_tokens;

    for (const wchar_t* cat_id : kCategories) {
        ISpObjectTokenCategory* cat = nullptr;
        if (FAILED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL, IID_ISpObjectTokenCategory,
                                    reinterpret_cast<void**>(&cat))) ||
            !cat) {
            continue;
        }
        if (SUCCEEDED(cat->SetId(cat_id, FALSE))) {
            IEnumSpObjectTokens* enum_tok = nullptr;
            if (SUCCEEDED(cat->EnumTokens(nullptr, nullptr, &enum_tok)) && enum_tok) {
                ULONG count = 0;
                if (SUCCEEDED(enum_tok->GetCount(&count))) {
                    for (ULONG i = 0; i < count && i < 16u; ++i) {
                        ISpObjectToken* tok = nullptr;
                        if (SUCCEEDED(enum_tok->Item(i, &tok)) && tok) {
                            bool gender_match = false;
                            ISpDataKey* attrs = nullptr;
                            if (SUCCEEDED(tok->OpenKey(L"Attributes", &attrs)) && attrs) {
                                wchar_t* gval = nullptr;
                                if (SUCCEEDED(attrs->GetStringValue(L"Gender", &gval)) && gval) {
                                    const bool is_fem = (_wcsicmp(gval, L"Female") == 0);
                                    gender_match = (is_fem == want_female);
                                    CoTaskMemFree(gval);
                                }
                                attrs->Release();
                            }
                            tok->AddRef();
                            any_tokens.push_back(tok);
                            if (gender_match) {
                                tok->AddRef();
                                matching_gender.push_back(tok);
                            }
                            tok->Release();
                        }
                    }
                }
                enum_tok->Release();
            }
        }
        cat->Release();
        // Prefer Speech_OneCore neural/concatenative voices whenever available.
        if (!any_tokens.empty()) break;
    }

    const auto& pool = !matching_gender.empty() ? matching_gender : any_tokens;
    if (!pool.empty()) {
        const std::size_t idx = static_cast<std::size_t>(voice_seed) % pool.size();
        (void)voice->SetVoice(pool[idx]);
    }
    for (auto* t : matching_gender)
        t->Release();
    for (auto* t : any_tokens)
        t->Release();
}

bool try_synthesize_sapi5_48k(std::string_view text_utf8, std::int32_t pitch_hz, std::uint32_t voice_seed,
                              std::vector<float>& out_pcm) {
    if (text_utf8.empty()) return false;

    struct CachedClip {
        std::string text;
        std::int32_t pitch_hz{};
        std::uint32_t persona_slot{};
        std::vector<float> pcm;
    };
    static std::mutex s_tts_mtx;
    static std::vector<CachedClip> s_cache;
    const std::uint32_t persona_slot = voice_seed & 3u;

    {
        std::lock_guard<std::mutex> lk(s_tts_mtx);
        for (const auto& c : s_cache) {
            if (c.pitch_hz == pitch_hz && c.persona_slot == persona_slot && c.text == text_utf8) {
                out_pcm = c.pcm;
                return !out_pcm.empty();
            }
        }
    }

    const std::string xml = build_expressive_sapi_xml(text_utf8, pitch_hz);

    const int wlen = MultiByteToWideChar(CP_UTF8, 0, xml.data(), static_cast<int>(xml.size()), nullptr, 0);
    if (wlen <= 0) return false;
    std::wstring wxml(static_cast<std::size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, xml.data(), static_cast<int>(xml.size()), wxml.data(), wlen);

    const HRESULT hr_co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool need_uninit = (hr_co == S_OK || hr_co == S_FALSE);

    IStream* mem_stream = nullptr;
    ISpStream* sp_stream = nullptr;
    ISpVoice* voice = nullptr;
    auto release_all = [&]() {
        if (voice) voice->Release();
        if (sp_stream) sp_stream->Release();
        if (mem_stream) mem_stream->Release();
        if (need_uninit) CoUninitialize();
    };

    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &mem_stream)) || !mem_stream) {
        release_all();
        return false;
    }
    if (FAILED(CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_ALL, IID_ISpStream,
                                reinterpret_cast<void**>(&sp_stream))) ||
        !sp_stream) {
        release_all();
        return false;
    }

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = kAudioSampleRate; // 48,000 Hz exact.
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 2;
    wfx.nAvgBytesPerSec = kAudioSampleRate * 2u;
    wfx.cbSize = 0;

    // SPDFID_WaveFormatEx = {C31ADBAE-527F-4FF5-A230-F62BB61FF70C}
    static constexpr GUID kWaveFormatExGuid = {
        0xC31ADBAE, 0x527F, 0x4FF5, {0xA2, 0x30, 0xF6, 0x2B, 0xB6, 0x1F, 0xF7, 0x0C}};
    if (FAILED(sp_stream->SetBaseStream(mem_stream, kWaveFormatExGuid, &wfx))) {
        release_all();
        return false;
    }

    if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, reinterpret_cast<void**>(&voice))) ||
        !voice) {
        release_all();
        return false;
    }

    select_best_sapi_voice(voice, pitch_hz, persona_slot);

    if (FAILED(voice->SetOutput(sp_stream, FALSE)) ||
        FAILED(voice->Speak(wxml.c_str(), SPF_DEFAULT | SPF_IS_XML, nullptr))) {
        release_all();
        return false;
    }

    STATSTG stat{};
    if (FAILED(mem_stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart < 96ull) {
        release_all();
        return false;
    }

    const std::size_t n_bytes =
        static_cast<std::size_t>(std::min<ULONGLONG>(stat.cbSize.QuadPart, 48'000ull * 2ull * 25ull));
    const std::size_t n_samp = n_bytes / 2u;
    std::vector<std::int16_t> raw_i16(n_samp, 0);
    LARGE_INTEGER zero{};
    (void)mem_stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG bytes_read = 0;
    const HRESULT hr_rd = mem_stream->Read(raw_i16.data(), static_cast<ULONG>(n_samp * 2u), &bytes_read);
    release_all();

    if (FAILED(hr_rd) || bytes_read < 96u) return false;
    const std::size_t valid_samp = bytes_read / 2u;

    // Trim excess leading/trailing silence while keeping 18 ms natural attack/release margin
    std::size_t first_nz = 0;
    while (first_nz < valid_samp && std::abs(static_cast<int>(raw_i16[first_nz])) < 48)
        ++first_nz;
    if (first_nz >= valid_samp) return false;
    std::size_t last_nz = valid_samp - 1u;
    while (last_nz > first_nz && std::abs(static_cast<int>(raw_i16[last_nz])) < 48)
        --last_nz;

    const std::size_t margin = 864u; // 18 ms @ 48 kHz
    const std::size_t i0 = (first_nz > margin) ? (first_nz - margin) : 0u;
    const std::size_t i1 = std::min<std::size_t>(valid_samp, last_nz + margin);
    if (i1 <= i0 + 48u) return false;

    float peak = 0.01f;
    out_pcm.resize(i1 - i0);
    for (std::size_t i = i0; i < i1; ++i) {
        const float v = static_cast<float>(raw_i16[i]) / 32768.0f;
        out_pcm[i - i0] = v;
        peak = std::max(peak, std::fabs(v));
    }
    const float gain = 0.88f / peak;
    const std::size_t fade_n = std::min<std::size_t>(240u, out_pcm.size() / 4u);
    for (std::size_t i = 0; i < out_pcm.size(); ++i) {
        float env = 1.0f;
        if (fade_n > 0 && i < fade_n)
            env = static_cast<float>(i) / static_cast<float>(fade_n);
        else if (fade_n > 0 && out_pcm.size() - i < fade_n)
            env = static_cast<float>(out_pcm.size() - i) / static_cast<float>(fade_n);
        out_pcm[i] = std::clamp(out_pcm[i] * gain * env, -0.98f, 0.98f);
    }
    polish_vocal_presence_48k(out_pcm);

    {
        std::lock_guard<std::mutex> lk(s_tts_mtx);
        if (s_cache.size() >= 24u) s_cache.erase(s_cache.begin());
        s_cache.push_back(CachedClip{std::string(text_utf8), pitch_hz, persona_slot, out_pcm});
    }
    return true;
}
#endif

} // namespace

SpeechAudioResult synthesize_speech_48k(const WorldKey& wk, std::string_view text_utf8, std::int32_t pitch_hz,
                                        std::uint32_t voice_seed, bool prefer_natural_os_voice) {
    return synthesize_speech_48k(wk, text_utf8, pitch_hz, voice_seed,
                                 prefer_natural_os_voice ? VoiceEngineMode::NaturalOfflineOs
                                                         : VoiceEngineMode::DeterministicKlatt);
}

SpeechAudioResult synthesize_speech_48k(const WorldKey& wk, std::string_view text_utf8, std::int32_t pitch_hz,
                                        std::uint32_t voice_seed, VoiceEngineMode mode) {
    SpeechAudioResult out{};
    out.subtitle_text = std::string(text_utf8);

#ifdef _WIN32
    if (mode == VoiceEngineMode::NaturalOfflineOs &&
        try_synthesize_sapi5_48k(text_utf8, pitch_hz, voice_seed, out.pcm_mono_48k)) {
        out.used_natural_os_voice = true;
        out.backend_tag = "VOICE-SAPI5-OFFLINE-48KHZ";
        return out;
    }
#else
    (void)mode;
#endif

    auto klatt = media::voice::synthesize_klatt_speech(wk, text_utf8, pitch_hz, voice_seed);
    out.pcm_mono_48k = std::move(klatt.pcm_mono_48k);
    out.subtitle_text = std::move(klatt.subtitle_text);
    out.backend_tag = std::move(klatt.plan.claim_tag);
    out.used_natural_os_voice = false;
    return out;
}

bool write_wav_mono_48k(const std::filesystem::path& path, std::span<const float> pcm_mono_48k) {
    const auto data_bytes = static_cast<std::uint32_t>(pcm_mono_48k.size() * 2u);
    std::array<std::uint8_t, 44> hdr{};
    std::memcpy(hdr.data() + 0, "RIFF", 4);
    encode_u32_le(hdr.data() + 4, 36u + data_bytes);
    std::memcpy(hdr.data() + 8, "WAVEfmt ", 8);
    encode_u32_le(hdr.data() + 16, 16u);
    encode_u16_le(hdr.data() + 20, 1u); // PCM
    encode_u16_le(hdr.data() + 22, 1u); // Mono
    encode_u32_le(hdr.data() + 24, kAudioSampleRate);
    encode_u32_le(hdr.data() + 28, kAudioSampleRate * 2u);
    encode_u16_le(hdr.data() + 32, 2u);
    encode_u16_le(hdr.data() + 34, 16u);
    std::memcpy(hdr.data() + 36, "data", 4);
    encode_u32_le(hdr.data() + 40, data_bytes);

    std::vector<std::uint8_t> payload(data_bytes);
    for (std::size_t i = 0; i < pcm_mono_48k.size(); ++i) {
        const float c = std::clamp(pcm_mono_48k[i], -1.0f, 1.0f);
        const auto s = static_cast<std::int16_t>(std::llround(c * 32767.0f));
        payload[i * 2u + 0u] = static_cast<std::uint8_t>(static_cast<std::uint16_t>(s) & 0xFFu);
        payload[i * 2u + 1u] = static_cast<std::uint8_t>((static_cast<std::uint16_t>(s) >> 8) & 0xFFu);
    }

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(hdr.data()), 44);
    if (!payload.empty()) {
        ofs.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    }
    return static_cast<bool>(ofs);
}

OfflineAudioAuditResult run_offline_audio_audit(const WorldKey& key) {
    OfflineAudioAuditResult res{};
    auto goertzel_power = [](const std::vector<float>& mono, double freq_hz) -> double {
        if (mono.empty()) return 0.0;
        const double omega = (2.0 * 3.14159265358979323846 * freq_hz) / static_cast<double>(kAudioSampleRate);
        const double coeff = 2.0 * std::cos(omega);
        double s1 = 0.0, s2 = 0.0;
        for (float x : mono) {
            const double s0 = static_cast<double>(x) + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double p = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return std::max(0.0, p) / static_cast<double>(mono.size());
    };

    std::vector<std::uint8_t> pcm16_bytes;
    auto append_block = [&](const std::array<float, kMixerBlockFrames * 2u>& blk, std::vector<float>& mono_out) {
        for (std::size_t i = 0; i < kMixerBlockFrames; ++i) {
            const float l = blk[i * 2u + 0u];
            const float r = blk[i * 2u + 1u];
            if (!std::isfinite(l) || !std::isfinite(r) || std::fabs(l) > 1.0001f || std::fabs(r) > 1.0001f) {
                res.clipped = true;
            }
            res.peak_abs = std::max(res.peak_abs, std::max(std::fabs(l), std::fabs(r)));
            mono_out.push_back(0.5f * (l + r));
            const auto ql = static_cast<std::int16_t>(std::clamp<long long>(
                static_cast<long long>(std::floor(static_cast<double>(std::clamp(l, -1.0f, 1.0f)) * 32767.0 + 0.5)),
                -32768LL, 32767LL));
            const auto qr = static_cast<std::int16_t>(std::clamp<long long>(
                static_cast<long long>(std::floor(static_cast<double>(std::clamp(r, -1.0f, 1.0f)) * 32767.0 + 0.5)),
                -32768LL, 32767LL));
            append_u16_le(pcm16_bytes, static_cast<std::uint16_t>(ql));
            append_u16_le(pcm16_bytes, static_cast<std::uint16_t>(qr));
        }
        res.stereo_frames += kMixerBlockFrames;
    };

    // 1. Deterministic 440 Hz Q16.16 reference sine tone mixed through Mixer
    {
        Mixer tone_mixer;
        tone_mixer.configure_cavern_acoustics(1600.0f, 900.0f, 0.10f);
        std::vector<float> tone_pcm(4800u, 0.0f);
        for (std::size_t i = 0; i < tone_pcm.size(); ++i) {
            const std::int64_t ph_q16 = (static_cast<std::int64_t>(i) * 411775LL * 440LL) / 48000LL;
            tone_pcm[i] = 0.50f * (static_cast<float>(math::sin_q16(ph_q16)) / 65536.0f);
        }
        (void)tone_mixer.play_mono(BusId::Music, VoicePriority::Ambient, std::move(tone_pcm), 0.85f, 0.0f, 18'000.0f,
                                   false);
        std::vector<float> tone_mono;
        tone_mono.reserve(16u * kMixerBlockFrames);
        std::array<float, kMixerBlockFrames * 2u> blk{};
        for (int b = 0; b < 16; ++b) {
            tone_mixer.render_block(blk);
            append_block(blk, tone_mono);
        }
        const double p_440 = goertzel_power(tone_mono, 440.0);
        const double p_1100 = std::max(1e-12, goertzel_power(tone_mono, 1100.0));
        res.tone_target_band_ratio = p_440 / p_1100;
    }

    // 2. Deterministic Q16.16 Klatt voice mixed through early reflections + 8-line Sabine Hadamard FDN
    {
        Mixer speech_mixer;
        speech_mixer.configure_cavern_acoustics(2400.0f, 1100.0f, 0.08f);
        const auto klatt =
            media::voice::synthesize_klatt_speech(key, "Hold the lamp high. Listen to the water echo.", 122);
        (void)speech_mixer.play_mono(BusId::Dialogue, VoicePriority::Dialogue, klatt.pcm_mono_48k, 0.90f, 0.25f,
                                     18'000.0f, false);
        std::vector<float> speech_mono;
        speech_mono.reserve(96u * kMixerBlockFrames);
        std::array<float, kMixerBlockFrames * 2u> blk{};
        for (int b = 0; b < 96; ++b) {
            speech_mixer.render_block(blk);
            append_block(blk, speech_mono);
        }
        double in_band = 0.0, out_band = 0.0;
        for (double f : {350.0, 600.0, 950.0, 1450.0, 2200.0, 2900.0})
            in_band += goertzel_power(speech_mono, f);
        for (double f : {40.0, 7500.0, 11000.0, 15000.0})
            out_band += goertzel_power(speech_mono, f);
        res.klatt_speech_band_ratio = in_band / std::max(1e-12, in_band + out_band);
    }

    res.mix_pcm16_hash = blake3_hash(pcm16_bytes);
    res.ok =
        !res.clipped && res.peak_abs > 0.05f && res.tone_target_band_ratio > 20.0 && res.klatt_speech_band_ratio > 0.60;
    return res;
}

} // namespace islwe::audio
