#include "islwe/audio/audio_engine.hpp"

#include <algorithm>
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
#include <mmdeviceapi.h>
#include <ksmedia.h>
#pragma warning(push, 0)
#include <sapi.h>
#pragma warning(pop)
#elif defined(ISLWE_HAS_ALSA)
#include <alsa/asoundlib.h>
#include <cerrno>
#include <chrono>
#endif

namespace islwe::audio {

PortalDiffractionResult compute_portal_diffraction(
    float source_db, float path_distance_m, int portal_bends, int closed_doors) noexcept
{
    const float d = std::max(1.0f, path_distance_m);
    const int bends = std::max(0, portal_bends);
    const int doors = std::max(0, closed_doors);
    PortalDiffractionResult r{};
    r.level_db = source_db - 20.0f * std::log10(d) - 4.5f * static_cast<float>(bends) - 18.0f * static_cast<float>(doors);
    const float atten_db = r.level_db - source_db;
    r.linear_gain = std::clamp(std::pow(10.0f, atten_db / 20.0f), 0.0f, 1.0f);
    r.lowpass_cutoff_hz = std::clamp(18'000.0f * std::pow(2.0f, -0.65f * static_cast<float>(bends + doors * 2)), 350.0f, 18'000.0f);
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
        const float exp_arg = (-3.0f * static_cast<float>(kPrimeDelays[k])) /
                              (static_cast<float>(kAudioSampleRate) * rt60_s_);
        gains_[k] = std::clamp(std::pow(10.0f, exp_arg), 0.05f, 0.992f);
    }
    return rt60_s_;
}

void FdnReverb::set_wet_mix(float wet) noexcept {
    wet_mix_ = std::clamp(wet, 0.0f, 1.0f);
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
    constexpr float kInvSqrt8 = 0.35355339059327376f;
    for (std::size_t n = 0; n < frames; ++n) {
        const float in_l = interleaved_lr[n * 2u + 0u];
        const float in_r = interleaved_lr[n * 2u + 1u];

        float x[8];
        for (std::size_t k = 0; k < 8; ++k) {
            const float raw = lines_[k][idx_[k]];
            // One-pole high-frequency rock-wall absorption filter
            lp_state_[k] = lp_state_[k] + (1.0f - damp_coeff_) * (raw - lp_state_[k]);
            x[k] = lp_state_[k] * gains_[k];
        }

        // Fast 3-stage Walsh-Hadamard butterfly (exact orthogonal energy preservation)
        float t0, t1;
        for (int i = 0; i < 8; i += 2) { t0 = x[i] + x[i + 1]; t1 = x[i] - x[i + 1]; x[i] = t0; x[i + 1] = t1; }
        for (int i = 0; i < 8; i += 4) {
            t0 = x[i] + x[i + 2]; t1 = x[i] - x[i + 2]; x[i] = t0; x[i + 2] = t1;
            t0 = x[i + 1] + x[i + 3]; t1 = x[i + 1] - x[i + 3]; x[i + 1] = t0; x[i + 3] = t1;
        }
        for (int i = 0; i < 4; ++i) {
            t0 = x[i] + x[i + 4]; t1 = x[i] - x[i + 4]; x[i] = t0; x[i + 4] = t1;
        }

        float wet_l = 0.0f, wet_r = 0.0f;
        for (std::size_t k = 0; k < 8; ++k) {
            const float fb = x[k] * kInvSqrt8;
            const float inject = ((k & 1u) == 0u) ? in_l : in_r;
            lines_[k][idx_[k]] = std::clamp(inject * 0.25f + fb, -2.0f, 2.0f);
            idx_[k] = (idx_[k] + 1u) % kPrimeDelays[k];
            if ((k & 1u) == 0u) wet_l += fb;
            else wet_r += fb;
        }

        interleaved_lr[n * 2u + 0u] = std::clamp(in_l * (1.0f - wet_mix_ * 0.4f) + wet_l * wet_mix_, -1.0f, 1.0f);
        interleaved_lr[n * 2u + 1u] = std::clamp(in_r * (1.0f - wet_mix_ * 0.4f) + wet_r * wet_mix_, -1.0f, 1.0f);
    }
}

void EchoTapState::configure(float ray_distance_m, float gain) {
    // tau_echo = 2 * d_ray / 343.0 s (§14.2) with finite 1.15s acoustic decay (never comb-flanges dialogue!)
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
    const float env = static_cast<float>(remaining_frames) / static_cast<float>(std::max<std::size_t>(1u, total_decay_frames));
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

VoiceHandle Mixer::play_mono(BusId bus, VoicePriority prio, std::vector<float> pcm_mono,
                             float gain, float azimuth_rad, float lowpass_cutoff_hz, bool loop)
{
    std::lock_guard<std::mutex> lk(mutex_);
    if (pcm_mono.empty()) return {};

    // Priority stealing: Dialogue > Sfx > Ambient (§14.2)
    std::size_t slot = kMaxVoices;
    for (std::size_t i = 0; i < kMaxVoices; ++i) {
        if (!voices_[i].active) { slot = i; break; }
    }
    if (slot == kMaxVoices) {
        VoicePriority lowest = prio;
        for (std::size_t i = 0; i < kMaxVoices; ++i) {
            if (static_cast<int>(voices_[i].priority) <= static_cast<int>(lowest)) {
                lowest = voices_[i].priority;
                slot = i;
            }
        }
    }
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

VoiceHandle Mixer::play_stereo(BusId bus, VoicePriority prio, std::vector<float> pcm_stereo,
                               float gain, bool loop)
{
    std::lock_guard<std::mutex> lk(mutex_);
    if (pcm_stereo.size() < 2u) return {};
    std::size_t slot = kMaxVoices;
    for (std::size_t i = 0; i < kMaxVoices; ++i) {
        if (!voices_[i].active) { slot = i; break; }
    }
    if (slot == kMaxVoices) slot = 0;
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
    for (auto& v : voices_) v.active = false;
    reverb_.clear();
}

void Mixer::configure_cavern_acoustics(float volume_m3, float surface_area_m2, float mean_absorption) {
    std::lock_guard<std::mutex> lk(mutex_);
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
        if (total_frames == 0) { v.active = false; continue; }

        // One-pole low-pass occlusion coefficient
        const float rc = 1.0f / (6.2831853f * v.lowpass_cutoff_hz);
        const float dt = 1.0f / static_cast<float>(kAudioSampleRate);
        const float alpha = dt / (rc + dt);

        // Per-voice Binaural ITD (up to +/-30 samples, zero inter-voice crosstalk!) & constant-power head-shadow ILD
        const float sin_az = std::sin(v.azimuth_rad);
        const int itd_samples = std::clamp(static_cast<int>(std::floor(0.00062f * static_cast<float>(kAudioSampleRate) * sin_az)), -30, 30);
        const float pan01 = std::clamp(0.5f + 0.5f * sin_az, 0.0f, 1.0f);
        const float gain_l = std::cos(pan01 * 1.5707963f);
        const float gain_r = std::sin(pan01 * 1.5707963f);

        for (std::size_t i = 0; i < kMixerBlockFrames; ++i) {
            if (v.cursor_frame >= total_frames) {
                if (v.loop) v.cursor_frame = 0;
                else { v.active = false; break; }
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
                // Crisp dry foreground speech + 38% cavern FDN reverb send for natural chamber presence!
                out_stereo[i * 2u + 0u] += fl * 0.78f;
                out_stereo[i * 2u + 1u] += fr * 0.78f;
                wet_bus[i * 2u + 0u]    += fl * 0.38f;
                wet_bus[i * 2u + 1u]    += fr * 0.38f;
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

    // Apply hammer-tap echolocation reflection strictly to SFX impulses, then merge into Sabine FDN cavern reverb!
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
    reverb_.process_stereo_inplace(wet_bus.data(), kMixerBlockFrames);

    const float master = bus_gains_[static_cast<std::size_t>(BusId::Master)];
    for (std::size_t i = 0; i < kMixerBlockFrames; ++i) {
        const float l = std::clamp((out_stereo[i * 2u + 0u] + wet_bus[i * 2u + 0u]) * master, -1.0f, 1.0f);
        const float r = std::clamp((out_stereo[i * 2u + 1u] + wet_bus[i * 2u + 1u]) * master, -1.0f, 1.0f);
        out_stereo[i * 2u + 0u] = std::isfinite(l) ? l : 0.0f;
        out_stereo[i * 2u + 1u] = std::isfinite(r) ? r : 0.0f;

        scope_l_[scope_pos_] = out_stereo[i * 2u + 0u];
        scope_r_[scope_pos_] = out_stereo[i * 2u + 1u];
        scope_pos_ = (scope_pos_ + 1u) & 511u;
    }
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
    for (const auto& v : voices_) if (v.active) ++cnt;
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
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        backend_name_ = "SilentSoftware";
    }

    // Pre-fill initial 100 ms queue
    pump();

    if (allow_hardware) {
#ifdef _WIN32
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            backend_name_ = "WASAPI-Float32-48kHz";
        }
        hw_thread_ = std::thread([this]() { hardware_thread_main(); });
#elif defined(ISLWE_HAS_ALSA)
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            backend_name_ = "POSIX-SilentSoftware";
        }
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
    hardware_active_.store(false, std::memory_order_relaxed);
}

std::size_t AudioDevice::queued_bytes() const noexcept {
    const std::size_t w = write_idx_.load(std::memory_order_acquire);
    const std::size_t r = read_idx_.load(std::memory_order_acquire);
    const std::size_t floats_avail = (w - r);
    return floats_avail * sizeof(float);
}

std::size_t AudioDevice::pump() {
    if (!mixer_ || ring_.empty()) return 0u;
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
        if (client) { client->Stop(); client->Release(); }
        if (render_client) render_client->Release();
        if (device) device->Release();
        if (enumerator) enumerator->Release();
        if (com_init) CoUninitialize();
    };

    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                          __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) { cleanup(); return; }

    hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    if (FAILED(hr) || !device) { cleanup(); return; }

    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
    if (FAILED(hr) || !client) { cleanup(); return; }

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
    if (FAILED(hr)) { cleanup(); return; }

    UINT32 buffer_frames = 0;
    hr = client->GetBufferSize(&buffer_frames);
    if (FAILED(hr) || buffer_frames == 0) { cleanup(); return; }

    hr = client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render_client));
    if (FAILED(hr) || !render_client) { cleanup(); return; }

    hr = client->Start();
    if (FAILED(hr)) { cleanup(); return; }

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
    // Gracefully falls back to silent software mixing on soundcard-less hosts/containers.
    snd_pcm_t* pcm = nullptr;
    if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) < 0 || !pcm) {
        return;
    }
    if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_FLOAT_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                           2u, kAudioSampleRate, 1, 100'000u) < 0)
    {
        snd_pcm_close(pcm);
        return;
    }

    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        backend_name_ = "ALSA-Float32-48kHz";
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
            const snd_pcm_sframes_t written = snd_pcm_writei(pcm, staging.data(), static_cast<snd_pcm_uframes_t>(frames_to_write));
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
    snd_pcm_close(pcm);
#endif
}

namespace {

#ifdef _WIN32
bool try_synthesize_sapi5_48k(std::string_view text_utf8,
                              std::int32_t pitch_hz,
                              std::vector<float>& out_pcm)
{
    if (text_utf8.empty()) return false;

    struct CachedClip {
        std::string text;
        std::int32_t pitch_hz{};
        std::vector<float> pcm;
    };
    static std::mutex s_tts_mtx;
    static std::vector<CachedClip> s_cache;

    {
        std::lock_guard<std::mutex> lk(s_tts_mtx);
        for (const auto& c : s_cache) {
            if (c.pitch_hz == pitch_hz && c.text == text_utf8) {
                out_pcm = c.pcm;
                return !out_pcm.empty();
            }
        }
    }

    // Build XML-escaped SAPI5 prosody markup (<pitch middle='...'/><rate absspeed='...'/>)
    const int pitch_mid = std::clamp((static_cast<int>(pitch_hz) - 126) / 6, -10, 10);
    const int rate_spd  = (pitch_hz < 100) ? -2 : 0;
    std::string xml;
    xml.reserve(text_utf8.size() + 96u);
    char hdr[80];
    std::snprintf(hdr, sizeof(hdr), "<pitch middle='%d'><rate absspeed='%d'>", pitch_mid, rate_spd);
    xml += hdr;
    for (char ch : text_utf8) {
        if (ch == '&') xml += "&amp;";
        else if (ch == '<') xml += "&lt;";
        else if (ch == '>') xml += "&gt;";
        else if (ch == '"') xml += "&quot;";
        else if (ch == '\'') xml += "&apos;";
        else xml.push_back(ch);
    }
    xml += "</rate></pitch>";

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
                                reinterpret_cast<void**>(&sp_stream))) || !sp_stream) {
        release_all();
        return false;
    }

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = kAudioSampleRate; // 48,000 Hz exact!
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 2;
    wfx.nAvgBytesPerSec = kAudioSampleRate * 2u;
    wfx.cbSize = 0;

    // SPDFID_WaveFormatEx = {C31ADBAE-527F-4FF5-A230-F62BB61FF70C}
    static constexpr GUID kWaveFormatExGuid = {
        0xC31ADBAE, 0x527F, 0x4FF5, {0xA2, 0x30, 0xF6, 0x2B, 0xB6, 0x1F, 0xF7, 0x0C}
    };
    if (FAILED(sp_stream->SetBaseStream(mem_stream, kWaveFormatExGuid, &wfx))) {
        release_all();
        return false;
    }

    if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice,
                                reinterpret_cast<void**>(&voice))) || !voice) {
        release_all();
        return false;
    }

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

    const std::size_t n_bytes = static_cast<std::size_t>(std::min<ULONGLONG>(stat.cbSize.QuadPart, 48'000ull * 2ull * 25ull));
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
    while (first_nz < valid_samp && std::abs(static_cast<int>(raw_i16[first_nz])) < 48) ++first_nz;
    if (first_nz >= valid_samp) return false;
    std::size_t last_nz = valid_samp - 1u;
    while (last_nz > first_nz && std::abs(static_cast<int>(raw_i16[last_nz])) < 48) --last_nz;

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
        if (fade_n > 0 && i < fade_n) env = static_cast<float>(i) / static_cast<float>(fade_n);
        else if (fade_n > 0 && out_pcm.size() - i < fade_n) env = static_cast<float>(out_pcm.size() - i) / static_cast<float>(fade_n);
        out_pcm[i] = std::clamp(out_pcm[i] * gain * env, -0.98f, 0.98f);
    }

    {
        std::lock_guard<std::mutex> lk(s_tts_mtx);
        if (s_cache.size() >= 24u) s_cache.erase(s_cache.begin());
        s_cache.push_back(CachedClip{std::string(text_utf8), pitch_hz, out_pcm});
    }
    return true;
}
#endif

} // namespace

SpeechAudioResult synthesize_speech_48k(const WorldKey& wk,
                                        std::string_view text_utf8,
                                        std::int32_t pitch_hz,
                                        std::uint32_t voice_seed,
                                        bool prefer_natural_os_voice)
{
    SpeechAudioResult out{};
    out.subtitle_text = std::string(text_utf8);

#ifdef _WIN32
    if (prefer_natural_os_voice && try_synthesize_sapi5_48k(text_utf8, pitch_hz, out.pcm_mono_48k)) {
        out.used_natural_os_voice = true;
        out.backend_tag = "VOICE-SAPI5-OFFLINE-48KHZ";
        return out;
    }
#else
    (void)prefer_natural_os_voice;
#endif

    auto klatt = media::voice::synthesize_klatt_speech(wk, text_utf8, pitch_hz, voice_seed);
    out.pcm_mono_48k = std::move(klatt.pcm_mono_48k);
    out.subtitle_text = std::move(klatt.subtitle_text);
    out.backend_tag = std::move(klatt.plan.claim_tag);
    out.used_natural_os_voice = false;
    return out;
}

bool write_wav_mono_48k(const std::filesystem::path& path,
                        std::span<const float> pcm_mono_48k)
{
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

} // namespace islwe::audio
