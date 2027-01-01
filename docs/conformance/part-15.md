# Part 15 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.21`)

> Requirements of [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.21`), one to a row. What the statuses mean stands in [`CONFORMANCE.md`](../CONFORMANCE.md#status-taxonomy).

## §15.1 Physical Foley, Echolocation, Hollow-Wall Drumminess & NHPP Ambience (`L5_media::audio`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `15.1-R1` | `§15.1` | `§15.1`, `§15.1.1`: `48 kHz` (`96 kHz` offline) modal/waveguide/Minnaert/Helmholtz/ice/fire/cart SFX + hollow-wall drumminess (`t < 1.8 m`) + `120 kHz`-windowed `ALG-AMBIENT-NHPP-v3` (`7` families, `1,024`-frame crossfade) | `libs/L5_media/src/audio_synth.cpp`, `tests/islwe_tests/gate_7_media_audio_voice_bidi.cpp` | **open:** the basic sounds and the ambience pass `gate_7`. Missing: windows of `120 kHz` for the ambience, the offline master at `96 kHz`, and the coupling to `SDL3`. | `open` |

## §15.2 3D Portal Diffraction, Sabine 8-Line Hadamard FDN, Echolocation & HRTF Binaural Mixer (`L6_audio`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `15.2-R1` | `§15.2` | `§15.2`, `§15.2.1`, `§15.2.2`: Ring-0 `L6_audio` (no ALSA/WASAPI includes/links), `Psi` Dijkstra diffraction, 6-tap early reflections + 8-line Hadamard FDN, 256-tap 72-dir build-time HRTF (`islwe_tablegen`) + Woodworth ITD, 6-bus mixer (`Master`, `Music`, `Ambience`, `Sfx`, `Dialogue`, `UI`) + EBU R128 `-1.0 dBTP` limiter | `libs/L6_audio/src/audio_engine.cpp`, `libs/L6_audio/CMakeLists.txt` | **open:** `L6_audio` includes WASAPI, SAPI and ALSA. The HRTF table (72 directions) is built and tested, and the mixer does not use it; the size of a room in the echo is a constant; there are five buses, no ducking for speech, and no `4x` true-peak limiter. | `open` |

## §15.3 Adaptive Cultural Music (`ALG-MUSIC-DP-v3`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `15.3-R1` | `§15.3` | `§15.3`, `§15.3.1`: `ALG-MUSIC-DP-v3` (`120 kHz` `duration_ticks`, `Delver/Deepfolk/Warden` Bjorklund rhythms + DP voice-leading over `10` scale degrees, `"ISLWE/AUDIO/MUSIC"`, clean bar/phrase transitions) | `libs/L5_media/src/audio_synth.cpp`, `libs/L6_audio/src/audio_engine.cpp` | Currently `ALG-MUSIC-DP-v1` (ms-based); `120 kHz` `"ISLWE/AUDIO/MUSIC"` contract & full bar/phrase transition suite open (Phase 9) | `open` |

## §15.4 Dual-Tier Non-ML Speech Stack & Optional `CommittedSurface` Edge-LLM Prose

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `15.4-R1` | `§15.4` | `§15.4`, `§15.4.1`, `§15.4.2`: `ALG-TTS-KLATT-v3` (`DiagnosticParametricFormant` unity-DC `Q30->Q28->Q24` cascade, `Echo Stalker` mimicry) backed by pinned `third_party/data/cmudict/` (`BSD-2-Clause`) + `CompiledFstV1` G2P replacing the `744`-entry provenance-unconfirmed bootstrap lexicon | `libs/L5_media/src/voice_klatt.cpp`, `tests/islwe_tests/gate_7_media_audio_voice_bidi.cpp` | `Q16.16` Klatt cascade passes `gate_7`, **but** still uses the `744`-entry provenance-unconfirmed bootstrap lexicon instead of pinned CMUdict + `CompiledFstV1` (Phase 9; `ProductionVoice` unit-selection & Edge-LLM deferred per Decision 5) | `open` |

## §15.5 Crisp Multi-Script Vector Bidi Typography & Commercial UX (`L6_text`, `HudCanvas`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `15.5-R1` | `§15.5` | `§15.5`, `§15.5.1`, `§15.5.2`: `third_party/data/ucd-16.0.0/` + `islwe_tablegen` NFC/Bidi tries (100% `BidiTest.txt`, `BidiCharacterTest.txt`, `NormalizationTest.txt`), `HarfBuzz` + `FreeType` + embedded `OFL-1.1` Noto Sans/Naskh Arabic (`assets/fonts/`) into `1024×1024` glyph atlas, commercial app state machine & RTL `1.0x–1.75x` `HudCanvas` | `libs/L6_text/src/text_shaper.cpp`, `apps/islwe_game/game_hud.cpp`, `libs/L7_render_vk/src/hud_canvas.cpp`, `libs/L7_tools_common/debug_deck_src/immediate_deck.cpp` | **open:** the letters that the font covers are ordered right, and a main menu begins each expedition with a seed of its own (`gate_7`, `scripts/verify_packaged_main_menu.py`). Missing: `HarfBuzz`, `FreeType`, the full Unicode data, Noto fonts and the glyph atlas; a way back while a world is made, a window for conflicting saves; high contrast, a setting for captions, rebinding of the mouse and the gamepad; and a mirrored layout for Arabic. | `open` |
| `15.5-R2` | `§15.5` | `§15.5.3`: a mark at the edge of the picture for `1 s` that points within `15°` to the source of a bite, a blast or a dart and turns with the view, one at the top edge for falling rock, several at once, none for harm without a place; a shape per kind, and the side in words in the captions | `apps/islwe_game/{hit_marks,main}.cpp`, `libs/L8_runtime/src/infinite_world_{physics,entities}.cpp` | `gate_3` `3.39` (bite, blast and dart from eight sides each, with the camera turning during the second; two marks at once; captions) and `gate_8` reference images `20`–`23`, one per kind | `verified` |

## §15.6 Platform Windowing, Input Mapping & Audio Device Contracts (`L6_platform`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `15.6-R1` | `§15.6` | `§15.6`, `§15.6.1`, `§15.6.2`: Vendored `SDL3` platform layer replacing Win32/Wayland/XCB/WASAPI/ALSA native backends (`InputBindings`, `GamepadButtonMap`, SPSC `48 kHz` `256`-frame audio stream + synthetic hardware-free fallback) | `libs/L6_platform/src/platform.cpp`, `libs/L6_audio/src/audio_engine.cpp` | `SDL3` not yet vendored; `L6_platform` & `L6_audio` currently run native Win32/Wayland/XCB/WASAPI/ALSA (Phase 9) | `open` |
