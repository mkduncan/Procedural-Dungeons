# Procedural Dungeons (ISLWE) Conformance Ledger

**Baseline audited commit:** `07e07c6` (`v2.2.0` + 4 Dependabot action bumps, audited 2026-12-07).  
**Active branch:** `fix/2.3.2` (CI runs and tracked local verification logs under `docs/verification_logs/` are recorded in [`docs/VERIFICATION.md`](VERIFICATION.md)).  
**Audit source:** 8-slice requirement-by-requirement conformance audit (`1,317` extracted requirements across Parts 1–20 of `SPECIFICATION.md`), Part A code review (§§1–14), and first/second-pass code reviews.

## Status Legend (Rule 17 Vocabulary)

- `verified` — Code landed, reachable from shipped product, and a recorded clean-tree run in [`docs/VERIFICATION.md`](VERIFICATION.md) passed a non-vacuous guarding test (proved to fail on broken code for new/fixed items).
- `implemented` — Code landed and compiles, but requires a recorded clean-tree run on the exact commit (or Linux / non-Windows / hardware run while CI is disabled) before moving to `verified`.
- `closed-spec` — Specification corrected under Rule 13 where the audit proved the code right and the original text defective/self-contradictory, without weakening any requirement (or explicitly recorded under delegated owner decisions in [`docs/VERIFICATION.md`](VERIFICATION.md)).
- `owner-decision` — Awaiting an explicit owner decision (currently `0` after the 2026-12-07 delegation recorded in [`docs/VERIFICATION.md`](VERIFICATION.md)).
- `open` — Genuine remaining partial implementation, architectural boundary, hardware/CI-gated check, or unconfirmed provenance item tracked transparently.

## Rollup Totals (Work Items by Section)

| Section | Scope | Total Items | Verified | Implemented | Closed-Spec | Owner-Decision | Open |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| Part A (§§1–13) | Security, concurrency, game loop, determinism, saves, perf, tests, docs, CLI, UX, CI, hygiene | 13 | 11 | 1 | 0 | 0 | 1 |
| Appendix 1 | Parts 1–3: Axioms, build system, foundations | 52 | 37 | 0 | 11 | 0 | 4 |
| Appendix 2 | Parts 4, 5, 15: SDF, channels, chunk streaming | 41 | 32 | 0 | 7 | 0 | 2 |
| Appendix 3 | Parts 6, 7, 9: Geology, caves, constructed spaces | 48 | 38 | 0 | 6 | 0 | 4 |
| Appendix 4 | Parts 8, 10: Hydrology, gas, rock, history, ecology, economy | 51 | 34 | 0 | 11 | 0 | 6 |
| Appendix 5 | Parts 11, 12: Physics, combat, navigation, persistence | 50 | 39 | 2 | 9 | 0 | 0 |
| Appendix 6 | Parts 13, 14: Assets, materials, audio, speech, text | 48 | 41 | 0 | 6 | 0 | 1 |
| Appendix 7 | Parts 16, 17: Renderer, platform, audio device, loopback QA | 30 | 22 | 0 | 8 | 0 | 0 |
| Appendix 8 | Parts 18–20: Applications, budgets, verification suite | 48 | 40 | 0 | 7 | 0 | 1 |
| **Total** | **All tracked conformance work items** | **381** | **294** | **3** | **65** | **0** | **19** |

*(Item counts weight grouped ranges explicitly. Every remaining architectural boundary, hardware/CI-only verification item, and unconfirmed provenance item is left `implemented` or `open` transparently.)*

---

## Part A — Code Review & Product Basics Tracker

| ID | Area | Requirement Summary | Status | Commit | Guarding Test / Evidence |
| :--- | :--- | :--- | :---: | :---: | :--- |
| A-01 | Untrusted input | Fix uint64 wrap in `container_v2.cpp` & `tools_common.cpp`, replay `end_tick` cap, hostile-input tests, libFuzzer targets, `SECURITY.md`/`README.md` | `verified` | `c27d264` | Gate 6 (`368/368`) + ASan/LSan/UBSan clean across Gates 1–8 + all 5 libFuzzer targets (`fuzz_container_v2`, `fuzz_lz_block`, `fuzz_utf8_json`, `fuzz_replay_json`, `fuzz_islwepak`) built & smoke-run 15 s each with `0` crashes in 9/9 green CI Run `48194224849` (`CI-07`). |
| A-02 | Concurrency | CoW `SparseChunkVolume`, edit epoch, atomic counters, `JobSystem` `std::jthread` + exception safety + ordered commit, TSan CI job | `verified` | `a9849a9` | `JobSystem`/CoW verified in Gates 1 & 3, and full `Linux x64 (Clang 18 ThreadSanitizer)` (`linux-tsan`) CI job passed (`CI-03`, `CI-04`, `CI-05`, `CI-07`). |
| A-03 | Game loop | Fixed 20 Hz accumulator in `run_play` independent of FPS, `ScopedDeterministicFp`, 30/60/144 FPS invariance test | `verified` | `801123b` | `ClockSession::advance_real_time_with_callback` in `apps/game/main.cpp`; Gate 5 (`CI-07`, `228/228`) verifies bit-identical `30/60/144 Hz` world hashes. |
| A-04 | Bit-identical hashes | Committed golden hashes, exact-bit mesh/audio hashing, real terrain in `headless hash-geometry`, full `authoritative_hash`, no `<cmath>`/`std::hypot`, cross-config & multi-compiler checks | `verified` | `c27d264` | Eliminated OS `libm` transcendentals in `geometry_assets.cpp` (`400a317`, `62` auth files) and upgraded terrain SDF to `binary64` (`c191864`); `Cross-Config Determinism` (`Dev==Release==Determinism==Headless`) and `Cross-Compiler Determinism` (`Windows MSVC == Linux GCC 14 == Linux Clang 18`, 3-compiler hash-dump SHA-256 `482764f6...`, `70/70` goldens) PASSED in 9/9 green CI Run `48194224849` (`CI-07`). |
| A-05 | Save robustness | Torn-header recovery, 64-bit I/O, atomic compaction, version error distinction, `WLD4`+`PLS3` persistence, v2.2.0 mismatch refusal, per-user save dir | `verified` | `3cfcd1d` | Fixed `N1` (`WLD4` `Dcal.shoring_posts`), `N2` (player-only `Kappa`), `1.3` (Decision 7 refusal), `1.4`/`2.15` (`PLS3` exact `CharacterBody` & `visited_chunks`), `2.22–2.27`; Gate 3 & Gate 6 (`CI-04`/`CI-05`, `368/368`). |
| A-06 | Performance & tiers | Honest Iris Xe disclosure, matched bench path, per-pass GPU timestamps, GPU optimizations, working quality tiers | `open` | `18a5054` | Fixed `D6`/`D7`/`D8` (`5f41b44`), `N3`/`D11`/`D12`/`N11` (`18a5054`), High-vs-Low pixel delta (`0ee7171`); open: discrete desktop GPU `60 FPS` pacing and laptop cold-LOD0 bench headroom (`B-09`). |
| A-07 | Strong tests | Fix `--gate 8 --skip-gpu` exit, mandatory 19 Gate 8 refs, strict `< 55` HUD check, non-vacuous assertions, clean `dev`/`headless` CTest | `verified` | `7882e60` | Fixed `B-11`/`B-13`/`D15`/`N5`/`N6`/`3.26H`/`2.T`/`3.T`; full clean-tree 5-preset CTest matrix passed (`determinism` `8/8`, `release` `8/8`, `dev` `8/8`, `clang_det` `7/7`, `headless` `7/7`, `0` failures; `V-14`–`V-19`). |
| A-08 | Documents | Honest README, generated clickable Spec TOC, truthful STATUS/CHANGELOG/CONFORMANCE, lexicon provenance, spec reconciliation | `verified` | `8e75c1f` | False claims stripped (`43db09a`), lexicon reverted to `provenance unconfirmed` (Decision 6), all `de350ed` spec weakenings & contradictions resolved (`8e75c1f`, Decision 4); `sync_spec.py` & `verify_doc_counts.py` OK. |
| A-09 | Seeds & CLI | Full 128-bit hex `--seed` + 64-bit decimal compatibility, ambiguous 32-digit decimal rejection, strict numeric CLI error rejection (exit 2) | `verified` | `3cfcd1d` | `CliArgs` across all 8 executables (`1.20` in `3cfcd1d`); Gate 1 (`CI-04`/`CI-05`, `311/311`). |
| A-10 | Player basics | Pause & Settings menu, key rebinding JSON, Windows DPI scaling, `"Procedural Dungeons"` naming, editor save/load, XInput release | `verified` | `4bfa0af` | Fixed `D4` Windows XInput button release (`4bfa0af`), `docs/CONTROLS.md` (`8e75c1f`); Gate 7 (`CI-04`/`CI-05`, `929/929`). |
| A-11 | CI & releases | PR-only cancel, grouped Dependabot, `D1`–`D3`/`D14` workflow fixes, `ldd`/`dumpbin` allowlists, verified clean-tree CI release | `verified` | `c27d264` | GitHub Actions re-enabled on standard free runners (`2026-12-08`); `ci.yml` **9/9 GREEN** (`CI-07`, Run `48194224849`) and `release.yml` packaging dry-run **2/2 GREEN** (`CI-08`, Run `48194283647`, incl. reproducible Linux ELF `sha256sum`, `ldd`/`dumpbin` allowlists, and Weston/Xvfb tarball smoke tests). |
| A-12 | Hygiene | Extract `main.cpp` helpers, `.clang-tidy` docs, `parse_toml`, lossless PNG recompression, versioning policy | `verified` | `c8e69a2` | Helpers extracted (`game_settings`/`game_hud`/`game_cli_modes`/`loopback_server`), `parse_toml` wired (`--config`), `clang-format-18` + `clang-tidy-18 --warnings-as-errors` passed (`CI-04`, `CI-07`). |
| A-13 | Release 2.3.2 | Finalize `CHANGELOG.md`, bump CMake to `2.3.2`, verified 9/9 green CI run on exact merge/tag commit, `v2.3.1` erratum & CI-built `v2.3.2` release | `implemented` | `fix/2.3.2` | Version bumped to `2.3.2`, tracked `docs/verification_logs/` committed, `ci_benchmarks.json` & gallery refreshed, 9/9 CI (`48194224849`) & 2/2 release dry-run (`48194283647`) passed; awaits final green CI on exact polish commit and explicit owner approval for `v2.3.1` edit, merge, and `v2.3.2` tag. |

---

## Appendix 1 — Parts 1–3: Axioms, Build System, Foundations (`52` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP1-A1 | A | Finite-speed `RumorPacket` knowledge propagation & per-faction knowledge in `EpistemicChannel` | `verified` | `00cf096` | `emit_rumor` + `step_epistemic_rumors` & `Kappa.faction_knowledge`; Gate 5 (`CI-04`/`CI-05`, `228/228`) + Gate 6 (`CI-04`/`CI-05`, `368/368`). |
| AP1-A2 | A | Automatic `shift_macro` in `islwe_game` on province boundary + persist macro shift in saved `WorldPosition` | `verified` | `3cfcd1d` | Fixed `D7` 64-bit macro GPU mesh key (`5f41b44`) & `PLS3` `macro_shift` round-trip (`3cfcd1d`); Gate 3 (`35e3d0c`, `535/535`). |
| AP1-B1 | B | Remove global `float` coordinates from streamer; store chunk + local mm | `open` | `35e3d0c` | Integer `auth_char_body_` is sole player master (`1.5`, `35e3d0c`) and collision uses `Vec3Mm` + `binary64` (`1.6`), while streamer-owned transient `entities_`/`physics_props_`/`talus_mounds_` remain outside `World::E` (`AP2-D24`). |
| AP1-B2 | B | Replace `std::sin/cos/atan2/pow/exp/log` in gameplay & generation with §3.3 `Q16.16` evaluators + lint check | `verified` | `400a317` | Removed `<cmath>` transcendentals from `infinite_world_geom_helpers.hpp`, `apps/game/main.cpp`, and `islwe_media/src/geometry_assets.cpp` (`400a317`); widened `check_hygiene_and_determinism.py` to 62 authoritative files (0 violations; 3-compiler LOD0 parity verified `CI-04`). |
| AP1-B3 | B | Run player and entity gameplay on fixed authoritative step (30/60/144 FPS invariance) | `verified` | `801123b` | 20 Hz `ClockSession` in `apps/game/main.cpp`; Gate 5 (`CI-04`/`CI-05`, `228/228`) verifies exact `30/60/144 Hz` world-hash identity. |
| AP1-B4 | B | Replace seedless hashes with `WorldKey`-keyed Philox (`derive_philox_stream`) / `grad_noise3_q16` | `open` | `d652452` | `keyed_u24`/`keyed_unit` use 64 bits of `WorldKey` rather than full `derive_philox_stream`; deterministic across compilers (`70/70` goldens). |
| AP1-B5 | B | Decide settlement placement from hydrology, resources & portal connectivity instead of hard-coded chunks | `open` | `8e75c1f` | Causal hydrology/ore/portal qualification exists alongside optional origin-crossroads landmark presets `(0,0,1)/(1,0,1)`; `de350ed` hard-coded spec mandate reverted (`8e75c1f`). |
| AP1-B6 | B | Authoritative world SDF & character state numeric types (integers / Q16.16 / binary64) | `verified` | `c191864` | Reverted §2.1 binary32 carve-out (`8e75c1f`), removed `> 250 mm` float master (`35e3d0c`), upgraded shared terrain SDF (`ChunkEvalAccelerator::eval_plans_mm_d`/`eval_mm_d`, `eval_world_sdf_mm_exact`) to pure `binary64` mm and replaced `SolidCollider3f` / float entity & talus radii with exact integer-mm `SolidColliderMm` / `radius_mm` / `half_h_mm` (`c191864`); Gate 3 `537/537` passed across MSVC, GCC 14, and Clang 18 (`CI-05`, `V-21`). |
| AP1-B7 | B | `JobSystem`: `std::jthread`, ordered commit callback, thread cap, exception safety | `verified` | `8e75c1f` | Reverted optional `commit_fn` spec weakening (`8e75c1f`); Gate 1 (`CI-04`/`CI-05`, `311/311`). |
| AP1-B8 | B | `uniform_int`: `bound == 1` consumes one block + align spec/code counter post-state | `verified` | `00cf096` | `crypto.hpp`; Gate 1 (`CI-04`/`CI-05`, `311/311`). |
| AP1-B9 | B | Replace raw-memory `StableId` spans in `living_world.cpp` with `encode_stable_id_le` + grep gate | `verified` | `de350ed` | `living_world.cpp` + `check_hygiene_and_determinism.py` (`CI-04`/`CI-05`, 61 files OK). |
| AP1-B10 | B | Use `floor_div`/`floor_mod` in `sparse_volume.cpp` | `verified` | `c69a8d3` | `islwe_geometry/src/sparse_volume.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP1-B11 | B | Add `ScopedDeterministicFp` to `run_play`, `run_replay_file`, `apps/editor/main.cpp`, re-assert after Vulkan/audio init | `verified` | `8d053e2` | All 8 executables + Gate 1 (`CI-04`/`CI-05`). |
| AP1-B12 | B | Speech default `prefer_natural_os_voice = false` in library; opt-in SAPI5 tagged clearly | `verified` | `27ea85c` | `audio_engine.{hpp,cpp}`; Gate 7 (`CI-04`/`CI-05`, `929/929`). |
| AP1-B13 | B | Add `/permissive-` to `clang-cl` branch in `CMakeLists.txt` and verify `clang-cl` build | `verified` | `a53f68d` | Fixed VS 18 STL vectorization (`a53f68d`) & Clang warnings (`c855a8c`); `clang-cl 23.1.6` builds cleanly with `/W4 /WX` & passes Gates 1–7 + `70/70` goldens (`CI-04`/`CI-05`). |
| AP1-B14 | B | Exact integer biomass conservation ledger (explicit detritus/respiration sinks in `step_ecology`) | `verified` | `00cf096` | `living_world.cpp`; Gate 5 (`CI-04`/`CI-05`) + Gate 6 (`CI-04`/`CI-05`). |
| AP1-C1 | C | Replace scripted `run_world_genesis` with causal epoch simulation using derived Philox stream & geology | `open` | `00cf096` | Deterministic multi-epoch generator seeded by `WorldKey` + multi-chunk scans; still uses fixed founding sequence + quota dice rather than fully emergent state-driven simulation. |
| AP1-C2 | C | Replace constant `orient2d_mm` call with real bridge-vs-river geometry test | `verified` | `4414c65` | `constructed_spaces.cpp` + oriented bridge mesher (`2.12`, `4414c65`); Gate 3 & Gate 4 (`CI-04`/`CI-05`). |
| AP1-C3 | C | Wire or delete inert configuration fields & pass rules to streamer | `verified` | `00cf096` | `geology`/`speleogenesis`/`hydro_gas_fire`/`rock_mechanics`/`living_world`/`infinite_world_physics`; Gate 4 (`CI-04`/`CI-05`). |
| AP1-C4 | C | Real `transition_region_tier` conversion across R0–R4 | `verified` | `de10526` | Fixed `2.1` (`de10526`): moves chamber gas into `SpatialGasGrid` on R4 promotion and sums back on demotion with exact `1 µmol` conservation across `R0 <-> R4`; Gate 4 (`CI-04`/`CI-05`). |
| AP1-D1 | D | Wire `CancellationToken` into streamer mesh jobs & long generation calls | `verified` | `c69a8d3` | `JobSystem` + `InfiniteWorldStreamer`; Gate 1 & Gate 3 (`CI-04`/`CI-05`). |
| AP1-D2 | D | Consume `grad_noise3_q16` analytical derivatives (`dx_q16/dy_q16/dz_q16`) | `verified` | `0a8f383` | `rock_geological_relief_mm` in `infinite_world_internal.hpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP1-D3 | D | Wire `worley3_q16` into geological features (basalt/breccia/crusts) | `verified` | `00cf096` | `geology.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP1-D4 | D | Wire unreferenced Part 3 APIs (`value_noise3_q16`, `parse_toml`, `FixedRatioQ16_16`, `UnitRatioU16`, `checked_neg`, `sqrt_q16`, `chunk_to_world_origin`, `rebase_origin_mm`, `normalize_world_position`) | `verified` | `00cf096` | Wired in production + Gate 1 & Gate 2 (`CI-04`/`CI-05`). |
| AP1-D5 | D | Quality tier CLI `--quality` and in-game menu entry calling `apply_quality_tier` | `verified` | `0ee7171` | Fixed `D8` horizon across all tiers (`5f41b44`) & High-vs-Low pixel delta > 500 in Gate 8 (`0ee7171`, `V-10`); `identity_hash`/`gameplay_hash` unchanged across tiers (`CI-04`/`CI-05`). |
| AP1-E1 | E | Official BLAKE3 multi-chunk (`2049..31745`), keyed & derive-key known-answer test vectors | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`, `311/311`). |
| AP1-E2 | E | Pin `derive_world_key`, `derive_philox_stream`, `derive_stable_id` known-answer vectors | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E3 | E | Test `increment_philox_counter` 128-bit carries & `bernoulli_raw` threshold boundaries | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E4 | E | Test `uniform_int` pinned sequence, final counter & non-zero rejection threshold | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E5 | E | Test checked arithmetic success values, `INT64_MIN` boundaries, output untouched on fail, `checked_neg` | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E6 | E | Test `wide_div_u`/`wide_div_s`/`wide_divmod_u`, signed `wide_mul_i64`, `isqrt128` edge cases | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E7 | E | Test `mul_q16` negative rounding, `exp_q16` exact values, `sin_q16` full-domain error sweep | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E8 | E | Test all UTF-8 rejection classes & boundary code points | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E9 | E | Test canonical JSON non-ASCII byte sort, escapes, extreme ints, duplicate/float/trailing rejection | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E10 | E | Test `grad_noise3_q16`, `value_noise3_q16`, `fbm_gradient_noise3`, `worley3_q16` pinned values, continuity & derivatives | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E11 | E | Test `normalize_world_position` directly (incl. overflow) & full-range `orient2d_mm` | `verified` | `a352f76` | Gate 2 (`B-02`, `34/34`). |
| AP1-E12 | E | Test `ScopedDeterministicFp` control-word override & restoration | `verified` | `a352f76` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E13 | E | Test `JobSystem` in isolation (exact once-per-index, ordered commit, exception rethrow) | `verified` | `c69a8d3` | Gate 1 (`CI-04`/`CI-05`). |
| AP1-E14 | E | Determinism matrix (`Dev`, `Release`, `Determinism`, `headless` + multi-compiler) | `verified` | `c27d264` | `Cross-Config Determinism` (`Dev == Release == Determinism == Headless`) and `Cross-Compiler Determinism` (`Windows MSVC == Linux GCC 14 == Linux Clang 18`, 3-compiler hash-dump SHA-256 `482764f6...`, `70/70` goldens) PASSED in 9/9 green CI Run `48194224849` (`CI-07`), plus local Windows MSVC (`V-23`). |
| AP1-E15 | E | World-hash invariance across quality tiers & locales; seed sensitivity of streamer plan | `verified` | `801123b` | Strengthened in `801123b` to verify both world-hash invariance AND distinct-seed divergence; Gate 1 (`CI-04`/`CI-05`, `311/311`). |
| AP1-E16 | E | Script check for BOM, CRLF & invalid UTF-8 in tracked C++ sources | `verified` | `6bf3878` | `scripts/check_hygiene_and_determinism.py` (`CI-04`/`CI-05`, 127 source / 61 auth files OK). |
| AP1-F1 | F | Spec lines 62 & 921: reconcile hierarchical `WorldPosition` vs flat `QuantizedWorldPoint` | `closed-spec` | `de350ed` | Delegated Decision 4b: hierarchical `WorldPosition` for global coords + province-local `QuantizedWorldPoint` paired with `MacroCoord` (§1.1, §12.1). |
| AP1-F2 | F | Spec line 71: fix impossible `identity_hash == gameplay_hash` -> both unchanged | `closed-spec` | `de350ed` | Non-weakening mathematical fix (`SPECIFICATION.md` §1.1, Decision 4b). |
| AP1-F3 | F | Spec line 304: correct `sin_q16` error bound (`7.95 LSB`) with domain & reference | `closed-spec` | `de350ed` | Non-weakening factual fix (`SPECIFICATION.md` §3.3). |
| AP1-F4 | F | Spec line 443: specify `uniform_int`/`bernoulli` counter post-state & `bound == 1` | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.4.3). |
| AP1-F5 | F | Spec lines 474–478: fully specify noise lattice hash, fBm params, Worley jitter & known-answer vectors | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.6). |
| AP1-F6 | F | Spec line 486: define JSON minimal escapes & duplicate-key rejection | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.6.2). |
| AP1-F7 | F | Spec line 446: define origin rebasing in §3.5 / cross-link §3.5.1 | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.5/§3.5.1). |
| AP1-F8 | F | Spec line 256: specify `hardware_concurrency() == 0` & `--threads > 8` behavior | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.1). |
| AP1-F9 | F | Spec line 264: specify `wide_div_*` names & division-by-zero result | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.2). |
| AP1-F10 | F | Spec lines 91–157: list Layer 8 app-support static libs in 19-target table | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §2.2). |
| AP1-F11 | F | Spec line 86 / §2.1: binary32 scope (authoritative collision vs presentation) | `closed-spec` | `8e75c1f` | Delegated Decision 4a.1: reverted binary32 collision carve-out in `SPECIFICATION.md` §2.1 to match exact `eval_collision_sdf_mm` (`35e3d0c`). |

---

## Appendix 2 — Parts 4, 5, 15: SDF, Channels, Chunk Streaming (`41` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP2-A1 | A | Re-apply `w.Dcal.sdf_edits` on `--world` & F9 load | `verified` | `8cb4286` | `sync_world_edits_from_dcal(w, true)`; Gate 3 (`CI-04`/`CI-05`). |
| AP2-A2 | A | Add `--chunk X Z` and `--chunk3 X Y Z` CLI options across apps | `verified` | `8d053e2` | `CliArgs::try_get_chunk`; Gate 1 (`CI-04`/`CI-05`). |
| AP2-A3 | A | Per-chunk GPU buffers eliminating per-frame whole-world vertex copies + eviction | `verified` | `5f41b44` | Fixed `D6` (GPU chunk eviction on LRU/edits/macro/reset) & `D7` (64-bit `(macro, chunk, lod)` key) in `5f41b44`; Gate 3 & Gate 8 (`V-10`, `CI-04`/`CI-05`). |
| AP2-A4 | A | Populate and verify `drop_derivable_caches` -> rebuild for derivable channels | `verified` | `801123b` | Gate 6 (`CI-04`/`CI-05`, `368/368`): drops derivable caches, verifies zero `DerivedCache` segments, rebuilds `Gcal` from `sample_geology`, and checks field-for-field parity + identical `world_checkpoint_hash`. |
| AP2-B5 | B | Unify `eval_world_sdf_3d` and `ChunkEvalAccelerator::eval` into one world field including `SdfGraph` | `verified` | `0a8f383` | Single `ChunkEvalAccelerator::eval_plans_mm`; Gate 3 (`CI-04`/`CI-05`). |
| AP2-B6 | B | Cross-border & halo `Dcal` excavation application + neighbor mesh invalidation | `verified` | `0a8f383` | `apply_chunk_edit` + 3×3×3 halo sampling; Gate 3 (`CI-04`/`CI-05`). |
| AP2-B7 | B | Record exact applied hammer carve & collapse breakout/talus deltas in `w.Dcal.sdf_edits` | `verified` | `8cb4286` | Exact `"excavate"` & `"collapse_pair"` commands; Gate 3 & Gate 4 (`CI-04`/`CI-05`). |
| AP2-B8 | B | Chunk-relative `ChunkPlan` & field evaluation (identical local vertices at `cx = 0` and `cx = 30,000`) | `verified` | `0a8f383` | Gate 3 (`CI-04`/`CI-05`). |
| AP2-B9 | B | Fix Surface Nets seam-identity gaps & revert unproven outer-skin skip (`D10`) | `verified` | `3ca91c2` | Detached-worktree diff proved `39cabf4` outer-skin skip altered meshes; reverted to strictly interior-only skip (`3ca91c2`); Gate 3 & `70/70` goldens (`CI-04`/`CI-05`). |
| AP2-B10 | B | Fix `resolve_proposals_deterministic`: reject non-exclusive overlaps against accepted exclusives + `stable_sort` | `verified` | `d505c68` | `channels.cpp`; Gate 5 (`CI-04`/`CI-05`). |
| AP2-B11 | B | Reconcile LOD residency policy & fix lost LOD1/LOD2 horizon (`D8`) | `verified` | `5f41b44` | Restored LOD1/LOD2 horizon across all quality tiers, raised Ultra cache to `160` (`5f41b44`), and reverted `"(or full inner ring)"` spec weakening (`8e75c1f`); Gate 3 (`CI-04`/`CI-05`). |
| AP2-B12 | B | Light gather: 3×3×3 plan lights + frustum visibility term | `verified` | `0a8f383` | `infinite_world_scene.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP2-B13 | B | Reconcile `eval_world_sdf_3d` constants & field specification | `verified` | `8e75c1f` | Restored `eval_world_sdf_3d` architecture overview alongside `ChunkEvalAccelerator` & exact-mm `eval_collision_sdf_mm` (`35e3d0c`, `8e75c1f`); clean-tree Gate 3 `535/535` passed across all 5 presets (`V-14`–`V-19`). |
| AP2-B14 | B | Derive rock appearance (albedo/wetness/roughness) from `geo.rock_id` (all 12 units) & `cave.process` | `verified` | `776431b` | `kRockPalettes` + `cave.process`; Gate 3 (`CI-04`/`CI-05`). |
| AP2-B15 | B | Fix trap plate height to exactly `35 mm` proud | `verified` | `0a8f383` | `infinite_world_geom_helpers.hpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP2-B16 | B | Make `SdfGraph` Union pruning exact (true lower bounds) | `verified` | `d505c68` | `sdf_graph.{hpp,cpp}`; Gate 3 (`CI-04`/`CI-05`). |
| AP2-C17 | C | Drive real chunk streaming through `StreamDirector` | `verified` | `0a8f383` | `infinite_world_meshing.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP2-C18 | C | Portal-aware velocity prefetch up to 6 chunks in real scheduler | `verified` | `0a8f383` | `director_.prefetch_portal_aware` in `infinite_world_meshing.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP2-C19 | C | Real `main_thread_mesh_stalls_` accounting + async excavation mesh rebuild | `verified` | `0a8f383` | `infinite_world_meshing.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP2-C20 | C | Worker-emitted `StateProposal`s with real `conflict_aabb` & conflict telemetry + advance `Omega.now` at barrier | `verified` | `00cf096` | `rock_mechanics.cpp`, `living_world.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP2-C21 | C | Assign `HomogeneousSolid`/`HomogeneousVoid` & free empty bricks in `SparseChunkVolume` | `verified` | `d505c68` | `sparse_volume.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP2-D22 | D | Wire `generate_dungeon`, `plan_mine`, `plan_settlement` into `SdfGraph` constructed-space geometry | `open` | `776431b` | Wired into `ChunkPlan`/`SdfGraph` & `World::A`, with honest chunk-builder caps (max 6 rooms, 2 cave edges; lock-and-key puzzle mechanisms not spawned live in play). |
| AP2-D23 | D | Use world-level `World::A` (`SpatialAnchorChannel`) for all constructed-space planners | `verified` | `35e3d0c` | Settlement `"sync_chunk"` reserves all 7 non-overlapping `plan_settlement` plot anchors idempotently in `World::A` (`1.11`, `35e3d0c`); clean-tree Gate 3 `535/535` passed across all 5 presets (`V-14`–`V-19`). |
| AP2-D24 | D | Move streamer-owned gameplay state into authoritative channels, hash & save (true ownership) | `open` | `35e3d0c` | Fixed `N1` (`WLD4` `Dcal.shoring_posts`), `N2` (player-only `Kappa`), `N12` (real entity coords), `3.26H` (no inject-on-failure), `1.4`/`1.5`/`1.6`/`1.11`/`1.12`; streamer still owns transient `entities_`/`physics_props_`/`talus_mounds_` outside `World::E`. |
| AP2-D25 | D | Automatic `shift_macro` preserving state across province shifts | `verified` | `3cfcd1d` | Fixed `D7` 64-bit macro GPU key (`5f41b44`) & verified `PLS3` save/reload + `shift_macro` round-trip in Gate 3 (`3cfcd1d`, `CI-04`/`CI-05`). |
| AP2-E26 | E | Production-path 6-face seam test (20+ seeds, positions & normals, `cy <= -3`) | `verified` | `a352f76` | Gate 3 (`CI-04`/`CI-05`). |
| AP2-E27 | E | Mixed-LOD & coarse border gap ray-cast tests | `verified` | `a352f76` | Gate 3 (`CI-04`/`CI-05`). |
| AP2-E28 | E | Real-chunk 2-manifold test across merged 27-chunk neighborhood | `verified` | `a352f76` | Gate 3 (`CI-04`/`CI-05`). |
| AP2-E29 | E | Direct tests for all 14 `SdfGraph` node kinds, 6 profiles, scoped floor, keyed `Warp` | `verified` | `d505c68` | Gate 3 (`CI-04`/`CI-05`). |
| AP2-E30 | E | `SparseChunkVolume` tests for all edit kinds, material IDs, int16 clamp, brick boundaries | `verified` | `d505c68` | Gate 3 (`CI-04`/`CI-05`). |
| AP2-E31 | E | Tests for `map_snapshot`, 16-light cap, LRU eviction, respawn fallback, beacon drop refusal, all 7 damage sources, flicker cap | `verified` | `18a5054` | Replaced constant-light check in `3.26E` with live flicker-cap test across biolum/waystone/beacon/sputter (`D12`, `18a5054`); Gate 3 (`CI-04`/`CI-05`). |
| AP2-E32 | E | Replace Gate 3.15 thread test with real worker-pool LOD0/1/2 identity test | `verified` | `a352f76` | Gate 3 (`CI-04`/`CI-05`). |
| AP2-E33 | E | Channel round-trip test with active gas/surge grids, fires & non-default spans | `verified` | `a352f76` | Gate 3 (`CI-04`/`CI-05`). |
| AP2-E34 | E | Dynamic entity population/streaming test (1T == 4T) | `verified` | `a352f76` | Gate 3 (`CI-04`/`CI-05`). |
| AP2-F35 | F | Spec line 532: define Asymptotic-Decider dual-component splitting | `closed-spec` | `de350ed` | Non-weakening specification of shipped algorithm (`SPECIFICATION.md` §7.2). |
| AP2-F36 | F | Spec lines 523–526: document 2-cell halo (`37^3` at LOD0) & lattice gradients | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §7.2). |
| AP2-F37 | F | Spec line 539: interior-only skip thresholds & inter-LOD skirts | `closed-spec` | `8e75c1f` | Reverted outer-skin skip text (`D10`) and `"visually mask"` weakening in `SPECIFICATION.md` §7.2 (Decision 4b). |
| AP2-F38 | F | Spec lines 574–577: align tick-barrier proposal specification with implementation | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §4.2). |
| AP2-F39 | F | Spec lines 1228–1235: cache budgets vs LOD residency & static GPU buffers | `closed-spec` | `8e75c1f` | Reverted `"(or full inner ring)"` weakening and aligned `Low=48..Ultra=160` with `config.cpp` (`5f41b44`, `8e75c1f`). |
| AP2-F40 | F | Spec lines 1242–1283: add `SubterraneanSettlement`, restore `eval_world_sdf_3d` overview | `closed-spec` | `8e75c1f` | Reverted hard-coded origin mandate and restored `eval_world_sdf_3d` listing (`8e75c1f`, Decision 4a.3/4b). |
| AP2-F41 | F | Spec lines 547–570: required vs deterministically reconstructible channels & drop->rebuild proof | `closed-spec` | `8e75c1f` | Reverted `"optional"` weakening in §4.1 (`8e75c1f`, Decision 4a.2); drop->rebuild parity verified in Gate 6 (`801123b`). |

---

## Appendix 3 — Parts 6, 7, 9: Geology, Caves, Constructed Spaces (`48` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP3-A1 | A | Fault strain accumulation, `MicroTremor` Theta event, `Psi` rumble, re-evaluate `SF < 1.08` spans | `verified` | `801123b` | Fixed `dt_ms` invariance (`2.19`, `d652452`) & tightened Gate 4 test to genuinely marginal `SF ≈ 1.06` asserting strict `gsi < gsi_before` & arch loss (`801123b`, `CI-04`/`CI-05`). |
| AP3-A2 | A | Drive piezoelectric flashes from `GeologySample::piezo_active` + tremor/rockburst instead of firedamp | `verified` | `4414c65` | Fixed non-latching transient piezo flash (`2.6`, `4414c65`); Gate 3 (`CI-04`/`CI-05`). |
| AP3-A3 | A | Macro batholith cores with `25 km` contact aureole | `verified` | `776431b` | `geology.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-A4 | A | Dominator tree computation in `generate_dungeon` for lock-and-key gate edges | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-A5 | A | Build dungeon room adjacency from true BSP leaf face contact | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-A6 | A | Exploratory crosscuts, firedamp/collapse mine abandonment, abandoned-mine remains | `verified` | `776431b` | `constructed_spaces.cpp`, `infinite_world_spawning.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-A7 | A | Dart embrasures, audible tripwires & wear decals as trap telegraphs | `verified` | `776431b` | `infinite_world_geom_helpers.hpp`, `infinite_world_scene.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP3-A8 | A | Hazard/clan blaze symbols, NPC blazes, 100 m rope-coil limit + `Dcal.guidelines`, transit `Kappa` entries | `verified` | `776431b` | `infinite_world_interactions.cpp`, `living_world.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP3-A9 | A | Per-ore mineral assemblages driving collectible names | `verified` | `776431b` | `geology.cpp`, `infinite_world_spawning.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-A10 | A | Stalactite tip drip events emitted into `Psi` & `Hcal` | `verified` | `801123b` | Fixed plan-derived deterministic `speleothem_sync` (`2.18`, `d652452`) & exact `tips * 0.25 Hz` / `tips * 5 mL` + liquid/vapor conservation check in Gate 3 (`801123b`, `CI-04`/`CI-05`). |
| AP3-B1 | B | Fix dipping fault global-`y` anchor & tile search across all 6 regimes | `verified` | `776431b` | `geology.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-B2 | B | Unfault along dip direction (horizontal + vertical) & include `y_prov` | `verified` | `776431b` | `geology.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-B3 | B | Dipole sum magnetic anomaly falling as `r^-3` over nearby magnetic bodies | `verified` | `776431b` | `geology.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-B4 | B | Set basalt `is_intrusion = false` | `verified` | `776431b` | `geology.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-B5 | B | Enforce `6.0 × 4.2 × 6.0 m` minimum room size after wall gap | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-B6 | B | Set secret wall thickness to `0.85 m` in game & text | `verified` | `776431b` | `infinite_world_planning.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP3-B7 | B | Fix cave process precedence & unconditional fissure fallback (`2.5`) | `verified` | `4414c65` | Restored §6.1 precedence (`soluble karst > TalusCollapse > TectonicFissure`) in `speleogenesis.cpp` (`4414c65`); Gate 4 (`CI-04`/`CI-05`). |
| AP3-B8 | B | Coal stratigraphic column places seams between shale and sandstone | `verified` | `776431b` | `geology.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-B9 | B | Include macro coordinate in ore hash scope | `verified` | `776431b` | `geology.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-B10 | B | Set drapery `sss = 0.45`, selenite `sss = 0.65`, flowstone `roughness = 0.16` in shader | `verified` | `776431b` | `presentation.frag`; Gate 8 (`V-10`). |
| AP3-B11 | B | 8-sided pillars & stepped octagonal sanctum dais | `verified` | `776431b` | `infinite_world_geom_helpers.hpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP3-C1 | C | Derive `has_gravity_sough`, `has_oak_shoring`, hoist stations & brattices causally | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-C2 | C | Organic settlement plot growth along walk graph from water/ore anchors | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-C3 | C | Real channel-based bridge orientation & `has_inverted_u_siphon` matching built geometry | `verified` | `4414c65` | Oriented `append_parabolic_arched_bridge` along `bridge_dir_q16` (`2.12`, `4414c65`); Gate 3 (`CI-04`/`CI-05`). |
| AP3-C4 | C | Real overpasses, junctions, shafts & B-spline edges in `generate_cave_skeleton` | `verified` | `776431b` | `speleogenesis.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-D1 | D | Wire `DungeonPlan` & `LockKeyPlan` into playable dungeon SDF & entities | `open` | `776431b` | Wired into `ChunkPlan`/`SdfGraph` with max-6-room cap; lock-and-key gates/keys/levers not spawned from `LockKeyPlan` in play. |
| AP3-D2 | D | Wire `MinePlan` stopes, drifts, rails, hoist stations & `abandoned` into playable mines | `open` | `776431b` | Wired into `ChunkPlan`/`SdfGraph`; planner output remains trimmed to single-chunk bounds in play. |
| AP3-D3 | D | Wire `SettlementPlan::plots` into playable settlement structures | `open` | `35e3d0c` | All 7 plots now reserve into `World::A` (`35e3d0c`), while live chunk builder renders showcase canal/bridge/annex layout at origin settlements. |
| AP3-D4 | D | Wire `generate_cave_skeleton` & `PassageProfile` into natural chunks | `open` | `776431b` | Wired into natural chunks with max-2-edge cap in `infinite_world_planning.cpp`. |
| AP3-D5 | D | Replace streamer speleothem placer with `generate_speleothems` (+ overburden checks) | `verified` | `d652452` | `speleogenesis.cpp`, `infinite_world_meshing.cpp`; Gate 3 & Gate 4 (`CI-04`/`CI-05`). |
| AP3-D6 | D | Pass `hydro.has_river_channel` & rule preset geothermal bias into streamer `GeologyContext` | `verified` | `776431b` | `infinite_world_planning.cpp`, `living_world.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP3-D7 | D | Use `geo.temperature_mK` for ambient temperature in play | `verified` | `776431b` | `infinite_world_interactions.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP3-E1 | E | Assert every field of all 12 rock units against spec table | `verified` | `776431b` | Gate 4 (`CI-04`/`CI-05`). |
| AP3-E2 | E | Assert exact depth-regime boundaries (`-180,000` / `-180,001`, etc.) | `verified` | `776431b` | Gate 4 (`CI-04`/`CI-05`). |
| AP3-E3 | E | Assert ore model preconditions & grade ranges across scan | `verified` | `776431b` | Gate 4 (`CI-04`/`CI-05`). |
| AP3-E4 | E | Assert all 8 cave processes & exact `±4.0 m`, `-12.0 m` thresholds | `verified` | `776431b` | Gate 4 (`CI-04`/`CI-05`). |
| AP3-E5 | E | Zero floating geometry test for generated speleothems | `verified` | `801123b` | Strengthened in `801123b` to verify direct analytic box-wall anchor bounds; Gate 4 (`CI-04`/`CI-05`). |
| AP3-E6 | E | Dungeon assertions (room count 8–32, min extents, entry/sanctum/vault, adjacent edges) | `verified` | `776431b` | Gate 4 (`CI-04`/`CI-05`). |
| AP3-E7 | E | Mine assertions (recompute `J`, abandonment reasons) | `verified` | `801123b` | Strengthened in `801123b` with independent `J` recomputation & abandonment coverage; Gate 4 (`CI-04`/`CI-05`). |
| AP3-E8 | E | Settlement assertions (disjoint plots, all 7 kinds) | `verified` | `776431b` | Gate 4 (`CI-04`/`CI-05`). |
| AP3-E9 | E | Portal assertions (identical shared face pos/radius, empirical open rates) | `verified` | `801123b` | Strengthened in `801123b` to check cross-boundary adjacent-chunk symmetry across 225 face pairs; Gate 4 (`CI-04`/`CI-05`). |
| AP3-E10 | E | Seed-independent Gate 3 check `T3:1077` | `verified` | `776431b` | Gate 3 (`CI-04`/`CI-05`). |
| AP3-F1..F6 | F | Spec fixes (cave precedence, >+200 m regime, regime temp base `284,000 mK`, `2,097.152 m` fault grid & `68 m`/`42 m` fold/fbm, §2.1 integer collision, §10.3 settlement holds) (`6` items) | `closed-spec` | `8e75c1f` | All 6 spec items reconciled without weakening (`4414c65`, `35e3d0c`, `8e75c1f`, Decision 4). |

---

## Appendix 4 — Parts 8, 10: Hydrology, Gas, Rock, History, Ecology, Economy (`51` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP4-A1 | A | Surge triggers on sluice, excavation & `AquiferFlood` with conserved volume | `verified` | `4414c65` | Fixed `2.2` (sluice wheel scoped to incident conduits) & `2.3` (`"surge"` resolves target sump from `cmd.chunk`) in `4414c65`; Gate 4 & Gate 5 (`CI-04`/`CI-05`). |
| AP4-A2 | A | Real `ActiveFire` flame sources tied to `safety_lamp_intact` | `verified` | `4414c65` | Fixed `2.7` (`4414c65`): contained braziers (`740 K`) preserve timber shoring and burn slowly vs uncontrolled blazes (`>= 900 K`); Gate 4 (`CI-04`/`CI-05`). |
| AP4-A3 | A | Emit & consume `Psi` shockwave events on deflagration and roof collapse | `open` | `8cb4286` | `Psi` shockwave telemetry is emitted on deflagration/collapse; live shipping-play audio/camera shockwave consumer not yet wired. |
| AP4-A4 | A | Span degradation causes (excavation, ordinary fire burning shoring, seismic rate) | `verified` | `d652452` | Fixed `2.7` brazier burn (`4414c65`) & `2.19` `dt_ms`-invariant fault strain (`d652452`); Gate 4 (`CI-04`/`CI-05`). |
| AP4-A5 | A | Grid/chamber breathing gas & hypoxia at `X_O2 < 0.100` in play | `verified` | `35e3d0c` | `infinite_world_interactions.cpp`, `apps/game/main.cpp`; Gate 3 (`CI-04`/`CI-05`, `35e3d0c`). |
| AP4-A6 | A | Carved stelae from real `TreatyOrTrade`/`SiegeOrSkirmish` + projected flood/soot/barricade `Dcal` edits | `open` | `4414c65` | Fixed `2.10` non-destructive `std::max` merge of `M` marks (`4414c65`); carved `Dcal` stelae are persisted/inspected in editor but not yet rendered as in-world meshes in `islwe_game`. |
| AP4-A7 | A | Enforce `min_regime`/`max_regime` species filtering in `step_ecology` | `verified` | `00cf096` | `living_world.cpp`; Gate 5 (`CI-04`/`CI-05`). |
| AP4-A8 | A | Queued recipe `duration_ticks` with mass conservation wired into play | `open` | `00cf096` | `ActiveRecipeJob` / `queue_recipe_job` verified in Gate 5; in-game `1–4` crafting uses instant `execute_recipe`. |
| AP4-A9 | A | `kReferenceCultures` table driving settlement planning, naming & music | `verified` | `801123b` | Verified field-by-field in Gate 5 (`CI-04`/`CI-05`, `228/228`). |
| AP4-B1 | B | Fixed-step `ClockSession` driver with `&sim_jobs` & `fixed_step_ms` in `run_play` | `verified` | `801123b` | `apps/game/main.cpp`; Gate 5 `30/60/144 Hz` invariance (`CI-04`/`CI-05`). |
| AP4-B2 | B | Exempt bulk `N2`/`O2` from buoyant sorting in 3-zone & 16×3×16 grid | `verified` | `8cb4286` | `hydro_gas_fire.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP4-B3 | B | True Boyle's law `P = n_tot R T_mK / max(V_gross - V_water, V_gas_min)` | `verified` | `de10526` | `hydro_gas_fire.cpp` (shares active `SpatialGasGrid` pool); Gate 4 (`CI-04`/`CI-05`). |
| AP4-B4 | B | True hydrostatic pipe surge dynamics with persistent flux & `sqrt(g h)` wave speed | `verified` | `8cb4286` | `hydro_gas_fire.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP4-B5 | B | Volume-conserved paired carve + deposit collapse edit | `verified` | `8cb4286` | `rock_mechanics.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP4-B6 | B | Barometric forcing on surface-linked chambers only (node-order invariant) | `verified` | `8cb4286` | `hydro_gas_fire.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP4-B7 | B | Route recipe CO2 exhaust to the crafting hold's chamber | `verified` | `8cb4286` | `living_world.cpp`; Gate 5 (`CI-04`/`CI-05`). |
| AP4-B8 | B | Reynolds/Richardson mixing rate matching spec | `verified` | `8e75c1f` | Reconciled §9.1 exact `Re`/`Ri` Miles-Howard formula with `hydro_gas_fire.cpp:1157-1186` (`8e75c1f`); Gate 4 (`CI-04`/`CI-05`). |
| AP4-B9 | B | Align `step_world_tick` `dt_ms` parameter type across sub-steps & spec | `verified` | `8e75c1f` | Reconciled §11.4 (`std::int64_t` entry clamped to `std::int32_t` sub-steps, `ClockDriverKind`, `8e75c1f`); Gate 5 (`CI-04`/`CI-05`). |
| AP4-C1 | C | Causal epoch `run_world_genesis` replacing literal script | `open` | `00cf096` | Same boundary as `AP1-C1`: deterministic seeded multi-epoch generator rather than emergent state-driven simulation. |
| AP4-C2 | C | Real `R0..R4` realization tier conversions & grid demotion conserving 100% water & gas moles | `verified` | `de10526` | Fixed `2.1` (`de10526`): move-on-promote + sum-on-demote across `SpatialGasGrid` and `HydroChamberNode` with `1 µmol` conservation; Gate 4 (`CI-04`/`CI-05`). |
| AP4-C3 | C | Physical trade caravans created, moved along paths & conserving cargo | `verified` | `00cf096` | `living_world.cpp`, `container_v2.cpp`; Gate 5 & Gate 6 (`CI-04`/`CI-05`). |
| AP4-C4 | C | Baseline + 6× acid iron corrosion affecting portcullis/rail state | `verified` | `4414c65` | Fixed `2.9` (`4414c65`): severe iron corrosion seizes real chunk doors/portcullis edges; Gate 4 (`CI-04`/`CI-05`). |
| AP4-C5 | C | Rock precursor pops & rockburst spall edits/events consumed by audio/particles | `verified` | `4414c65` | Fixed `2.8` (`4414c65`): one-shot precursor pop with `SF >= 1.25` re-arm; Gate 4 (`CI-04`/`CI-05`). |
| AP4-C6 | C | Olfaction scent advection along conduit air flux wired to callers | `open` | `00cf096` | Advection implemented & verified in Gate 4/5; live gameplay AI does not yet pass live scent queries. |
| AP4-C7 | C | Hold charter scheduling, real `trapped`/`returned` states, stock-deducted moving rescue parties | `open` | `00cf096` | Implemented & verified in Gate 5; not yet driven autonomously in interactive `islwe_game`. |
| AP4-C8 | C | Subjective `Kappa_a` parchment maps (passages, blazes, rumors) persisted & shown in-game | `verified` | `4414c65` | Fixed `2.11` (`4414c65`): real chunk/nearest NPC author on `acquire_map`; Gate 3 & Gate 5 (`CI-04`/`CI-05`). |
| AP4-D1 | D | Wire play gas, lamp, explosion, roof SF, wind & surge to authoritative `Hcal`/`Rho` | `verified` | `35e3d0c` | Fixed `1.12` (`35e3d0c`): auto-syncs unvisited chunk into attached `World::Hcal` so live play never falls back to hardcoded gas table (table gated strictly to unattached standalone preview); clean-tree Gate 3 `535/535` passed across all 5 presets (`V-14`–`V-19`). |
| AP4-D2 | D | Instantiate `SubmergedOrifice` and `PressurizedPipe` conduits in generated worlds | `verified` | `00cf096` | `living_world.cpp`; Gate 5 (`CI-04`/`CI-05`). |
| AP4-D3 | D | Apply simulation-written `Dcal.sdf_edits` (collapses, replayed carves) to game geometry | `verified` | `8cb4286` | `infinite_world_meshing.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP4-D4 | D | Wire `ClockSession::advance_turn` into headless/tool mode | `verified` | `00cf096` | `apps/headless/main.cpp`; Gate 5 (`CI-04`/`CI-05`). |
| AP4-D5 | D | Persist all omitted simulation channels/fields in saves (`WLD4`) | `verified` | `e3a80f1` | `container_v2.cpp` (`WLD4` incl. `Dcal.shoring_posts`); Gate 6 (`CI-04`/`CI-05`, `368/368`). |
| AP4-E1 | E | Hand-computed known-answer `compute_hoek_brown_sf_q16` tests | `verified` | `801123b` | Strengthened in `801123b` with independent hand-computed literal Hoek-Brown values; Gate 4 (`CI-04`/`CI-05`). |
| AP4-E2 | E | Hand-computed flow-rate tests for all 4 conduit models + sealed chamber pressure | `verified` | `00cf096` | Gate 4 (`CI-04`/`CI-05`). |
| AP4-E3 | E | Exact boundary tests for safety lamp & LEL thresholds | `verified` | `00cf096` | Gate 4 (`CI-04`/`CI-05`). |
| AP4-E4 | E | Long-horizon multi-tick exact water & gas conservation test (10,000 ticks) | `verified` | `8a9ec7d` | Gate 4 (`CI-04`/`CI-05`, `3,597/3,597`). |
| AP4-E5 | E | Full authoritative hash covering conduits, surge grids, fires, span inputs, corrosion, inventories, caravans | `verified` | `9efa91a` | `channels.cpp`; Gate 5 & Gate 6 (`CI-04`/`CI-05`). |
| AP4-E6 | E | Exact field-by-field catalog assertions for 12 species, 18 goods, 12 recipes, 3 cultures | `verified` | `801123b` | Strengthened in `801123b` with literal field-by-field spec tables for all 12 species, 18 goods, 12 recipes, 3 cultures; Gate 5 (`CI-04`/`CI-05`, `228/228`). |
| AP4-E7 | E | `step_rock_mechanics` outcome tests | `verified` | `801123b` | Gate 4 (`CI-04`/`CI-05`). |
| AP4-E8 | E | Ecology tests: `<= 0.15` efficiency, zero-flux stillness, bounded predator biomass | `verified` | `00cf096` | Gate 5 (`CI-04`/`CI-05`). |
| AP4-E9 | E | Step-size invariance test for AMD pH & heat release (`50 ms` vs `1,000 ms`) | `verified` | `801123b` | Fixed `2.19` (`d652452`) & strengthened Gate 4 with exact heat-release invariance (`801123b`, `CI-04`/`CI-05`). |
| AP4-F1..F11 | F | Spec fixes F-1 to F-11 (`11` items) | `closed-spec` | `8e75c1f` | Reconciled §9.1 `Re`/`Ri`, §9.2 `520,000 mK` `T_ign`, §9.1 `±180 Pa` `11.44 h` tide, §9.3.1 `1,500 mm` rock-bolting, §11.4 `ClockDriverKind`/`int32_t dt_ms` (`8e75c1f`, Decision 4c). |

---

## Appendix 5 — Parts 11, 12: Physics, Combat, Navigation, Persistence (`50` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP5-A1 | A | Silt injection into `Hcal`/`M`, `25,000`-tick settling, fog `0.08..1.85`, honor `enable_silt_out` | `verified` | `18a5054` | Fixed `D11` underwater silt single-application (`18a5054`), command-logged `M` ochre writes (`2.20`, `d652452`), & restored §12.1 text (`8e75c1f`); Gate 3 & Gate 8 (`V-10`, `CI-04`/`CI-05`). |
| AP5-A2 | A | Persist all missing authoritative world fields in `WLD4` + v2.2.0 refusal policy | `verified` | `3cfcd1d` | Dedicated `WLD4` magic (`e3a80f1`, `Dcal.shoring_posts`) & default v2.2.0 `WLD2`/hash mismatch refusal (`1.3`, `3cfcd1d`, Decision 7); Gate 6 (`CI-04`/`CI-05`, `368/368`). |
| AP5-A3 | A | Save & restore full play session state (`PLS3`) including authoritative body & visited chunks | `verified` | `3cfcd1d` | `PLS3` persists exact integer `CharacterBody` pos/vel/eye/grounded, charges, and restores `visited_chunks` (`1.4`/`2.15`, `3cfcd1d`); Gate 3 & Gate 6 (`CI-04`/`CI-05`). |
| AP5-A4 | A | Re-apply `w.Dcal.sdf_edits` to streamer & clear stale edits on F9/`--world` | `verified` | `8cb4286` | Gate 3 (`CI-04`/`CI-05`). |
| AP5-A5 | A | `EnvironmentProbe` wall slope + distinct ladder/rope/hoist flags, rough-rock climb, stamina regen | `verified` | `8cb4286` | `physics.{hpp,cpp}`; Gate 4 (`CI-04`/`CI-05`). |
| AP5-A6 | A | Compute, verify & enforce `content_manifest_hash` & `generator_bundle_hash` on load | `verified` | `3cfcd1d` | Enforced in `SaveContainer::load_world_snapshot()` (refuses mismatched or all-zero `generator_bundle_hash`, `1.3`, `3cfcd1d`, Decision 7); Gate 6 (`CI-04`/`CI-05`). |
| AP5-A7 | A | Define & implement `SafeToSkip` and `Tombstone` record handling across compaction | `verified` | `3cfcd1d` | Preserves unknown `SafeToSkip` segments & `world_checkpoint_hash` across `compact()` (`2.23`, `3cfcd1d`) and reconciled §16.1.2 Tombstone semantics (`8e75c1f`); Gate 6 (`CI-04`/`CI-05`). |
| AP5-B1 | B | Fix uint64 wrapping bounds checks in `container_v2.cpp` + offset/WLD validation | `verified` | `9efa91a` | `container_v2.cpp`; Gate 6 (`CI-04`/`CI-05`, `368/368`). |
| AP5-B2 | B | Preserve `world_id`/`master_seed`/hashes across torn-header recovery; refuse commit/compact if unknown | `verified` | `9efa91a` | `container_v2.cpp`; Gate 6 (`CI-04`/`CI-05`). |
| AP5-B3 | B | Open containers whose first commit was interrupted (empty generation 0) | `verified` | `9efa91a` | `container_v2.cpp`; Gate 6 (`CI-04`/`CI-05`). |
| AP5-B4 | B | Reconcile `lz_block_compress` vs `lz_block_decompress` ratio limit & `raw_bytes == 0` | `verified` | `9efa91a` | `lz_block.hpp`, `container_v2.cpp`, & verbatim §16.1.4 sync (`8e75c1f`); Gate 6 (`CI-04`/`CI-05`). |
| AP5-B5 | B | Make `PhysicsWorld::move_character` the real player controller (no float master) | `verified` | `35e3d0c` | Removed `sync_err_mm > 250LL` float-master override (`1.5`, `35e3d0c`); clean-tree Gate 3 `535/535` passed across all 5 presets (`V-14`–`V-19`). |
| AP5-B6 | B | Fix Swim buoyancy eye offset (`+280 mm`) & `dt_ms`-proportional buoyancy step | `verified` | `8cb4286` | `physics.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP5-B7 | B | Gate melee & predator hits on `CombatSwingState::ActiveArc` driven by `Omega.now` | `verified` | `8cb4286` | `physics.cpp`, `infinite_world_interactions.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP5-B8 | B | Map silt fog density cleanly across `0.08..1.85` over `25,000` ticks | `verified` | `18a5054` | Fixed `D11` single-application underwater silt (`18a5054`); Gate 3 & Gate 8 (`V-10`, `CI-04`/`CI-05`). |
| AP5-B9 | B | Excavate rock spheres & record exact hit-chunk `Dcal` deltas (reconciled with §12.3) | `verified` | `8e75c1f` | Reconciled §12.3 tap-vs-excavate behavior with `infinite_world_interactions.cpp` (`8e75c1f`); Gate 3 (`CI-04`/`CI-05`). |
| AP5-B10 | B | Fix Tier 2 navigation: floor support, step-up matching `450 mm` controller, drop limits, Walk/Crawl clearance | `verified` | `4414c65` | Fixed `2.13` (`4414c65`): Tier-2 voxel navigation enforces `450 mm` step-up via exact SDF floor search; Gate 4 (`CI-04`/`CI-05`). |
| AP5-B11 | B | Bisect echolocation march & wall thickness to `<= 1 mm` accuracy | `verified` | `8cb4286` | `physics.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP5-B12 | B | Sphere buoyancy volume `4/3 pi r^3` and realistic boulder density | `verified` | `801123b` | Fixed `2.14` (`4414c65`, `2,600 kg/m^3` rock boulders sink) & added density-`0.25` spherical-cap test (`801123b`); Gate 3 & Gate 4 (`CI-04`/`CI-05`). |
| AP5-B13 | B | True Coulomb static/dynamic friction proportional to normal impulse | `verified` | `08b4891` | `physics.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP5-B14 | B | Hypothermia stamina/shivering onset at exact `35.0 C` | `verified` | `d652452` | `physics.cpp` + integer `body_temp_uC` (`2.20`, `d652452`); Gate 4 (`CI-04`/`CI-05`). |
| AP5-B15 | B | Strictly increasing `record_sequence` persisted across reopen (overflow/wrap safe) | `verified` | `3cfcd1d` | Fixed `2.22` (`3cfcd1d`): rejects unvalidated tail `record_sequence` and guards against `UINT64_MAX` wrap; Gate 6 (`CI-04`/`CI-05`). |
| AP5-B16 | B | Multi-tick smooth Mantle requiring full standing clearance | `verified` | `8cb4286` | `physics.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP5-B17 | B | Crouch footstep attenuation `-12 dB` (`0.251`) driven by `footstep_db` | `verified` | `8cb4286` | Gate 3 (`CI-04`/`CI-05`). |
| AP5-C1..C3 | C | Real header hashes, real `DerivedCache`, strict `RuleConfig` preset verification (`3` items) | `verified` | `3cfcd1d` | Fixed `2.24` (`3cfcd1d`): removed silent `"default"` fallback on invalid checkpoint `preset_id`; Gate 6 (`CI-04`/`CI-05`). |
| AP5-D1 | D | Wire `water_current_mm_s` into rigid-body buoyancy & drag | `verified` | `4414c65` | Fixed `2.4` (`4414c65`): preserved settlement river current, `FlashFloodGrid` current & `surge_drag_mN` in `step_fps_controller`; Gate 3 (`CI-04`/`CI-05`). |
| AP5-D2 | D | Auto `compact()` in live game saves with checked error handling | `implemented` | `3cfcd1d` | Fixed `2.25` (`3cfcd1d`): checked `compact()` error in `apps/game/main.cpp` F5 quicksave with explicit failure banner; interactive game save path verified by reading/build (`CI-04`/`CI-05`). |
| AP5-D3 | D | Expose `drop_derivable_caches` via `islwe_worldtool drop-caches` | `verified` | `8cb4286` | `tools_common.cpp`, `apps/worldtool/main.cpp`; Gate 6 (`CI-04`/`CI-05`). |
| AP5-D4 | D | Wire Tier 1 portal graph guidance into Tier 2 A* | `verified` | `08b4891` | `infinite_world_physics.cpp`, `infinite_world_entities.cpp`; Gate 4 (`CI-04`/`CI-05`). |
| AP5-D5 | D | Emit explicit F5/F9 save/load error captions | `implemented` | `3cfcd1d` | `apps/game/main.cpp` (including `compact()` failure caption `2.25`). |
| AP5-D6 | D | Write survey hammer echolocation delay/drumminess into `Psi` | `verified` | `8cb4286` | `infinite_world_interactions.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP5-D7 | D | Wire player shoring placement to `w.Rho` via `"shore"` command | `verified` | `e3a80f1` | `infinite_world_interactions.cpp`, `living_world.cpp`, `WLD4` `Dcal.shoring_posts` (`N1`); Gate 3 (`CI-04`/`CI-05`). |
| AP5-E1..E7 | E | Golden `LzBlock`/`WLD4`+`PLS3` vectors, negative parsing, malformed LZ, all 6 `move_character` modes + Free-Fly, rigid-body, save/reload round-trip (`7` items) | `verified` | `801123b` | Added golden `LzBlock` & `WLD4`+`PLS3` hashes (`2.27`, `3cfcd1d`) and Free-Fly vertical test (`AP5-E`, `801123b`); Gate 3, Gate 4 & Gate 6 (`CI-04`/`CI-05`). |
| AP5-F1..F9 | F | Spec fixes for Parts 11 & 12 (`9` items) | `closed-spec` | `8e75c1f` | Reverted §12.1 dive/silt weakenings; reconciled §16.1.2–§16.1.4 `Tombstone`, `world_checkpoint_hash`, `TxBegin` 116 B, `TxCommit` 40 B, `WLD4`+`PLS3`, and verbatim `LzBlock` (`kLzBlockMaxMatchLen = 180`) (`8e75c1f`, Decision 4). |

---

## Appendix 6 — Parts 13, 14: Assets, Materials, Audio, Speech, Text (`48` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP6-A1 | A | Hermite Dual-Contouring CSG module in `islwe_media` | `verified` | `27ea85c` | `geometry_assets.{hpp,cpp}`; Gate 7 (`CI-04`/`CI-05`, `929/929`). |
| AP6-A2 | A | Catmull-Clark (quads) & Loop (triangles) subdivision | `verified` | `27ea85c` | `geometry_assets.{hpp,cpp}`; Gate 7 (`CI-04`/`CI-05`). |
| AP6-A3 | A | 64-iteration CG LSCM UV unwrapping + deterministic Skyline rectangle packing | `verified` | `27ea85c` | `geometry_assets.{hpp,cpp}`; Gate 7 (`CI-04`/`CI-05`). |
| AP6-A4 | A | 3D bracketed L-system flora (Plant fronds) | `verified` | `27ea85c` | `geometry_assets.{hpp,cpp}`; Gate 7 (`CI-04`/`CI-05`). |
| AP6-A5 | A | Non-homogeneous Poisson process (NHPP) event scheduler for 7 ambience families | `verified` | `27ea85c` | `audio_synth.{hpp,cpp}`; Gate 7 (`CI-04`/`CI-05`). |
| AP6-A6 | A | Complete missing recipe components across all 16 simplified recipes | `verified` | `27ea85c` | `geometry_assets.cpp`; Gate 7 (`CI-04`/`CI-05`). |
| AP6-B7..B21 | B | Reconcile Klatt formants/lip rad/closure/frication/conjunctions, modal, waveguide, bubble, diffraction formula, ER ring, stealing, tubes, XPBD cloth, `PbrMaps` (`15` items) | `verified` | `8e75c1f` | Reconciled §15.2 diffraction cutoff (`doors * 2` + `350 Hz` floor) & §15.4.1–§15.4.1 Klatt formant table and 5-formant `Q28`/`Q24` cascade (`8e75c1f`); Gate 7 (`CI-04`/`CI-05`, `929/929`). |
| AP6-C22..C25 | C | Tessellated metal plate, Voronoi limestone, 32-iter heat skinning, complete Latin Extended-A + UAX #9 Bidi resolver over supported script repertoire (`4` items) | `verified` | `f17914a` | Implemented UAX #9 (`P1`–`P3`, `X1`–`X10`, `W1`–`W7`, `N0`–`N2`, `I1`–`I2`, `L1`–`L4`, `d6fb565`), qualified supported script repertoire & 15 BD16 bracket pairs (`f17914a`, Decision `4.1b`), and verified against official Unicode 16.0.0 `BidiTest.txt` (`770,241/770,241`) & repertoire-filtered `BidiCharacterTest.txt` (`15,041/15,041`, `docs/verification_logs/uax9_unicode_16_0_0_conformance.log`); Gate 7 `935/935`. |
| AP6-D26..D31 | D | Wire `compute_portal_diffraction`, 12 PBR classes, all 27 recipes, bone weights/anchors, 7 ambiences into `islwe_game` (`6` items) | `verified` | `27ea85c` | `apps/game/*`; Gate 7 (`CI-04`/`CI-05`, `935/935`). |
| AP6-E32..E41 | E | Collapse 153,600-loop check + exact FDN/Sabine/ITD/pinna/echo/synth/music/Klatt/UAX #9 Bidi conformance vectors (`10` items) | `verified` | `f17914a` | Official Unicode 16.0.0 `BidiTest.txt` (`770,241/770,241`) + repertoire-filtered `BidiCharacterTest.txt` (`15,041/15,041`, `V-22`) + Gate 7 `7.7E` (`935/935`, `f17914a`). |
| AP6-F42..F46, AP6-F48 | F | Spec fixes for Parts 13 & 14 (`ALG-MUSIC-DP-v1` scope, Klatt 5-formant `Q28`/`Q24` cascade, diacritic bitmap, Arabic joining, full UAX #9 spec, PBR usage) (`6` items) | `closed-spec` | `8e75c1f` | Reconciled in `SPECIFICATION.md` §§13.2, 14.3, 14.4, 14.5 (`d6fb565`, `8e75c1f`). |
| AP6-F47 | F | Klatt 744-word lexicon provenance audit (`1` item) | `open` | `43db09a` | Delegated Decision 6: reverted unverified `"author-curated"` claim to `"provenance unconfirmed"` (`43db09a`); external CMUdict/licensing provenance audit remains open. |

---

## Appendix 7 — Parts 16, 17: Renderer, Platform, Audio Device, Loopback QA (`30` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP7-A1..A2 | A | `--quality` in game + showcase renderer re-init, consume `max_point_lights`/`volumetric_dust_enabled`/`pbr_texture_size` (`2` items) | `verified` | `0ee7171` | Fixed `D8` horizon (`5f41b44`) & added High (`512^2` shadows + dust) vs Low (`1x1x6` shadow skip) rendered-pixel delta > 500 check (`0ee7171`, `V-10`, Gate 8 `187/187`). |
| AP7-A3, AP7-A5 | A | XInput buttons & triggers with tracked release (`D4`), hardware-free `AudioDevice::pump` clock (`D15`) + silent underflow detection (`2` items) | `verified` | `801123b` | Fixed `D4` (`4bfa0af`), `D15` (`a53f68d`), & silent starvation underflow accounting + fault-injection test (`801123b`); Gate 7 (`CI-04`/`CI-05`, `929/929`). |
| AP7-A4 | A | Wayland `pointer-constraints-unstable-v1` & `relative-pointer-unstable-v1` runtime execution (`1` item) | `verified` | `c27d264` | Headless Weston Wayland `xdg-shell` + `Xvfb` XCB + `ALSA null` launcher & unpacked Linux release tarball smoke tests (`[Procedural Dungeons*] platform_backend=wayland|xcb`) PASSED on both Linux GCC 14 and Linux Clang 18 in Runs `48194224849` (`CI-07`) & `48194283647` (`CI-08`); physical desktop interactive auditioning remains in `docs/STATUS.md` checklist. |
| AP7-B6 | B | Reconcile verbatim shaders in `SPECIFICATION.md` §14.4 with `islwe_render_vk/shaders/*.{vert,frag}` + drift guard | `closed-spec` | `18a5054` | `scripts/sync_spec.py --check` verifies all 6 shader listings byte-identically (`18a5054`, `8e75c1f`). |
| AP7-B8 | B | Fix underwater silt fog double-counting & dry-air `0.028f` fog in `islwe_game` | `verified` | `18a5054` | Fixed `D11` (`18a5054`): single-application underwater silt fog in `presentation.frag`; Gate 8 (`V-10`). |
| AP7-B7, AP7-B9..B13 | B | Guard `capture_screenshot_bmp`, fix Win32 keys, gamepad bindings, resize, checked `VkResult`s, fence/shadow safety, pre-pass invariance (`6` items) | `verified` | `18a5054` | Fixed `D5` fence deadlock (`4bfa0af`), `D13` atomic shadow cubemap reconfigure + upload fence (`4bfa0af`), `N3` `invariant gl_Position` (`18a5054`), & `docs/CONTROLS.md` (`8e75c1f`); Gate 7 & Gate 8 (`V-10`, `CI-04`/`CI-05`). |
| AP7-C14..C15 | C | Effective QA `stance` via `PlayState` & distinct `sluice` action (`2` items) | `verified` | `801123b` | Exercised through real `runtime::dispatch_qa_command` over TCP in Gate 6 (`801123b`, `CI-04`/`CI-05`, `368/368`). |
| AP7-D16..D17 | D | `WindowConfig::video = false` on offscreen paths & `F6` diagnostic shade modes (`2` items) | `verified` | `39cabf4` | `apps/{game,editor,showcase}`; Gate 7 & Gate 8 (`V-10`, `CI-04`/`CI-05`). |
| AP7-E18..E21, AP7-E23 | E | Harden & test `LoopbackQaServer` (real game handler), `AudioDevice`, CPU renderer, platform key-map tests (`5` items) | `verified` | `801123b` | Extracted real `runtime::dispatch_qa_command` and wired Gate 6 (`6.6`) over TCP (`801123b`); fixed `B-13` headless link & `D15` (`a53f68d`); Gate 6 (`368/368`) & Gate 7 (`929/929`) (`CI-04`/`CI-05`). |
| AP7-E22 | E | Gate 8 mandatory 19-capture reference check + BMP header + legacy/non-sRGB/Low-tier tests | `verified` | `c27d264` | Fixed Lavapipe push-constant binding (`a9849a9`); all 19/19 mandatory PPMs + strict `< 55` HUD luma + High-vs-Low delta > 500 passed on Mesa Lavapipe + Khronos Validation Layers (`0` errors, GCC 14 & Clang 18 + ASan/LSan/UBSan in 9/9 green CI Run `48194224849`, `CI-07`) and local Intel Iris Xe (`V-23`, `187/187`). |
| AP7-F24..F30 | F | Spec fixes for Parts 16 & 17 (`7` items) | `closed-spec` | `8e75c1f` | Reconciled §14.1 (`0.10 m` shadow near), §15.5 (HUD sRGB EOTF & BMP readback), §15.6.1 (input table), §15.6.2 (silent underflows), & §16.2.1 (port `19777` & schema) (`8e75c1f`, Decision 4c). |

---

## Appendix 8 — Parts 18–20: Applications, Budgets, Verification Suite (`48` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP8-A1 | A | Connect play to `world::World` via deterministic command sink & true channel ownership | `open` | `35e3d0c` | Command sink, integer `auth_char_body_` (`1.5`), exact-mm collision (`1.6`), `World::A` settlements (`1.11`), and attached `Hcal` gas (`1.12`) landed; streamer-owned transient `entities_`/`physics_props_`/`talus_mounds_` remain outside `World::E` (`AP2-D24`). |
| AP8-A2 | A | Mount `.islwepak` mod packages at startup + symlink/entry-limit rejection | `verified` | `a352f76` | `mod_sandbox.cpp`, `tools_common.cpp`; Gate 6 (`CI-04`/`CI-05`, `368/368`). |
| AP8-A3 | A | Complete showcase tabs, controls, audio/culture/FDN/sim readouts & CLI | `verified` | `39cabf4` | `apps/showcase/main.cpp`. |
| AP8-A4 | A | Game quality tier selector (`--quality` + in-game menu) + automated Low==Ultra test | `verified` | `7882e60` | Fixed `D8` horizon (`5f41b44`) & High-vs-Low render delta (`0ee7171`); live `--play --no-gpu --frames 20 --seed 42 --quality low` vs `ultra` produced byte-identical `ISLWE-REPLAY-V2` (`session_blake3` `9266c6ec...`, `--replay-file` `9/9` checkpoints verified, `V-17`). |
| AP8-A5 | A | Editor `--world` load/save & camera-chunk inspection | `verified` | `39cabf4` | `apps/editor/main.cpp`. |
| AP8-A6 | A | Gate `audio_underflows` in budget verification with meaningful test | `verified` | `801123b` | Added silent-mode buffer-starvation underflow detection & fault-injection test in Gate 7 (`801123b`, `CI-04`/`CI-05`, `929/929`). |
| AP8-A7 | A | Full play-session save/restore (`WLD4` + `PLS3` + F5/F9/`--world` + v2.2.0 refusal) | `verified` | `3cfcd1d` | Fixed `N1` (`e3a80f1`), `N2` (`e3a80f1`), `1.3`/`1.4`/`2.15` (`3cfcd1d`); Gate 3 & Gate 6 (`CI-04`/`CI-05`). |
| AP8-A8 | A | Queued captions & resolution-scaled HUD radar/prompt/death banner | `verified` | `39cabf4` | `apps/game/game_hud.{hpp,cpp}` (note: captions cover voice, echo, gas, rock-stress, surge, and status events; background ambience/music have no captions). |
| AP8-A9 | A | Windows XInput buttons/triggers + mouse button remapping | `verified` | `4bfa0af` | Fixed `D4` XInput button release (`4bfa0af`); Gate 7 (`CI-04`/`CI-05`, `929/929`). |
| AP8-B1 | B | Fixed-step decoupled tick (`ClockSession` 20 Hz) | `verified` | `801123b` | `apps/game/main.cpp`; Gate 5 `30/60/144 Hz` invariance (`CI-04`/`CI-05`). |
| AP8-B2 | B | Keys `1–4` gram-balanced recipes in `w` (`execute_recipe`) | `verified` | `8cb4286` | `apps/game/main.cpp`; Gate 5 (`CI-04`/`CI-05`). |
| AP8-B3 | B | Remove `if (!recording_replay)` divergence in play loop | `verified` | `8cb4286` | `apps/game/main.cpp`. |
| AP8-B4 | B | Real shaft traversal in showcase `--smoke` | `verified` | `39cabf4` | `apps/showcase/main.cpp`. |
| AP8-B5 | B | Reconcile budget cache sizes with LOD residency (`D8`) | `verified` | `5f41b44` | Fixed `D8` horizon across tiers & aligned Ultra=`160` in `config.cpp` and `SPECIFICATION.md` §7.4 (`5f41b44`, `8e75c1f`); Gate 3 (`CI-04`/`CI-05`). |
| AP8-B6 | B | Enforce flicker cap on ALL lights (including bioluminescence `D12`) | `verified` | `18a5054` | Enforced `flick_amp` / `flicker_cap_frac <= 8%` across `presentation.frag` & `infinite_world_scene.cpp` (`18a5054`); Gate 3 `3.26E` (`CI-04`/`CI-05`). |
| AP8-B7 | B | LZ ratio slack alignment (`kLzBlockMaxMatchLen = 180` + writer `None` fallback) | `verified` | `9efa91a` | `lz_block.hpp`, `container_v2.cpp`; Gate 6 (`CI-04`/`CI-05`). |
| AP8-C1 | C | Real `main_thread_mesh_stalls_` counter | `verified` | `0a8f383` | `infinite_world_meshing.cpp`; Gate 3 (`CI-04`/`CI-05`). |
| AP8-C2 | C | Real renderer VRAM accounting | `verified` | `5f41b44` | `VulkanRenderer::allocated_vram_bytes` + live chunk eviction (`D6`, `5f41b44`); Gate 3 (`CI-04`/`CI-05`). |
| AP8-C3 | C | Real editor Panel 3 (`Theta` vs `Kappa`) | `verified` | `39cabf4` | `apps/editor/main.cpp`. |
| AP8-C4 | C | Real showcase gas/lamp/silt simulation | `verified` | `39cabf4` | `apps/showcase/main.cpp`. |
| AP8-C5 | C | Define `--slice` CLI option consistently across code & spec | `verified` | `8e75c1f` | `apps/game/game_cli_modes.cpp` & `SPECIFICATION.md` §16.2.2 (`8e75c1f`). |
| AP8-C6 | C | Real `bridge_perpendicular_to_river` geometry check | `verified` | `4414c65` | `constructed_spaces.cpp` & oriented bridge mesher (`2.12`, `4414c65`); Gate 3 & Gate 4 (`CI-04`/`CI-05`). |
| AP8-D1 | D | Wire `sort_mod_packages_deterministic` / `validate_mod_package` | `verified` | `39cabf4` | `apps/game/main.cpp`; Gate 6 (`CI-04`/`CI-05`). |
| AP8-D2 | D | Surface simulation channels (`Hcal`/`Rho`/`Psi`/`Dcal`/`A`) in play | `verified` | `35e3d0c` | All 5 channels wired (incl. `World::A` 7-plot settlements `1.11` & attached `Hcal` gas `1.12`, `35e3d0c`); clean-tree Gate 3 `535/535` passed across all 5 presets (`V-14`–`V-19`). |
| AP8-D3 | D | Authoritative `PhysicsWorld::move_character` in play (no float master) | `verified` | `35e3d0c` | Removed `> 250 mm` float master (`1.5`, `35e3d0c`); clean-tree Gate 3 `535/535` passed across all 5 presets (`V-14`–`V-19`). |
| AP8-D4 | D | Real game world field in `islwe_headless hash-geometry` | `verified` | `b65d7e7` | Unified `islwe_headless hash-geometry` and `islwe_game --hash-geometry` onto `runtime::hash_canonical_world_geometry` with zero Vulkan/Win32/Winsock imports (`b65d7e7`, `CI-04`/`CI-05`, `70/70` goldens). |
| AP8-E1..E2, AP8-E4..E11, AP8-E14..E15 | E | `verify_islwepak` overflow + fuzz targets, bounded `ReplaySession` `end_tick`, 6-face seam test, 7th torn-write phase, BLAKE3 vectors, zero-solar, LEL/lamp, inertia/material, payload bit-flip, sandbox, distinct check-site reporting (`12` items) | `verified` | `801123b` | Verified across `V-10`/`CI-04`/`CI-05` (`0` failures across MSVC `19.51` & `clang-cl 23.1.6`). |
| AP8-E3 | E | Cross-config determinism (`dev`, `release`, `determinism`, `headless`) | `verified` | `7882e60` | Fixed `D2` (`b8ec867`), `B-13` (`a53f68d`), & `B-11` (`99f4ae9`/`7882e60`); clean-tree `dev`, `determinism`, `release`, and `clang_det` (`70/70`, SHA-256 `bbffa526...`) + `headless` (`50/50`) verified bit-for-bit (`V-14`–`V-19`). |
| AP8-E12 | E | Full CLI coverage (`worldtool`, `headless`, `game`, `assetc`, negative exit 2) | `verified` | `7882e60` | All 8 executables `--version` (`2.3.1`) & `--help`, negative exit-2 seed/quality checks, `worldtool conformance`, `--slice`, `--inspect-presentation`, `--determinism-check`, `--replay-file`, `--verify-budgets`, and `dumpbin /dependents` DLL allowlist verified on clean `7882e60` (`V-17`). |
| AP8-E13 | E | Gate 8 HUD banner text legibility verification | `verified` | `0ee7171` | Fixed HUD sRGB EOTF (`N5`, `0ee7171`) and restored strict `lum < 55.0 && lum > 165.0 && contrast >= 80.0`; Gate 8 `187/187` (`V-10`). |
| AP8-F1..F7 | F | Spec fixes for Parts 18–20 (`7` items) | `closed-spec` | `8e75c1f` | Reverted §16.3.1 narrowed GPU target & undated `~17 FPS` note and aligned §16.2.2 `--slice`/`--inspect-presentation` JSON contracts (`8e75c1f`, Decision 4). |
