# ARM64 Per-Stage Tick Timing Spread (`ARM64-10`, 10 Trials)

- **Workflow:** `.github/workflows/probe-arm64-tick-stages.yml` (temporary; `workflow_dispatch` on `main`, deleted in PR #78, temporarily restored in PR #86 for the post-fix 30-trial verification below, and deleted again in PR #88)
- **Run:** [`50435462633`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50435462633) (`11/11` jobs completed `success`, 2026-12-19, commit `e0b3b8d`)
- **Runner:** `ubuntu-24.04-arm` (4 vCPU ARM64, `LP_NUM_THREADS=2`, single GCC 14 `determinism` binary built once in `build-arm64`)
- **Configurations per trial (`--verify-budgets --runs 3 --frames 20`):**
  - `CI_EXACT`: `--threads 4 --offscreen-render` (matches `ci.yml` `linux-arm64` step)
  - `NO_RENDER`: `--threads 4` (no Lavapipe Vulkan renderer)
  - `T1_RENDER`: `--threads 1 --offscreen-render` (single-threaded `JobSystem` + single-threaded `InfiniteWorldStreamer`)

## Summary & Root Cause

*(Corrected `2026-12-19`: the earlier wording claiming "All variance comes from the exact three stages" and that every other stage was "flat across all 30 runs (within 3 us of `T1_RENDER`)" was inaccurate.)* In the pre-fix `e0b3b8d` 10-trial data (`50435462633`), the **dominant** variance came from the three stages that invoke `JobSystem::parallel_for_deterministic` (`s6_gas_fire`, `s3_rock_mech`, `s7_eco_econ`), while several other stages also varied:

- **Dominant variance (parallel micro-dispatch stages):** `s6_gas_fire` (`CI_EXACT` `145–1,259 us`, spread `1,114 us`; `NO_RENDER` `863–2,138 us`, spread `1,275 us`; `T1_RENDER` `64–77 us`, spread `13 us`), `s3_rock_mech` (`CI_EXACT` `269–610 us`, spread `341 us`; `NO_RENDER` `389–1,588 us`, spread `1,199 us`; `T1_RENDER` `2–3 us`, spread `1 us`), and `s7_eco_econ` (`CI_EXACT` `24–396 us`, spread `372 us`; `NO_RENDER` `278–737 us`, spread `459 us`; `T1_RENDER` `14–20 us`, spread `6 us`).
- **Additional stages that varied:** `s5_hydrology` (`CI_EXACT` `19–40 us`, spread `21 us`, single-tick max `32–84 us`; `NO_RENDER` `16–38 us`, spread `22 us`, max `24–84 us`; `T1_RENDER` `19–35 us`, spread `16 us`, max `24–61 us`), `s8_barrier` (`CI_EXACT` `16–22 us`, spread `6 us`, max `22–53 us`; `NO_RENDER` `16–21 us`, spread `5 us`, max `22–46 us`; `T1_RENDER` `16–20 us`, spread `4 us`, max `21–61 us`), `det_hash` (`CI_EXACT` `17–21 us`, spread `4 us`, max `349–438 us`; `NO_RENDER` `17–21 us`, spread `4 us`, max `347–435 us`; `T1_RENDER` `17–21 us`, spread `4 us`, max `347–440 us`), `s9_fidelity` (`CI_EXACT` `0–2 us`, spread `2 us`, max `2–10 us`; `NO_RENDER` `0–1 us`, spread `1 us`, max `2–3 us`; `T1_RENDER` `0–1 us`, spread `1 us`, max `2–25 us`), plus single-tick max jitter on `s1_events` (`NO_RENDER`/`T1_RENDER` max `1–2 us`) and `s2_entity_soa` (`NO_RENDER` max `1–10 us`). Only `s4_conduits` remained `0–0 us` avg and `1–1 us` max across all 30 pre-fix runs.

- **`T1_RENDER` (1T, 10/10 `ok=true`):** `sim_tick_avg_us` `136–183 us` (median `175.0 us`, spread `47 us`, max single tick `622 us`). True compute cost: `s3_rock_mech` `2–3 us`, `s6_gas_fire` `64–77 us`, `s7_eco_econ` `14–20 us`.
- **`CI_EXACT` (4T + Lavapipe, 10/10 `ok=true`, though 5/10 trials had `run 0 > 4,000 us` up to `5,340 us`):** `sim_tick_avg_us` `349–1,673 us` (median `995.0 us`, spread `1,324 us`, max single tick `11,948 us`). `s3_rock_mech` jumps to `269–610 us` (`max 5,016 us`), `s6_gas_fire` to `145–1,259 us` (`max 8,013 us`, spread `1,114 us`), `s7_eco_econ` to `24–396 us` (`max 3,949 us`).
- **`NO_RENDER` (4T, NO Lavapipe, 9/10 `ok=true` — Trial 3 missed budget at `4,383 us > 4,000 us`, `runs=[5049, 4193, 4383]`):** `sim_tick_avg_us` `868–4,383 us` (median `2,018.0 us`, spread `3,515 us`, max single tick `11,835 us`). This rules out Lavapipe software rendering (`CI_EXACT` is actually faster than `NO_RENDER` on `run 2` because Lavapipe frame rendering lets `InfiniteWorldStreamer` drain its initial chunk-mesh burst between ticks).
- **Root cause:** `libs/L5_simulation` (`rock_mechanics.cpp:289`, `hydro_gas_fire.cpp:1185,1338`, `living_world.cpp:1271`) dispatched tiny per-struct loops (`n >= 2`, total compute `2–20 us`) through `JobSystem::parallel_for_deterministic`, and `libs/L0_core/src/job_system.cpp:134-157` unconditionally blocked on `done_cv.wait()` until every queued helper lambda executed—even after the calling thread had already completed all items in `run_slice()`. While `InfiniteWorldStreamer(4)`'s 4 CPU-bound meshing workers saturated all 4 vCPUs, waiting for an unstarted helper thread to receive a Linux CFS timeslice stalled the simulation thread by `1–8 ms` per tick (also explaining the `CI-66m` Linux Clang `4,762 us` miss).
- **Fix (PR #78):** (1) Replace the unconditional `remaining` wait in `JobSystem::parallel_for_deterministic` with an atomic `kClosed | active_helpers` gate so the caller returns immediately once all work is done without waiting on unstarted queued helpers (while still waiting via `done_cv` for any helper that entered `run_slice()` before `kClosed`); (2) raise the micro-dispatch threshold on the 4 tiny per-struct loops (`rock_mechanics.cpp:288`, `hydro_gas_fire.cpp:1185,1338`, `living_world.cpp:1271`) to `>= 64` items (leaving heavy multi-grid loops `grids.size() > 1u` parallel). No budget, thread count, run count, or deterministic output (`0/70` golden hashes) is changed.

## `CI_EXACT` (`ok = 10/10`, `sim_tick_avg_us` min `349` / med `995.0` / max `1673` us, spread `1324` us)

| Stage | Avg Min (us) | Avg Median (us) | Avg Max (us) | Avg Spread (us) | Single-Tick Max Range (us) |
|---|---:|---:|---:|---:|---:|
| `s1_events` | 0 | 0.0 | 0 | 0 | 1–1 |
| `s2_entity_soa` | 0 | 0.0 | 0 | 0 | 1–1 |
| `s3_rock_mech` | 269 | 431.0 | 610 | 341 | 2730–5016 |
| `s4_conduits` | 0 | 0.0 | 0 | 0 | 1–1 |
| `s5_hydrology` | 19 | 35.5 | 40 | 21 | 32–84 |
| `s6_gas_fire` | 145 | 924.5 | 1259 | 1114 | 946–8013 |
| `s7_eco_econ` | 24 | 328.5 | 396 | 372 | 52–3949 |
| `s8_barrier` | 16 | 20.5 | 22 | 6 | 22–53 |
| `s9_fidelity` | 0 | 1.0 | 2 | 2 | 2–10 |
| `det_hash` | 17 | 20.0 | 21 | 4 | 349–438 |

| Trial | `ok` | Median `sim_tick_avg_us` | `sim_tick_max_us` | Per-Run Avgs (us) | `s3` avg | `s6` avg | `s7` avg |
|---:|:---:|---:|---:|---|---:|---:|---:|
| 1 | `true` | 1,413 | 7,585 | `[3179, 1413, 256]` | 269 | 983 | 306 |
| 2 | `true` | 1,058 | 11,948 | `[5340, 1058, 338]` | 510 | 1,259 | 394 |
| 3 | `true` | 359 | 9,186 | `[4921, 359, 344]` | 528 | 1,042 | 224 |
| 4 | `true` | 1,673 | 9,595 | `[3295, 1673, 334]` | 434 | 892 | 351 |
| 5 | `true` | 349 | 3,228 | `[349, 961, 268]` | 297 | 145 | 24 |
| 6 | `true` | 663 | 9,401 | `[3403, 663, 328]` | 355 | 793 | 232 |
| 7 | `true` | 564 | 8,068 | `[4244, 564, 323]` | 544 | 703 | 381 |
| 8 | `true` | 932 | 7,838 | `[3663, 932, 321]` | 285 | 957 | 313 |
| 9 | `true` | 1,064 | 10,112 | `[4517, 1064, 325]` | 428 | 1,059 | 396 |
| 10 | `true` | 1,111 | 10,034 | `[4262, 1111, 326]` | 610 | 862 | 344 |

## `NO_RENDER` (`ok = 9/10`, `sim_tick_avg_us` min `868` / med `2018.0` / max `4383` us, spread `3515` us)

| Stage | Avg Min (us) | Avg Median (us) | Avg Max (us) | Avg Spread (us) | Single-Tick Max Range (us) |
|---|---:|---:|---:|---:|---:|
| `s1_events` | 0 | 0.0 | 0 | 0 | 1–2 |
| `s2_entity_soa` | 0 | 0.0 | 0 | 0 | 1–10 |
| `s3_rock_mech` | 389 | 550.0 | 1588 | 1199 | 2739–5060 |
| `s4_conduits` | 0 | 0.0 | 0 | 0 | 1–1 |
| `s5_hydrology` | 16 | 31.5 | 38 | 22 | 24–84 |
| `s6_gas_fire` | 863 | 1173.0 | 2138 | 1275 | 4360–8019 |
| `s7_eco_econ` | 278 | 395.0 | 737 | 459 | 1931–3944 |
| `s8_barrier` | 16 | 20.0 | 21 | 5 | 22–46 |
| `s9_fidelity` | 0 | 1.0 | 1 | 1 | 2–3 |
| `det_hash` | 17 | 20.5 | 21 | 4 | 347–435 |

| Trial | `ok` | Median `sim_tick_avg_us` | `sim_tick_max_us` | Per-Run Avgs (us) | `s3` avg | `s6` avg | `s7` avg |
|---:|:---:|---:|---:|---|---:|---:|---:|
| 1 | `true` | 1,954 | 8,137 | `[3214, 1954, 1249]` | 479 | 1,192 | 414 |
| 2 | `true` | 2,082 | 11,378 | `[4142, 1233, 2082]` | 635 | 1,184 | 587 |
| 3 | `false` | 4,383 | 11,090 | `[5049, 4193, 4383]` | 1,588 | 2,138 | 737 |
| 4 | `true` | 2,479 | 10,902 | `[3094, 2479, 992]` | 594 | 1,162 | 344 |
| 5 | `true` | 2,875 | 10,719 | `[2875, 1426, 2952]` | 389 | 1,568 | 404 |
| 6 | `true` | 1,817 | 10,871 | `[3950, 1817, 784]` | 511 | 1,065 | 532 |
| 7 | `true` | 868 | 10,039 | `[3493, 723, 868]` | 428 | 917 | 278 |
| 8 | `true` | 1,454 | 11,835 | `[3483, 805, 1454]` | 542 | 903 | 386 |
| 9 | `true` | 3,468 | 10,730 | `[3468, 3620, 1086]` | 723 | 1,608 | 311 |
| 10 | `true` | 1,326 | 8,738 | `[3462, 840, 1326]` | 558 | 863 | 376 |

## `T1_RENDER` (`ok = 10/10`, `sim_tick_avg_us` min `136` / med `175.0` / max `183` us, spread `47` us)

| Stage | Avg Min (us) | Avg Median (us) | Avg Max (us) | Avg Spread (us) | Single-Tick Max Range (us) |
|---|---:|---:|---:|---:|---:|
| `s1_events` | 0 | 0.0 | 0 | 0 | 1–2 |
| `s2_entity_soa` | 0 | 0.0 | 0 | 0 | 1–1 |
| `s3_rock_mech` | 2 | 3.0 | 3 | 1 | 3–15 |
| `s4_conduits` | 0 | 0.0 | 0 | 0 | 1–1 |
| `s5_hydrology` | 19 | 32.0 | 35 | 16 | 24–61 |
| `s6_gas_fire` | 64 | 75.0 | 77 | 13 | 73–121 |
| `s7_eco_econ` | 14 | 18.0 | 20 | 6 | 21–57 |
| `s8_barrier` | 16 | 19.0 | 20 | 4 | 21–61 |
| `s9_fidelity` | 0 | 1.0 | 1 | 1 | 2–25 |
| `det_hash` | 17 | 20.0 | 21 | 4 | 347–440 |

| Trial | `ok` | Median `sim_tick_avg_us` | `sim_tick_max_us` | Per-Run Avgs (us) | `s3` avg | `s6` avg | `s7` avg |
|---:|:---:|---:|---:|---|---:|---:|---:|
| 1 | `true` | 136 | 475 | `[136, 135, 139]` | 2 | 64 | 14 |
| 2 | `true` | 175 | 599 | `[175, 175, 180]` | 3 | 75 | 20 |
| 3 | `true` | 180 | 582 | `[184, 170, 180]` | 3 | 77 | 19 |
| 4 | `true` | 183 | 599 | `[174, 183, 186]` | 3 | 75 | 19 |
| 5 | `true` | 140 | 480 | `[138, 140, 142]` | 2 | 65 | 14 |
| 6 | `true` | 173 | 574 | `[172, 173, 178]` | 3 | 75 | 18 |
| 7 | `true` | 175 | 588 | `[169, 175, 177]` | 3 | 74 | 18 |
| 8 | `true` | 175 | 599 | `[171, 175, 182]` | 3 | 76 | 19 |
| 9 | `true` | 174 | 622 | `[173, 174, 181]` | 3 | 76 | 18 |
| 10 | `true` | 176 | 593 | `[176, 173, 179]` | 3 | 75 | 18 |

---

## Intermediate Pre-PR #87 Dispatches (`main` commit `b4e3cd7`, 2026-12-19)

After PR #78 (`JobSystem` `kClosed` gate + `>= 64` micro-dispatch thresholds) and PR #86 (`JobSystem::parallel_dispatches()` telemetry + Gate 5 `5.15`), two sequential 10-trial runs were dispatched on `b4e3cd7`:

- **`ARM64-30-R1a`** ([`50495560618`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50495560618)): `11/11` jobs completed `success`. `CI_EXACT` `10/10 ok` (`sim_tick_avg_us = 144–187 us`, med `164.0 us`, spread `43 us`, `cb_p99 = 66–165 us`); `T1_RENDER` `10/10 ok` (`140–182 us`, spread `42 us`, `cb_p99 = 68–104 us`); `NO_RENDER` `9/10 ok` (`trial_2_NO_RENDER.json` `ok=false`, `commit_barrier_p99_us = 2,475 > 2,000`, `sim_tick_avg_us = 323 us`).
- **`ARM64-30-R2a`** ([`50499745897`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50499745897)): `10/11` jobs completed `success`. `CI_EXACT` `9/10 ok` (`sim_tick_avg_us = 131–181 us`, med `165.5 us`, spread `50 us`, `trial_7_CI_EXACT.json` `ok=false`, `commit_barrier_p99_us = 3,061 > 2,000`, `sim_det_hash_max_us = 3,423 us`); `NO_RENDER` `10/10 ok` (`133–172 us`, `cb_p99 = 50–1,096 us`); `T1_RENDER` `10/10 ok` (`136–175 us`, `cb_p99 = 63–133 us`).
- **Stop & root-cause fix (PR #87, merged as `3ca653b`):** Stopped before dispatching a 3rd run. Investigation showed `InfiniteWorldStreamer` held coarse `cache_mtx_` across `std::make_shared<ChunkPlan>(*it->second)` deep copies, `certified_volumes_` writes, and `ready_queue_`/`ready_plan_queue_`/`ready_hero_lod_mesh_` pushes while its 4 background meshing workers ran at the same OS priority as the main simulation/commit thread on 4-vCPU runners. PR #87 added `JobSystem(..., low_priority_workers = true)` (Linux `nice +10`, Windows `THREAD_PRIORITY_BELOW_NORMAL`), made published `ChunkPlan`s immutable via external `plan_access_seqs_`, and split `ready_mtx_` and `cert_mtx_` (never nested with `cache_mtx_`).

---

## Post-Fix 30-Trial Verification (`ARM64-30-R1`..`R3`, `main` commit `3ca653b`, 2026-12-19)

- **Runs (3 sequential `workflow_dispatch` runs on `main`, `33/33` jobs `success`, `90/90` probes `ok=true`):**
  - **`ARM64-30-R1`:** [`50505113404`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50505113404) (`11/11`, `30/30 ok`)
  - **`ARM64-30-R2`:** [`50509041387`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50509041387) (`11/11`, `30/30 ok`)
  - **`ARM64-30-R3`:** [`50511003951`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50511003951) (`11/11`, `30/30 ok`)
- **Stages that varied across the 30 post-fix trials:** In `CI_EXACT` (`30/30`), average variance appeared in `s5_hydrology` (`15–31`, spread `16`), `s6_gas_fire` (`62–79`, spread `17`), `s7_eco_econ` (`11–25`, spread `14`), `s8_barrier` (`15–22`, spread `7`), `det_hash` (`17–21`, spread `4`), `s3_rock_mech` (`0–2`, spread `2`), and `s9_fidelity` (`0–2`, spread `2`), with single-tick max jitter also on `s1_events` (`1–7`) and `s4_conduits` (`1–22`). In `NO_RENDER` (`30/30`), one outlier tick raised `s6_gas_fire` (`max 2,094`, avg `60–112`) and `s8_barrier` (`max 3,023`, avg `15–69`), while `cb_p99` stayed `30–85 us` (`cb_max = 173 us`). In `T1_RENDER` (`30/30`), `sim_tick_avg_us` stayed `126–182 us` (spread `56 us`) and `cb_p99` stayed `56–217 us`.
- **Temporary probe cleanup:** Both `.github/workflows/probe-arm64-tick-stages.yml` and `.github/workflows/probe-item4-reverts.yml` are deleted in PR #88.
- **Revert proof log:** See [`item4_jobsystem_and_thresholds_reverts.txt`](item4_jobsystem_and_thresholds_reverts.txt) (`MUT-11` `5/5` killed + `MUT-12b` `6/6` killed).

### Post-Fix `CI_EXACT` (`ok = 30/30`, `sim_tick_avg_us` min `118` / med `161.5` / max `178` us, spread `60` us, `cb_p99` `59–1064` us, `cb_max` `1064` us, `sim_tick_max` `471–675` us)

| Stage | Avg Min (us) | Avg Median (us) | Avg Max (us) | Avg Spread (us) | Single-Tick Max Range (us) |
|---|---:|---:|---:|---:|---:|
| `s1_events` | 0 | 0.0 | 0 | 0 | 1–7 |
| `s2_entity_soa` | 0 | 0.0 | 0 | 0 | 1–1 |
| `s3_rock_mech` | 0 | 1.0 | 2 | 2 | 2–25 |
| `s4_conduits` | 0 | 0.0 | 0 | 0 | 1–22 |
| `s5_hydrology` | 15 | 27.0 | 31 | 16 | 24–69 |
| `s6_gas_fire` | 62 | 76.0 | 79 | 17 | 69–114 |
| `s7_eco_econ` | 11 | 17.0 | 25 | 14 | 19–64 |
| `s8_barrier` | 15 | 19.0 | 22 | 7 | 21–86 |
| `s9_fidelity` | 0 | 1.0 | 2 | 2 | 1–46 |
| `det_hash` | 17 | 20.0 | 21 | 4 | 346–453 |

| Run-Trial | `ok` | `sim_tick_avg_us` | `sim_tick_max_us` | `cb_p99` | `cb_max` | Per-Run Avgs (us) | `s5` | `s6` | `s7` | `s8` | `det_hash` |
|---|:---:|---:|---:|---:|---:|---|---:|---:|---:|---:|---:|
| R1-T1 | `true` | 171 | 597 | 78 | 146 | `[168, 171, 180]` | 30 | 77 | 17 | 20 | 21 |
| R1-T2 | `true` | 162 | 576 | 1064 | 1064 | `[160, 162, 178]` | 23 | 77 | 17 | 22 | 20 |
| R1-T3 | `true` | 136 | 472 | 68 | 110 | `[136, 134, 141]` | 17 | 65 | 14 | 18 | 17 |
| R1-T4 | `true` | 125 | 475 | 59 | 96 | `[122, 125, 140]` | 16 | 62 | 13 | 15 | 17 |
| R1-T5 | `true` | 161 | 599 | 74 | 154 | `[159, 161, 182]` | 28 | 77 | 16 | 19 | 21 |
| R1-T6 | `true` | 128 | 474 | 98 | 98 | `[128, 123, 142]` | 17 | 62 | 13 | 16 | 17 |
| R1-T7 | `true` | 171 | 594 | 71 | 149 | `[171, 171, 185]` | 29 | 78 | 19 | 20 | 21 |
| R1-T8 | `true` | 176 | 612 | 76 | 154 | `[176, 175, 195]` | 28 | 79 | 25 | 21 | 21 |
| R1-T9 | `true` | 172 | 618 | 70 | 143 | `[172, 170, 180]` | 30 | 77 | 17 | 20 | 21 |
| R1-T10 | `true` | 168 | 580 | 72 | 147 | `[168, 158, 183]` | 27 | 76 | 18 | 19 | 20 |
| R2-T1 | `true` | 123 | 479 | 63 | 94 | `[120, 123, 142]` | 17 | 62 | 12 | 16 | 17 |
| R2-T2 | `true` | 128 | 471 | 59 | 93 | `[128, 125, 140]` | 15 | 63 | 14 | 17 | 17 |
| R2-T3 | `true` | 178 | 602 | 78 | 143 | `[172, 178, 185]` | 31 | 77 | 20 | 21 | 21 |
| R2-T4 | `true` | 176 | 627 | 110 | 153 | `[175, 176, 185]` | 29 | 79 | 20 | 20 | 20 |
| R2-T5 | `true` | 156 | 595 | 111 | 141 | `[153, 156, 178]` | 24 | 75 | 18 | 19 | 20 |
| R2-T6 | `true` | 153 | 675 | 78 | 136 | `[153, 152, 186]` | 22 | 75 | 20 | 20 | 20 |
| R2-T7 | `true` | 162 | 598 | 72 | 157 | `[162, 157, 181]` | 28 | 76 | 16 | 20 | 21 |
| R2-T8 | `true` | 174 | 603 | 79 | 164 | `[172, 174, 187]` | 31 | 78 | 19 | 20 | 21 |
| R2-T9 | `true` | 118 | 478 | 60 | 92 | `[117, 118, 141]` | 15 | 62 | 11 | 15 | 17 |
| R2-T10 | `true` | 135 | 481 | 64 | 98 | `[134, 135, 142]` | 16 | 65 | 17 | 17 | 17 |
| R3-T1 | `true` | 165 | 594 | 69 | 143 | `[162, 165, 183]` | 29 | 76 | 16 | 20 | 21 |
| R3-T2 | `true` | 165 | 580 | 66 | 172 | `[165, 165, 184]` | 29 | 77 | 17 | 19 | 20 |
| R3-T3 | `true` | 165 | 591 | 77 | 141 | `[165, 162, 181]` | 28 | 77 | 17 | 19 | 20 |
| R3-T4 | `true` | 129 | 480 | 79 | 99 | `[129, 127, 142]` | 16 | 63 | 15 | 16 | 17 |
| R3-T5 | `true` | 153 | 584 | 91 | 134 | `[153, 147, 182]` | 23 | 75 | 18 | 18 | 20 |
| R3-T6 | `true` | 124 | 474 | 111 | 111 | `[123, 124, 139]` | 16 | 62 | 12 | 16 | 17 |
| R3-T7 | `true` | 121 | 478 | 59 | 91 | `[121, 120, 139]` | 16 | 62 | 12 | 16 | 17 |
| R3-T8 | `true` | 173 | 593 | 82 | 157 | `[170, 173, 184]` | 29 | 78 | 18 | 21 | 21 |
| R3-T9 | `true` | 169 | 593 | 71 | 147 | `[166, 169, 182]` | 29 | 77 | 17 | 20 | 20 |
| R3-T10 | `true` | 158 | 591 | 70 | 153 | `[158, 158, 179]` | 27 | 75 | 16 | 19 | 21 |

---

## Addendum (`2026-12-20`): Work Item 4 Isolated Cache-Lock Split Measurement

Work Item 4 isolated PR #87's cache-lock split (`ready_mtx_`, `cert_mtx_`, and `plan_access_seqs_`) on `main @ ad6f6aa` while keeping `JobSystem(..., low_priority_workers = true)` active on both sides in [`item4_arm64_lock_split_60v60.md`](item4_arm64_lock_split_60v60.md) (never-merged PR #105, run [`50598681301`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50598681301), `8/8` jobs `success`). Both `without_split` and `with_split` passed `60/60` (`0` misses each; two-sided Fisher's exact `p = 1`); `commit_barrier_p99_us` median was `70.0 us` without split vs `70.5 us` with split (Mann-Whitney U `p = 0.924579`); and `commit_barrier_max_us` median was `183.0 us` without split vs `202.5 us` with split (~10% higher per-check maximum with the split, Mann-Whitney U `p = 1.0846e-05`). `MUT-12b` (`50502143101`) shows only that a unit test fails when `low_priority_workers` is reverted.
