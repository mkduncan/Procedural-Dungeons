# Mandatory Pre-Release Phase-Exit Audit — `v3.2.1` (Phases 1–4)

- **Scope:** Read-only pre-release phase-exit audit of `docs/CONFORMANCE.md`, `docs/conformance/part-01.md`–`part-16.md`, and Phases 1–4 runtime/test coverage on the `v3.2.1` branch stack (covering PRs #58–#78 (`55ba3d5`), prior to tagging `v3.2.1`).
- **Date:** 2026-12-19 UTC
- **Automated scripts:** `python scripts/verify_doc_counts.py` EXIT 0 (`2,482` `§` citations, matching CI run `50453455541` on `63b2ddf`); `python scripts/sync_spec.py --check` EXIT 0 (`1` verbatim block `upg_backend_v1.h` matched).
- **`SPECIFICATION.md` Appendix B:** `Open items: 0` confirmed (`ISLWE-MONO-SPEC-3.0`, version `3.0.6`).

## Headline Verdict
- **`3 / 4` previously-`verified` parent rows HOLD:** `§3.3`, `§14.5` (under owner Decision 5), and `GATE-1`.
- **`1 / 4` previously-`verified` parent row REVERTED `verified -> open`:** `ALG-ENCOUNTER-NWAY-v3` (`ALG-05`, plus child `6.2-R1` in `docs/conformance/part-06.md`).
- **2 additional child lines REVERTED for strict consistency with `ALG-07` / `ALG-09`:** `10.1-R1` (`docs/conformance/part-10.md`) and `10.3-R2` (`docs/conformance/part-10.md`).
- **Post-revert ledger rollup (`121` parent units):** **`3` `verified`**, **`0` `implemented`**, **`112` `open`**, **`3` `hardware-gated`**, **`3` `deferred`** (vs. `v3.2.0`'s `35` `verified`).
- **Post-revert requirement-line counts (`411` total):** **`195` `verified`**, **`204` `open`**, **`9` `deferred`**, **`3` `hardware-gated`** (down from `199` / `200` after reverting `ALG-05`, `6.2-R1`, `10.1-R1`, and `10.3-R2`).
- **`0` `open` lines across all 16 part files lack an explicit downstream phase (`Phase 5–12`).**

## Why `ALG-ENCOUNTER-NWAY-v3` (`ALG-05`) & `6.2-R1` Reverted to `open` (Phase 5/6)
1. `synthesize_district_network` (`libs/L4_generation/src/speleogenesis.cpp:2911-2921`) re-runs `resolve_nway_encounters` on parent-sliced edges (hardcoded `rock_gsi = 70`, `hydraulic_head_m = 8` vs. Region call `hydraulic_head_m = 12` at `:2731`), overwriting `dist.edges[rf.local_ordinal].resolved_p0_mm/p1_mm` away from the committed parent Region skeleton (`6.2-R3`).
2. Both runtime call sites (`:2730-2738`, `:2912-2921`) ignore `nway.converged`, and `net.encounter_resolutions` / `dist.encounter_resolutions` have `0` readers anywhere in `libs/` or `apps/` (`Intersect` emits no explicit junction/breach portal or historical event; `ReserveForHistoricalBreach` is write-only).
3. Runtime passes cave edges only (no rivers, mines, dungeons, or roads; `hard_lock`, `res_priority`, `history_age`, and `historical_breach_candidate` default to `false`/`0`); `resolve_nway_encounters` (`:1641-1652`) does not skip adjacent edges sharing a vertex `u`; `eval_morph_generic` (`:2798-2804`) evaluates pre-resolution `net.nodes[idx].region_local_mm` rather than `resolved_p0_mm/p1_mm`; uses straight segments in `double` + `uint64_t feature_id` rather than 3D spline sweeps + `StableId`.
4. `gate_4` (`4.21`, `4.27(a)`, `4.27(b)`) uses the 4-arg legacy overload, omits `clamp_to_env` / `env_62` checks, passes degenerate `{}` zero-length segments for the 6-key tie-break without asserting `winner_feature_id` / stationary winner, fails to isolate `d_sampling` / `d_structural` / `d_hydraulic` / `profile.min_septum_mm > 2,400` / `needed_shift > 18,000` / Philox `Reroute`, omits clamping assertions for 6 profile fields and canonical constants of archetypes `1, 3, 4, 5`, and runs `max_retries = 2u` instead of `4`.

## Why `10.1-R1` & `10.3-R2` Reverted to `open` (Phase 6)
- `10.1-R1`: `sample_audit_40_rows_pr49_55.md` #25 (`ALG-07`) found `CulturalProgramKind::SunkenSanctuary` has `0` callers in `libs/`/`apps/` and the canonical `(priority_class DESC, production_id ASC, candidate_ordinal ASC)` tie-break is untested (deleting the sort fails `0` tests).
- `10.3-R2`: `sample_audit_40_rows_pr49_55.md` #26 (`ALG-09`) found `route_mine_haulage_astar` (`libs/L4_generation/src/constructed_spaces.cpp:975`) can emit a vertical segment exceeding `<= 8%` grade on fallback, and `gate_4` `4.31(b)` omits hazard avoidance and individual 4-reason abandonment checks.

## Additional Citation & Formatting Fixes Applied
- `docs/conformance/part-10.md` (`10.2-R3`): confirmed `\|\|` already escaped (no GFM table column split).
- `docs/conformance/part-14.md` (`14.5-R1`, `14.5-R2`): fixed Req IDs `1.4-R3` -> `1.4-R3c`, `2.1-R5` -> `2.1-R5b`/`2.1-R5c`/`2.1-R6b`.
- `docs/conformance/part-03.md` (`3.1-R8`): removed stale `"geology.hpp uses raw uint64_t"` (`geology.hpp:122` uses `GeologicAgeYears`).
- `docs/conformance/part-03.md` (`3.6-R13`): removed `--hardware-tier` from `"0 CI invocations"` (`ci.yml` invokes it; `--rules-toml`/`parse_toml` remain 0).
- `docs/conformance/part-16.md` (`16.2-R3`): updated `"validated on windows-msvc CI"` to all 4 CI platforms.
- `docs/conformance/part-02.md`: reordered `2.3-R4b` before `2.3-R4c`.
- `docs/CONFORMANCE.md` (`ALG-HISTORY-COMPACT-v3`): updated `"0 runtime callers"` to note it is called in `run_world_genesis` & `step_world_tick` and appends summary stubs without evicting `Theta.events`.
- `docs/CONFORMANCE.md` (`§12.3`, `ALG-26`, `ALG-28`) & `docs/STATUS.md` (`§12`): removed stale `3.2.1 +` prefix.
- `docs/CONFORMANCE.md` (`ALG-06`) & `docs/conformance/part-16.md` (`ALG-06`): clarified `7.2-R7` is `Ph 5/10` (not `Ph 5`).
- `docs/CONFORMANCE.md` (`GATE-3`): included gas/fire (`Ph 5`) & `R4`-promote receipts (`Ph 6`).
- `docs/CONFORMANCE.md` (`S02`) & `docs/conformance/part-16.md` (`S02-R1`): clarified wording after `ALG-05` revert (`ALG-05` open `Ph 5/6`; `Recast` open `Ph 6`).
