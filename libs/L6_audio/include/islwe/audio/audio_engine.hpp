#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/media/audio_synth.hpp"
#include "islwe/media/voice_klatt.hpp"
#include "islwe/tables/hrtf_table_72.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace islwe::audio {

inline constexpr std::uint32_t kAudioSampleRate = 48'000u;
inline constexpr std::size_t kMixerBlockFrames = 256u;     // 5.33 ms stereo block (§15.2)
inline constexpr std::size_t kTargetQueuedBytes = 38'400u; // 100 ms stereo float32 (§15.6)

enum class BusId : std::uint8_t {
    Master = 0,
    Music = 1,
    Ambience = 2,
    Sfx = 3,
    Dialogue = 4,
    Count = 5,
};

enum class VoicePriority : std::uint8_t {
    Ambient = 0,
    Sfx = 1,
    Dialogue = 2, // Highest: Dialogue > Sfx > Ambient (§15.2)
};

// Topological Portal Diffraction & Low-Pass Occlusion (§15.2)
struct PortalDiffractionResult {
    float level_db{0.0f};
    float linear_gain{1.0f};
    float lowpass_cutoff_hz{18'000.0f};
};

[[nodiscard]] PortalDiffractionResult compute_portal_diffraction(float source_db, float path_distance_m,
                                                                 int portal_bends, int closed_doors) noexcept;

// Embedded deterministic 72-direction spherical-head-and-pinna HRTF table (§15.2.2)
[[nodiscard]] const tables::HrtfTable& default_hrtf_table() noexcept;

// Sabine-Calibrated 8-Line Walsh-Hadamard Feedback Delay Network (§15.2)
class FdnReverb {
public:
    static constexpr std::array<std::size_t, 8> kPrimeDelays = {1481u, 1877u, 2311u, 2803u, 3371u, 4007u, 4793u, 5653u};

    FdnReverb();

    // Computes Sabine RT60 = clamp(0.161 * V / max(1, S * alpha_bar), 0.14, 4.80)
    // and line gains g_k = 10^(-3 * L_k / (fs * RT60))
    float calibrate_sabine(float volume_m3, float surface_area_m2, float mean_absorption) noexcept;

    void set_wet_mix(float wet) noexcept;
    void set_damping(float damp) noexcept;
    void set_uniform_line_gains(float gain) noexcept;
    void process_stereo_inplace(float* interleaved_lr, std::size_t frames) noexcept;
    void clear() noexcept;

    // Orthogonal normalized 8-point Walsh-Hadamard transform (1/sqrt(8) * H_8) (§15.2)
    static void apply_walsh_hadamard_8(std::array<float, 8>& x) noexcept;

    [[nodiscard]] float rt60_seconds() const noexcept { return rt60_s_; }
    [[nodiscard]] const std::array<float, 8>& line_gains() const noexcept { return gains_; }

private:
    std::array<std::vector<float>, 8> lines_;
    std::array<std::size_t, 8> idx_{};
    std::array<float, 8> gains_{};
    std::array<float, 8> lp_state_{};
    float rt60_s_{1.6f};
    float damp_coeff_{0.22f};
    float wet_mix_{0.35f};
};

// 6-Tap Shoebox Image-Source Early Lateral Cavern Reflections (§15.2)
struct EarlyReflections {
    // 8192 frames (~170.7 ms @ 48 kHz) accommodates max tap 1.67 * 28.0 m = 6544 frames cleanly (§15.2)
    static constexpr std::size_t kRingSize = 8192u;
    static constexpr std::size_t kRingMask = kRingSize - 1u;
    std::array<float, kRingSize> ring_l{};
    std::array<float, kRingSize> ring_r{};
    std::size_t write_pos{0};
    std::array<std::size_t, 6> tap_delays{283u, 397u, 521u, 677u, 859u, 1093u};
    std::array<float, 6> tap_gains{0.30f, 0.27f, 0.23f, 0.20f, 0.16f, 0.13f};
    float lp_l{0.0f};
    float lp_r{0.0f};
    float damp{0.30f};

    void calibrate(float volume_m3, float surface_area_m2, float mean_absorption) noexcept;
    void process_block(const float* in_lr, float* early_out_lr, std::size_t frames) noexcept;
    void clear() noexcept;
};

// Hammer-Tap Echolocation Early Reflection Delay Line (§15.2)
struct EchoTapState {
    std::vector<float> ring;
    std::size_t write_pos{0};
    std::size_t delay_frames{0};
    std::size_t remaining_frames{0};
    std::size_t total_decay_frames{1};
    float feedback_gain{0.55f};
    bool enabled{false};

    void configure(float ray_distance_m, float gain = 0.58f);
    float process(float in_sample) noexcept;
};

struct VoiceHandle {
    std::uint32_t id{0};
};

struct ActiveVoice {
    std::uint32_t id{0};
    BusId bus{BusId::Sfx};
    VoicePriority priority{VoicePriority::Sfx};
    std::vector<float> pcm;
    bool stereo{false};
    bool loop{false};
    std::size_t cursor_frame{0};
    float gain{1.0f};
    float azimuth_rad{0.0f}; // For ITD/ILD binaural spatialization
    float lowpass_cutoff_hz{18'000.0f};
    float lp_state_l{0.0f};
    float lp_state_r{0.0f};
    std::array<float, 64> itd_ring_l{};
    std::array<float, 64> itd_ring_r{};
    std::size_t itd_pos{0};
    bool active{false};
};

// Binaural ITD/ILD 5-Bus 48 kHz Mixer (§15.2)
class Mixer {
public:
    static constexpr std::size_t kMaxVoices = 32u;

    Mixer();

    void set_bus_gain(BusId bus, float gain) noexcept;
    [[nodiscard]] float bus_gain(BusId bus) const noexcept;

    VoiceHandle play_mono(BusId bus, VoicePriority prio, std::vector<float> pcm_mono, float gain = 0.8f,
                          float azimuth_rad = 0.0f, float lowpass_cutoff_hz = 18'000.0f, bool loop = false);

    VoiceHandle play_stereo(BusId bus, VoicePriority prio, std::vector<float> pcm_stereo, float gain = 0.8f,
                            bool loop = false);

    void stop_all();
    void configure_cavern_acoustics(float volume_m3, float surface_area_m2, float mean_absorption);
    void trigger_echolocation_reflection(float ray_distance_m);

    // Renders exactly kMixerBlockFrames (256) interleaved stereo float32 frames (512 floats)
    void render_block(std::array<float, kMixerBlockFrames * 2u>& out_stereo);

    // Snapshot latest 512 stereo frames for QA oscilloscope
    void copy_oscilloscope(std::vector<float>& left_out, std::vector<float>& right_out) const;

    [[nodiscard]] float current_rt60() const noexcept { return reverb_.rt60_seconds(); }
    [[nodiscard]] float last_echo_delay_s() const noexcept { return last_echo_delay_s_; }
    [[nodiscard]] std::size_t active_voice_count() const;
    [[nodiscard]] std::array<std::size_t, 6> early_reflection_delays() const;
    [[nodiscard]] std::array<float, 8> reverb_line_gains() const;

    // Test/verification hooks for unclamped peak headroom inspection (§15.2, AP6-E32)
    void set_output_clamp_enabled(bool enabled) noexcept;
    [[nodiscard]] float last_preclamp_peak() const noexcept;

private:
    [[nodiscard]] std::size_t acquire_voice_slot_locked(VoicePriority prio) const noexcept;

    mutable std::mutex mutex_;
    std::array<float, 5> bus_gains_{0.90f, 0.55f, 0.65f, 0.90f, 0.95f};
    std::array<ActiveVoice, kMaxVoices> voices_{};
    std::uint32_t next_voice_id_{1};
    EarlyReflections early_reflections_{};
    FdnReverb reverb_{};
    EchoTapState echo_tap_{};
    float last_echo_delay_s_{0.0f};
    bool output_clamp_enabled_{true};
    float last_preclamp_peak_{0.0f};
    // Oscilloscope ring (512 samples per channel)
    std::array<float, 512> scope_l_{};
    std::array<float, 512> scope_r_{};
    std::size_t scope_pos_{0};
};

// Dual-Tier Speech Synthesis (§15.4):
//   1. Native Offline OS Concatenative Voice (Windows SAPI5 48 kHz in-memory PCM, zero network/DLLs,
//      routed through binaural ITD/ILD + Sabine 8-line Hadamard cavern FDN)
//   2. Pure-Q16.16 Deterministic Articulatory-Klatt Formant Synthesizer fallback / diagnostic mode.
enum class VoiceEngineMode : std::uint8_t {
    NaturalOfflineOs = 0,
    DeterministicKlatt = 1,
};

struct SpeechAudioResult {
    std::vector<float> pcm_mono_48k;
    std::string subtitle_text;
    std::string backend_tag;
    bool used_natural_os_voice{false};
};

// Defaults to deterministic built-in Q16.16 Klatt speech on all platforms (§15.4, AP6-B17).
[[nodiscard]] SpeechAudioResult synthesize_speech_48k(const WorldKey& wk, std::string_view text_utf8,
                                                      std::int32_t pitch_hz = 122, std::uint32_t voice_seed = 0u,
                                                      bool prefer_natural_os_voice = false);

[[nodiscard]] SpeechAudioResult synthesize_speech_48k(const WorldKey& wk, std::string_view text_utf8,
                                                      std::int32_t pitch_hz, std::uint32_t voice_seed,
                                                      VoiceEngineMode mode);

// Writes 48,000 Hz 16-bit PCM mono RIFF .wav file for QA auditing & showcase export
[[nodiscard]] bool write_wav_mono_48k(const std::filesystem::path& path, std::span<const float> pcm_mono_48k);

// Deterministic offline audio mix verification (§15.1, §15.2, §15.4.1)
struct OfflineAudioAuditResult {
    bool ok{false};
    std::size_t stereo_frames{0};
    float peak_abs{0.0f};
    bool clipped{false};
    double tone_target_band_ratio{0.0};
    double klatt_speech_band_ratio{0.0};
    Blake3Hash mix_pcm16_hash{};
};

[[nodiscard]] OfflineAudioAuditResult run_offline_audio_audit(const WorldKey& key);

// Queue-Paced Real-Time 48 kHz Stereo Float32 Audio Output Device (WASAPI / ALSA / Silent fallback) (§15.6)
class AudioDevice {
public:
    AudioDevice() = default;
    ~AudioDevice();

    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;

    bool start(Mixer* mixer, bool allow_hardware = true);
    void stop();

    // Pumps Mixer::render_block until queued_bytes() >= kTargetQueuedBytes (38,400 B = 100 ms).
    // When no hardware consumer is active, advances the silent software clock at 48 kHz using
    // simulated_elapsed_us (if > 0) or monotonic wall-clock time so voices, reverb, and scope progress (§15.6.2,
    // AP7-A5).
    std::size_t pump(std::uint64_t simulated_elapsed_us = 0u);

    [[nodiscard]] std::size_t queued_bytes() const noexcept;
    [[nodiscard]] bool hardware_active() const noexcept { return hardware_active_.load(std::memory_order_relaxed); }
    [[nodiscard]] std::uint64_t underflow_count() const noexcept { return underflows_.load(std::memory_order_relaxed); }
    [[nodiscard]] std::string backend_name() const;

private:
    // Lock-free SPSC float ring buffer (65536 floats = 256 KB ~ 682 ms stereo @ 48 kHz)
    static constexpr std::size_t kRingFloats = 65536u;
    static constexpr std::size_t kRingMask = kRingFloats - 1u;

    void hardware_thread_main();

    Mixer* mixer_{nullptr};
    std::vector<float> ring_;
    std::atomic<std::size_t> write_idx_{0};
    std::atomic<std::size_t> read_idx_{0};
    std::atomic<bool> running_{false};
    std::atomic<bool> hardware_active_{false};
    std::atomic<bool> hw_thread_alive_{false};
    std::atomic<std::uint64_t> underflows_{0};
    std::uint64_t last_silent_pump_us_{0};
    std::uint64_t silent_frame_rem_us_{0};
    mutable std::mutex state_mtx_;
    std::string backend_name_{"SilentSoftware"};
    std::thread hw_thread_;
};

} // namespace islwe::audio
