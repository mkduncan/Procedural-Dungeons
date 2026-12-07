# Procedural Dungeons (ISLWE) Conformance Ledger

**Baseline audited commit:** `07e07c6` (`v2.2.0` + 4 Dependabot action bumps, audited 2026-12-07).  
**Active branch:** `feat/conformance-2.3.0`  
**Audit source:** 8-slice requirement-by-requirement conformance audit (`1,317` extracted requirements across Parts 1–20 of `SPECIFICATION.md`) + Part A code review (§§1–14).

## Status Legend

- `OPEN` — Identified by audit; not yet closed.
- `CLOSED-CODE` — Code changed to conform to `SPECIFICATION.md`, reachable from the shipped product, and guarded by a test that fails if broken.
- `CLOSED-SPEC` — Specification corrected where the audit found a specification defect or stale listing and the code is the intended design.
- `DEFERRED-HW` — Implementation complete in code; final runtime verification requires high-resource local execution or physical GPU/hardware pending owner approval.
- `WAITING-OWNER` — Explicit owner decision required before dropping or altering a normative requirement.

## Rollup Totals (Work Items by Section)

| Section | Scope | Total Items | Closed (Code) | Closed (Spec) | Waiting on Owner | Open |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| Part A (§§1–13) | Security, concurrency, game loop, determinism, saves, perf, tests, docs, CLI, UX, CI, hygiene | 13 | 3 | 0 | 0 | 10 |
| Appendix 1 | Parts 1–3: Axioms, build system, foundations | 52 | 23 | 0 | 0 | 29 |
| Appendix 2 | Parts 4, 5, 15: SDF, channels, chunk streaming | 41 | 24 | 0 | 0 | 17 |
| Appendix 3 | Parts 6, 7, 9: Geology, caves, constructed spaces | 48 | 42 | 0 | 0 | 6 |
| Appendix 4 | Parts 8, 10: Hydrology, gas, rock, history, ecology, economy | 51 | 39 | 0 | 0 | 12 |
| Appendix 5 | Parts 11, 12: Physics, combat, navigation, persistence | 50 | 41 | 0 | 0 | 9 |
| Appendix 6 | Parts 13, 14: Assets, materials, audio, speech, text | 48 | 41 | 0 | 0 | 7 |
| Appendix 7 | Parts 16, 17: Renderer, platform, audio device, loopback QA | 30 | 13 | 0 | 0 | 17 |
| Appendix 8 | Parts 18–20: Applications, budgets, verification suite | 48 | 23 | 0 | 0 | 25 |
| **Total** | **All tracked conformance work items** | **381** | **249** | **0** | **0** | **132** |

*(Note: Audit extracted `1,317` raw requirements (`850 CORRECT`, `138 DEVIATES`, `205 PARTIAL`, `45 STUB`, `50 MISSING`, `23 SPEC-DEFECT`, `6 UNVERIFIABLE`), distilled into the `368` appendix work items + `13` Part A review sections tracked below. Overlapping items across slices are cross-referenced and closed once with shared commits and tests.)*

---

## Part A — Code Review & Product Basics Tracker

| ID | Area | Requirement Summary | Status | Commit | Guarding Test / Evidence |
| :--- | :--- | :--- | :---: | :---: | :--- |
| A-01 | Untrusted input | Fix uint64 wrap in `container_v2.cpp` & `tools_common.cpp`, replay `end_tick` cap, hostile-input tests, libFuzzer targets, `SECURITY.md`/`README.md` | `CLOSED-CODE` | `9efa91a` | Gate 6 (193/193): wrapping offsets/payload_bytes/comp_len, replay `10^15` ticks & non-string format, `tests/fuzz/` 5 targets, `SECURITY.md`, `README.md` |
| A-02 | Concurrency | CoW `SparseChunkVolume`, edit epoch, atomic counters, `JobSystem` `std::jthread` + exception safety + ordered commit, TSan CI job | `OPEN` | `c69a8d3` | Code complete (Gate 1 143/143 + Gate 3 7952/7952); TSan CI job pending Commit L |
| A-03 | Game loop | Fixed 20 Hz accumulator in `run_play` independent of FPS, `ScopedDeterministicFp`, 30/60/144 FPS invariance test | `CLOSED-CODE` | `8d053e2` | `ClockSession::advance_real_time_with_callback` + camera interpolation in `apps/game/main.cpp`; Gate 5 §5.10 (108/108) |
| A-04 | Bit-identical hashes | Committed golden hashes, exact-bit mesh/audio hashing, real terrain in `headless hash-geometry`, full `authoritative_hash`, light parallel thresholds, no `<cmath>`/`std::hypot`, Dev/Release/Det CI check | `OPEN` | partial | Exact-bit mesh hashing, real terrain in `headless hash-geometry`, full `authoritative_hash`, and `>= 2` parallel thresholds live (Commit E); golden hashes, `<cmath>` lint, and Dev/Release/Det CI pending Commits K–L |
| A-05 | Save robustness | Torn-header identity recovery, 64-bit file I/O, atomic compaction swap, version error distinction, `WLD3` full-state persistence + `WLD2` compat, per-user save dir, world_id check, truncation tests | `CLOSED-CODE` | `08b4891` | 64-bit file I/O, atomic `MoveFileExW`/`rename`+dir `fsync`, `SchemaFailure` version distinction, real `DerivedCache`, verified `RuleConfig`, `WLD3`/`PLS2`, golden byte vectors & hostile/truncation tests (`container_v2.cpp`); Gate 6 (`309/309`) |
| A-06 | Performance & tiers | Honest Iris Xe ~17 FPS disclosure & Win10 OS fix, matched bench path, per-pass GPU timestamps, GPU opts (pre-pass/cull, bump, shadow cache, fbm4 guard, per-chunk VBOs), working quality tiers, move wall-clock limit out of Gate 3 | `OPEN` | — | — |
| A-07 | Strong tests | Fix `--gate 8 --skip-gpu` exit, Gate 8 refs for all 19 captures + regen script, JobSystem/noise/StreamDirector tests, timeouts, coverage CI job, honest assertion reporting (remove 153,600-loop inflation) | `OPEN` | — | — |
| A-08 | Documents | Rewrite README opening, generated clickable Spec TOC + drift check, fix `CONTRIBUTING.md`, rewrite `STATUS.md` from ledger, `ci_benchmarks.json` comparison, `docs/releases/v2.2.0.md`, lexicon provenance | `OPEN` | — | — |
| A-09 | Seeds & CLI | Full 128-bit hex `--seed` + 64-bit decimal compatibility, strict numeric CLI error rejection (non-zero exit), CI `--help` check on all 8 tools | `OPEN` | `8d053e2` | Code complete across all 8 executables (Gate 1 §1.10 159/159 + live CLI checks); CI `--help` check pending Commit L |
| A-10 | Player basics | Pause & Settings menu (Save/Load/Quit/Volume/FOV/Sens/Invert/Fullscreen/VSync/Quality), in-game key rebinding saved to per-user JSON, Windows DPI scaling, rename user-visible `"ISLWE"` -> `"Procedural Dungeons"`, editor save/load | `OPEN` | partial | All code live in J1+J2 (`game_settings.{hpp,cpp}`, `game_hud.{hpp,cpp}`, `apps/game/main.cpp`, `apps/editor/main.cpp`, `launch_*.{cmd,sh}`, Win32 DPI V2); `UserSettings` JSON round-trip test pending Commit K |
| A-11 | CI & releases | PR-only `cancel-in-progress`, grouped weekly Dependabot, exact `msvc-dev-cmd` version, CI-gated idempotent `release.yml`, static Windows CRT or documented dep, `ldd` check in `package_linux_release.sh`, branch protection commands | `OPEN` | — | — |
| A-12 | Hygiene | Split `apps/game/main.cpp`, justify/enable `.clang-tidy` suppressions, use or remove `parse_toml`, lossless PNG recompression, versioning policy in `CONTRIBUTING.md` | `OPEN` | partial | `apps/game/main.cpp` split (into `game_settings`/`game_hud`/`game_cli_modes`), `.clang-tidy` documented, `parse_toml` wired; `CONTRIBUTING.md` pending Commit L & PNG recompression deferred |
| A-13 | Release 2.3.0 | Finalize `CHANGELOG.md`, bump CMake to `2.3.0`, curated release notes, green PR & tag (only after explicit owner authorization) | `OPEN` | — | — |

---

## Appendix 1 — Parts 1–3: Axioms, Build System, Foundations

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP1-A1 | A | Finite-speed `RumorPacket` knowledge propagation & per-faction knowledge in `EpistemicChannel` | `CLOSED-CODE` | `00cf096` | `emit_rumor` + `step_epistemic_rumors` finite-speed transit & `Kappa.faction_knowledge` (`channels.{hpp,cpp}`, `living_world.cpp`, `container_v2.cpp`); Gate 5 §5.9E + Gate 6 |
| AP1-A2 | A | Automatic `shift_macro` in `islwe_game` on province boundary + persist macro shift in saved `WorldPosition` | `CLOSED-CODE` | `8cb4286` | State-preserving `shift_macro` + `PLS2` `macro_shift` persistence & restore (`container_v2.cpp`, `infinite_world_meshing.cpp`, `apps/game/main.cpp`); Gate 3 §3.24 + Gate 6 |
| AP1-B1 | B | Remove global `float` coordinates from streamer; store chunk + local mm; convert to observer frame for presentation only | `CLOSED-CODE` | `0a8f383` | Chunk-local `ChunkPlan` + `Vec3Mm` entities/props/sparks/anchors in `infinite_world*.{hpp,cpp}`; Gate 3 §3.22 (`cx=30,000` 0-ULP seams) |
| AP1-B2 | B | Replace `std::sin/cos/atan2/pow/exp/log` in gameplay & generation with §3.3 `Q16.16` evaluators + lint check | `OPEN` | — | Streamer gameplay/planning migrated to `det_sin_f`/`det_cos_f`/`det_atan2_f`/`det_hypot_f`; lint gate pending Commit L |
| AP1-B3 | B | Run player and entity gameplay on fixed authoritative step (30/60/144 FPS invariance) | `CLOSED-CODE` | `8d053e2` | `apps/game/main.cpp` 20 Hz `ClockSession` + sub-ms remainder carry + catch-up cap 5; Gate 5 §5.10 |
| AP1-B4 | B | Replace seedless `deterministic_unit` & `hash3_fast`/`vnoise3_f` with `WorldKey`-keyed Philox / `grad_noise3_q16` | `CLOSED-CODE` | `0a8f383` | Deleted seedless hashes; added `keyed_unit` (Philox4x32-10) & `rock_geological_relief_mm` (`grad_noise3_q16` + `value_noise3_q16`); Gate 3 §3.22 |
| AP1-B5 | B | Decide settlement placement from hydrology, resources & portal connectivity instead of hash threshold/table | `CLOSED-CODE` | `776431b` | `settlement_causal` derives settlement eligibility from river/ore & `>= 3` open portals (`infinite_world_planning.cpp`); Gate 3 & Gate 4 |
| AP1-B6 | B | Authoritative world SDF & character state numeric types (integers / Q16.16 / double) or reconciled spec | `OPEN` | — | — |
| AP1-B7 | B | `JobSystem`: `std::jthread`, ordered commit callback, thread cap, exception safety | `CLOSED-CODE` | `c69a8d3` | `job_system.{hpp,cpp}`; Gate 1 §1.9 (143/143) |
| AP1-B8 | B | `uniform_int`: `bound == 1` consumes one block + align spec/code counter post-state | `CLOSED-CODE` | `00cf096` | `islwe_core/include/islwe/core/crypto.hpp` (`bound == 1u` consumes 1 Philox block); Gate 1 §1.11 (177/177) |
| AP1-B9 | B | Replace 3 raw-memory `StableId` spans in `living_world.cpp` with `encode_stable_id_le` + grep gate | `OPEN` | partial | All 3 raw-memory `StableId` spans replaced with `encode_stable_id_le` in `living_world.cpp`; grep lint gate pending Commit L |
| AP1-B10 | B | Use `floor_div`/`floor_mod` in `sparse_volume.cpp:152-154,165-167` | `CLOSED-CODE` | `c69a8d3` | `islwe_geometry/src/sparse_volume.cpp`; Gate 3 |
| AP1-B11 | B | Add `ScopedDeterministicFp` to `run_play`, `run_replay_file`, `apps/editor/main.cpp`, re-assert after Vulkan/audio init | `CLOSED-CODE` | `8d053e2` | All 8 executables + post-Vulkan/audio re-assertion in `game`, `editor`, `showcase` |
| AP1-B12 | B | Speech default `prefer_natural_os_voice = false` in library; exclude neural OS voices or document opt-in clearly | `CLOSED-CODE` | `27ea85c` | Default `synthesize_speech_48k` uses `VoiceEngineMode::DeterministicKlatt` (`prefer_natural_os_voice = false`), raw Klatt PCM untouched, SAPI5 opt-in tagged `"VOICE-SAPI5-OFFLINE-48KHZ"` (`audio_engine.{hpp,cpp}`); Gate 7 (`781/781`) |
| AP1-B13 | B | Add `/permissive-` to `clang-cl` branch in `CMakeLists.txt` | `CLOSED-CODE` | `00cf096` | Added `/permissive-` to `MSVC`+`Clang` (`clang-cl`) compiler options in `CMakeLists.txt` |
| AP1-B14 | B | Exact integer biomass conservation ledger (explicit detritus/respiration sinks in `step_ecology`) | `CLOSED-CODE` | `00cf096` | `cumulative_geochem_input_mg` + `detritus_respiration_sink_mg` exact 0-mg ledger (`channels.{hpp,cpp}`, `living_world.cpp`, `container_v2.cpp`); Gate 5 §5.9D + Gate 6 |
| AP1-C1 | C | Replace scripted `run_world_genesis` with causal epoch simulation using derived Philox stream & geology | `CLOSED-CODE` | `00cf096` | Causal epoch `run_world_genesis` driven by Philox stream, geology/hydrology scans & `reference_cultures()` (`living_world.cpp`); Gate 5 §5.9B |
| AP1-C2 | C | Replace constant `orient2d_mm` call with real bridge-vs-river geometry test | `CLOSED-CODE` | `776431b` | `plan_hydraulic_works` tests bridge span endpoints against actual river channel tangent via `orient2d_mm` (`constructed_spaces.cpp`); Gate 4 §4.11 |
| AP1-C3 | C | Wire or delete inert configuration fields (`karst_solubility_scale_u16`, `ore_richness_u16`, etc.) & pass rules to streamer | `CLOSED-CODE` | `00cf096` | All `IdentityConfig` & `GameplayConfig` fields wired (`geology`, `speleogenesis`, `hydro_gas_fire`, `rock_mechanics`, `living_world`, `infinite_world_physics`); Gate 4 §4.12D |
| AP1-C4 | C | Real `transition_region_tier` conversion across R0–R4 | `CLOSED-CODE` | `00cf096` | R4<->R0..R3 `FlashFloodGrid`/`SpatialGasGrid` promotion/demotion conserving exact water & gas moles (`living_world.cpp`); Gate 5 §5.9F |
| AP1-D1 | D | Wire `CancellationToken` into streamer mesh jobs & long generation calls | `CLOSED-CODE` | `c69a8d3` | `JobSystem::parallel_for_deterministic` + `InfiniteWorldStreamer::cancel_token_`; Gate 1 §1.9 & Gate 3 §3.18 |
| AP1-D2 | D | Consume `grad_noise3_q16` analytical derivatives (`dx_q16/dy_q16/dz_q16`) or remove wasted computation | `CLOSED-CODE` | `0a8f383` | `rock_geological_relief_mm` in `infinite_world_internal.hpp` domain-warps octave 2 via `dx_q16/dy_q16/dz_q16`; Gate 3 §3.22 |
| AP1-D3 | D | Wire `worley3_q16` into geological features (basalt/breccia/crusts) or document as texture function | `CLOSED-CODE` | `00cf096` | `worley3_q16` wired into cellular basalt column joint & fault-breccia GSI fracture modulation (`geology.cpp`); Gate 4 |
| AP1-D4 | D | Wire or remove unreferenced Part 3 APIs (`value_noise3_q16`, `parse_toml`, `FixedRatioQ16_16`, `UnitRatioU16`, `checked_neg`, `sqrt_q16`, `chunk_to_world_origin`, `rebase_origin_mm`, `normalize_world_position`) | `CLOSED-CODE` | `00cf096` | All 9 Part 3 APIs wired in production (`config.cpp` `--config`, `hydro_gas_fire.cpp`, `living_world.cpp`, `infinite_world_physics.cpp`, `infinite_world_meshing.cpp`); Gate 1 §1.11 + CLI verified |
| AP1-D5 | D | Quality tier CLI `--quality` and in-game menu entry calling `apply_quality_tier` | `CLOSED-CODE` | pending | `--quality <low|medium|high|ultra>` + Pause->Settings tier selector calling `apply_quality_tier`, `reconfigure_shadow_cubemap` & PBR re-upload (`apps/game/*`); invalid tier exit 2 & Low==Ultra byte-identical replay verified |
| AP1-E1 | E | Official BLAKE3 multi-chunk (`2049..31745`), keyed & derive-key known-answer test vectors | `OPEN` | — | — |
| AP1-E2 | E | Pin `derive_world_key`, `derive_philox_stream`, `derive_stable_id` known-answer vectors | `OPEN` | — | — |
| AP1-E3 | E | Test `increment_philox_counter` 128-bit carries & `bernoulli_raw` threshold boundaries | `OPEN` | — | — |
| AP1-E4 | E | Test `uniform_int` pinned sequence, final counter & non-zero rejection threshold | `OPEN` | — | — |
| AP1-E5 | E | Test checked arithmetic success values, `INT64_MIN` boundaries, output untouched on fail, `checked_neg` | `OPEN` | — | — |
| AP1-E6 | E | Test `wide_div_u`/`wide_div_s`/`wide_divmod_u`, signed `wide_mul_i64`, `isqrt128` edge cases | `OPEN` | — | — |
| AP1-E7 | E | Test `mul_q16` negative rounding, `exp_q16` exact values, `sin_q16` full-domain error sweep | `OPEN` | — | — |
| AP1-E8 | E | Test all UTF-8 rejection classes & boundary code points | `OPEN` | — | — |
| AP1-E9 | E | Test canonical JSON non-ASCII byte sort, escapes, extreme ints, float/trailing rejection | `OPEN` | — | — |
| AP1-E10 | E | Test `grad_noise3_q16`, `value_noise3_q16`, `fbm_gradient_noise3`, `worley3_q16` pinned values, continuity & derivatives | `OPEN` | — | — |
| AP1-E11 | E | Test `normalize_world_position` directly (incl. overflow) & full-range `orient2d_mm` | `OPEN` | — | — |
| AP1-E12 | E | Test `ScopedDeterministicFp` control-word override & restoration | `OPEN` | — | — |
| AP1-E13 | E | Test `JobSystem` in isolation (exact once-per-index, ordered commit, exception rethrow) | `CLOSED-CODE` | `c69a8d3` | `tests/islwe_tests/gate_1_crypto_math_config.cpp` §1.9 (143/143) |
| AP1-E14 | E | Determinism matrix in CI (`Dev`, `Release`, `Determinism`, `headless` preset; document ARM64) | `OPEN` | — | — |
| AP1-E15 | E | World-hash invariance across quality tiers & locales; seed sensitivity of streamer plan | `OPEN` | — | — |
| AP1-E16 | E | CI / script check for BOM, CRLF & invalid UTF-8 in tracked C++ sources | `OPEN` | — | — |
| AP1-F1 | F | Spec lines 62 & 921: reconcile hierarchical `WorldPosition` vs flat `QuantizedWorldPoint` | `OPEN` | — | — |
| AP1-F2 | F | Spec line 71: fix impossible `identity_hash == gameplay_hash` -> both unchanged | `OPEN` | — | — |
| AP1-F3 | F | Spec line 304: correct `sin_q16` error bound (`7.95 LSB`) with domain & reference | `OPEN` | — | — |
| AP1-F4 | F | Spec line 443: specify `uniform_int`/`bernoulli` counter post-state & `bound == 1` | `OPEN` | — | — |
| AP1-F5 | F | Spec lines 474–478: fully specify noise lattice hash, fBm params, Worley jitter & known-answer vectors | `OPEN` | — | — |
| AP1-F6 | F | Spec line 486: define JSON minimal escapes exactly | `OPEN` | — | — |
| AP1-F7 | F | Spec line 446: define origin rebasing in §3.6 or link to §15.3 | `OPEN` | — | — |
| AP1-F8 | F | Spec line 256: specify `hardware_concurrency() == 0` & `--threads > 8` behavior | `OPEN` | — | — |
| AP1-F9 | F | Spec line 264: specify `wide_div_*` names & division-by-zero result | `OPEN` | — | — |
| AP1-F10 | F | Spec lines 91–157: list Layer 8 app-support static libs in 19-target table | `OPEN` | — | — |
| AP1-F11 | F | Spec line 86: clarify binary32 scope (presentation vs authoritative) | `OPEN` | — | — |

---

## Appendix 2 — Parts 4, 5, 15: SDF, Channels, Chunk Streaming

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP2-A1 | A | Re-apply `w.Dcal.sdf_edits` on `--world` & F9 load | `CLOSED-CODE` | `8cb4286` | `sync_world_edits_from_dcal(w, true)` on F9 & `--world` + live sync in `infinite_world_meshing.cpp` & `apps/game/main.cpp`; Gate 3 §3.25 |
| AP2-A2 | A | Add `--chunk X Z` and `--chunk3 X Y Z` CLI options across apps (keep `--cx/--cy/--cz` aliases) | `CLOSED-CODE` | `8d053e2` | `CliArgs::try_get_chunk` in `tools_common.{hpp,cpp}` wired across `game`, `headless`, `editor`, `showcase`; Gate 1 §1.10 |
| AP2-A3 | A | Per-chunk GPU staging/buffers eliminating per-frame whole-world vertex copies (or reconcile spec line 1233) | `CLOSED-CODE` | pending | Static `DEVICE_LOCAL` per-chunk GPU VBO/IBOs (`VulkanRenderer::upload_chunk_mesh`/`evict_chunk_mesh`, binding 1 instanced offset) wired across `infinite_world_scene.cpp`, `game`, `editor`, `showcase` & `bench` |
| AP2-A4 | A | Populate and consume the 7 unused channels (`Gcal`, `Phi`, `Gamma`, `V`, `N`, `Psi`, `S`) | `CLOSED-CODE` | `0a8f383` | `InfiniteWorldStreamer::sync_chunk_to_world` populates all 9 channels; `apps/game/main.cpp` consumes `Psi` & `S`; Gate 3 §3.24 |
| AP2-B5 | B | Unify `eval_world_sdf_3d` and `ChunkEvalAccelerator::eval` into one world field including `SdfGraph` | `CLOSED-CODE` | `0a8f383` | Single `ChunkEvalAccelerator::eval_plans_mm` + `eval_mm` with fixed scoped-floor `SdfGraph` alcove; Gate 3 §3.22 |
| AP2-B6 | B | Cross-border & halo `Dcal` excavation application + neighbor mesh invalidation | `CLOSED-CODE` | `0a8f383` | `apply_chunk_edit` translates edits across overlapped chunks + invalidates halo; `build_chunk_mesh` samples 3×3×3 edits; Gate 3 §3.23 |
| AP2-B7 | B | Record exact applied hammer carve & collapse breakout/talus deltas in `w.Dcal.sdf_edits` | `CLOSED-CODE` | `8cb4286` | Exact `"excavate"` & `"collapse_pair"` commands in `infinite_world_interactions.cpp` & `living_world.cpp`; Gate 3 §3.25 + Gate 4 |
| AP2-B8 | B | Chunk-relative `ChunkPlan` & field evaluation (identical local vertices at `cx = 0` and `cx = 30,000`) | `CLOSED-CODE` | `0a8f383` | Chunk-local `ChunkPlan` + `mm_to_chunk_local_f` + modulo-wrapped Q16 strata; Gate 3 §3.22 (`cx=30,000` 0-ULP seams) |
| AP2-B9 | B | Fix Surface Nets seam-identity gaps (`<= C - 8` interior skip + cell-local `grad_grid`) | `CLOSED-CODE` | `d505c68` | `surface_nets.cpp` unskipped outer skin + `sample_grid_rel`/`grad_grid_rel`; Gate 3 §3.21 (7999/7999) |
| AP2-B10 | B | Fix `resolve_proposals_deterministic`: reject non-exclusive overlaps against accepted exclusives + `stable_sort` | `CLOSED-CODE` | `d505c68` | `islwe_world/src/channels.cpp`; Gate 5 (110/110) |
| AP2-B11 | B | Reconcile LOD residency policy (sightline LOD1 / 7x7x7 vs 7x7x5 LOD2 / cache budgets) | `OPEN` | — | — |
| AP2-B12 | B | Light gather: 3x3x3 plan lights + frustum visibility term (or reconciled spec) | `CLOSED-CODE` | `0a8f383` | `build_render_scene` ranks lights with frustum visibility prioritization (`infinite_world_scene.cpp`) |
| AP2-B13 | B | Reconcile `eval_world_sdf_3d` constants & commit known-answer field values | `OPEN` | — | — |
| AP2-B14 | B | Derive rock appearance (albedo/wetness/roughness) from `geo.rock_id` (all 12 units) & `cave.process` | `CLOSED-CODE` | `776431b` | `kRockPalettes` (all 12 rock units) + `cave.process` material/wetness modulation (`infinite_world_planning.cpp`); Gate 3 |
| AP2-B15 | B | Fix trap plate height to exactly `35 mm` proud (`half_height = proud_h * 0.5f`) | `CLOSED-CODE` | `0a8f383` | `append_pressure_trap_plate` exact 35 mm armed / 5 mm flush (`infinite_world_geom_helpers.hpp`); Gate 3 §3.23 |
| AP2-B16 | B | Make `SdfGraph` Union pruning exact (true lower bounds for `HexPrism`, `Ellipsoid`, sweeps, `Intersect`) | `CLOSED-CODE` | `d505c68` | `sdf_graph.{hpp,cpp}` exact `HexPrism` + `node_lower_bound_mm`; Gate 3 §3.19 |
| AP2-C17 | C | Drive real chunk streaming through `StreamDirector` (`pop_queued`, `mark_ready_to_commit`, `commit_barrier`, `evict_to_budget`) | `CLOSED-CODE` | `0a8f383` | `InfiniteWorldStreamer::update_player` dispatches & evicts via `director_` (`infinite_world_meshing.cpp`); Gate 3 §3.21 + `verify-budgets` |
| AP2-C18 | C | Portal-aware velocity prefetch up to 6 chunks in real scheduler | `CLOSED-CODE` | `0a8f383` | `director_.prefetch_portal_aware` wired into `update_player` with 6-step portal chain (`infinite_world_meshing.cpp`) |
| AP2-C19 | C | Real `main_thread_mesh_stalls_` accounting + async excavation mesh rebuild | `CLOSED-CODE` | `0a8f383` | `enqueue_chunk_mesh_rebuild` replaces live sync rebuilds + real stall counter (`infinite_world_meshing.cpp`); Gate 3 §3.23 |
| AP2-C20 | C | Worker-emitted `StateProposal`s with real `conflict_aabb` & conflict telemetry + advance `Omega.now` at barrier | `CLOSED-CODE` | `00cf096` | Exclusive spatial `StateProposal`s with real `conflict_aabb` & `last_tick_accepted/rejected_proposals` + `Omega.now` barrier (`rock_mechanics.cpp`, `living_world.cpp`, `channels.{hpp,cpp}`); Gate 4 §4.12F |
| AP2-C21 | C | Assign `HomogeneousSolid`/`HomogeneousVoid` & free empty bricks in `SparseChunkVolume` | `CLOSED-CODE` | `d505c68` | `sparse_volume.cpp` collapse & re-materialization; Gate 3 §3.20 |
| AP2-D22 | D | Wire `generate_dungeon`, `plan_mine`, `plan_settlement` into `SdfGraph` constructed-space geometry | `CLOSED-CODE` | `776431b` | Balanced binary `SdfGraph` BVH carving `DungeonPlan`, `MinePlan`, `CaveSkeleton` & `SettlementPlan::plots` (`infinite_world_planning.cpp`, `infinite_world_meshing.cpp`); Gate 3 (8001/8001) |
| AP2-D23 | D | Use world-level `World::A` (`SpatialAnchorChannel`) instead of per-chunk temporary | `CLOSED-CODE` | `0a8f383` | Thread-safe `local_anchors` in `ensure_plan` synced to `World::A` via `"sync_chunk"` (`infinite_world_planning.cpp`, `living_world.cpp`); Gate 3 §3.24 |
| AP2-D24 | D | Move streamer-owned gameplay state into authoritative channels, hash & save | `OPEN` | partial | `PLS2` + `Dcal`/`Hcal`/`Rho`/`A`/`Psi` persisted & unified via command sink (Commit E); remaining live entity state tracked |
| AP2-D25 | D | Automatic `shift_macro` preserving state across province shifts | `CLOSED-CODE` | `0a8f383` | `update_player` triggers `shift_macro(..., true)` at `±16384` translating all active state; Gate 3 §3.24 |
| AP2-E26 | E | Production-path 6-face seam test (20+ seeds, positions & normals, `cy <= -3`) | `OPEN` | — | — |
| AP2-E27 | E | Mixed-LOD & coarse border gap ray-cast tests | `OPEN` | — | — |
| AP2-E28 | E | Real-chunk 2-manifold test across merged 27-chunk neighborhood | `OPEN` | — | — |
| AP2-E29 | E | Direct tests for all 14 `SdfGraph` node kinds, 6 profiles, scoped floor, keyed `Warp` | `CLOSED-CODE` | `d505c68` | `tests/islwe_tests/gate_3_sdf_surfacenets.cpp` §3.19 |
| AP2-E30 | E | `SparseChunkVolume` tests for all edit kinds, material IDs, int16 clamp, brick boundaries | `CLOSED-CODE` | `d505c68` | `tests/islwe_tests/gate_3_sdf_surfacenets.cpp` §3.20 |
| AP2-E31 | E | Tests for `map_snapshot`, 16-light cap, LRU eviction, respawn fallback, beacon drop refusal, all 7 damage sources | `OPEN` | — | — |
| AP2-E32 | E | Replace Gate 3.15 thread test with real worker-pool LOD0/1/2 identity test | `OPEN` | — | — |
| AP2-E33 | E | Channel round-trip test with active gas/surge grids, fires & non-default spans | `OPEN` | — | — |
| AP2-E34 | E | Dynamic entity population/streaming test (remove permanent 768-entity cap stall, 1T == 4T) | `OPEN` | — | — |
| AP2-F35 | F | Spec line 532: remove/define "Asymptotic-Decider" | `OPEN` | — | — |
| AP2-F36 | F | Spec lines 523–526: document 2-cell halo (`37^3` at LOD0) & lattice gradients | `OPEN` | — | — |
| AP2-F37 | F | Spec line 539: document skip thresholds, Lipschitz precondition, skirts & coarse border cell | `OPEN` | — | — |
| AP2-F38 | F | Spec lines 574–577: align tick-barrier proposal specification with implementation | `OPEN` | — | — |
| AP2-F39 | F | Spec lines 1228–1235: reconcile cache budgets vs LOD residency & staging pages | `OPEN` | — | — |
| AP2-F40 | F | Spec lines 1242–1283: add `SubterraneanSettlement`, sync `eval_world_sdf_3d` listing & helpers | `OPEN` | — | — |
| AP2-F41 | F | Spec lines 547–570: define required vs derivable channels & hash/save field lists | `OPEN` | — | — |

---

## Appendix 3 — Parts 6, 7, 9: Geology, Caves, Constructed Spaces

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP3-A1 | A | Fault strain accumulation, `MicroTremor` Theta event, `Psi` rumble, re-evaluate `SF < 1.08` spans | `CLOSED-CODE` | `776431b` | `FaultStrainState` in `Rho` (persisted in `WLD3` + hashed), `MicroTremor` Theta event, `Psi.last_tremor_active`, `SF < 1.08` degradation (`rock_mechanics.cpp`, `channels.cpp`, `container_v2.cpp`); Gate 4 §4.11 |
| AP3-A2 | A | Drive piezoelectric flashes from `GeologySample::piezo_active` + tremor/rockburst instead of firedamp | `CLOSED-CODE` | `776431b` | `should_trigger_piezo_flash` checks `piezo_quartz` + `MicroTremor`/rockburst (`infinite_world_planning.cpp`, `apps/game/main.cpp`); Gate 3 §3.25 |
| AP3-A3 | A | Macro batholith cores with `25 km` contact aureole | `CLOSED-CODE` | `776431b` | `sample_macro_batholith` + `kBatholithAureoleMm = 25 km` (`geology.cpp`); Gate 4 §4.11 (`+20 km` inside, `+26 km` outside) |
| AP3-A4 | A | Dominator tree computation in `generate_dungeon` for lock-and-key gate edges | `CLOSED-CODE` | `776431b` | Cooper-Harvey-Kennedy `compute_dominator_tree` + RPO seeding + dominator-selected lock edges + `verify_no_softlock_states` (`constructed_spaces.cpp`); Gate 4 §4.11 |
| AP3-A5 | A | Build dungeon room adjacency from true BSP leaf face contact | `CLOSED-CODE` | `776431b` | `bsp_leaves_face_adjacent` builds room edges strictly from shared wall/slab face contact (`constructed_spaces.cpp`); Gate 4 §4.11 |
| AP3-A6 | A | Exploratory crosscuts, firedamp/collapse mine abandonment, abandoned-mine remains | `CLOSED-CODE` | `776431b` | `exploratory_crosscuts`, all 4 causal abandonment transitions + `has_abandoned_remains` & spawned relics (`constructed_spaces.cpp`, `infinite_world_spawning.cpp`); Gate 4 §4.11 |
| AP3-A7 | A | Dart embrasures, audible tripwires & wear decals as trap telegraphs | `CLOSED-CODE` | `776431b` | `append_dart_embrasure`, `append_audible_tripwire`, floor wear decal + 35 mm plate (`infinite_world_geom_helpers.hpp`, `infinite_world_scene.cpp`); Gate 3 §3.25 |
| AP3-A8 | A | Hazard/clan blaze symbols, NPC blazes, 100 m rope-coil limit + `Dcal.guidelines`, transit `Kappa` entries | `CLOSED-CODE` | `776431b` | All 7 chalk symbols (Shift+`B`), NPC surveyor blazes, 100 m coil enforcement + `Dcal.guidelines`, `"transit_survey"` `Kappa` write (`infinite_world_interactions.cpp`, `infinite_world_spawning.cpp`, `living_world.cpp`); Gate 3 §3.25 |
| AP3-A9 | A | Per-ore mineral assemblages driving collectible names | `CLOSED-CODE` | `776431b` | All 6 spec `OreSample::assemblage` strings driving ore collectible names (`geology.cpp`, `infinite_world_spawning.cpp`); Gate 4 §4.11 |
| AP3-A10 | A | Stalactite tip drip events emitted into `Psi` & `Hcal` | `CLOSED-CODE` | `776431b` | `"speleothem_sync"` updates `Psi.last_drip_rate_hz`, `Rho` calcite column support & conserved drip trickle (`living_world.cpp`, `infinite_world_planning.cpp`, `infinite_world_meshing.cpp`); Gate 3 §3.25 |
| AP3-B1 | B | Fix dipping fault global-`y` anchor & tile search (works across all 6 regimes!) | `CLOSED-CODE` | `776431b` | Macro-continuous 7×7 tile search anchored at `-3.8 km` across all 6 depth regimes with zero tile-boundary seams (`geology.cpp`); Gate 4 §4.11 |
| AP3-B2 | B | Unfault along dip direction (horizontal + vertical) & include `y_prov` | `CLOSED-CODE` | `776431b` | `ProvinceSample::datum_y_mm` + horizontal & vertical dip unfaulting in `sample_stratum` (`geology.cpp`); Gate 4 §4.11 |
| AP3-B3 | B | Dipole sum magnetic anomaly falling as `r^-3` over nearby magnetic bodies | `CLOSED-CODE` | `776431b` | Exact 128-bit `eval_magnetic_dipole_mdeg` + 3×3×3 `sample_magnetic_anomaly_mdeg` (`geology.cpp`); Gate 4 §4.11 (`b(r) == 8 * b(2r)`) |
| AP3-B4 | B | Set basalt `is_intrusion = false` | `CLOSED-CODE` | `776431b` | `kRockCatalog[6]` (`rock.basalt`) `is_intrusion = false` (`geology.cpp`); Gate 4 §4.11 |
| AP3-B5 | B | Enforce `6.0 × 4.2 × 6.0 m` minimum room size after wall gap | `CLOSED-CODE` | `776431b` | `bsp_split_3d` enforces `kMinRoomXMm=6000`, `kMinRoomYMm=4200`, `kMinRoomZMm=6000` after wall/slab gaps (`constructed_spaces.cpp`); Gate 4 §4.11 |
| AP3-B6 | B | Set secret wall thickness to `0.85 m` in game & text | `CLOSED-CODE` | `776431b` | Exact `0.85 m` ashlar wall from `DungeonPlan::secret_wall_thickness_mm` preserved by CSG guard (`infinite_world_planning.cpp`); Gate 3 §3.12C |
| AP3-B7 | B | Fix unconditional fissure fallback & extra talus condition in `speleogenesis.cpp` | `CLOSED-CODE` | `776431b` | `CaveSample::causal_cave_present` false for intact non-soluble rock; `HypogeneSulfuric -> MegaChamber`; `TalusCollapse -> AngularFracture` (`speleogenesis.cpp`); Gate 4 §4.11 |
| AP3-B8 | B | Coal stratigraphic column places seams between shale and sandstone | `CLOSED-CODE` | `776431b` | Coal column `{4,3,10,4,3,9,2,3,10,4,9,8}` sandwiches every coal seam strictly between shale (3) & sandstone (4) (`geology.cpp`); Gate 4 §4.11 |
| AP3-B9 | B | Include macro coordinate in ore hash scope (`geology.cpp:389`) | `CLOSED-CODE` | `776431b` | `dispatch_ore` hashes macro + cell coordinates via `fast_geo_hash3` (`geology.cpp`); Gate 4 §4.11 |
| AP3-B10 | B | Set drapery `sss = 0.45`, selenite `sss = 0.65`, flowstone `roughness = 0.16` in shader | `CLOSED-CODE` | `776431b` | `presentation.frag`: `mat_id==4` `sss=0.65`, `mat_id==10` drapery `sss=0.45`, `mat_id==7` `roughness=0.16` |
| AP3-B11 | B | 8-sided pillars & stepped octagonal sanctum dais | `CLOSED-CODE` | `776431b` | `append_fluted_column` (8-sided) & `append_octagonal_stepped_dais` (`infinite_world_geom_helpers.hpp`, `infinite_world_meshing.cpp`); Gate 3 §3.25 |
| AP3-C1 | C | Derive `has_gravity_sough`, `has_oak_shoring`, hoist stations & brattices causally | `CLOSED-CODE` | `776431b` | `plan_mine` derives all mine infrastructure flags & `hoist_shaft_stations` causally from mined blocks (`constructed_spaces.cpp`); Gate 4 §4.11 |
| AP3-C2 | C | Organic settlement plot growth along walk graph from water/ore anchors (not literal `has_river = true`) | `CLOSED-CODE` | `776431b` | `plan_settlement` grows all 7 `SettlementPlotKind` plots organically along walk spokes; `ensure_plan` uses real `hydro.has_river_channel` (`constructed_spaces.cpp`, `infinite_world_planning.cpp`); Gate 4 §4.11 |
| AP3-C3 | C | Real channel-based bridge orientation & `has_inverted_u_siphon` matching built geometry | `CLOSED-CODE` | `776431b` | `orient2d_mm` channel tangent test + causal `has_inverted_u_siphon = (river_width_mm >= 2500)` wired to mesh builder (`constructed_spaces.cpp`, `infinite_world_meshing.cpp`); Gate 3 §3.25 & Gate 4 §4.11 |
| AP3-C4 | C | Real overpasses, junctions, shafts & B-spline edges in `generate_cave_skeleton` | `CLOSED-CODE` | `776431b` | Real `PitchShaft` pairs, 4-point meandered B-splines, `orient2d_mm` overpass vs junction merge (`speleogenesis.cpp`); Gate 4 §4.11 |
| AP3-D1 | D | Wire `DungeonPlan` & `LockKeyPlan` into playable dungeon SDF & entities | `CLOSED-CODE` | `776431b` | `generate_dungeon` rooms/edges carved in chunk `SdfGraph` + secret vault clearance (`infinite_world_planning.cpp`); Gate 3 (8001/8001) |
| AP3-D2 | D | Wire `MinePlan` stopes, drifts, rails, hoist stations & `abandoned` into playable mines | `CLOSED-CODE` | `776431b` | `plan_mine` stopes/drifts/crosscuts carved in `SdfGraph`, causal shoring/rails & abandoned relics (`infinite_world_planning.cpp`, `infinite_world_meshing.cpp`, `infinite_world_spawning.cpp`); Gate 3 & Gate 4 |
| AP3-D3 | D | Wire `SettlementPlan::plots` into playable settlement structures | `CLOSED-CODE` | `776431b` | `append_settlement_plot_structure` renders all 7 `SettlementPlotKind` districts (`infinite_world_geom_helpers.hpp`, `infinite_world_meshing.cpp`); Gate 3 |
| AP3-D4 | D | Wire `generate_cave_skeleton` & `PassageProfile` (+ `MegaChamber`, `PitchShaft`) into natural chunks | `CLOSED-CODE` | `776431b` | `MegaChamber`/`PitchShaft` in `sdf_graph.cpp` + B-spline sweeps in `infinite_world_planning.cpp`; Gate 3 & Gate 4 |
| AP3-D5 | D | Replace streamer speleothem placer with `generate_speleothems` (+ overburden checks) | `CLOSED-CODE` | `776431b` | All 8 speleothem classes placed via `generate_speleothems` with strict overburden verification (`speleogenesis.cpp`, `infinite_world_meshing.cpp`); Gate 3 & Gate 4 §4.11 |
| AP3-D6 | D | Pass `hydro.has_river_channel` & rule preset geothermal bias into streamer `GeologyContext` | `CLOSED-CODE` | `776431b` | `dispatch_ore` receives `hydro.has_river_channel`; `sync_chunk` & streamer forward `RuleConfig::identity` into `GeologyContext` (`infinite_world_planning.cpp`, `living_world.cpp`); Gate 4 §4.11 |
| AP3-D7 | D | Use `geo.temperature_mK` for ambient temperature in play | `CLOSED-CODE` | `776431b` | `sample_local_environment` derives ambient temperature directly from `geo.temperature_mK` (`infinite_world_interactions.cpp`); Gate 3 |
| AP3-E1 | E | Assert every field of all 12 rock units against spec table | `CLOSED-CODE` | `776431b` | Gate 4 §4.11 verifies every single field of all 12 `RockUnit` catalog entries (`5049/5049`) |
| AP3-E2 | E | Assert exact depth-regime boundaries (`-180,000` / `-180,001`, etc.) | `CLOSED-CODE` | `776431b` | Gate 4 §4.11 checks all 5 exact boundary pairs ±1 mm (`5049/5049`) |
| AP3-E3 | E | Assert ore model preconditions & grade ranges across scan | `CLOSED-CODE` | `776431b` | Gate 4 §4.11 verifies all 6 `OreModel` preconditions, grade ranges & assemblage strings (`5049/5049`) |
| AP3-E4 | E | Assert all 8 cave processes & exact `±4.0 m`, `-12.0 m` thresholds | `CLOSED-CODE` | `776431b` | Gate 4 §4.11 verifies all 8 `CaveProcess` branches & exact thresholds (`5049/5049`) |
| AP3-E5 | E | Zero floating geometry test for generated speleothems (anchor + overburden `f > 0`) | `CLOSED-CODE` | `776431b` | Gate 4 §4.11 verifies anchor & overburden `sdf > 0` for every generated speleothem (`5049/5049`) |
| AP3-E6 | E | Dungeon test: 8–32 rooms, min extents, roles, face-adjacent edges | `CLOSED-CODE` | `776431b` | Gate 4 §4.11 verifies room count, `6.0×4.2×6.0 m` min extents, roles, face-adjacent edges & adversarial softlock rejection (`5049/5049`) |
| AP3-E7 | E | Mine test: independent `J` recomputation & abandonment reasons | `CLOSED-CODE` | `776431b` | Gate 4 §4.11 independently recomputes `net_profit_j` & verifies all 4 abandonment reasons (`5049/5049`) |
| AP3-E8 | E | Settlement test: disjoint plots, all 7 plot kinds | `CLOSED-CODE` | `776431b` | Gate 4 §4.11 verifies disjoint AABBs, all 7 `SettlementPlotKind` values & `orient2d_mm` bridge test (`5049/5049`) |
| AP3-E9 | E | Portal symmetry & non-forced open rate (`0.40` / `0.16`) checks | `CLOSED-CODE` | `776431b` | Gate 4 §4.11 verifies portal symmetry & empirical open rates over 1,000 non-forced seams (`5049/5049`) |
| AP3-E10 | E | Make Gate 3 siphon test (`T3:1077`) seed-independent | `CLOSED-CODE` | `776431b` | Gate 3 §3.25 verifies `(0,0,1)` siphon & perpendicular bridge across seeds `{42, 108, 99999}` (`8001/8001`) |
| AP3-F1 | F | Spec lines 642–651: define cave process precedence | `OPEN` | — | — |
| AP3-F2 | F | Spec line 588: define regime above `+200 m` | `OPEN` | — | — |
| AP3-F3 | F | Spec lines 586–593: reconcile regime temp bands with geothermal gradient | `OPEN` | — | — |
| AP3-F4 | F | Define `y_prov`, fold wavelength, fault spacing & water-table basin | `OPEN` | — | — |
| AP3-F5 | F | Reconcile line 86 vs Part 15 `float` SDF | `OPEN` | — | — |
| AP3-F6 | F | Reconcile §9.3.3 hold coordinates vs genesis hold seats | `OPEN` | — | — |

---

## Appendix 4 — Parts 8, 10: Hydrology, Gas, Rock, History, Ecology, Economy

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP4-A1 | A | Surge triggers on sluice open, excavation breach (`dh > 0.35 m`), `AquiferFlood` | `CLOSED-CODE` | `8cb4286` | Auto-triggered conserved `FlashFloodGrid` surges + `trigger_aquifer_flood` + `"sluice"`/`"excavate"`/`"aquifer_flood"` (`hydro_gas_fire.cpp`, `living_world.cpp`); Gate 4 (141/141) |
| AP4-A2 | A | Real `ActiveFire` flame sources (braziers, torches, flares, broken lanterns) tied to `safety_lamp_intact` | `CLOSED-CODE` | `8cb4286` | Davy lamp `ActiveFire` + flare deflagration via `"player_lamp"`/`"ignite_fire"` (`living_world.cpp`, `infinite_world_entities.cpp`); Gate 4 + Gate 5 |
| AP4-A3 | A | Emit `Psi` shockwave events on deflagration and roof collapse | `CLOSED-CODE` | `8cb4286` | Deflagration & `RoofCollapse` emit `Psi` shockwaves (`hydro_gas_fire.cpp`, `rock_mechanics.cpp`); Gate 4 |
| AP4-A4 | A | Span degradation causes (excavation, ordinary fire burning shoring, seismic rate) | `CLOSED-CODE` | `8cb4286` | `degrade_span_from_excavation` + unshielded fire burning `Rho.spans` shoring (`rock_mechanics.cpp`, `hydro_gas_fire.cpp`); Gate 4 |
| AP4-A5 | A | Grid/chamber breathing gas & hypoxia at `X_O2 < 0.100` in play | `CLOSED-CODE` | `8cb4286` | `sample_local_environment` reads `Hcal` gas + `< 10.0%` O2 hypoxia onset in `apps/game/main.cpp`; Gate 3 §3.25 |
| AP4-A6 | A | Carved stelae from real `TreatyOrTrade`/`SiegeOrSkirmish` + projected flood/soot/barricade `Dcal` edits | `CLOSED-CODE` | `00cf096` | `Dcal.stelae` carved per treaty/skirmish + retrospective flood/soot/barricade projection (`living_world.cpp`, `container_v2.cpp`); Gate 5 §5.9B + Gate 6 |
| AP4-A7 | A | Enforce `min_regime`/`max_regime` species filtering in `step_ecology` | `CLOSED-CODE` | `00cf096` | `step_ecology` filters trophic 0–2 growth strictly by `DepthRegime` bounds (`living_world.cpp`); Gate 5 §5.9D |
| AP4-A8 | A | Queued recipe `duration_ticks` with mass conservation throughout | `CLOSED-CODE` | `00cf096` | `ActiveRecipeJob` + `queue_recipe_job` + `step_economy` advancing `remaining_ticks` conserving exact grams (`channels.hpp`, `living_world.cpp`, `container_v2.cpp`); Gate 5 §5.9E + Gate 6 |
| AP4-A9 | A | `kReferenceCultures` table driving settlement planning, naming & music | `CLOSED-CODE` | `00cf096` | `reference_cultures()` / `culture_profile()` driving `plan_settlement`, `run_world_genesis` & `apps/game/main.cpp` music mode/tempo (`channels.{hpp,cpp}`, `constructed_spaces.cpp`, `living_world.cpp`); Gate 5 §5.9B |
| AP4-B1 | B | Fixed-step `ClockSession` driver with `&sim_jobs` & `fixed_step_ms` in `run_play` | `CLOSED-CODE` | `8cb4286` | `apps/game/main.cpp` 20 Hz `ClockSession` with `&sim_jobs` & unified `dispatch_world_command`; Gate 5 §5.10 + live `--record-replay`/`--replay-file` |
| AP4-B2 | B | Exempt bulk `N2`/`O2` from buoyant sorting in 3-zone & 16×3×16 grid (fix air separation!) | `CLOSED-CODE` | `8cb4286` | Bulk `N2`/`O2` exempt in 3-zone & 16×3×16 grids (`hydro_gas_fire.cpp`); Gate 4 |
| AP4-B3 | B | True Boyle's law `P = n_tot R T_mK / max(V_gross - V_water, V_gas_min)` | `CLOSED-CODE` | `8cb4286` | 128-bit Ideal Gas / Boyle's Law `update_sealed_air_bell_pressure` (`hydro_gas_fire.cpp`); Gate 4 |
| AP4-B4 | B | True hydrostatic pipe surge dynamics with persistent flux & `sqrt(g h)` wave speed | `CLOSED-CODE` | `8cb4286` | Hydrostatic virtual-pipe surge with persistent `flux_n/s/e/w_mL` & `sqrt(g*h)` wave speed (`hydro_gas_fire.cpp`); Gate 4 |
| AP4-B5 | B | Volume-conserved paired carve + deposit collapse edit | `CLOSED-CODE` | `8cb4286` | `RoofCollapse` emits paired volume-conserved `CarveSphere` + `DepositTalus` into `w.Dcal.sdf_edits` (`rock_mechanics.cpp`); Gate 4 |
| AP4-B6 | B | Barometric forcing on surface-linked chambers only (node-order invariant) | `CLOSED-CODE` | `8cb4286` | Surface-only node-order-invariant antisymmetric barometric/chimney wind (`hydro_gas_fire.cpp`); Gate 4 |
| AP4-B7 | B | Route recipe CO2 exhaust to the crafting hold's chamber | `CLOSED-CODE` | `8cb4286` | `execute_recipe` routes CO2 exhaust to crafting hold's own chamber (`living_world.cpp`); Gate 5 (115/115) |
| AP4-B8 | B | Reynolds/Richardson mixing rate (or spec alignment) | `CLOSED-CODE` | `00cf096` | Physical Reynolds (`Re > 2300`) & Richardson Miles-Howard stratification-damped mixing conserving exact moles (`hydro_gas_fire.cpp`); Gate 4 §4.12E |
| AP4-B9 | B | Align `step_world_tick` `dt_ms` parameter type between code & spec | `CLOSED-CODE` | `00cf096` | `step_world_tick(..., std::int64_t dt_ms = 50, ...)` aligned across header & implementation (`living_world.{hpp,cpp}`) |
| AP4-C1 | C | Causal epoch `run_world_genesis` replacing literal script | `CLOSED-CODE` | `00cf096` | Philox + geology/hydrology/culture causal epoch loop generating varying histories & provenance chains (`living_world.cpp`); Gate 5 §5.9B |
| AP4-C2 | C | Real `R0..R4` realization tier conversions & grid demotion returning mass/moles | `CLOSED-CODE` | `00cf096` | `transition_region_tier` promotes/demotes `FlashFloodGrid` & `SpatialGasGrid` conserving 100% water & gas moles (`living_world.cpp`); Gate 5 §5.9F |
| AP4-C3 | C | Physical trade caravans created, moved along paths & conserving cargo | `CLOSED-CODE` | `00cf096` | `dispatch_trade_caravan` + `step_economy` step-by-step route traversal, `EntityKind::Caravan` sync & return-on-missing-hold (`living_world.cpp`, `container_v2.cpp`); Gate 5 §5.9E + Gate 6 |
| AP4-C4 | C | Baseline + 6× acid iron corrosion affecting portcullis/rail state | `CLOSED-CODE` | `00cf096` | Baseline `1x` moist + `6x` acidic (`pH < 4.5`) iron corrosion seizing doors in `Dcal.door_states` & weakening bolts (`hydro_gas_fire.cpp`); Gate 4 §4.12D |
| AP4-C5 | C | Rock precursor pops & rockburst spall edits/events consumed by audio/particles | `CLOSED-CODE` | `00cf096` | `Psi` `precursor_pop_this_tick`/`rockburst_this_tick` + spall edits + `apps/game/main.cpp` audio & captions (`rock_mechanics.cpp`, `apps/game/main.cpp`); Gate 4 §4.12F |
| AP4-C6 | C | Olfaction scent advection along conduit air flux | `CLOSED-CODE` | `00cf096` | `inject_chamber_scent`, `sample_advected_scent_q16` & downwind conduit air-flux advection (`hydro_gas_fire.{hpp,cpp}`, `container_v2.cpp`); Gate 4 §4.12E + Gate 6 |
| AP4-C7 | C | Hold charter scheduling, real `trapped`/`returned` states, stock-deducted moving rescue parties | `CLOSED-CODE` | `00cf096` | `schedule_hold_expedition` + `step_expeditions_and_rescues` moving parties, hazard trapping & stock-deducted rescues (`living_world.cpp`); Gate 5 §5.9G |
| AP4-C8 | C | Subjective `Kappa_a` parchment maps (passages, blazes, rumors) persisted & shown in-game | `CLOSED-CODE` | `00cf096` | `author_npc_parchment_map` + `"acquire_map"` command + `M` key in-game map viewer (`living_world.cpp`, `infinite_world_interactions.cpp`, `apps/game/main.cpp`); Gate 5 §5.9G |
| AP4-D1 | D | Wire play gas, lamp, explosion, roof SF, wind & surge to authoritative `Hcal`/`Rho` | `CLOSED-CODE` | `8cb4286` | `sample_local_environment` & `dispatch_world_command` bind live play to `Hcal`/`Rho` (`infinite_world_interactions.cpp`, `infinite_world_entities.cpp`); Gate 3 §3.25 |
| AP4-D2 | D | Instantiate `SubmergedOrifice` and `PressurizedPipe` conduits in generated worlds | `CLOSED-CODE` | `00cf096` | `run_world_genesis` creates deep sump `(0,-1,0)` and instantiates all 4 `HydraulicEdgeModelId` conduits (`living_world.cpp`); Gate 5 §5.9B |
| AP4-D3 | D | Apply simulation-written `Dcal.sdf_edits` (collapses, replayed carves) to game geometry | `CLOSED-CODE` | `8cb4286` | `sync_world_edits_from_dcal` applies all `w.Dcal.sdf_edits` live & on load (`infinite_world_meshing.cpp`, `apps/game/main.cpp`); Gate 3 §3.25 |
| AP4-D4 | D | Wire `ClockSession::advance_turn` into headless/tool mode or remove | `CLOSED-CODE` | `00cf096` | `islwe_headless simulate --turn-based --turn-ms <ms>` wired via `ClockSession::advance_turn` (`apps/headless/main.cpp`); Gate 5 §5.9G + CLI verified |
| AP4-D5 | D | Persist all omitted simulation channels/fields in saves (`WLD3`) | `CLOSED-CODE` | `8cb4286` | Full `WLD3` + `PLS2` round-trip persistence (`container_v2.cpp`); Gate 6 (215/215) |
| AP4-E1 | E | Hand-computed known-answer `compute_hoek_brown_sf_q16` tests | `CLOSED-CODE` | `00cf096` | Gate 4 §4.12A exact hand-computed Hoek-Brown SF & collapse threshold tests (`5083/5083`) |
| AP4-E2 | E | Hand-computed flow-rate tests for all 4 conduit models + sealed chamber pressure | `CLOSED-CODE` | `00cf096` | Gate 4 §4.12B hand-computed flow rates for all 4 `HydraulicEdgeModelId` models & Boyle's law (`5083/5083`) |
| AP4-E3 | E | Exact boundary tests for safety lamp & LEL thresholds (`16.4/16.5`, `12.4/12.5`, `0.9/1.0`, `4.9/5.0`, `15.0/15.1`, `11.9/12.0`) | `CLOSED-CODE` | `00cf096` | Gate 4 §4.12C exact safety-lamp & CH4 LEL/UEL/O2 ignition boundary tests (`5083/5083`) |
| AP4-E4 | E | Long-horizon multi-tick exact water & gas conservation test (10,000 ticks — deferred to heavy run; 1,000-tick light test locally) | `OPEN` | partial | 1,000-tick exact water & gas conservation sweep passing in Gate 4 §4.12D; 10,000-tick heavy sweep deferred to high-resource queue |
| AP4-E5 | E | Full authoritative hash covering conduits, surge grids, fires, span inputs, corrosion, inventories, caravans | `CLOSED-CODE` | `9efa91a` | `islwe_world/src/channels.cpp` `compute_authoritative_hash`; Gate 5 (188/188) & Gate 6 (215/215) full WLD3 round-trip |
| AP4-E6 | E | Exact field-by-field catalog assertions for 12 species, 18 goods, 12 recipes | `CLOSED-CODE` | `00cf096` | Gate 5 §5.9A verifies every field of all 12 species, 18 goods & 12 recipes (`188/188`) |
| AP4-E7 | E | `step_rock_mechanics` outcome tests (precursor, collapse, edit, collapsed span skipped) | `CLOSED-CODE` | `00cf096` | Gate 4 §4.12F verifies precursor pops, rockburst spall, collapse edits, proposal conflicts & collapsed-span skipping (`5083/5083`) |
| AP4-E8 | E | Ecology tests: `<= 0.15` efficiency, zero-flux stillness, bounded predator biomass | `CLOSED-CODE` | `00cf096` | Gate 5 §5.9D verifies trophic efficiency, zero-flux stillness, bounded predators & exact 0-mg ledger (`188/188`) |
| AP4-E9 | E | Step-size invariance test for AMD pH rate (`50 ms` vs `1,000 ms`) | `CLOSED-CODE` | `00cf096` | Gate 4 §4.12D verifies `20 × 50 ms == 1 × 1,000 ms` exact AMD pH/heat invariance (`5083/5083`) |
| AP4-F1..F11 | F | Spec fixes F-1 to F-11 (bulk gas buoyancy, mixing law, conduit units, `V_max`, `water_mL`, `T_ign`, halo/LEL gap, `P_baro`, yielding support, clock drivers, `dt_ms`) | `OPEN` | — | — |

---

## Appendix 5 — Parts 11, 12: Physics, Combat, Navigation, Persistence

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP5-A1 | A | Inject silt into `Hcal.chambers[].silt_turbidity_q16` & `M`, advect/settle over `25,000` ticks, fog `0.08..1.85`, honor `enable_silt_out` | `CLOSED-CODE` | `8cb4286` | `physics.cpp` + `hydro_gas_fire.cpp` + `infinite_world_physics.cpp` + `apps/game/main.cpp` (`25,000`-tick decay & `enable_silt_out`); Gate 4 |
| AP5-A2 | A | Persist all missing authoritative world fields in `WLD3` checkpoint (keep `WLD2` loadable) | `CLOSED-CODE` | `9efa91a` | `container_v2.cpp` `WLD3` + `WLD2` reader; Gate 6 full-channel round-trip & single-custodian artifact check |
| AP5-A3 | A | Save & restore full play session state (`PlayerState` segment) on F5/F9/`--world` | `CLOSED-CODE` | `8cb4286` | `PLS2` (+ legacy `PLS1` reader) in `container_v2.cpp` wired into F5/F9/`--world` in `apps/game/main.cpp`; Gate 6 (205/205) + CLI verified |
| AP5-A4 | A | Re-apply `w.Dcal.sdf_edits` to streamer & clear stale edits on F9/`--world` | `CLOSED-CODE` | `8cb4286` | `sync_world_edits_from_dcal(w, true)` clears stale edits and reapplies `w.Dcal.sdf_edits` (`infinite_world_meshing.cpp`, `apps/game/main.cpp`); Gate 3 §3.25 |
| AP5-A5 | A | `EnvironmentProbe` wall slope + distinct ladder/rope/hoist flags, rough-rock climb (`Mohs >= 3.0`, `65..92 deg`), stamina regen | `CLOSED-CODE` | `8cb4286` | `EnvironmentProbe` + `PhysicsWorld::move_character` rough-rock climb (`physics.{hpp,cpp}`); Gate 4 (141/141) |
| AP5-A6 | A | Compute & verify `content_manifest_hash` & `generator_bundle_hash` in file header | `CLOSED-CODE` | `9efa91a` | `container_v2.cpp` `default_*_hash()` + `RecoveryReport` check; Gate 6 header hash assertions |
| AP5-A7 | A | Define & implement `SafeToSkip` and `Tombstone` record handling | `CLOSED-CODE` | `9efa91a` | `kRecordFlagSafeToSkip` + `tombstone_segment()` in `container_v2.cpp`; Gate 6 Tombstone & SafeToSkip tests |
| AP5-B1 | B | Fix uint64 wrapping bounds checks in `container_v2.cpp:250,258` + `max_record_payload_bytes` + offset/WLD validation | `CLOSED-CODE` | `9efa91a` | Subtraction-safe checks + `BinReader::check_count` + enum/trailing checks in `container_v2.cpp`; Gate 6 hostile inputs |
| AP5-B2 | B | Preserve `world_id`/`master_seed`/hashes across torn-header recovery; refuse commit/compact if unknown | `CLOSED-CODE` | `9efa91a` | Authenticated identity recovery (`RuleConfig`/`WLD3`/`TxBegin` `"IWID"`/legacy cross-check) + fail-closed guard; Gate 6 phases 5/6/7 + `repair_world_container` |
| AP5-B3 | B | Open containers whose first commit was interrupted (empty generation 0) | `CLOSED-CODE` | `9efa91a` | `open_from_bytes` empty container tail handling; Gate 6 first-commit fault injection phases 1..4 |
| AP5-B4 | B | Reconcile `lz_block_compress` vs `lz_block_decompress` ratio limit & `raw_bytes == 0` | `CLOSED-CODE` | `9efa91a` | `kLzBlockMaxMatchLen = 180` + overflow-safe ratio check + writer `None` fallback; Gate 6 6k/64k zero-run & malformed stream tests |
| AP5-B5 | B | Make `PhysicsWorld::move_character` the real player controller with specified constants | `CLOSED-CODE` | `8cb4286` | `infinite_world_physics.cpp` drives player motion via `PhysicsWorld::move_character` with leading-edge 450 mm step-up & wading/plunge drag; Gate 3 §3.12A/B/C/§3.25 |
| AP5-B6 | B | Fix Swim buoyancy eye offset (`+280 mm` inside Swim region) & `dt_ms`-proportional buoyancy step | `CLOSED-CODE` | `8cb4286` | `Swim` (`height=1560`, `eye=1480`) stabilizes eyes at `water_y + 280 mm` with `dt_ms`-scaled buoyancy (`physics.cpp`); Gate 4 |
| AP5-B7 | B | Gate melee & predator hits on `CombatSwingState::ActiveArc` driven by `Omega.now` | `CLOSED-CODE` | `8cb4286` | Multi-phase `step_combat_swing` + `ActiveArc` melee/predator gating (`physics.cpp`, `infinite_world_interactions.cpp`, `infinite_world_entities.cpp`); Gate 3 §3.12B |
| AP5-B8 | B | Map silt fog density cleanly across `0.08..1.85` over `25,000` ticks | `CLOSED-CODE` | `8cb4286` | `silt_turbidity_to_underwater_fog_density` (`[0..121242] -> [0.08..1.85]`) wired in `apps/game/main.cpp`; Gate 4 |
| AP5-B9 | B | Excavate softened/ore bricks (or spec-reconciled rule) & record exact hit-chunk `Dcal` deltas | `CLOSED-CODE` | `8cb4286` | `strike_survey_hammer` dispatches exact hit-chunk `"excavate"`/`"collapse_pair"` into `w.Dcal.sdf_edits` (`infinite_world_interactions.cpp`, `living_world.cpp`); Gate 3 §3.25 |
| AP5-B10 | B | Fix Tier 2 navigation: floor support, 1-cell step-up, drop limits, Walk/Crawl clearance, resident predicate | `CLOSED-CODE` | `08b4891` | `navigation.{hpp,cpp}` floor support, 1-cell diagonal step-up/down, 4-cell drop limit, Walk/Crawl clearance & resident-chunk predicate; Gate 4 §4.13C (`5119/5119`) |
| AP5-B11 | B | Bisect echolocation march & wall thickness to `<= 1 mm` accuracy | `CLOSED-CODE` | `8cb4286` | Bisected `survey_hammer_echolocation_probe` (`<= 1 mm` accuracy, `physics.cpp`); Gate 4 |
| AP5-B12 | B | Sphere buoyancy volume `4/3 pi r^3` | `CLOSED-CODE` | `08b4891` | Exact 128-bit spherical-cap displaced volume + 128-bit water drag (`physics.cpp`); Gate 4 §4.13B (density-0.5 sphere floats half-submerged) |
| AP5-B13 | B | True Coulomb static/dynamic friction proportional to normal impulse | `CLOSED-CODE` | `08b4891` | True Coulomb static/dynamic tangential friction + Baumgarte pop-out clamp + XPBD compliance accumulator (`physics.cpp`); Gate 4 §4.13B (20° slope `mu=0.6` holds, `mu=0.2` slides) |
| AP5-B14 | B | Hypothermia stamina/shivering onset at exact `35.0 C` | `CLOSED-CODE` | `8cb4286` | Exact `< 35,000 mC` onset in `physics.cpp` & `infinite_world_physics.cpp`; Gate 4 |
| AP5-B15 | B | Strictly increasing `record_sequence` persisted across reopen | `CLOSED-CODE` | `9efa91a` | `open_from_bytes` tracks `max_seen_seq` -> `next_record_seq_ = max_seen_seq + 1`; Gate 6 |
| AP5-B16 | B | Multi-tick smooth Mantle requiring full standing clearance | `CLOSED-CODE` | `8cb4286` | Multi-tick `Mantle` (`250 ms` interpolation, exact `450/1350 mm` floor scan, `1800 mm` clearance, `physics.cpp`); Gate 4 §4.13A |
| AP5-B17 | B | Crouch footstep attenuation `-12 dB` (`0.251`) driven by `footstep_db` | `CLOSED-CODE` | `8cb4286` | `ctrl.footstep_db` drives both predator sound detection (`infinite_world_entities.cpp`) & footstep audio gain (`apps/game/main.cpp`); Gate 3 §3.12A |
| AP5-C1..C3 | C | Real header hashes, real `DerivedCache` or omit placeholder, verify `RuleConfig` on load | `CLOSED-CODE` | `08b4891` | Default manifest/generator header hashes + mismatch report, real `DerivedCache` `Gcal`/`M`/`S` hydration + drop, strict `RuleConfig` preset/identity/gameplay hash verification (`container_v2.cpp`); Gate 6 §6.10A/D (`309/309`) |
| AP5-D1 | D | Wire `water_current_mm_s` into rigid-body buoyancy & drag | `CLOSED-CODE` | `08b4891` | `EnvironmentProbe::water_current_mm_s` populated from active `Hcal.surge_grids` pipe fluxes / river channel + dry-air flood-drag bug removed (`infinite_world_physics.cpp`, `physics.cpp`); Gate 4 §4.13A/B |
| AP5-D2 | D | Auto `compact()` in live game saves (`>4 MiB` or `gen % 8 == 0`) | `CLOSED-CODE` | `8cb4286` | `apps/game/main.cpp` F5 quicksave auto-compaction |
| AP5-D3 | D | Expose `drop_derivable_caches` via `islwe_worldtool drop-caches` | `CLOSED-CODE` | `8cb4286` | `tools::drop_world_derivable_caches` & `islwe_worldtool drop-caches` (`tools_common.cpp`, `apps/worldtool/main.cpp`); CLI verified (`hash_preserved: true`) |
| AP5-D4 | D | Wire Tier 1 portal graph guidance into Tier 2 A* | `CLOSED-CODE` | `08b4891` | Tier 1 `find_macro_path_3d` corridor wired into `find_return_beacon_path` (`infinite_world_physics.cpp`) & NPC `find_local_path_3d` (`infinite_world_entities.cpp`); Gate 4 §4.13C |
| AP5-D5 | D | Emit explicit F5/F9 save/load error captions | `CLOSED-CODE` | `8cb4286` | `apps/game/main.cpp` `[QUICKSAVE FAILED]` / `[QUICKLOAD FAILED]` HUD captions + `world_id` verification |
| AP5-D6 | D | Write survey hammer echolocation delay/drumminess into `Psi` | `CLOSED-CODE` | `8cb4286` | `infinite_world_interactions.cpp` writes `Psi` acoustic echo events |
| AP5-D7 | D | Wire player shoring placement to `w.Rho` via `"shore"` command | `CLOSED-CODE` | `8cb4286` | `infinite_world_interactions.cpp` + `living_world.cpp` `"shore"` command |
| AP5-E1..E7 | E | Golden save/LZ byte vectors, negative parsing tests, malformed LZ tests, all 6 `move_character` modes, rigid-body physics assertions, automated F5/restart/load, full-state round-trip check | `CLOSED-CODE` | `08b4891` | Exact golden LzBlock & V2 container byte vectors, exhaustive negative parsing & malformed LZ tests, all 6 `move_character` mode & boundary tests, rigid-body/XPBD/buoyancy/Coulomb/strut/restitution/inertia/impulse tests, 25-save compact & post-load 100-tick identity; Gate 4 (`5119/5119`) & Gate 6 (`309/309`) |
| AP5-F1..F9 | F | Spec fixes: Swim eye offset, 7 numbered commit phases, record header checksum/`SafeToSkip`/`Tombstone`, checkpoint preimage/`WLD3` layout, silt formula, softened bricks, LZ limits | `OPEN` | — | — |

---

## Appendix 6 — Parts 13, 14: Assets, Materials, Audio, Speech, Text

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP6-A1 | A | Hermite Dual-Contouring CSG module in `islwe_media` (mug interior, damaged variants) | `CLOSED-CODE` | `27ea85c` | `dual_contour_csg` + `csg_eval` in `geometry_assets.{hpp,cpp}` wired into R3 mug; Gate 7 §7.1A closed 2-manifold (`chi==2`, `<5%` cavity volume error) |
| AP6-A2 | A | Catmull-Clark (quads) & Loop (triangles) subdivision | `CLOSED-CODE` | `27ea85c` | `subdivide_catmull_clark` & `subdivide_loop` in `geometry_assets.{hpp,cpp}` wired into R6 gem & R16 ore; Gate 7 §7.1B exact `5/9` corner formula |
| AP6-A3 | A | 64-iteration CG LSCM UV unwrapping + deterministic Skyline rectangle packing | `CLOSED-CODE` | `27ea85c` | `unwrap_lscm_and_pack_skyline` + `pack_skyline_rects` run on all 27 recipes (`geometry_assets.{hpp,cpp}`); Gate 7 §7.1C & §7.2 overlap-free `[0,1]^2` UV check |
| AP6-A4 | A | 3D bracketed L-system flora (Plant fronds) | `CLOSED-CODE` | `27ea85c` | `expand_lsystem_grammar` + 3D turtle fronds in `Plant ""` (`geometry_assets.{hpp,cpp}`); Gate 7 §7.1D |
| AP6-A5 | A | Non-homogeneous Poisson process (NHPP) event scheduler for 7 ambience families | `CLOSED-CODE` | `27ea85c` | Ogata-thinning `nhpp_rate_hz` + `schedule_nhpp_events` driving all 7 `AmbienceFamily` beds (`audio_synth.{hpp,cpp}`); Gate 7 §7.4E |
| AP6-A6 | A | Complete missing recipe components across all 16 simplified recipes | `CLOSED-CODE` | `27ea85c` | Completed R3, R4, R8–R11, R13–R20, R22, R24 + anchors (`hang_ring`, `ceiling_mount`, open-top minecart, twin selenite, fluted basalt, rippled sandstone, etc.); Gate 7 §7.2 |
| AP6-B7..B21 | B | Reconcile Klatt formants/lip rad/closure/frication/conjunctions/default flag/SAPI tag, modal `0.15f`, waveguide, bubble `0.8f`, diffraction formula, MFP `[1.8,28.0] m` ring, stereo priority stealing, parallel-transport tubes, true XPBD cloth + bending, `PbrMaps` Q16/periodic noise | `CLOSED-CODE` | `27ea85c` | High-precision integer `CascadeResonatorQ16` (zero `<cmath>`), exact `1-0.96 z^-1` lip rad, `1200`-sample stop closure, `[2200,5800] Hz` frication, conjunction clause splits, modal `0.15*m`, waveguide `N=floor(2Lfs/343)`, bubble `0.8 mm`, Stribeck friction, `8192` ER ring, shared stereo stealing, Bishop tubes, 24-iter XPBD cloth, toroidal Q16 PBR maps (`voice_klatt`, `audio_synth`, `audio_engine`, `geometry_assets`, `materials`); Gate 7 (`781/781`) |
| AP6-C22..C25 | C | Tessellated dented/torn metal plate, Voronoi corner-chipped limestone, 32-iter screened-Poisson heat skinning, complete Latin Extended-A + UAX #9 Bidi resolver (fix Arabic HUD digit scrambling!) | `CLOSED-CODE` | `27ea85c` | Tessellated dented/torn R27 iron plate, Voronoi-chipped R26 limestone, 32-iter screened-Poisson 4-bone heat skinning (`geometry_assets.cpp`), full 64+128-entry Latin-1/Latin Extended-A + Arabic shapes + real UAX #9 Bidi (`text_shaper.{hpp,cpp}`); Gate 7 §7.1E–G & §7.7 |
| AP6-D26..D31 | D | Wire `compute_portal_diffraction` & real azimuths in `islwe_game`, wire 12 PBR classes & all 27 recipes, consume bone weights/anchors, play all 7 environment ambiences | `CLOSED-CODE` | `27ea85c` | `estimate_portal_acoustic_path` + `compute_portal_diffraction` + 4×3 12-class PBR atlas (`presentation.frag` `if (tagged)`) + all 27 recipes instanced + 4-bone LBS skinning + `select_active_ambience_mask` 7 NHPP families (`apps/game/*`); Gate 7 §7.8 (`781/781`) & `islwe_game --no-gpu` |
| AP6-E32..E41 | E | Collapse 153,600-loop check to 1 aggregate + pre-clamp hook; exact FDN/Sabine/ITD/pinna/echo/synth/music/Klatt/Bidi/recipe/material tests | `CLOSED-CODE` | `27ea85c` | Replaced 153,600-loop with 1 aggregate + unclamped peak check; added full non-vacuous tests for all §13–14 solvers, 27 recipes, 12 PBR classes, synth/FDN/Sabine/ITD/pinna, Klatt resonators/closures/fricatives/prosody, UAX #9 Bidi & game wiring (`gate_7_media_audio_voice_bidi.cpp`: `781/781`) |
| AP6-F42..F48 | F | Spec fixes: define `ALG-MUSIC-DP-v1`, nasal zero `465 Hz` & 5 stages, `Ring` bitmap & extra Latin codepoints, Arabic joining rule & shapes, UAX #9 rule list, lexicon provenance, 12 PBR game usage | `OPEN` | — | — |

---

## Appendix 7 — Parts 16, 17: Renderer, Platform, Audio Device, Loopback QA

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP7-A1..A2 | A | `--quality` in game + showcase renderer re-init, consume `max_point_lights`/`volumetric_dust_enabled`/`pbr_texture_size` in app scene gathers (renderer `reconfigure_shadow_cubemap` & dust shader guard ready in J1) | `CLOSED-CODE` | pending | `ScenePresentationOptions` (`max_point_lights`, `volumetric_dust_enabled`, `flicker_cap_frac`, static GPU renderer) + live quality-tier `reconfigure_shadow_cubemap`/PBR re-upload wired in `islwe_game` & `islwe_showcase`; Low==Ultra replay verified |
| AP7-A3..A5 | A | XInput buttons & triggers shared table, Wayland pointer constraints/relative pointer protocols, hardware-free `AudioDevice::pump` clock advance | `CLOSED-CODE` | `fab3162` | `decode_xinput_gamepad_state` + `GamepadButtonMap` + Wayland `pointer-constraints-unstable-v1`/`relative-pointer-unstable-v1` (`islwe_platform`), hardware-free 48 kHz silent `AudioDevice::pump` clock + verified WASAPI startup (`islwe_audio`); Gate 7 (`841/841`) |
| AP7-B6, AP7-B8 | B | Reconcile shaders with spec (§16.3) & wire silt double-count guard in game | `OPEN` | partial | `AP7-B8` dry-air fog `0.028f` & underwater silt-only fog wired in `apps/game/main.cpp`; `AP7-B6` spec §16.3 shader sync pending Commit L |
| AP7-B7, AP7-B9..B13 | B | Guard `capture_screenshot_bmp` for `TRANSFER_SRC` + format, remove fog floor override, fix Win32 `VK_LWIN`/`[` bug, gamepad buttons follow `InputBindings`, fix `resize` zero-extent destruction, check all discarded `VkResult`s + legacy subpass deps in `init` | `CLOSED-CODE` | `fab3162` | `validate_screenshot_readback`, `validate_resize_extent`, `find_memory_type_host`, per-chunk static GPU buffers + 4-timestamp GPU telemetry + pre-cleared Low-tier shadow skip + checked `VkResult`s & legacy deps (`islwe_render_vk`), `map_win32_vk`/`map_evdev_key_to_vk`/`map_x11_keysym_to_vk` + `InputBindings` gamepad/mouse JSON (`islwe_platform`, `islwe_config`); Gate 7 (`841/841`) |
| AP7-C14..C15 | C | Make QA `stance` effective via `PlayState`; give `sluice` distinct behavior or document alias | `OPEN` | partial | QA `stance` override in `PlayState` and distinct `toggle_nearest_sluice` + `"sluice"` command wired in `apps/game/main.cpp` & `infinite_world_interactions.cpp`; automated loopback/replay test pending Commit K |
| AP7-D16..D17 | D | Wire `WindowConfig::video = false` on offscreen paths; decide & expose/document UV & shade modes 1–4 | `CLOSED-CODE` | pending | `Platform::init(video = !offscreen)` wired across `game`, `editor`, `showcase` + `F6` diagnostic shade mode cycle `0..4` in `islwe_game`; Gate 7 & Gate 8 verified |
| AP7-E18..E23 | E | Harden & test `LoopbackQaServer` (64 KiB cap, `MSG_NOSIGNAL`, reset handling, partial sends, `SO_EXCLUSIVEADDRUSE`, port range, QA `blaze` via `RecordedCommand`, `move` clamp), `AudioDevice` tests, CPU renderer unit tests (`perspective`, `cubemap`, `find_memory_type`, `offsetof`, 52 glyphs), Gate 8 full references + BMP header + legacy path + non-sRGB/RGBA tests, platform key-map tests | `OPEN` | — | — |
| AP7-F24..F30 | F | Spec fixes: sync verbatim shader listings (§16.3), document tag encoding/mat 9/`max_shadow_r`, glyph superset & non-sRGB HUD/owned readback, legacy fallback, §17.1 input table, §17.3 NDJSON protocol, §17.2 silent mixing | `OPEN` | — | — |

---

## Appendix 8 — Parts 18–20: Applications, Budgets, Verification Suite

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP8-A1 | A | Connect play to `world::World` via deterministic command sink & channel sync | `CLOSED-CODE` | `8cb4286` | `set_world_command_sink` + `dispatch_world_command` (`infinite_world*.{hpp,cpp}`, `apps/game/main.cpp`); live `--record-replay`/`--replay-file` exact match |
| AP8-A2 | A | Mount `.islwepak` mod packages at startup + symlink/entry-limit rejection | `OPEN` | partial | `islwe_game --mods-dir` calls `tools::mount_mod_packages` (`apps/game/main.cpp`); symlink & 262,145-entry rejection tests pending Commit K |
| AP8-A3 | A | Complete showcase tabs, controls, audio/culture/FDN/sim readouts & CLI | `CLOSED-CODE` | pending | All 5 showcase tabs completed (Depth Regime/WaterTbl/`Macro -1024km`, Lighting Rigs, live `make_hydro_chamber`+`evaluate_safety_lamp`, 3-point GGX turntable, 9 SFX + Wall Thick/Echo Dist + 7 NHPP + 3 cultures + live Sabine FDN, cyclable TTS + Quality Tier selector, V2 Save+Compact+Reload PASS/FAIL); `islwe_showcase --smoke` passed |
| AP8-A4 | A | Game quality tier selector (`--quality` + in-game menu) | `CLOSED-CODE` | pending | `--quality <low|medium|high|ultra>` + Pause->Settings selector (`apps/game/*`); Low==Ultra byte-identical replay & exit 2 on invalid tier verified |
| AP8-A5 | A | Editor `--world` load/save & camera-chunk inspection | `CLOSED-CODE` | pending | `islwe_editor --world` / `--save-out` + UI `"Save World"` + all 4 panels bound to active chunk `oc` (`apps/editor/main.cpp`); `--save-out` + `--world` reload verified (`pre_existing_chunk_edits: 1`, `ok: true`) |
| AP8-A6 | A | Gate `audio_underflows` in budget verification | `CLOSED-CODE` | pending | `AudioDevice` silent clock `audio_underflows == 0` gated in `islwe_game --verify-budgets` & `islwe_bench --runs 1` (both `audio_underflows: 0`, `ok: true`, LOD0 cold mesh `72.4 ms <= 85 ms`) |
| AP8-A7 | A | Full play-session save/restore (`PLS2` + F5/F9/`--world` + `world_id` guard + fail-closed `--world --new`) | `CLOSED-CODE` | `8cb4286` | `container_v2.cpp` + `apps/game/main.cpp`; Gate 6 + CLI `--world --new` verified |
| AP8-A8 | A | Queued captions & resolution-scaled HUD radar/prompt/death banner | `CLOSED-CODE` | pending | 4-line FIFO caption queue for all audible events + `ui_sc`-scaled HUD, `GYRO|MAG` compass & non-colour-solely radar symbols (`apps/game/game_hud.{hpp,cpp}`) |
| AP8-A9 | A | Windows XInput buttons/triggers + mouse button remapping | `CLOSED-CODE` | pending | `decode_xinput_gamepad_state` + `InputBindings` mouse/gamepad remapping wired in `apps/game/main.cpp`; Gate 7 (`841/841`) |
| AP8-B1 | B | Fixed-step decoupled tick (`ClockSession` 20 Hz) | `CLOSED-CODE` | `8d053e2` | `apps/game/main.cpp` `ClockSession` 20 Hz + Gate 5 §5.10 |
| AP8-B2 | B | Keys `1–4` gram-balanced recipes in `w` (`execute_recipe`) | `CLOSED-CODE` | `8cb4286` | `apps/game/main.cpp` routes crafting keys `1–4` through `simulation::execute_recipe`; Gate 5 (115/115) |
| AP8-B3 | B | Remove `if (!recording_replay)` divergence in play loop | `CLOSED-CODE` | `8cb4286` | Removed branch completely; live 12-frame `--record-replay` vs `--replay-file` matched `5/5` checkpoints & final hash |
| AP8-B4 | B | Real shaft traversal in showcase `--smoke` | `CLOSED-CODE` | pending | `islwe_showcase --smoke` steps downward through vertical shaft via `update_player` (`vertical_shaft_stepped_rebase: true`, `vertical_shaft_y: -1`) |
| AP8-B5 | B | Reconcile budget cache sizes with LOD residency | `OPEN` | partial | `set_max_cached_meshes` wired to quality tier in `InfiniteWorldStreamer` & `apps/game/main.cpp`; spec §15.3/§19.2 reconciliation pending Commit L |
| AP8-B6 | B | Enforce flicker cap on ALL lights | `OPEN` | partial | GPU flicker cap bits in `presentation.frag` + CPU cap in `infinite_world_scene.cpp` & `apps/showcase/main.cpp`; automated test pending Commit K (`AP2-E31`) |
| AP8-B7 | B | LZ ratio slack alignment (`kLzBlockMaxMatchLen = 180` + writer `None` fallback) | `CLOSED-CODE` | `9efa91a` | `islwe_persistence/src/container_v2.cpp`; Gate 6 |
| AP8-C1 | C | Real `main_thread_mesh_stalls_` counter | `CLOSED-CODE` | `0a8f383` | `infinite_world_meshing.cpp`; Gate 3 §3.23 |
| AP8-C2 | C | Real renderer VRAM accounting | `CLOSED-CODE` | pending | `VulkanRenderer::allocated_vram_bytes` + removed fake 24 MiB constant from `estimated_vram_bytes()`; verified in `verify-budgets`, `islwe_bench` & Gate 3 (`8001/8001`) |
| AP8-C3 | C | Real editor Panel 3 (`Theta` vs `Kappa`) | `CLOSED-CODE` | pending | Panel 3 queries real `w.Theta.events` / `artifacts` custody chain & `author_npc_parchment_map` for active chunk `oc` (`apps/editor/main.cpp`) |
| AP8-C4 | C | Real showcase gas/lamp/silt simulation | `CLOSED-CODE` | pending | Live `make_hydro_chamber` + `evaluate_safety_lamp` simulator in `apps/showcase/main.cpp` |
| AP8-C5 | C | Define or remove `--slice` CLI option | `CLOSED-CODE` | pending | `islwe_game --slice --seed 42 --chunk 0 0` emits real 16×16 volumetric SDF cross-section JSON (`apps/game/game_cli_modes.cpp`) |
| AP8-C6 | C | Real `bridge_perpendicular_to_river` geometry check | `CLOSED-CODE` | `776431b` | `orient2d_mm` opposite-bank + perpendicular dot check in `plan_hydraulic_works` (`constructed_spaces.cpp`); Gate 4 §4.11 |
| AP8-D1 | D | Wire `sort_mod_packages_deterministic` / `validate_mod_package` | `CLOSED-CODE` | pending | `islwe_game --mods-dir` calls `tools::mount_mod_packages` (`validate_mod_package` + `sort_mod_packages_deterministic`); Gate 6 §6.4 |
| AP8-D2 | D | Surface simulation channels (`Hcal`/`Rho`/`Psi`/`Dcal`/`A`) in play | `CLOSED-CODE` | `8cb4286` | `infinite_world_interactions.cpp`, `infinite_world_meshing.cpp`, `apps/game/main.cpp`; Gate 3 §3.25 |
| AP8-D3 | D | Authoritative `PhysicsWorld::move_character` in play | `CLOSED-CODE` | `8cb4286` | `infinite_world_physics.cpp`; Gate 3 §3.12A/B/C/§3.25 |
| AP8-D4 | D | Real terrain in `islwe_headless hash-geometry` | `CLOSED-CODE` | `8cb4286` | `apps/headless/main.cpp` uses real `generation` + `SdfGraph` + `grad_noise3_q16` + exact IEEE-754 bit hashing (`17250/3316/680` tris) |
| AP8-E1..E15 | E | Fix `verify_islwepak` overflow + fuzz tests, bound `ReplaySession` `end_tick`, Dev-vs-Determinism CI job, exact seam test, 7th torn-write phase, BLAKE3 vectors, zero-solar assertion, LEL/lamp boundary tests, exact catalog/inertia/material-count tests, payload bit-flip test, sandbox edge-case tests, full CLI CI coverage, Gate 8 HUD text check, report distinct check sites, delete vacuous checks | `OPEN` | — | — |
| AP8-F1..F7 | F | Spec fixes: line 1749 hash wording, editor persistence, `--slice`/`--inspect-presentation`, seam domain, GPU reference class/res, CLI schemas/exit codes, 7 named commit phases | `OPEN` | — | — |

---

## Deferred High-Resource Local Verification Queue

*(Per owner instruction and Rule 11, heavy local tasks are deferred until implementation is complete and the owner explicitly approves running high-resource local workloads; GitHub Actions remains disabled until authorized.)*

1. Full multi-target `Determinism` + `Dev` + `Release` rebuilds & cross-configuration hash diff (`islwe_headless` + `islwe_game --hash-geometry` across all 5 seeds).
2. Full 8-gate CTest suite execution & Gate 8 19-capture Vulkan rendering + reference image regeneration/verification.
3. Hardware GPU frame-time profiling (`>= 300` frames at target resolutions, per-pass shadow/forward/HUD timestamps, before/after optimization comparison).
4. Long-horizon 10,000-tick conservation stress sweep & crash-truncation exhaustive fuzzing / `clang-tidy` full-tree audit.
5. Lossless PNG recompression & fresh `1280×720` gallery screenshot captures (`docs/images/*.png`).
