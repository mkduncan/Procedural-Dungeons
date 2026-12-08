# Procedural Dungeons (ISLWE) Conformance Ledger

**Baseline audited commit:** `07e07c6` (`v2.2.0` + 4 Dependabot action bumps, audited 2026-12-07).  
**Active branch:** `fix/2.3.1` (clean-tree baseline recorded at `b8ec867` in [`docs/VERIFICATION.md`](VERIFICATION.md)).  
**Audit source:** 8-slice requirement-by-requirement conformance audit (`1,317` extracted requirements across Parts 1–20 of `SPECIFICATION.md`), Part A code review (§§1–14), and first/second-pass code reviews.

## Status Legend (Rule 17 Vocabulary)

- `verified` — Code landed, reachable from shipped product, and a recorded clean-tree run in [`docs/VERIFICATION.md`](VERIFICATION.md) passed a non-vacuous guarding test (proved to fail on broken code for new/fixed items).
- `implemented` — Code landed and compiles, but requires a recorded run (or Linux / non-Windows / hardware run) before moving to `verified`.
- `closed-spec` — Specification corrected under Rule 13 where the audit proved the code right and the original text defective/self-contradictory, without weakening any requirement (or explicitly recorded under delegated owner decisions in [`docs/VERIFICATION.md`](VERIFICATION.md)).
- `owner-decision` — Awaiting an explicit owner decision (currently `0` after the 2026-12-07 delegation recorded in [`docs/VERIFICATION.md`](VERIFICATION.md)).
- `open` — Defect, partial implementation, hollow test, unverified claim, or unapproved specification weakening/contradiction not yet resolved.

## Rollup Totals (Work Items by Section)

| Section | Scope | Total Items | Verified | Implemented | Closed-Spec | Owner-Decision | Open |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| Part A (§§1–13) | Security, concurrency, game loop, determinism, saves, perf, tests, docs, CLI, UX, CI, hygiene | 13 | 3 | 1 | 0 | 0 | 9 |
| Appendix 1 | Parts 1–3: Axioms, build system, foundations | 52 | 29 | 0 | 9 | 0 | 14 |
| Appendix 2 | Parts 4, 5, 15: SDF, channels, chunk streaming | 41 | 24 | 0 | 3 | 0 | 14 |
| Appendix 3 | Parts 6, 7, 9: Geology, caves, constructed spaces | 48 | 33 | 0 | 0 | 0 | 15 |
| Appendix 4 | Parts 8, 10: Hydrology, gas, rock, history, ecology, economy | 51 | 23 | 0 | 0 | 0 | 28 |
| Appendix 5 | Parts 11, 12: Physics, combat, navigation, persistence | 50 | 25 | 0 | 0 | 0 | 25 |
| Appendix 6 | Parts 13, 14: Assets, materials, audio, speech, text | 48 | 12 | 0 | 0 | 0 | 36 |
| Appendix 7 | Parts 16, 17: Renderer, platform, audio device, loopback QA | 30 | 4 | 0 | 1 | 0 | 25 |
| Appendix 8 | Parts 18–20: Applications, budgets, verification suite | 48 | 29 | 0 | 0 | 0 | 19 |
| **Total** | **All tracked conformance work items** | **381** | **182** | **1** | **13** | **0** | **185** |

*(Item counts weight grouped ranges explicitly; every row that Review 1 or Review 2 found partial, defective, hollow, or backed by an unapproved spec edit has been re-opened to `open` until fixed and verified in [`docs/VERIFICATION.md`](VERIFICATION.md).)*

---

## Part A — Code Review & Product Basics Tracker

| ID | Area | Requirement Summary | Status | Commit | Guarding Test / Evidence |
| :--- | :--- | :--- | :---: | :---: | :--- |
| A-01 | Untrusted input | Fix uint64 wrap in `container_v2.cpp` & `tools_common.cpp`, replay `end_tick` cap, hostile-input tests, libFuzzer targets, `SECURITY.md`/`README.md` | `implemented` | `9efa91a` | Gate 6 (`B-02`, `330/330`) guards parser/bounds/replay caps; 5 libFuzzer targets under `tests/fuzz/` have not yet been built/run locally. |
| A-02 | Concurrency | CoW `SparseChunkVolume`, edit epoch, atomic counters, `JobSystem` `std::jthread` + exception safety + ordered commit, TSan CI job | `open` | `b8ec867` | Fixed `D3` TSan non-headless config in `b8ec867`; TSan has never been executed locally or in CI. |
| A-03 | Game loop | Fixed 20 Hz accumulator in `run_play` independent of FPS, `ScopedDeterministicFp`, 30/60/144 FPS invariance test | `verified` | `8d053e2` | `ClockSession::advance_real_time_with_callback` in `apps/game/main.cpp`; Gate 5 subtest 5.10 (`B-02`, `195/195`). |
| A-04 | Bit-identical hashes | Committed golden hashes, exact-bit mesh/audio hashing, real terrain in `headless hash-geometry`, full `authoritative_hash`, no `<cmath>`/`std::hypot`, cross-config & multi-compiler checks | `open` | `b8ec867` | MSVC `70/70` (`B-03`/`B-07`/`B-12`) and `50/50` headless (`B-15`) pass; open: `geom_helpers.hpp`/`internal.hpp`/`main.cpp` lint exclusion, `std::sin/cos` in `append_transformed_template`, separate `headless hash-geometry` field, `floor_div` repro (`N7`), `39cabf4` outer-skin diff (`D10`), and second-compiler (`clang-cl` `B-17` / Linux GCC/Clang) confirmation. |
| A-05 | Save robustness | Torn-header recovery, 64-bit I/O, atomic compaction, version error distinction, `WLD3` persistence, v2.2.0 mismatch handling, per-user save dir | `open` | `08b4891` | Open: v2.2.0 `generator_bundle_hash` mismatch ignored on load (Decision 7: refuse), float eye saved instead of authoritative body, Part 2 defects `2.22–2.26`. |
| A-06 | Performance & tiers | Honest Iris Xe disclosure, matched bench path, per-pass GPU timestamps, GPU optimizations, working quality tiers | `open` | `8a9ec7d` | Open: `D6`/`D7` GPU mesh leak & macro key collision, `D8` lost LOD1/LOD2 horizon across tiers, `N3` depth pre-pass missing `invariant gl_Position`, `release` LOD0 `ok=false` (`B-09`). |
| A-07 | Strong tests | Fix `--gate 8 --skip-gpu` exit, Gate 8 refs for all 19 captures, non-vacuous assertions, clean `dev`/`headless` CTest | `open` | `b8ec867` | Open: `dev` CTest failed Gate 3 timeout & Gate 7 `D15` (`B-11`), `headless` `islwe_tests` failed to link (`B-13`), `3.26H` inject-on-failure fallbacks, Gate 8 optional skips/HUD threshold `N5`/self-generated refs `N6`/tier tautology, hollow flicker/underflow/QA echo tests. |
| A-08 | Documents | Honest README, generated clickable Spec TOC, truthful STATUS/CHANGELOG/CONFORMANCE, lexicon provenance, spec reconciliation | `open` | `fix/2.3.1` | Claims stripped & lexicon reverted to `provenance unconfirmed`; open until `de350ed` spec weakenings/contradictions are reconciled in Step 9. |
| A-09 | Seeds & CLI | Full 128-bit hex `--seed` + 64-bit decimal compatibility, strict numeric CLI error rejection (exit 2) | `verified` | `8d053e2` | `CliArgs` across all 8 executables; Gate 1 subtest 1.10 (`B-02`, `308/308`). |
| A-10 | Player basics | Pause & Settings menu, key rebinding JSON, Windows DPI scaling, `"Procedural Dungeons"` naming, editor save/load | `open` | `39cabf4` | Open: `D4` XInput gamepad buttons never release on Windows. |
| A-11 | CI & releases | PR-only cancel, grouped Dependabot, `D1`–`D3`/`D14` workflow fixes, `ldd`/`dumpbin` allowlists, verified clean-tree release | `open` | `b8ec867` | Fixed `D1`/`D2`/`D3`/`D14` in `b8ec867`; CI disabled; `v2.3.0` bypassed `release.yml`; open until `v2.3.0` notes corrected & clean-tree `v2.3.1` verified. |
| A-12 | Hygiene | Extract `main.cpp` helpers, `.clang-tidy` docs, `parse_toml`, lossless PNG recompression, versioning policy | `verified` | `8a9ec7d` | Helpers extracted (`game_settings`/`game_hud`/`game_cli_modes`), `parse_toml` wired (`--config`), gallery PNGs recompressed (`14.55 -> 9.06 MiB`). |
| A-13 | Release 2.3.1 | Finalize `CHANGELOG.md`, bump CMake to `2.3.1`, verified clean-tree build/gates/artefacts, edit `v2.3.0` notes & publish `v2.3.1` | `open` | — | Pending completion of `fix/2.3.1` work order and clean-tree verification in `docs/VERIFICATION.md`. |

---

## Appendix 1 — Parts 1–3: Axioms, Build System, Foundations (`52` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP1-A1 | A | Finite-speed `RumorPacket` knowledge propagation & per-faction knowledge in `EpistemicChannel` | `verified` | `00cf096` | `emit_rumor` + `step_epistemic_rumors` & `Kappa.faction_knowledge`; Gate 5 (`B-02`, `195/195`) + Gate 6 (`B-02`, `330/330`). |
| AP1-A2 | A | Automatic `shift_macro` in `islwe_game` on province boundary + persist macro shift in saved `WorldPosition` | `open` | `8cb4286` | Open: `D7` GPU mesh key omits macro coords; save/reload/macro-shift round-trip test needed. |
| AP1-B1 | B | Remove global `float` coordinates from streamer; store chunk + local mm | `open` | `0a8f383` | Open: streamer-owned entities/props/sluices still simulated in float (`AP2-D24`); float master re-seeds integer body >250 mm. |
| AP1-B2 | B | Replace `std::sin/cos/atan2/pow/exp/log` in gameplay & generation with §3.3 `Q16.16` evaluators + lint check | `open` | `de350ed` | Open: `check_hygiene_and_determinism.py` excludes `infinite_world_geom_helpers.hpp`, `infinite_world_internal.hpp`, `main.cpp`; `append_transformed_template` still calls `std::sin/cos`. |
| AP1-B3 | B | Run player and entity gameplay on fixed authoritative step (30/60/144 FPS invariance) | `verified` | `8d053e2` | 20 Hz `ClockSession` in `apps/game/main.cpp`; Gate 5 subtest 5.10 (`B-02`). |
| AP1-B4 | B | Replace seedless hashes with `WorldKey`-keyed Philox (`derive_philox_stream`) / `grad_noise3_q16` | `open` | `0a8f383` | Open: `keyed_unit` uses 64 key bits rather than full `derive_philox_stream`. |
| AP1-B5 | B | Decide settlement placement from hydrology, resources & portal connectivity instead of hard-coded chunks | `open` | `776431b` | Open: hard-coded origin/settlement chunks `(0,0,1)/(1,0,1)` remain and were written into spec. |
| AP1-B6 | B | Authoritative world SDF & character state numeric types (integers / Q16.16 / binary64) | `open` | `de350ed` | Open (Decision 4a.1): revert §1.2 binary32 collision carve-out and eliminate float collision/authoritative thresholds. |
| AP1-B7 | B | `JobSystem`: `std::jthread`, ordered commit callback, thread cap, exception safety | `open` | `c69a8d3` | Code passed Gate 1 (`B-02`); open to revert `de350ed` spec weakening making `commit_fn` optional. |
| AP1-B8 | B | `uniform_int`: `bound == 1` consumes one block + align spec/code counter post-state | `verified` | `00cf096` | `crypto.hpp`; Gate 1 subtest 1.11 (`B-02`, `308/308`). |
| AP1-B9 | B | Replace raw-memory `StableId` spans in `living_world.cpp` with `encode_stable_id_le` + grep gate | `verified` | `de350ed` | `living_world.cpp` + `check_hygiene_and_determinism.py` (`B-16`). |
| AP1-B10 | B | Use `floor_div`/`floor_mod` in `sparse_volume.cpp` | `verified` | `c69a8d3` | `sparse_volume.cpp`; Gate 3 (`B-02`). |
| AP1-B11 | B | Add `ScopedDeterministicFp` to `run_play`, `run_replay_file`, `apps/editor/main.cpp`, re-assert after Vulkan/audio init | `verified` | `8d053e2` | All 8 executables + Gate 1 subtest (`B-02`). |
| AP1-B12 | B | Speech default `prefer_natural_os_voice = false` in library; opt-in SAPI5 tagged clearly | `verified` | `27ea85c` | `audio_engine.{hpp,cpp}`; Gate 7 (`B-02`, `865/865`). |
| AP1-B13 | B | Add `/permissive-` to `clang-cl` branch in `CMakeLists.txt` and verify `clang-cl` build | `open` | `00cf096` | `/permissive-` added, but `clang-cl 23.1.6` failed to build (`B-17`, VS 18 STL `_Find_vectorized`). |
| AP1-B14 | B | Exact integer biomass conservation ledger (explicit detritus/respiration sinks in `step_ecology`) | `verified` | `00cf096` | `living_world.cpp`; Gate 5 subtest 5.9D (`B-02`) + Gate 6 (`B-02`). |
| AP1-C1 | C | Replace scripted `run_world_genesis` with causal epoch simulation using derived Philox stream & geology | `open` | `00cf096` | Open (Review 1 Part 2 §2.2): fixed 6-event founding sequence + quota dice; events do not read world state. |
| AP1-C2 | C | Replace constant `orient2d_mm` call with real bridge-vs-river geometry test | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP1-C3 | C | Wire or delete inert configuration fields & pass rules to streamer | `verified` | `00cf096` | `geology`/`speleogenesis`/`hydro_gas_fire`/`rock_mechanics`/`living_world`/`infinite_world_physics`; Gate 4 (`B-02`). |
| AP1-C4 | C | Real `transition_region_tier` conversion across R0–R4 | `open` | `00cf096` | Open (`2.1`): R4 gas is copied instead of moved (duplicating moles) and overwritten on demotion. |
| AP1-D1 | D | Wire `CancellationToken` into streamer mesh jobs & long generation calls | `verified` | `c69a8d3` | `JobSystem` + `InfiniteWorldStreamer`; Gate 1 & Gate 3 (`B-02`). |
| AP1-D2 | D | Consume `grad_noise3_q16` analytical derivatives (`dx_q16/dy_q16/dz_q16`) | `verified` | `0a8f383` | `rock_geological_relief_mm` in `infinite_world_internal.hpp`; Gate 3 (`B-02`). |
| AP1-D3 | D | Wire `worley3_q16` into geological features (basalt/breccia/crusts) | `verified` | `00cf096` | `geology.cpp`; Gate 4 (`B-02`). |
| AP1-D4 | D | Wire unreferenced Part 3 APIs (`value_noise3_q16`, `parse_toml`, `FixedRatioQ16_16`, `UnitRatioU16`, `checked_neg`, `sqrt_q16`, `chunk_to_world_origin`, `rebase_origin_mm`, `normalize_world_position`) | `verified` | `00cf096` | Wired in production + Gate 1 & Gate 2 (`B-02`). |
| AP1-D5 | D | Quality tier CLI `--quality` and in-game menu entry calling `apply_quality_tier` | `open` | `39cabf4` | Open: `D8` loses LOD1/LOD2 horizon at all tiers; Gate 8 tier test tautological; Low==Ultra check lacks committed test. |
| AP1-E1 | E | Official BLAKE3 multi-chunk (`2049..31745`), keyed & derive-key known-answer test vectors | `verified` | `a352f76` | Gate 1 (`B-02`, `308/308`). |
| AP1-E2 | E | Pin `derive_world_key`, `derive_philox_stream`, `derive_stable_id` known-answer vectors | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E3 | E | Test `increment_philox_counter` 128-bit carries & `bernoulli_raw` threshold boundaries | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E4 | E | Test `uniform_int` pinned sequence, final counter & non-zero rejection threshold | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E5 | E | Test checked arithmetic success values, `INT64_MIN` boundaries, output untouched on fail, `checked_neg` | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E6 | E | Test `wide_div_u`/`wide_div_s`/`wide_divmod_u`, signed `wide_mul_i64`, `isqrt128` edge cases | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E7 | E | Test `mul_q16` negative rounding, `exp_q16` exact values, `sin_q16` full-domain error sweep | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E8 | E | Test all UTF-8 rejection classes & boundary code points | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E9 | E | Test canonical JSON non-ASCII byte sort, escapes, extreme ints, duplicate/float/trailing rejection | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E10 | E | Test `grad_noise3_q16`, `value_noise3_q16`, `fbm_gradient_noise3`, `worley3_q16` pinned values, continuity & derivatives | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E11 | E | Test `normalize_world_position` directly (incl. overflow) & full-range `orient2d_mm` | `verified` | `a352f76` | Gate 2 (`B-02`, `34/34`). |
| AP1-E12 | E | Test `ScopedDeterministicFp` control-word override & restoration | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E13 | E | Test `JobSystem` in isolation (exact once-per-index, ordered commit, exception rethrow) | `verified` | `c69a8d3` | Gate 1 subtest 1.9 (`B-02`). |
| AP1-E14 | E | Determinism matrix (`Dev`, `Release`, `Determinism`, `headless` + multi-compiler) | `open` | `b8ec867` | Open: `headless` `islwe_tests` failed link (`B-13`), `dev` CTest failed (`B-11`), `clang-cl` failed (`B-17`), Linux CI off. |
| AP1-E15 | E | World-hash invariance across quality tiers & locales; seed sensitivity of streamer plan | `verified` | `a352f76` | Gate 1 (`B-02`). |
| AP1-E16 | E | Script check for BOM, CRLF & invalid UTF-8 in tracked C++ sources | `verified` | `de350ed` | `scripts/check_hygiene_and_determinism.py` (`B-16`). |
| AP1-F1 | F | Spec lines 62 & 921: reconcile hierarchical `WorldPosition` vs flat `QuantizedWorldPoint` | `open` | `de350ed` | Open pending Step 9 spec review (Decision 4b). |
| AP1-F2 | F | Spec line 71: fix impossible `identity_hash == gameplay_hash` -> both unchanged | `closed-spec` | `de350ed` | Non-weakening mathematical fix (`SPECIFICATION.md` §1.3, Decision 4b). |
| AP1-F3 | F | Spec line 304: correct `sin_q16` error bound (`7.95 LSB`) with domain & reference | `closed-spec` | `de350ed` | Non-weakening factual fix (`SPECIFICATION.md` §3.3). |
| AP1-F4 | F | Spec line 443: specify `uniform_int`/`bernoulli` counter post-state & `bound == 1` | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.5). |
| AP1-F5 | F | Spec lines 474–478: fully specify noise lattice hash, fBm params, Worley jitter & known-answer vectors | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.7). |
| AP1-F6 | F | Spec line 486: define JSON minimal escapes & duplicate-key rejection | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.8). |
| AP1-F7 | F | Spec line 446: define origin rebasing in §3.6 / cross-link §15.3 | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.6/§15.3). |
| AP1-F8 | F | Spec line 256: specify `hardware_concurrency() == 0` & `--threads > 8` behavior | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.1). |
| AP1-F9 | F | Spec line 264: specify `wide_div_*` names & division-by-zero result | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §3.2). |
| AP1-F10 | F | Spec lines 91–157: list Layer 8 app-support static libs in 19-target table | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §2.2). |
| AP1-F11 | F | Spec line 86 / §1.2: binary32 scope (authoritative collision vs presentation) | `open` | `de350ed` | Open (Decision 4a.1): revert binary32 collision carve-out. |

---

## Appendix 2 — Parts 4, 5, 15: SDF, Channels, Chunk Streaming (`41` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP2-A1 | A | Re-apply `w.Dcal.sdf_edits` on `--world` & F9 load | `verified` | `8cb4286` | `sync_world_edits_from_dcal(w, true)`; Gate 3 subtest 3.25 (`B-02`). |
| AP2-A2 | A | Add `--chunk X Z` and `--chunk3 X Y Z` CLI options across apps | `verified` | `8d053e2` | `CliArgs::try_get_chunk`; Gate 1 subtest 1.10 (`B-02`). |
| AP2-A3 | A | Per-chunk GPU buffers eliminating per-frame whole-world vertex copies + eviction | `open` | `39cabf4` | Open: `D6` GPU chunk meshes never evicted (VRAM grows unboundedly); `D7` key lacks macro coords. |
| AP2-A4 | A | Populate and verify `drop_derivable_caches` -> rebuild for the 7 channels (`Gcal`, `Phi`, `Gamma`, `V`, `N`, `Psi`, `S`) | `open` | `0a8f383` | Open (Decision 4a.2): no drop -> rebuild identity test exists. |
| AP2-B5 | B | Unify `eval_world_sdf_3d` and `ChunkEvalAccelerator::eval` into one world field including `SdfGraph` | `verified` | `0a8f383` | Single `ChunkEvalAccelerator::eval_plans_mm`; Gate 3 subtest 3.22 (`B-02`). |
| AP2-B6 | B | Cross-border & halo `Dcal` excavation application + neighbor mesh invalidation | `verified` | `0a8f383` | `apply_chunk_edit` + 3×3×3 halo sampling; Gate 3 subtest 3.23 (`B-02`). |
| AP2-B7 | B | Record exact applied hammer carve & collapse breakout/talus deltas in `w.Dcal.sdf_edits` | `verified` | `8cb4286` | Exact `"excavate"` & `"collapse_pair"` commands; Gate 3 subtest 3.25 & Gate 4 (`B-02`). |
| AP2-B8 | B | Chunk-relative `ChunkPlan` & field evaluation (identical local vertices at `cx = 0` and `cx = 30,000`) | `verified` | `0a8f383` | Gate 3 subtest 3.22 (`B-02`). |
| AP2-B9 | B | Fix Surface Nets seam-identity gaps & prove outer-skin skip Lipschitz bound (`D10`) | `open` | `d505c68` | Open (`D10`): `39cabf4` outer-skin skip relies on unproven Lipschitz bound; before/after diff of `fab3162`/`39cabf4`/`a352f76` required. |
| AP2-B10 | B | Fix `resolve_proposals_deterministic`: reject non-exclusive overlaps against accepted exclusives + `stable_sort` | `verified` | `d505c68` | `channels.cpp`; Gate 5 (`B-02`). |
| AP2-B11 | B | Reconcile LOD residency policy & fix lost LOD1/LOD2 horizon (`D8`) | `open` | `de350ed` | Open: `D8` loses LOD1/LOD2 at all tiers; spec weakening `"(or full inner ring)"` & false `"up to 160 Ultra"` pending revert. |
| AP2-B12 | B | Light gather: 3×3×3 plan lights + frustum visibility term | `verified` | `0a8f383` | `infinite_world_scene.cpp`; Gate 3 (`B-02`). |
| AP2-B13 | B | Reconcile `eval_world_sdf_3d` constants & known-answer field values | `open` | `a352f76` | Open: normative listing deleted in `de350ed` without owner approval (Decision 4b). |
| AP2-B14 | B | Derive rock appearance (albedo/wetness/roughness) from `geo.rock_id` (all 12 units) & `cave.process` | `verified` | `776431b` | `kRockPalettes` + `cave.process`; Gate 3 (`B-02`). |
| AP2-B15 | B | Fix trap plate height to exactly `35 mm` proud | `verified` | `0a8f383` | `infinite_world_geom_helpers.hpp`; Gate 3 subtest 3.23 (`B-02`). |
| AP2-B16 | B | Make `SdfGraph` Union pruning exact (true lower bounds) | `verified` | `d505c68` | `sdf_graph.{hpp,cpp}`; Gate 3 subtest 3.19 (`B-02`). |
| AP2-C17 | C | Drive real chunk streaming through `StreamDirector` | `verified` | `0a8f383` | `infinite_world_meshing.cpp`; Gate 3 subtest 3.21 (`B-02`). |
| AP2-C18 | C | Portal-aware velocity prefetch up to 6 chunks in real scheduler | `verified` | `0a8f383` | `director_.prefetch_portal_aware` in `infinite_world_meshing.cpp`; Gate 3 (`B-02`). |
| AP2-C19 | C | Real `main_thread_mesh_stalls_` accounting + async excavation mesh rebuild | `verified` | `0a8f383` | `infinite_world_meshing.cpp`; Gate 3 subtest 3.23 (`B-02`). |
| AP2-C20 | C | Worker-emitted `StateProposal`s with real `conflict_aabb` & conflict telemetry + advance `Omega.now` at barrier | `verified` | `00cf096` | `rock_mechanics.cpp`, `living_world.cpp`; Gate 4 subtest 4.12F (`B-02`). |
| AP2-C21 | C | Assign `HomogeneousSolid`/`HomogeneousVoid` & free empty bricks in `SparseChunkVolume` | `verified` | `d505c68` | `sparse_volume.cpp`; Gate 3 subtest 3.20 (`B-02`). |
| AP2-D22 | D | Wire `generate_dungeon`, `plan_mine`, `plan_settlement` into `SdfGraph` constructed-space geometry | `open` | `776431b` | Open (Review 1 Part 2 §2.1): room/edge caps trim plans (max 6 rooms, 2 cave edges); lock-and-key mechanisms not spawned in play. |
| AP2-D23 | D | Use world-level `World::A` (`SpatialAnchorChannel`) for all constructed-space planners | `open` | `0a8f383` | Open: `plan_settlement` still does not reserve boxes through `World::A`. |
| AP2-D24 | D | Move streamer-owned gameplay state into authoritative channels, hash & save (true ownership, no float master) | `open` | `8a9ec7d` | Open (Review 2): streamer still owns living entities/props/sluices in float; float master >250 mm; mirror introduced `N1` (phantom shoring) & `N2` (all-agent explored restore) & `N12` (fabricated `E` positions); `3.26H` has inject-on-failure fallbacks. |
| AP2-D25 | D | Automatic `shift_macro` preserving state across province shifts | `open` | `0a8f383` | Open: `D7` GPU mesh key collides after macro shift; needs save->reload->macro-shift test. |
| AP2-E26 | E | Production-path 6-face seam test (20+ seeds, positions & normals, `cy <= -3`) | `verified` | `a352f76` | Gate 3 subtest 3.26B (`B-02`). |
| AP2-E27 | E | Mixed-LOD & coarse border gap ray-cast tests | `verified` | `a352f76` | Gate 3 subtest 3.26C (`B-02`). |
| AP2-E28 | E | Real-chunk 2-manifold test across merged 27-chunk neighborhood | `verified` | `a352f76` | Gate 3 subtest 3.26D (`B-02`). |
| AP2-E29 | E | Direct tests for all 14 `SdfGraph` node kinds, 6 profiles, scoped floor, keyed `Warp` | `verified` | `d505c68` | Gate 3 subtest 3.19 (`B-02`). |
| AP2-E30 | E | `SparseChunkVolume` tests for all edit kinds, material IDs, int16 clamp, brick boundaries | `verified` | `d505c68` | Gate 3 subtest 3.20 (`B-02`). |
| AP2-E31 | E | Tests for `map_snapshot`, 16-light cap, LRU eviction, respawn fallback, beacon drop refusal, all 7 damage sources, flicker cap | `open` | `a352f76` | Open: flicker-cap subtest in `3.26E` measures a constant light (`D12` uncapped). |
| AP2-E32 | E | Replace Gate 3.15 thread test with real worker-pool LOD0/1/2 identity test | `verified` | `a352f76` | Gate 3 subtest 3.26F (`B-02`). |
| AP2-E33 | E | Channel round-trip test with active gas/surge grids, fires & non-default spans | `verified` | `a352f76` | Gate 3 subtest 3.26G (`B-02`). |
| AP2-E34 | E | Dynamic entity population/streaming test (1T == 4T) | `verified` | `a352f76` | Gate 3 subtest 3.26F (`B-02`). |
| AP2-F35 | F | Spec line 532: define Asymptotic-Decider dual-component splitting | `closed-spec` | `de350ed` | Non-weakening specification of shipped algorithm (`SPECIFICATION.md` §4.3). |
| AP2-F36 | F | Spec lines 523–526: document 2-cell halo (`37^3` at LOD0) & lattice gradients | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §4.3). |
| AP2-F37 | F | Spec line 539: skip thresholds, Lipschitz precondition, skirts & coarse border cell | `open` | `de350ed` | Open (Decision 4b): revert `"visually mask"` weakening & unproven Lipschitz text until `D10` verified. |
| AP2-F38 | F | Spec lines 574–577: align tick-barrier proposal specification with implementation | `closed-spec` | `de350ed` | Non-weakening clarification (`SPECIFICATION.md` §5.2). |
| AP2-F39 | F | Spec lines 1228–1235: cache budgets vs LOD residency & staging pages | `open` | `de350ed` | Open (Decision 4b): revert `"(or full inner ring)"` and false `"160 Ultra"` contradiction. |
| AP2-F40 | F | Spec lines 1242–1283: add `SubterraneanSettlement`, restore/sync `eval_world_sdf_3d` listing | `open` | `de350ed` | Open (Decision 4a.3/4b): revert hard-coded origin archetypes and restore synced field specification. |
| AP2-F41 | F | Spec lines 547–570: required vs derivable channels & drop->rebuild proof | `open` | `de350ed` | Open (Decision 4a.2): revert `"optional"` weakening and require drop->rebuild proof. |

---

## Appendix 3 — Parts 6, 7, 9: Geology, Caves, Constructed Spaces (`48` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP3-A1 | A | Fault strain accumulation, `MicroTremor` Theta event, `Psi` rumble, re-evaluate `SF < 1.08` spans | `open` | `776431b` | Open (`2.19`): fault strain increment is step-size dependent (`dt_ms` invariance broken). |
| AP3-A2 | A | Drive piezoelectric flashes from `GeologySample::piezo_active` + tremor/rockburst instead of firedamp | `open` | `776431b` | Open (`2.6`): piezo flash latches on instead of decaying after a tremor/rockburst. |
| AP3-A3 | A | Macro batholith cores with `25 km` contact aureole | `verified` | `776431b` | `geology.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-A4 | A | Dominator tree computation in `generate_dungeon` for lock-and-key gate edges | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-A5 | A | Build dungeon room adjacency from true BSP leaf face contact | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-A6 | A | Exploratory crosscuts, firedamp/collapse mine abandonment, abandoned-mine remains | `verified` | `776431b` | `constructed_spaces.cpp`, `infinite_world_spawning.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-A7 | A | Dart embrasures, audible tripwires & wear decals as trap telegraphs | `verified` | `776431b` | `infinite_world_geom_helpers.hpp`, `infinite_world_scene.cpp`; Gate 3 subtest 3.25 (`B-02`). |
| AP3-A8 | A | Hazard/clan blaze symbols, NPC blazes, 100 m rope-coil limit + `Dcal.guidelines`, transit `Kappa` entries | `verified` | `776431b` | `infinite_world_interactions.cpp`, `living_world.cpp`; Gate 3 subtest 3.25 (`B-02`). |
| AP3-A9 | A | Per-ore mineral assemblages driving collectible names | `verified` | `776431b` | `geology.cpp`, `infinite_world_spawning.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-A10 | A | Stalactite tip drip events emitted into `Psi` & `Hcal` | `open` | `776431b` | Open (`2.18`): `"speleothem_sync"` depends on mesher timing; drip test cannot fail. |
| AP3-B1 | B | Fix dipping fault global-`y` anchor & tile search across all 6 regimes | `verified` | `776431b` | `geology.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-B2 | B | Unfault along dip direction (horizontal + vertical) & include `y_prov` | `verified` | `776431b` | `geology.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-B3 | B | Dipole sum magnetic anomaly falling as `r^-3` over nearby magnetic bodies | `verified` | `776431b` | `geology.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-B4 | B | Set basalt `is_intrusion = false` | `verified` | `776431b` | `geology.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-B5 | B | Enforce `6.0 × 4.2 × 6.0 m` minimum room size after wall gap | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-B6 | B | Set secret wall thickness to `0.85 m` in game & text | `verified` | `776431b` | `infinite_world_planning.cpp`; Gate 3 subtest 3.12C (`B-02`). |
| AP3-B7 | B | Fix cave process precedence & unconditional fissure fallback (`2.5`) | `open` | `776431b` | Open (`2.5`): cave precedence in code (`talus > fissure > karst`) contradicts `SPECIFICATION.md` (`karst > talus > fissure`). |
| AP3-B8 | B | Coal stratigraphic column places seams between shale and sandstone | `verified` | `776431b` | `geology.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-B9 | B | Include macro coordinate in ore hash scope | `verified` | `776431b` | `geology.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-B10 | B | Set drapery `sss = 0.45`, selenite `sss = 0.65`, flowstone `roughness = 0.16` in shader | `verified` | `776431b` | `presentation.frag`; Gate 8 (`B-02`). |
| AP3-B11 | B | 8-sided pillars & stepped octagonal sanctum dais | `verified` | `776431b` | `infinite_world_geom_helpers.hpp`; Gate 3 subtest 3.25 (`B-02`). |
| AP3-C1 | C | Derive `has_gravity_sough`, `has_oak_shoring`, hoist stations & brattices causally | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-C2 | C | Organic settlement plot growth along walk graph from water/ore anchors | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-C3 | C | Real channel-based bridge orientation & `has_inverted_u_siphon` matching built geometry | `open` | `776431b` | Open (`2.12`): built bridge geometry still ignores planned bridge orientation. |
| AP3-C4 | C | Real overpasses, junctions, shafts & B-spline edges in `generate_cave_skeleton` | `verified` | `776431b` | `speleogenesis.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-D1 | D | Wire `DungeonPlan` & `LockKeyPlan` into playable dungeon SDF & entities | `open` | `776431b` | Open: capped to 6 rooms; lock-and-key gates/keys/levers/sluices not spawned from `LockKeyPlan` in play. |
| AP3-D2 | D | Wire `MinePlan` stopes, drifts, rails, hoist stations & `abandoned` into playable mines | `open` | `776431b` | Open: planner output trimmed/clamped in play. |
| AP3-D3 | D | Wire `SettlementPlan::plots` into playable settlement structures | `open` | `776431b` | Open: plots clamped/trimmed and anchored to hard-coded origin chunks. |
| AP3-D4 | D | Wire `generate_cave_skeleton` & `PassageProfile` into natural chunks | `open` | `776431b` | Open: capped to 2 cave edges in chunk builder. |
| AP3-D5 | D | Replace streamer speleothem placer with `generate_speleothems` (+ overburden checks) | `verified` | `776431b` | `speleogenesis.cpp`, `infinite_world_meshing.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-D6 | D | Pass `hydro.has_river_channel` & rule preset geothermal bias into streamer `GeologyContext` | `verified` | `776431b` | `infinite_world_planning.cpp`, `living_world.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP3-D7 | D | Use `geo.temperature_mK` for ambient temperature in play | `verified` | `776431b` | `infinite_world_interactions.cpp`; Gate 3 (`B-02`). |
| AP3-E1 | E | Assert every field of all 12 rock units against spec table | `verified` | `776431b` | Gate 4 subtest 4.11 (`B-02`). |
| AP3-E2 | E | Assert exact depth-regime boundaries (`-180,000` / `-180,001`, etc.) | `verified` | `776431b` | Gate 4 subtest 4.11 (`B-02`). |
| AP3-E3 | E | Assert ore model preconditions & grade ranges across scan | `verified` | `776431b` | Gate 4 subtest 4.11 (`B-02`). |
| AP3-E4 | E | Assert all 8 cave processes & exact `±4.0 m`, `-12.0 m` thresholds | `verified` | `776431b` | Gate 4 subtest 4.11 (`B-02`). |
| AP3-E5 | E | Zero floating geometry test for generated speleothems | `verified` | `776431b` | Gate 4 subtest 4.11 (`B-02`). |
| AP3-E6 | E | Dungeon assertions (room count 8–32, min extents, entry/sanctum/vault, adjacent edges) | `verified` | `776431b` | Gate 4 subtest 4.11 (`B-02`). |
| AP3-E7 | E | Mine assertions (recompute `J`, abandonment reasons) | `verified` | `776431b` | Gate 4 subtest 4.11 (`B-02`). |
| AP3-E8 | E | Settlement assertions (disjoint plots, all 7 kinds) | `verified` | `776431b` | Gate 4 subtest 4.11 (`B-02`). |
| AP3-E9 | E | Portal assertions (identical shared face pos/radius, empirical open rates) | `verified` | `776431b` | Gate 3 & Gate 4 (`B-02`). |
| AP3-E10 | E | Seed-independent Gate 3 check `T3:1077` | `verified` | `776431b` | Gate 3 (`B-02`). |
| AP3-F1..F6 | F | Spec fixes (cave precedence, >+200 m regime, regime temp bands, fault/fold defs, §1.2 float SDF, settlement hold coords) (`6` items) | `open` | `de350ed` | Open (Decisions 4a/4c): `de350ed` edits introduced contradictions on cave precedence, regime temp base, fault/fold grid, and weakened §1.2/§9.3.3. |

---

## Appendix 4 — Parts 8, 10: Hydrology, Gas, Rock, History, Ecology, Economy (`51` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP4-A1 | A | Surge triggers on sluice, excavation & `AquiferFlood` with conserved volume | `open` | `8cb4286` | Open (`2.2`/`2.3`): one sluice wheel opens all sluice gates (`infinite_world_interactions.cpp:567`); `"surge"` hard-codes sump 0 (`living_world.cpp:1377`). |
| AP4-A2 | A | Real `ActiveFire` flame sources tied to `safety_lamp_intact` | `open` | `8cb4286` | Open (`2.7`): braziers strip timber shoring in ~15 s. |
| AP4-A3 | A | Emit & consume `Psi` shockwave events on deflagration and roof collapse | `open` | `8cb4286` | Open: `Psi` shockwave consumer missing in shipping play loop. |
| AP4-A4 | A | Span degradation causes (excavation, ordinary fire burning shoring, seismic rate) | `open` | `8cb4286` | Open (`2.7`/`2.19`): brazier shoring burn defect & step-size-dependent fault strain. |
| AP4-A5 | A | Grid/chamber breathing gas & hypoxia at `X_O2 < 0.100` in play | `verified` | `8cb4286` | `infinite_world_interactions.cpp`, `apps/game/main.cpp`; Gate 3 subtest 3.25 (`B-02`). |
| AP4-A6 | A | Carved stelae from real `TreatyOrTrade`/`SiegeOrSkirmish` + projected flood/soot/barricade `Dcal` edits | `open` | `00cf096` | Open (`2.10`): soot/watermark `M` marks overwritten on chunk sync; stelae not rendered in game. |
| AP4-A7 | A | Enforce `min_regime`/`max_regime` species filtering in `step_ecology` | `verified` | `00cf096` | `living_world.cpp`; Gate 5 subtest 5.9D (`B-02`). |
| AP4-A8 | A | Queued recipe `duration_ticks` with mass conservation wired into play | `open` | `00cf096` | Open: `ActiveRecipeJob` / `queue_recipe_job` is test-only; play crafting uses instant `execute_recipe`. |
| AP4-A9 | A | `kReferenceCultures` table driving settlement planning, naming & music | `verified` | `00cf096` | `channels.{hpp,cpp}`, `constructed_spaces.cpp`, `living_world.cpp`, `apps/game/main.cpp`; Gate 5 subtest 5.9B (`B-02`). |
| AP4-B1 | B | Fixed-step `ClockSession` driver with `&sim_jobs` & `fixed_step_ms` in `run_play` | `verified` | `8cb4286` | `apps/game/main.cpp`; Gate 5 subtest 5.10 (`B-02`). |
| AP4-B2 | B | Exempt bulk `N2`/`O2` from buoyant sorting in 3-zone & 16×3×16 grid | `verified` | `8cb4286` | `hydro_gas_fire.cpp`; Gate 4 (`B-02`). |
| AP4-B3 | B | True Boyle's law `P = n_tot R T_mK / max(V_gross - V_water, V_gas_min)` | `verified` | `8cb4286` | `hydro_gas_fire.cpp`; Gate 4 (`B-02`). |
| AP4-B4 | B | True hydrostatic pipe surge dynamics with persistent flux & `sqrt(g h)` wave speed | `verified` | `8cb4286` | `hydro_gas_fire.cpp`; Gate 4 (`B-02`). |
| AP4-B5 | B | Volume-conserved paired carve + deposit collapse edit | `verified` | `8cb4286` | `rock_mechanics.cpp`; Gate 4 (`B-02`). |
| AP4-B6 | B | Barometric forcing on surface-linked chambers only (node-order invariant) | `verified` | `8cb4286` | `hydro_gas_fire.cpp`; Gate 4 (`B-02`). |
| AP4-B7 | B | Route recipe CO2 exhaust to the crafting hold's chamber | `verified` | `8cb4286` | `living_world.cpp`; Gate 5 (`B-02`). |
| AP4-B8 | B | Reynolds/Richardson mixing rate matching spec | `open` | `00cf096` | Open: spec §8.2.1 formula contradicts code (`de350ed`). |
| AP4-B9 | B | Align `step_world_tick` `dt_ms` parameter type across sub-steps & spec | `open` | `00cf096` | Open: §10.5 claims `int64_t` across all sub-steps while sub-steps take `int32_t`. |
| AP4-C1 | C | Causal epoch `run_world_genesis` replacing literal script | `open` | `00cf096` | Open: fixed 6-event founding sequence + quota dice; events do not read world state. |
| AP4-C2 | C | Real `R0..R4` realization tier conversions & grid demotion conserving 100% water & gas moles | `open` | `00cf096` | Open (`2.1`): `enable_spatial_gas_grid` copies chamber gas (duplicating moles) and demotion overwrites chamber; tier test hides duplication. |
| AP4-C3 | C | Physical trade caravans created, moved along paths & conserving cargo | `verified` | `00cf096` | `living_world.cpp`, `container_v2.cpp`; Gate 5 subtest 5.9E & Gate 6 (`B-02`). |
| AP4-C4 | C | Baseline + 6× acid iron corrosion affecting portcullis/rail state | `open` | `00cf096` | Open (`2.9`): corrosion keyed by span id instead of door/iron object id. |
| AP4-C5 | C | Rock precursor pops & rockburst spall edits/events consumed by audio/particles | `open` | `00cf096` | Open (`2.8`): precursor pop fires every tick rather than periodically. |
| AP4-C6 | C | Olfaction scent advection along conduit air flux wired to callers | `open` | `00cf096` | Open: scent advection is test-only (no game caller passes real values). |
| AP4-C7 | C | Hold charter scheduling, real `trapped`/`returned` states, stock-deducted moving rescue parties | `open` | `00cf096` | Open: expedition scheduling is test-only (not driven in live world). |
| AP4-C8 | C | Subjective `Kappa_a` parchment maps (passages, blazes, rumors) persisted & shown in-game | `open` | `00cf096` | Open (`2.11`): wrong map author used when acquiring/showing map. |
| AP4-D1 | D | Wire play gas, lamp, explosion, roof SF, wind & surge to authoritative `Hcal`/`Rho` | `open` | `8cb4286` | Open: table fallbacks remain in `infinite_world_interactions.cpp:53-54`. |
| AP4-D2 | D | Instantiate `SubmergedOrifice` and `PressurizedPipe` conduits in generated worlds | `verified` | `00cf096` | `living_world.cpp`; Gate 5 subtest 5.9B (`B-02`). |
| AP4-D3 | D | Apply simulation-written `Dcal.sdf_edits` (collapses, replayed carves) to game geometry | `verified` | `8cb4286` | `infinite_world_meshing.cpp`; Gate 3 subtest 3.25 (`B-02`). |
| AP4-D4 | D | Wire `ClockSession::advance_turn` into headless/tool mode | `verified` | `00cf096` | `apps/headless/main.cpp`; Gate 5 subtest 5.9G (`B-02`). |
| AP4-D5 | D | Persist all omitted simulation channels/fields in saves (`WLD3`) | `verified` | `8cb4286` | `container_v2.cpp`; Gate 6 (`B-02`, `330/330`). |
| AP4-E1 | E | Hand-computed known-answer `compute_hoek_brown_sf_q16` tests | `verified` | `00cf096` | Gate 4 subtest 4.12A (`B-02`). |
| AP4-E2 | E | Hand-computed flow-rate tests for all 4 conduit models + sealed chamber pressure | `verified` | `00cf096` | Gate 4 subtest 4.12B (`B-02`). |
| AP4-E3 | E | Exact boundary tests for safety lamp & LEL thresholds | `verified` | `00cf096` | Gate 4 subtest 4.12C (`B-02`). |
| AP4-E4 | E | Long-horizon multi-tick exact water & gas conservation test (10,000 ticks) | `verified` | `8a9ec7d` | Gate 4 subtest 4.12F (`B-02`, `5,119/5,119`). |
| AP4-E5 | E | Full authoritative hash covering conduits, surge grids, fires, span inputs, corrosion, inventories, caravans | `verified` | `9efa91a` | `channels.cpp`; Gate 5 & Gate 6 (`B-02`). |
| AP4-E6 | E | Exact field-by-field catalog assertions for 12 species, 18 goods, 12 recipes | `open` | `00cf096` | Open: Gate 5 subtest 5.9A checks counts/ranges rather than literal spec table values. |
| AP4-E7 | E | `step_rock_mechanics` outcome tests | `verified` | `00cf096` | Gate 4 subtest 4.12F (`B-02`). |
| AP4-E8 | E | Ecology tests: `<= 0.15` efficiency, zero-flux stillness, bounded predator biomass | `verified` | `00cf096` | Gate 5 subtest 5.9D (`B-02`). |
| AP4-E9 | E | Step-size invariance test for AMD pH rate (`50 ms` vs `1,000 ms`) | `verified` | `00cf096` | Gate 4 subtest 4.12D (`B-02`). |
| AP4-F1..F11 | F | Spec fixes F-1 to F-11 (`11` items) | `open` | `de350ed` | Open (Decision 4c): contradictions remain in §8.2.1 mixing law, §8.2.2 `T_ign`, §8.2.4 `P_baro`, §8.3.2 yielding support, §10.5 `ClockMode`/`dt_ms`. |

---

## Appendix 5 — Parts 11, 12: Physics, Combat, Navigation, Persistence (`50` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP5-A1 | A | Silt injection into `Hcal`/`M`, `25,000`-tick settling, fog `0.08..1.85`, honor `enable_silt_out` | `open` | `8cb4286` | Open: `D11` underwater silt counted 2–3× in shader/main; §11.1 weakening pending revert. |
| AP5-A2 | A | Persist all missing authoritative world fields in `WLD3` + v2.2.0 policy | `open` | `9efa91a` | Open (Decision 7 & `2.26`): WLD3 layout changed twice under one magic; v2.2.0 mismatch refusal needed. |
| AP5-A3 | A | Save & restore full play session state (`PLS2`) including authoritative body & visited chunks | `open` | `8cb4286` | Open (`2.15`, `N1`, `N2`): saves float eye instead of authoritative body; `PLS2.visited_chunks` unused. |
| AP5-A4 | A | Re-apply `w.Dcal.sdf_edits` to streamer & clear stale edits on F9/`--world` | `verified` | `8cb4286` | Gate 3 subtest 3.25 (`B-02`). |
| AP5-A5 | A | `EnvironmentProbe` wall slope + distinct ladder/rope/hoist flags, rough-rock climb, stamina regen | `verified` | `8cb4286` | `physics.{hpp,cpp}`; Gate 4 (`B-02`). |
| AP5-A6 | A | Compute, verify & enforce `content_manifest_hash` & `generator_bundle_hash` on load | `open` | `9efa91a` | Open (Decision 7): `generator_hash_mismatch` ignored by callers and skipped when all-zero. |
| AP5-A7 | A | Define & implement `SafeToSkip` and `Tombstone` record handling across compaction | `open` | `9efa91a` | Open (`2.23`): compaction drops `SafeToSkip` segments; §12.1.2 Tombstone replay text contradicts code. |
| AP5-B1 | B | Fix uint64 wrapping bounds checks in `container_v2.cpp` + offset/WLD validation | `verified` | `9efa91a` | `container_v2.cpp`; Gate 6 (`B-02`, `330/330`). |
| AP5-B2 | B | Preserve `world_id`/`master_seed`/hashes across torn-header recovery; refuse commit/compact if unknown | `verified` | `9efa91a` | `container_v2.cpp`; Gate 6 (`B-02`). |
| AP5-B3 | B | Open containers whose first commit was interrupted (empty generation 0) | `verified` | `9efa91a` | `container_v2.cpp`; Gate 6 (`B-02`). |
| AP5-B4 | B | Reconcile `lz_block_compress` vs `lz_block_decompress` ratio limit & `raw_bytes == 0` | `verified` | `9efa91a` | `container_v2.cpp`; Gate 6 (`B-02`). |
| AP5-B5 | B | Make `PhysicsWorld::move_character` the real player controller (no float master) | `open` | `8cb4286` | Open: float position re-seeds integer body on drift `> 250 mm` (`infinite_world_physics.cpp:202-216`). |
| AP5-B6 | B | Fix Swim buoyancy eye offset (`+280 mm`) & `dt_ms`-proportional buoyancy step | `verified` | `8cb4286` | `physics.cpp`; Gate 4 (`B-02`). |
| AP5-B7 | B | Gate melee & predator hits on `CombatSwingState::ActiveArc` driven by `Omega.now` | `verified` | `8cb4286` | `physics.cpp`, `infinite_world_interactions.cpp`; Gate 3 subtest 3.12B (`B-02`). |
| AP5-B8 | B | Map silt fog density cleanly across `0.08..1.85` over `25,000` ticks | `open` | `8cb4286` | Open (`D11`): double/triple-counted underwater in `presentation.frag` & `main.cpp`. |
| AP5-B9 | B | Excavate softened/ore bricks (matching §11.2 rule) & record exact hit-chunk `Dcal` deltas | `open` | `8cb4286` | Open: code digs any rock while §11.2 specifies GSI<50, coal, evaporite, ore or masonry. |
| AP5-B10 | B | Fix Tier 2 navigation: floor support, step-up matching `450 mm` controller, drop limits, Walk/Crawl clearance | `open` | `08b4891` | Open (`2.13`): Tier 2 plans `512 mm` steps that the `450 mm` character controller cannot climb. |
| AP5-B11 | B | Bisect echolocation march & wall thickness to `<= 1 mm` accuracy | `verified` | `8cb4286` | `physics.cpp`; Gate 4 (`B-02`). |
| AP5-B12 | B | Sphere buoyancy volume `4/3 pi r^3` and realistic boulder density | `open` | `08b4891` | Open (`2.14`): spall boulders have density `< 1.0` (lighter than water, float instead of sink). |
| AP5-B13 | B | True Coulomb static/dynamic friction proportional to normal impulse | `verified` | `08b4891` | `physics.cpp`; Gate 4 subtest 4.13B (`B-02`). |
| AP5-B14 | B | Hypothermia stamina/shivering onset at exact `35.0 C` | `verified` | `8cb4286` | `physics.cpp`; Gate 4 (`B-02`). |
| AP5-B15 | B | Strictly increasing `record_sequence` persisted across reopen (overflow/wrap safe) | `open` | `9efa91a` | Open (`2.22`): `next_record_seq_` wrap handling defect. |
| AP5-B16 | B | Multi-tick smooth Mantle requiring full standing clearance | `verified` | `8cb4286` | `physics.cpp`; Gate 4 subtest 4.13A (`B-02`). |
| AP5-B17 | B | Crouch footstep attenuation `-12 dB` (`0.251`) driven by `footstep_db` | `verified` | `8cb4286` | Gate 3 subtest 3.12A (`B-02`). |
| AP5-C1..C3 | C | Real header hashes, real `DerivedCache`, strict `RuleConfig` preset verification (`3` items) | `open` | `08b4891` | Open (`2.24`): silent preset fallback defect in `container_v2.cpp`. |
| AP5-D1 | D | Wire `water_current_mm_s` into rigid-body buoyancy & drag | `open` | `08b4891` | Open (`2.4`): river/surge current overwritten (`infinite_world_physics.cpp:346`). |
| AP5-D2 | D | Auto `compact()` in live game saves with checked error handling | `open` | `8cb4286` | Open (`2.25`): `compact()` return error ignored in `apps/game/main.cpp`. |
| AP5-D3 | D | Expose `drop_derivable_caches` via `islwe_worldtool drop-caches` | `verified` | `8cb4286` | `tools_common.cpp`, `apps/worldtool/main.cpp`; Gate 6 (`B-02`). |
| AP5-D4 | D | Wire Tier 1 portal graph guidance into Tier 2 A* | `verified` | `08b4891` | `infinite_world_physics.cpp`, `infinite_world_entities.cpp`; Gate 4 subtest 4.13C (`B-02`). |
| AP5-D5 | D | Emit explicit F5/F9 save/load error captions | `verified` | `8cb4286` | `apps/game/main.cpp`. |
| AP5-D6 | D | Write survey hammer echolocation delay/drumminess into `Psi` | `verified` | `8cb4286` | `infinite_world_interactions.cpp`; Gate 3 (`B-02`). |
| AP5-D7 | D | Wire player shoring placement to `w.Rho` via `"shore"` command | `verified` | `8cb4286` | `infinite_world_interactions.cpp`, `living_world.cpp`; Gate 3 (`B-02`). |
| AP5-E1..E7 | E | Golden save/LZ byte vectors, negative parsing, malformed LZ, 6 `move_character` modes, rigid-body, save/reload round-trip (`7` items) | `verified` | `08b4891` | Gate 4 (`B-02`, `5,119/5,119`) & Gate 6 (`B-02`, `330/330`). |
| AP5-F1..F9 | F | Spec fixes for Parts 11 & 12 (`9` items) | `open` | `de350ed` | Open (Decisions 4b/4c): §11.1 dive/silt weakenings; §12.1.3 checkpoint/`TxBegin`/`TxCommit`/`Tombstone` & §12.2 LZ listing contradictions. |

---

## Appendix 6 — Parts 13, 14: Assets, Materials, Audio, Speech, Text (`48` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP6-A1 | A | Hermite Dual-Contouring CSG module in `islwe_media` | `verified` | `27ea85c` | `geometry_assets.{hpp,cpp}`; Gate 7 subtest 7.1A (`B-02`). |
| AP6-A2 | A | Catmull-Clark (quads) & Loop (triangles) subdivision | `verified` | `27ea85c` | `geometry_assets.{hpp,cpp}`; Gate 7 subtest 7.1B (`B-02`). |
| AP6-A3 | A | 64-iteration CG LSCM UV unwrapping + deterministic Skyline rectangle packing | `verified` | `27ea85c` | `geometry_assets.{hpp,cpp}`; Gate 7 subtest 7.1C/7.2 (`B-02`). |
| AP6-A4 | A | 3D bracketed L-system flora (Plant fronds) | `verified` | `27ea85c` | `geometry_assets.{hpp,cpp}`; Gate 7 subtest 7.1D (`B-02`). |
| AP6-A5 | A | Non-homogeneous Poisson process (NHPP) event scheduler for 7 ambience families | `verified` | `27ea85c` | `audio_synth.{hpp,cpp}`; Gate 7 subtest 7.4E (`B-02`). |
| AP6-A6 | A | Complete missing recipe components across all 16 simplified recipes | `verified` | `27ea85c` | `geometry_assets.cpp`; Gate 7 subtest 7.2 (`B-02`). |
| AP6-B7..B21 | B | Reconcile Klatt formants/lip rad/closure/frication/conjunctions, modal, waveguide, bubble, diffraction formula, ER ring, stealing, tubes, XPBD cloth, `PbrMaps` (`15` items) | `open` | `27ea85c` | Open (Review 1 Part 3 §6): Klatt formant table (§14.4.2) and diffraction cutoff formula (§14.2) still disagree with `SPECIFICATION.md`. |
| AP6-C22..C25 | C | Tessellated metal plate, Voronoi limestone, 32-iter heat skinning, complete Latin Extended-A + full UAX #9 Bidi resolver (`4` items) | `open` | `27ea85c` | Open (`D9` & Decision 5): `text_shaper.cpp` is a single-level subset missing X1–X10, isolates, BN, LRM/RLM, and has wrong Arabic character classes. |
| AP6-D26..D31 | D | Wire `compute_portal_diffraction`, 12 PBR classes, all 27 recipes, bone weights/anchors, 7 ambiences into `islwe_game` (`6` items) | `verified` | `27ea85c` | `apps/game/*`; Gate 7 subtest 7.8 (`B-02`, `865/865`). |
| AP6-E32..E41 | E | Collapse 153,600-loop check + exact FDN/Sabine/ITD/pinna/echo/synth/music/Klatt/UAX #9 Bidi conformance vectors (`10` items) | `open` | `27ea85c` | Open: no UAX #9 conformance vectors (`BidiCharacterTest`-style) or Arabic HUD golden test in Gate 7; `dev` Gate 7 failed `D15` (`B-11`). |
| AP6-F42..F48 | F | Spec fixes for Parts 13 & 14 (`7` items) | `open` | `de350ed` | Open (Decisions 4c/5/6): lexicon reverted to `provenance unconfirmed`; §14.4.3 Klatt stages/Q16 recurrence & §14.5 UAX #9 text need reconciliation. |

---

## Appendix 7 — Parts 16, 17: Renderer, Platform, Audio Device, Loopback QA (`30` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP7-A1..A2 | A | `--quality` in game + showcase renderer re-init, consume `max_point_lights`/`volumetric_dust_enabled`/`pbr_texture_size` (`2` items) | `open` | `39cabf4` | Open: `D8` lost LOD1/LOD2 horizon; Gate 8 tier test tautological. |
| AP7-A3..A5 | A | XInput buttons & triggers, Wayland pointer constraints/relative pointer, hardware-free `AudioDevice::pump` clock (`3` items) | `open` | `fab3162` | Open: `D4` XInput buttons never release on Windows; `D15` `dev.pump(0u)==0u` failed in `B-11`. |
| AP7-B6 | B | Reconcile verbatim shaders in `SPECIFICATION.md` §16.3 with `islwe_render_vk/shaders/*.{vert,frag}` + drift guard | `closed-spec` | `de350ed` | `scripts/sync_spec.py --check` verifies verbatim match (`SPECIFICATION.md` §16.3). |
| AP7-B8 | B | Fix underwater silt fog double-counting & dry-air `0.028f` fog in `islwe_game` | `open` | `39cabf4` | Open (`D11`): silt still added 2–3× across `main.cpp` and `presentation.frag`. |
| AP7-B7, AP7-B9..B13 | B | Guard `capture_screenshot_bmp`, fix Win32 keys, gamepad bindings, resize, checked `VkResult`s, fence/shadow safety (`6` items) | `open` | `fab3162` | Open: `D5` fence reset before fallible grows hangs permanently; `D13` shadow cubemap reconfigure leaves dangling view on failure & `vkQueueWaitIdle` per upload; `N3` pre-pass missing `invariant gl_Position`. |
| AP7-C14..C15 | C | Effective QA `stance` via `PlayState` & distinct `sluice` action (`2` items) | `verified` | `a352f76` | `apps/game/main.cpp`, `infinite_world_interactions.cpp`; Gate 5 & Gate 6 (`B-02`). |
| AP7-D16..D17 | D | `WindowConfig::video = false` on offscreen paths & `F6` diagnostic shade modes (`2` items) | `verified` | `39cabf4` | `apps/{game,editor,showcase}`; Gate 7 & Gate 8 (`B-02`). |
| AP7-E18..E21, AP7-E23 | E | Harden & test `LoopbackQaServer` (real game handler), `AudioDevice`, CPU renderer, platform key-map tests (`5` items) | `open` | `a352f76` | Open: Gate 6 QA server test drives an echo handler instead of game's; Gate 7 failed `headless` link (`B-13`) and `dev` `D15` (`B-11`). |
| AP7-E22 | E | Gate 8 mandatory 19-capture reference check + BMP header + legacy/non-sRGB/Low-tier tests | `open` | `8a9ec7d` | Open (`N5`/`N6`): `check_optional_reference_image_256x144` still skips silently if missing; HUD threshold loosened `55 -> 105`; references self-generated on Iris Xe with `validation=false`. |
| AP7-F24..F30 | F | Spec fixes for Parts 16 & 17 (`7` items) | `open` | `de350ed` | Open (Decision 4c): contradictions in §16.4 readback/non-sRGB, §17.1/§17.3 input & QA protocol, §17.2 silent underflow accounting. |

---

## Appendix 8 — Parts 18–20: Applications, Budgets, Verification Suite (`48` items)

| ID | Group | Requirement Area | Status | Commit | Guarding Test / Evidence |
| :--- | :---: | :--- | :---: | :---: | :--- |
| AP8-A1 | A | Connect play to `world::World` via deterministic command sink & true channel ownership | `open` | `8cb4286` | Open (`AP2-D24`): streamer still owns living entities/props in float; float master >250 mm. |
| AP8-A2 | A | Mount `.islwepak` mod packages at startup + symlink/entry-limit rejection | `verified` | `a352f76` | `mod_sandbox.cpp`, `tools_common.cpp`; Gate 6 (`B-02`, `330/330`). |
| AP8-A3 | A | Complete showcase tabs, controls, audio/culture/FDN/sim readouts & CLI | `verified` | `39cabf4` | `apps/showcase/main.cpp`. |
| AP8-A4 | A | Game quality tier selector (`--quality` + in-game menu) + automated Low==Ultra test | `open` | `39cabf4` | Open: `D8` horizon loss; no committed Low==Ultra automated test. |
| AP8-A5 | A | Editor `--world` load/save & camera-chunk inspection | `verified` | `39cabf4` | `apps/editor/main.cpp`. |
| AP8-A6 | A | Gate `audio_underflows` in budget verification with meaningful test | `open` | `39cabf4` | Open: `audio_underflows` is always 0 on hardware-free silent clock; needs fault-injection underflow test. |
| AP8-A7 | A | Full play-session save/restore (`PLS2` + F5/F9/`--world` + v2.2.0 refusal) | `open` | `8cb4286` | Open: `N1` phantom shoring, `N2` all-agent explored restore, float eye saved, v2.2.0 mismatch not refused. |
| AP8-A8 | A | Queued captions & resolution-scaled HUD radar/prompt/death banner | `verified` | `39cabf4` | `apps/game/game_hud.{hpp,cpp}`. |
| AP8-A9 | A | Windows XInput buttons/triggers + mouse button remapping | `open` | `39cabf4` | Open (`D4`): XInput buttons never release on Windows. |
| AP8-B1 | B | Fixed-step decoupled tick (`ClockSession` 20 Hz) | `verified` | `8d053e2` | `apps/game/main.cpp`; Gate 5 subtest 5.10 (`B-02`). |
| AP8-B2 | B | Keys `1–4` gram-balanced recipes in `w` (`execute_recipe`) | `verified` | `8cb4286` | `apps/game/main.cpp`; Gate 5 (`B-02`). |
| AP8-B3 | B | Remove `if (!recording_replay)` divergence in play loop | `verified` | `8cb4286` | `apps/game/main.cpp`. |
| AP8-B4 | B | Real shaft traversal in showcase `--smoke` | `verified` | `39cabf4` | `apps/showcase/main.cpp`. |
| AP8-B5 | B | Reconcile budget cache sizes with LOD residency (`D8`) | `open` | `de350ed` | Open: `D8` loses LOD1/LOD2; spec falsely claims `"up to 160 Ultra"` vs code `96`. |
| AP8-B6 | B | Enforce flicker cap on ALL lights (including bioluminescence `D12`) | `open` | `a352f76` | Open (`D12`): `presentation.frag:445` `0.90 + 0.10*sin` uncapped; Gate 3 flicker test measures a constant light. |
| AP8-B7 | B | LZ ratio slack alignment (`kLzBlockMaxMatchLen = 180` + writer `None` fallback) | `verified` | `9efa91a` | `container_v2.cpp`; Gate 6 (`B-02`). |
| AP8-C1 | C | Real `main_thread_mesh_stalls_` counter | `verified` | `0a8f383` | `infinite_world_meshing.cpp`; Gate 3 subtest 3.23 (`B-02`). |
| AP8-C2 | C | Real renderer VRAM accounting | `verified` | `39cabf4` | `VulkanRenderer::allocated_vram_bytes`; Gate 3 (`B-02`). |
| AP8-C3 | C | Real editor Panel 3 (`Theta` vs `Kappa`) | `verified` | `39cabf4` | `apps/editor/main.cpp`. |
| AP8-C4 | C | Real showcase gas/lamp/silt simulation | `verified` | `39cabf4` | `apps/showcase/main.cpp`. |
| AP8-C5 | C | Define `--slice` CLI option consistently across code & spec | `verified` | `39cabf4` | `apps/game/game_cli_modes.cpp`. |
| AP8-C6 | C | Real `bridge_perpendicular_to_river` geometry check | `verified` | `776431b` | `constructed_spaces.cpp`; Gate 4 subtest 4.11 (`B-02`). |
| AP8-D1 | D | Wire `sort_mod_packages_deterministic` / `validate_mod_package` | `verified` | `39cabf4` | `apps/game/main.cpp`; Gate 6 (`B-02`). |
| AP8-D2 | D | Surface simulation channels (`Hcal`/`Rho`/`Psi`/`Dcal`/`A`) in play | `verified` | `8cb4286` | Gate 3 subtest 3.25 (`B-02`). |
| AP8-D3 | D | Authoritative `PhysicsWorld::move_character` in play (no float master) | `open` | `8cb4286` | Open: float re-seed above `250 mm` drift remains. |
| AP8-D4 | D | Real game world field in `islwe_headless hash-geometry` | `open` | `8cb4286` | Open: `headless hash-geometry` builds a separate `SdfGraph` rather than sharing the game world field. |
| AP8-E1..E2, AP8-E4..E11, AP8-E14..E15 | E | `verify_islwepak` overflow + fuzz targets, bounded `ReplaySession` `end_tick`, 6-face seam test, 7th torn-write phase, BLAKE3 vectors, zero-solar, LEL/lamp, inertia/material, payload bit-flip, sandbox, distinct check-site reporting (`12` items) | `verified` | `a352f76` | Recorded clean-tree run `B-02` (`7,504/7,504` across `1,424` sites on `determinism`/`release`). |
| AP8-E3 | E | Cross-config determinism (`dev`, `release`, `determinism`, `headless`) | `open` | `b8ec867` | Open: `D2` fixed in `b8ec867`, `headless` `islwe_tests` failed link (`B-13`), `dev` CTest failed (`B-11`). |
| AP8-E12 | E | Full CLI coverage (`worldtool`, `headless`, `game`, `assetc`, negative exit 2) | `open` | `de350ed` | Open: CLI matrix not yet recorded in `docs/VERIFICATION.md`. |
| AP8-E13 | E | Gate 8 HUD banner text legibility verification | `open` | `8a9ec7d` | Open (`N5`): threshold loosened `55 -> 105` without measured sRGB justification. |
| AP8-F1..F7 | F | Spec fixes for Parts 18–20 (`7` items) | `open` | `de350ed` | Open (Decisions 4b/4c): §19.2 performance target narrowed with undated `~17 FPS`; §18 `--slice`/`--inspect-presentation` contradictions. |
