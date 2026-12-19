# ARM64 Per-Stage Tick Timing Spread (`ARM64-10`, 10 Trials)

- **Workflow:** `.github/workflows/probe-arm64-tick-stages.yml` (temporary; `workflow_dispatch` on `main`, deleted in PR #78)
- **Run:** [`50435462633`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50435462633) (`11/11` jobs completed `success`, 2026-12-19, commit `e0b3b8d`)
- **Runner:** `ubuntu-24.04-arm` (4 vCPU ARM64, `LP_NUM_THREADS=2`, single GCC 14 `determinism` binary built once in `build-arm64`)
- **Configurations per trial (`--verify-budgets --runs 3 --frames 20`):**
  - `CI_EXACT`: `--threads 4 --offscreen-render` (matches `ci.yml` `linux-arm64` step)
  - `NO_RENDER`: `--threads 4` (no Lavapipe Vulkan renderer)
  - `T1_RENDER`: `--threads 1 --offscreen-render` (single-threaded `JobSystem` + single-threaded `InfiniteWorldStreamer`)

## Summary & Root Cause

All variance comes from the **exact three stages** that invoke `JobSystem::parallel_for_deterministic` (`s3_rock_mech`, `s6_gas_fire`, `s7_eco_econ`). Every other stage (`s1_events`, `s2_entity_soa`, `s4_conduits`, `s5_hydrology`, `s8_barrier`, `s9_fidelity`) and `det_hash` is flat across all 30 runs (within 3 us of `T1_RENDER`).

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
