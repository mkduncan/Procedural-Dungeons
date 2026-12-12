# Windows x64 (`MSVC Determinism`) `chunk_lod0_mesh_us` History (Since `6c11570`)

Compiled from every `Windows x64 (MSVC Determinism)` CI job since `6c11570` (`CI-29`, 2026-12-11), including failed initial attempts before re-runs.

- **Measured Windows runs:** `32` (`4` exceeded `85,000 us` budget)
- **`chunk_lod0_mesh_us` summary:** min `41,708 us`, median `68,955 us`, max `118,932 us`
- **PR #45+ Acceptance Target:** `20` consecutive Windows runs `< 85,000 us` and median `< 65,000 us`.

| Run / Attempt | Date (UTC) | Commit | Branch / PR | Result | `chunk_lod0_mesh_us` | Verts | `commit_barrier_p99_us` | `sim_tick_avg_us` | `audio_block_avg_us` |
|---|---|---|---|---|---:|---:|---:|---:|---:|
| [`48827766979` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48827766979) | 2026-12-11 16:41:20 | `6c11570` | `main` | `success` | `48,515` | 11,315 | 751 | 97 | 10 |
| [`48861317552` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48861317552) | 2026-12-11 19:44:01 | `3bc38ac` | PR #31 (`fix/3.2.1-08-audit-repair-and-records`) | `success` | `67,194` | 11,315 | 1,102 | 130 | 17 |
| [`48864417711` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48864417711) | 2026-12-11 20:01:38 | `f54010e` | PR #31 (`fix/3.2.1-08-audit-repair-and-records`) | `failure` | `88,959` **(>85k)** | 11,315 | 1,026 | 154 | 19 |
| [`48864417711` (att 2)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48864417711) | 2026-12-11 20:01:38 | `f54010e` | PR #31 (`fix/3.2.1-08-audit-repair-and-records`) | `failure` | `93,134` **(>85k)** | 11,315 | 906 | 142 | 23 |
| [`48870683595` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48870683595) | 2026-12-11 20:37:04 | `68f110b` | PR #32 (`fix/3.2.1-09-remove-dead-herolod-in-build-chunk-mesh`) | `success` | `41,708` | 11,315 | 803 | 94 | 10 |
| [`48874044550` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48874044550) | 2026-12-11 20:56:39 | `6480ffd` | `main` | `success` | `69,793` | 11,315 | 994 | 129 | 23 |
| [`48879762685` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48879762685) | 2026-12-11 21:29:49 | `2a148de` | PR #31 (`fix/3.2.1-08-audit-repair-and-records`) | `success` | `59,489` | 11,315 | 932 | 130 | 14 |
| [`48882482666` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48882482666) | 2026-12-11 21:46:02 | `1009065` | `main` | `success` | `44,576` | 11,315 | 779 | 107 | 10 |
| [`48887812809` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48887812809) | 2026-12-11 22:19:05 | `a31ab64` | PR #33 (`fix/3.2.1-10-spec-306-immediatedeck-tools-common`) | `failure` | *(failed earlier)* | — | — | — | — |
| [`48893978975` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48893978975) | 2026-12-11 22:59:48 | `3e6f30e` | PR #33 (`fix/3.2.1-10-spec-306-immediatedeck-tools-common`) | `failure` | `118,932` **(>85k)** | 11,315 | 1,448 | 183 | 25 |
| [`48893978975` (att 2)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48893978975) | 2026-12-11 22:59:48 | `3e6f30e` | PR #33 (`fix/3.2.1-10-spec-306-immediatedeck-tools-common`) | `success` | `66,380` | 11,315 | 1,677 | 154 | 17 |
| [`48897965805` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48897965805) | 2026-12-11 23:27:21 | `83688ed` | `main` | `success` | `75,882` | 11,315 | 1,033 | 157 | 22 |
| [`48903071799` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48903071799) | 2026-12-12 00:05:14 | `3d0ac86` | PR #34 (`ci/3.2.1-11a-lavapipe-ref-regen-workflow`) | `success` | `46,382` | 11,315 | 806 | 101 | 11 |
| [`48905999826` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48905999826) | 2026-12-12 00:28:29 | `d1f6161` | `main` | `failure` | *(failed earlier)* | — | 2,698 | — | — |
| [`48905999826` (att 2)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48905999826) | 2026-12-12 00:28:29 | `d1f6161` | `main` | `failure` | *(failed earlier)* | — | 2,989 | — | — |
| [`48910820959` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48910820959) | 2026-12-12 01:08:52 | `27864a2` | PR #35 (`fix/3.2.1-11b-commit-barrier-contention`) | `success` | `71,757` | 11,315 | 45 | 165 | 19 |
| [`48912525492` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48912525492) | 2026-12-12 01:23:57 | `78edcaf` | `main` | `success` | `63,137` | 11,315 | 38 | 133 | 19 |
| [`48915178500` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48915178500) | 2026-12-12 01:48:14 | `43f12e5` | PR #36 (`fix/3.2.1-11-restore-pr29-gate3-checks`) | `success` | `74,647` | 11,315 | 84 | 155 | 18 |
| [`48917818418` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48917818418) | 2026-12-12 02:13:19 | `a2e2714` | `main` | `success` | `75,385` | 11,315 | 38 | 158 | 19 |
| [`48924349530` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48924349530) | 2026-12-12 03:18:43 | `9a5ad6d` | PR #37 (`feat/3.2.1-12-phase4-gen1-regional-speleogenesis`) | `success` | `67,608` | 11,315 | 33 | 154 | 19 |
| [`48926130132` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48926130132) | 2026-12-12 03:37:14 | `7d99597` | `main` | `success` | `67,742` | 11,315 | 36 | 155 | 19 |
| [`48930864581` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48930864581) | 2026-12-12 04:28:01 | `76f9ba8` | PR #38 (`feat/3.2.1-13-phase4-gen2-nway-weaving-contracts`) | `success` | `68,118` | 11,315 | 55 | 154 | 19 |
| [`48933125986` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48933125986) | 2026-12-12 04:52:32 | `d544210` | `main` | `success` | `73,430` | 11,315 | 71 | 143 | 15 |
| [`48937916204` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48937916204) | 2026-12-12 05:45:28 | `b7532cd` | PR #39 (`feat/3.2.1-14-phase4-gen3-speleothems-s03`) | `cancelled` | *(failed earlier)* | — | — | — | — |
| [`48938330814` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48938330814) | 2026-12-12 05:50:13 | `4d9fc77` | PR #39 (`feat/3.2.1-14-phase4-gen3-speleothems-s03`) | `success` | `49,434` | 11,315 | 51 | 101 | 11 |
| [`48939996383` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48939996383) | 2026-12-12 06:08:59 | `489f45f` | `main` | `failure` | `95,037` **(>85k)** | 11,315 | 45 | 167 | 18 |
| [`48939996383` (att 2)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48939996383) | 2026-12-12 06:08:59 | `489f45f` | `main` | `success` | `76,374` | 11,315 | 32 | 146 | 14 |
| [`48944164014` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48944164014) | 2026-12-12 06:55:34 | `63117cb` | PR #40 (`feat/3.2.1-15-phase4-gen4-grammar-constraints`) | `success` | `63,277` | 11,315 | 33 | 130 | 14 |
| [`48946675278` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48946675278) | 2026-12-12 07:23:31 | `82a41d1` | `main` | `success` | `45,236` | 11,315 | 43 | 91 | 10 |
| [`48948888879` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48948888879) | 2026-12-12 07:48:25 | `633ec57` | PR #41 (`feat/3.2.1-16-phase4-gen5-dungeons-alg08`) | `success` | `71,021` | 11,477 | 34 | 157 | 19 |
| [`48950465871` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48950465871) | 2026-12-12 08:06:34 | `9c9988d` | PR #41 (`feat/3.2.1-16-phase4-gen5-dungeons-alg08`) | `success` | `68,042` | 11,477 | 32 | 152 | 17 |
| [`48953138169` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48953138169) | 2026-12-12 08:36:21 | `3127e63` | `main` | `success` | `71,061` | 11,477 | 35 | 155 | 19 |
| [`48954737172` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48954737172) | 2026-12-12 08:54:07 | `6eb6b3a` | PR #42 (`feat/3.2.1-17-phase4-gen6-mines-alg09`) | `success` | `70,223` | 11,477 | 31 | 176 | 17 |
| [`48956252557` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48956252557) | 2026-12-12 09:10:54 | `09057e2` | `main` | `success` | `63,815` | 11,477 | 38 | 138 | 13 |
| [`48958582184` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48958582184) | 2026-12-12 09:36:18 | `e0e4475` | PR #43 (`feat/3.2.1-18-phase4-gen7-settlements-alg10`) | `success` | `73,761` | 11,477 | 77 | 162 | 19 |
| [`48960527535` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48960527535) | 2026-12-12 09:57:50 | `a5434b2` | `main` | `success` | `71,099` | 11,477 | 57 | 166 | 19 |
