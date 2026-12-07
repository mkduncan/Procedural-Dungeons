#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"

#include <cstdint>
#include <vector>

namespace islwe::media::audio {

inline constexpr std::uint32_t kSampleRateHz = 48'000u;

enum class ModalPreset : std::uint8_t {
    StoneFootstep = 0,
    IronClank = 1,
    CrystalChime = 2,
    RockStressMicroPop = 3,
    HollowWallHammerTap = 4,
};

enum class AmbienceFamily : std::uint8_t {
    Hydrology = 0,
    Airflow = 1,
    Ecology = 2,
    Settlement = 3,
    Machinery = 4,
    Fire = 5,
    Geology = 6,
    Count = 7,
};

enum class MusicCulture : std::uint8_t {
    Delver = 0,         // 4/4 Dorian above D3
    Deepfolk = 1,       // 5/4 Phrygian with Bjorklund Euclidean rhythms E(k, n)
    PluckedChamber = 2, // 3/4 Aeolian above A2
};

struct ModalSynthResult {
    std::vector<float> pcm_mono;
    float fundamental_hz{0.0f};
};

// 1. 12-mode dispersive Euler-Bernoulli Modal Resonator Bank + Hollow-Wall Drumminess (§14.1)
// When wall_thickness_m < 1.8f, scales f1 by max(0.42f, wall_thickness_m / 1.8f) and damping by 0.55x.
[[nodiscard]] ModalSynthResult synthesize_modal(const WorldKey& key, ModalPreset preset, float wall_thickness_m = 4.0f,
                                                std::uint32_t duration_ms = 320u, std::uint32_t seed_ordinal = 0u);

// 2. 1D Digital Waveguide Shaft (bidirectional delay lines, R(z) = -0.94*(0.7 + 0.3 z^-1)) (§14.1)
[[nodiscard]] std::vector<float> synthesize_waveguide(const WorldKey& key, float shaft_length_m,
                                                      std::uint32_t duration_ms = 450u,
                                                      std::uint32_t seed_ordinal = 0u);

// 3. Minnaert Bubble & Stream Synthesis (f_b = 3.26 / r_b) (§14.1)
[[nodiscard]] std::vector<float> synthesize_water(const WorldKey& key, float bubble_radius_mm = 2.2f,
                                                  std::uint32_t duration_ms = 500u, std::uint32_t seed_ordinal = 0u);

// 4. Additional Physical Models (§14.1)
[[nodiscard]] std::vector<float> synthesize_wind(const WorldKey& key, float draft_speed_mps,
                                                 std::uint32_t duration_ms = 600u, std::uint32_t seed_ordinal = 0u);
[[nodiscard]] std::vector<float> synthesize_fire(const WorldKey& key, float intensity, std::uint32_t duration_ms = 600u,
                                                 std::uint32_t seed_ordinal = 0u);
[[nodiscard]] std::vector<float> synthesize_scrape(const WorldKey& key, float velocity_mps,
                                                   std::uint32_t duration_ms = 400u, std::uint32_t seed_ordinal = 0u);
[[nodiscard]] std::vector<float> synthesize_organic(const WorldKey& key, std::uint8_t species_idx,
                                                    std::uint32_t duration_ms = 420u, std::uint32_t seed_ordinal = 0u);

// 5. 7 Click-Free 1024-Frame Crossfaded NHPP Ambience Families (§14.1)
struct NhppEvent {
    float time_s{0.0f};
    float amplitude{1.0f};
    float param{0.5f};
};

[[nodiscard]] float nhpp_rate_hz(AmbienceFamily family, float time_s) noexcept;

[[nodiscard]] std::vector<NhppEvent> schedule_nhpp_events(const WorldKey& key, AmbienceFamily family, float duration_s,
                                                          std::uint32_t seed_ordinal = 0u);

[[nodiscard]] std::vector<float> synthesize_nhpp_ambience(const WorldKey& key, AmbienceFamily family,
                                                          std::uint32_t duration_ms = 1200u,
                                                          std::uint32_t seed_ordinal = 0u);

// 6. Adaptive Cultural Music Composer (ALG-MUSIC-DP-v1) (§14.3)
struct MusicPhrase {
    MusicCulture culture{MusicCulture::Delver};
    std::vector<int> midi_notes;
    std::vector<bool> rhythm_pulses; // Bjorklund Euclidean rhythm E(k, n)
    std::vector<float> pcm_stereo;   // Interleaved stereo float32 @ 48 kHz
};

[[nodiscard]] std::vector<bool> bjorklund_euclidean_rhythm(int pulses, int steps);

[[nodiscard]] MusicPhrase compose_cultural_music(const WorldKey& key, MusicCulture culture, WorldTime now,
                                                 std::uint32_t section_id, std::int32_t tension_q16,
                                                 std::int32_t danger_q16, std::uint32_t duration_ms = 2400u);

[[nodiscard]] bool verify_pcm_finite_clamped(const std::vector<float>& pcm) noexcept;

} // namespace islwe::media::audio
