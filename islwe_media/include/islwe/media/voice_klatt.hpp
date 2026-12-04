#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::media::voice {

enum class VoiceClaim : std::uint8_t {
    DiagnosticParametricFormant = 0, // Honest disclosure ("VOICE-KLATT-DIAGNOSTIC-v2") (§14.4)
};

struct SpeechPlan {
    VoiceClaim claim{VoiceClaim::DiagnosticParametricFormant};
    std::string claim_tag{"VOICE-KLATT-DIAGNOSTIC-v2"};
    std::string surface_nfc; // Authoritative subtitle source (§14.4)
    std::int32_t pitch_hz{125};
};

struct SpeechSynthResult {
    SpeechPlan plan{};
    std::vector<float> pcm_mono_48k;
    float max_abs{0.0f};
    std::string subtitle_text; // Always derived directly from plan.surface_nfc
};

// Pure-Q16.16 Unity-DC Klatt Formant Cascade Speech Synthesis (ZERO <cmath>!) (§14.4)
[[nodiscard]] SpeechSynthResult synthesize_klatt_speech(const WorldKey& key,
                                                        std::string_view text_utf8,
                                                        std::int32_t pitch_hz = 128,
                                                        std::uint32_t voice_seed = 0u);

} // namespace islwe::media::voice
