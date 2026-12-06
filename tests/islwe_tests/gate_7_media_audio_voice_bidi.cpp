#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/audio/audio_engine.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/media/audio_synth.hpp"
#include "islwe/media/geometry_assets.hpp"
#include "islwe/media/materials.hpp"
#include "islwe/media/voice_klatt.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/text/text_shaper.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::tests {

// =============================================================================
// GATE 7: 27 3D Subject Recipes, 12 PBR Maps, Sabine FDN Audio, Q16.16 Klatt TTS, Bidi
// =============================================================================
void gate_7_media_audio_klatt_bidi() {
    std::cout << "[Gate 7] Procedural 3D Subjects, 12 PBR Maps, Sabine FDN, Q16.16 Klatt TTS & Bidi...\n";

    const auto wk = derive_world_key(seed128_from_u64(0x77777777ull, 0x88888888ull));

    // 7.1 All 27 canonical 3D subject recipes (§13.2)
    const auto& recipes = media::geometry::canonical_subject_recipes();
    CHECK(recipes.size() == 27u);
    for (const auto& r : recipes) {
        const auto m = media::geometry::compile_subject_mesh(wk, r.family, r.subject_id);
        CHECK_MSG(m.has_value(), std::string(r.subject_id) + " failed");
        if (m.has_value()) {
            CHECK(!m->vertices.empty() && !m->indices.empty());
            CHECK_MSG(m->verify_bone_weight_sums(), std::string(r.subject_id) + " bone weights != 65535");
            if (r.subject_id == "item.lantern" || r.subject_id == "item.miners_safety_lamp" ||
                r.subject_id == "material.crystal" || r.subject_id == "species.snare_glowworm" ||
                (r.family == media::geometry::AssetFamily::Plant && r.subject_id.empty())) {
                CHECK_MSG(m->max_emissive >= 0.35f,
                          std::string(r.subject_id) + " max_emissive=" + std::to_string(m->max_emissive));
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
    const auto tap_solid = media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap, 4.00f);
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
    for (auto cult : {media::audio::MusicCulture::Delver, media::audio::MusicCulture::Deepfolk,
                      media::audio::MusicCulture::PluckedChamber}) {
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
        // Prove legible upper-formant (F2/F3 > 1 kHz) energy & multi-syllable envelope modulation.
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

        // Prove front vowel ("see", F2 ~ 2290 Hz) has substantially higher F2 centroid than back vowel ("saw", F2 ~ 840
        // Hz).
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
        CHECK_MSG(hf_see > hf_saw * 1.22, "Front vs back vowel F2 distinction too weak: hf_see=" +
                                              std::to_string(hf_see) + " hf_saw=" + std::to_string(hf_saw));

        // Prove connected non-robotic speech: continuous voiced phrase ("Hold the warm glow") has ZERO >24ms
        // dead-silent word chops.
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
        CHECK_MSG(max_zero_run < 1150u,
                  "Connected speech still contains robotic inter-word dead silence! max_zero_run=" +
                      std::to_string(max_zero_run));

        // Prove generative music evolves non-repetitively across consecutive section_ids.
        const auto m0 = media::audio::compose_cultural_music(wk, media::audio::MusicCulture::PluckedChamber,
                                                             WorldTime{1000}, 0u, 28000, 8192, 1800u);
        const auto m1 = media::audio::compose_cultural_music(wk, media::audio::MusicCulture::PluckedChamber,
                                                             WorldTime{1000}, 1u, 28000, 8192, 1800u);
        CHECK(m0.midi_notes != m1.midi_notes && m0.pcm_stereo != m1.pcm_stereo);

        // Adversarial Prosody & Allophony Verification (§14.4):
        // 1. Intervocalic alveolar tap [ɾ] on "water" has ZERO >14ms voiceless stop silence.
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
        CHECK_MSG(w_zero_max < 650u,
                  "Intervocalic tap in 'water' had robotic stop silence! w_zero_max=" + std::to_string(w_zero_max));

        // 2. Iambic lexical stress ("below" = B IH0 L OW1): 2nd half (stressed OW1) has greater RMS energy than
        // unstressed 1st half.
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
        CHECK_MSG(rms2 > rms1 * 1.08, "Iambic word 'below' misplaced stress onto prefix syllable! rms1=" +
                                          std::to_string(rms1) + " rms2=" + std::to_string(rms2));

        // 3. ToBI Interrogative Rise ('?') vs Declarative Cadence Fall ('.'): measure autocorrelation F0 on final
        // nuclear vowel.
        auto estimate_tail_f0_hz = [](const std::vector<float>& pcm) -> double {
            if (pcm.size() < 4800u) return 0.0;
            const std::size_t win = 1920u; // 40 ms window inside final stressed syllable
            const std::size_t start = pcm.size() - 2800u;
            double best_corr = -1e30;
            std::size_t best_lag = 400u;
            for (std::size_t lag = 180u; lag <= 640u; ++lag) { // 75 Hz . 266 Hz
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
            pmix.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, sp_water.pcm_mono_48k, 0.9f, az_rad,
                           16000.0f);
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
        const double hf_rear = render_azimuth_hf(3.14159f);
        CHECK_MSG(hf_rear < hf_front * 0.92, "Pinna rear-hemisphere spectral cueing failed! hf_front=" +
                                                 std::to_string(hf_front) + " hf_rear=" + std::to_string(hf_rear));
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
    for (std::uint8_t px : atlas.r8_pixels())
        if (px > 0) ++nonzero_px;
    CHECK(nonzero_px > 500);

    // Verify printable symbol glyphs (&, *, ^, #, $, @) rasterize with non-zero ink in the atlas
    const std::string sym_str = "&*^#$@";
    const auto g_sym = atlas.shape_and_layout_utf8(sym_str);
    CHECK(g_sym.size() == sym_str.size());
    for (const auto& gl : g_sym) {
        const int x0 = static_cast<int>(std::floor(gl.u0 * 512.0f));
        const int y0 = static_cast<int>(std::floor(gl.v0 * 512.0f));
        const int x1 = static_cast<int>(std::ceil(gl.u1 * 512.0f));
        const int y1 = static_cast<int>(std::ceil(gl.v1 * 512.0f));
        int ink = 0;
        for (int py = std::max(0, y0); py < std::min(512, y1); ++py) {
            for (int px = std::max(0, x0); px < std::min(512, x1); ++px) {
                if (atlas.r8_pixels()[static_cast<std::size_t>(py) * 512u + static_cast<std::size_t>(px)] > 0u) {
                    ++ink;
                }
            }
        }
        CHECK_MSG(ink > 0,
                  "Missing glyph bitmap ink for codepoint U+" + std::to_string(static_cast<unsigned>(gl.codepoint)));
    }

    // 7.7 Deterministic Offline Audio Render & Spectral Content Audit (§14.1, §14.2, §14.4)
    {
        const auto aud1 = audio::run_offline_audio_audit(wk);
        const auto aud2 = audio::run_offline_audio_audit(wk);
        CHECK_MSG(aud1.ok, "offline audio audit failed");
        CHECK(!aud1.clipped);
        CHECK(aud1.stereo_frames == (16u + 96u) * audio::kMixerBlockFrames);
        CHECK(aud1.peak_abs > 0.05f && aud1.peak_abs <= 1.0001f);
        CHECK_MSG(aud1.tone_target_band_ratio > 20.0,
                  "440 Hz tone spectral purity ratio=" + std::to_string(aud1.tone_target_band_ratio));
        CHECK_MSG(aud1.klatt_speech_band_ratio > 0.60,
                  "Klatt formant band energy ratio=" + std::to_string(aud1.klatt_speech_band_ratio));
        CHECK(aud1.mix_pcm16_hash == aud2.mix_pcm16_hash);
    }

    // 7.8 Linux Evdev (/dev/input/event*) and Legacy Joystick (/dev/input/js0) Gamepad Decoder (§17.1)
    {
        struct MemoryGamepadReader final : platform::GamepadEventReader {
            std::vector<std::uint8_t> bytes;
            std::size_t pos{0};
            bool eof_at_end{false};
            std::ptrdiff_t read_bytes(void* dst, std::size_t cap) override {
                if (pos >= bytes.size()) return eof_at_end ? 0 : -1;
                const std::size_t n = std::min(cap, bytes.size() - pos);
                std::memcpy(dst, bytes.data() + pos, n);
                pos += n;
                return static_cast<std::ptrdiff_t>(n);
            }
        };

        // Recorded /dev/input/js0 packets: deadzone axis, active X/Y axes, South button press & release, then EOF
        MemoryGamepadReader js_reader;
        auto push_js = [&](std::int16_t val, std::uint8_t type, std::uint8_t num) {
            platform::LinuxJsEventPacket p{10u, val, type, num};
            const auto* raw = reinterpret_cast<const std::uint8_t*>(&p);
            js_reader.bytes.insert(js_reader.bytes.end(), raw, raw + sizeof(p));
        };
        push_js(2000, platform::LinuxGamepadDecoder::kJsEventAxis, 0u);   // Inside deadzone -> 0
        push_js(-24576, platform::LinuxGamepadDecoder::kJsEventAxis, 1u); // Up on left stick -> +0.75
        push_js(16384, platform::LinuxGamepadDecoder::kJsEventAxis, 3u);  // Right stick X -> +0.50
        push_js(1, platform::LinuxGamepadDecoder::kJsEventButton, 0u);    // South -> Space pressed
        push_js(1, platform::LinuxGamepadDecoder::kJsEventButton, 2u);    // West -> 'E' pressed

        platform::LinuxGamepadDecoder js_dec;
        platform::InputState in{};
        CHECK(js_dec.poll_js(js_reader, in));
        CHECK(in.pad_connected);
        CHECK(std::fabs(in.pad_lx) < 1e-4f);
        CHECK(in.pad_ly > 0.70f && in.pad_ly < 0.80f);
        CHECK(in.pad_rx > 0.45f && in.pad_rx < 0.55f);
        CHECK(in.keys[platform::Platform::kKeySpace] && in.keys_pressed[platform::Platform::kKeySpace]);
        CHECK(in.keys['E'] && in.keys_pressed['E']);
        js_reader.eof_at_end = true;
        CHECK(!js_dec.poll_js(js_reader, in)); // Disconnect signaled cleanly on EOF

        // Recorded /dev/input/event* (evdev) packets with custom [0.255] axis range + BTN_NORTH/BTN_EAST
        MemoryGamepadReader ev_reader;
        auto push_ev = [&](std::uint16_t type, std::uint16_t code, std::int32_t value) {
            platform::LinuxEvdevEventPacket p{1, 1000, type, code, value};
            const auto* raw = reinterpret_cast<const std::uint8_t*>(&p);
            ev_reader.bytes.insert(ev_reader.bytes.end(), raw, raw + sizeof(p));
        };
        push_ev(platform::LinuxGamepadDecoder::kEvAbs, platform::LinuxGamepadDecoder::kAbsX, 255); // Full right -> +1.0
        push_ev(platform::LinuxGamepadDecoder::kEvAbs, platform::LinuxGamepadDecoder::kAbsY, 128); // Center -> 0.0
        push_ev(platform::LinuxGamepadDecoder::kEvKey, platform::LinuxGamepadDecoder::kBtnEast, 1); // Crouch 'C'
        push_ev(platform::LinuxGamepadDecoder::kEvKey, platform::LinuxGamepadDecoder::kBtnWest, 1); // Hammer 'H'

        platform::LinuxGamepadDecoder ev_dec;
        ev_dec.set_evdev_axis_range(platform::LinuxGamepadDecoder::kAbsX, 0, 255);
        ev_dec.set_evdev_axis_range(platform::LinuxGamepadDecoder::kAbsY, 0, 255);
        platform::InputState ev_in{};
        CHECK(ev_dec.poll_evdev(ev_reader, ev_in));
        CHECK(ev_in.pad_connected);
        CHECK(ev_in.pad_lx > 0.98f);
        CHECK(std::fabs(ev_in.pad_ly) < 1e-4f);
        CHECK(ev_in.keys['C'] && ev_in.keys_pressed['C']);
        CHECK(ev_in.keys['H'] && ev_in.keys_pressed['H']);
        ev_reader.eof_at_end = true;
        CHECK(!ev_dec.poll_evdev(ev_reader, ev_in));
    }

    // 7.9 Localized HUD archetype display names through islwe_text (no raw enum names on HUD)
    {
        using runtime::ChunkArchetype;
        constexpr std::array<ChunkArchetype, 9> kAllArchetypes = {
            ChunkArchetype::NaturalCavern,   ChunkArchetype::AncientDungeon,     ChunkArchetype::DelverMine,
            ChunkArchetype::CrystalRift,     ChunkArchetype::SeleniteGeode,      ChunkArchetype::FloodedGrotto,
            ChunkArchetype::LavaTubeGallery, ChunkArchetype::AbyssalVentChamber, ChunkArchetype::SubterraneanSettlement,
        };
        text::GlyphAtlas512 hud_atlas;
        for (const auto arch : kAllArchetypes) {
            const std::string_view key = runtime::chunk_archetype_l10n_key(arch);
            const std::string_view en = runtime::chunk_archetype_display_name(arch, "en");
            const std::string_view ar = runtime::chunk_archetype_display_name(arch, "ar");
            const std::string_view xa = runtime::chunk_archetype_display_name(arch, "en-XA");
            CHECK(en != key && ar != key && xa != key);
            CHECK(en.find(' ') != std::string_view::npos);
            CHECK(en != runtime::chunk_archetype_name(arch));
            CHECK(!hud_atlas.shape_and_layout_utf8(en).empty());
            CHECK(!hud_atlas.shape_and_layout_utf8(ar).empty());
            CHECK(!hud_atlas.shape_and_layout_utf8(xa).empty());
        }
        CHECK(runtime::chunk_archetype_display_name(ChunkArchetype::SubterraneanSettlement, "en") ==
              "Subterranean Settlement");
        CHECK(runtime::chunk_archetype_display_name(ChunkArchetype::AncientDungeon, "en") == "Ancient Dungeon");
        CHECK(runtime::chunk_archetype_display_name(ChunkArchetype::DelverMine, "en") == "Delver Mine");
    }
}

} // namespace islwe::tests
