# Windows x64 (`MSVC Determinism`) `chunk_lod0_mesh_us` History (Since `6c11570`)

Compiled from every `Windows x64 (MSVC Determinism)` CI job since `6c11570` (`CI-29`, 2026-12-11), including failed initial attempts before re-runs.

- **Pre-optimization baseline runs (`6c11570`..PR #44 `48962470545`):** `33` measured Windows runs (`5` exceeded `85,000 us` budget: min `41,708 us`, median `69,793 us`, max `118,932 us`).
- **PR #45–#47 Optimization Series (`e4350b4`..`74be0e1`):** `9` CI runs on PRs #45–#47 & `main` (`min = 33,743 us`, `max = 73,090 us` after PR #47).
- **Parallel-matrix trial runs (`WIN-20` on `74be0e1`, `WIN-20-PR48` on `025901b`):** **Do not count as budget acceptance.** Parallel trials on a single commit do not substitute for `20` consecutive push runs on `main` `< 85,000 us` with median `< 65,000 us`. Acceptance remains **open** after `fcbb6f0` (`49010994049`, `85,766 us`). See [`windows_main_push_mesh_history.md`](windows_main_push_mesh_history.md) for the dedicated `main`-push-only acceptance table (`6/20` consecutive `< 85,000 us` as of `acd04b2`) and root-cause analysis.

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
| [`48962470545` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48962470545) | 2026-12-12 10:19:08 | `a2f652b` | PR #44 (`docs/3.2.1-19-records-audit-cleanup`) | `failure` | `86,415` **(>85k)** | 11,477 | 42 | 147 | 22 |
| [`48976525179` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48976525179) | 2026-12-12 12:52:54 | `e4350b4` | PR #45 (`perf/3.2.1-20a-meshing-plan-brick-cert`) | `success` | `51,173` | 11,477 | 39 | 99 | 11 |
| [`48978085347` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48978085347) | 2026-12-12 13:09:41 | `29900e9` | `main` | `success` | `66,764` | 11,477 | 57 | 136 | 15 |
| [`48978609201` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48978609201) | 2026-12-12 13:15:14 | `329e0e9` | PR #46 (`perf/3.2.1-20b-noise-cache-block-eval`) | `success` | `48,464` | 11,477 | 86 | 131 | 15 |
| [`48980522982` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48980522982) | 2026-12-12 13:35:23 | `06abd2b` | `main` | `failure` | `86,952` **(>85k)** | 11,477 | 33 | 159 | 28 |
| [`48981034091` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48981034091) | 2026-12-12 13:40:50 | `7dd640e` | PR #47 (`perf/3.2.1-20c-inline-math-sign-bisect`) | `success` *(Win; GCC/tidy failed)* | `41,266` | 11,477 | 39 | 135 | 15 |
| [`48982319645` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48982319645) | 2026-12-12 13:54:39 | `c2bc2e2` | PR #47 (`perf/3.2.1-20c-inline-math-sign-bisect`) | `success` *(Win; GCC/Clang failed)* | `37,001` | 11,477 | 47 | 98 | 11 |
| [`48984014989` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48984014989) | 2026-12-12 14:12:16 | `c979e89` | PR #47 (`perf/3.2.1-20c-inline-math-sign-bisect`) | `failure` *(`sim_tick=283 > 182`; mesh passed)* | `66,922` | 11,477 | 61 | 283 | 19 |
| [`48984014989` (att 2)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48984014989) | 2026-12-12 14:31:13 | `c979e89` | PR #47 (`perf/3.2.1-20c-inline-math-sign-bisect`) | `success` | `33,743` | 11,477 | 51 | 103 | 11 |
| [`48986615282` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48986615282) | 2026-12-12 14:38:47 | `74be0e1` | `main` | `success` | `73,090` | 11,477 | 40 | 169 | 17 |
| [`48988444505` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48988444505) | 2026-12-12 15:04:56 | `8a6df9e` | PR #44 (`docs/3.2.1-19-records-audit-cleanup`) | `success` | `41,293` | 11,477 | — | 177 | 15 |
| [`48989723296` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48989723296) | 2026-12-12 15:18:59 | `c84a216` | `main` | `success` | `68,448` | 11,477 | — | 163 | 20 |
| [`48993839534` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48993839534) | 2026-12-12 15:59:44 | `d56c181` | PR #48 (`fix/3.2.1-21-repair-assertions-and-audit-sample`) | `failure` | `86,997` **(>85k)** | 11,477 | — | 167 | 28 |
| [`48996258834` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48996258834) | 2026-12-12 16:25:19 | `025901b` | PR #48 (`fix/3.2.1-21-repair-assertions-and-audit-sample`) | `failure` *(`sim_tick=225 > 182`; mesh passed)* | `79,899` | 11,477 | 34 | 225 | 18 |
| [`48999309084` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48999309084) | 2026-12-12 | `aece4c2` | PR #48 (`fix/3.2.1-21-repair-assertions-and-audit-sample`) | `success` | `60,186` | — | — | 158 | 30 |
| [`49000594069` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49000594069) | 2026-12-12 | `0a8dd54` | `main` | `success` | `45,091` | — | — | 146 | 14 |
| [`49004593770` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49004593770) | 2026-12-12 | `1a65862` | PR #49 (`fix/3.2.1-22-phase4-constraint-coordinator-alg07`) | `success` | `57,443` | — | 36 | 136 | 22 |
| [`49006558387` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49006558387) | 2026-12-12 17:53:48 | `1e1cf4b` | `main` | `success` | `59,873` | 11,477 | 35 | 179 | 17 |
| [`49009260421` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49009260421) | 2026-12-12 18:20:07 | `32a0acb` | PR #50 (`fix/3.2.1-23-phase4-mine-retirement-alg09`) | `success` | `39,914` | 11,477 | 45 | 105 | 12 |
| [`49010994049` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49010994049) | 2026-12-12 18:36:33 | `fcbb6f0` | `main` | `failure` | `85,766` **(>85k)** | 11,477 | 68 | 178 | 28 |
| [`49012905898` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49012905898) | 2026-12-12 | `f28fdd4` | PR #51 (`fix/3.2.1-24-phase4-settlement-retirement-alg10`) | `success` *(Win; tidy failed)* | `67,399` | 11,477 | 34 | 158 | 28 |
| [`49014209817` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49014209817) | 2026-12-12 | `6859e87` | PR #51 (`fix/3.2.1-24-phase4-settlement-retirement-alg10`) | `success` | `38,851` | 11,477 | 55 | 121 | 11 |
| [`49015892471` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49015892471) | 2026-12-12 | `7058097` | `main` | `success` | `54,505` | 11,477 | 56 | 133 | 22 |
| [`49019346810` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49019346810) | 2026-12-12 | `cec3ebf` | PR #52 (`fix/3.2.1-25-phase4-part6-regional-district-alg04`) | `success` | `81,197` | 11,477 | 66 | 165 | 18 |
| [`49021110004` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49021110004) | 2026-12-12 | `36bd3c1` | `main` | `success` | `47,666` | 11,477 | 45 | 134 | 15 |
| [`49025282936` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49025282936) | 2026-12-12 | `5dc7b8f` | PR #53 (`fix/3.2.1-26-phase4-part6-speleothems-s02-s03`) | `success` | `55,188` | 11,477 | 50 | 155 | 19 |
| [`49026662882` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49026662882) | 2026-12-12 | `031cc78` | `main` | `success` | `55,319` | 11,477 | 44 | 163 | 19 |
| [`49033902691` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49033902691) | 2026-12-12 | `57fd38f` | PR #54 (`fix/3.2.1-27-phase4-part5-geology-alg01-02-03`) | `success` *(Win; Linux LP64 failed)* | `43,094` | 11,477 | 40 | 91 | 11 |
| [`49035677635` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49035677635) | 2026-12-12 | `a23b9f6` | PR #54 (`fix/3.2.1-27-phase4-part5-geology-alg01-02-03`) | `failure` *(`sim1=246 > 182`; mesh `73,699` OK)* | `73,699` | 11,477 | 55 | 246 | 28 |
| [`49037515821` (att 3)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49037515821) | 2026-12-12 | `9d81b1f` | PR #54 (`fix/3.2.1-27-phase4-part5-geology-alg01-02-03`) | `success` *(Win OK; Linux doc drift)* | `50,034` | 11,477 | 45 | 104 | 13 |
| [`49040049854`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49040049854) | 2026-12-12 | `df2a7ad` | PR #54 (`fix/3.2.1-27-phase4-part5-geology-alg01-02-03`) | `success` *(11/11 PASS)* | `43,170` | 11,477 | 53 | 100 | 12 |
| [`49042064823`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49042064823) | 2026-12-12 | `0ab17fe` | `main` (PR #54 merge) | `success` *(11/11 PASS)* | `60,194` | 11,477 | 43 | 159 | 19 |
| [`49049357474` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49049357474) | 2026-12-13 | `4ff82ae` | PR #55 (`fix/3.2.1-28-phase4-part7-meshing-streamer-alg06`) | `success` *(Win/TSan OK; Gate 8 regen)* | `62,004` | 11,481 | 68 | 153 | 19 |
| [`49051662515` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49051662515) | 2026-12-13 01:32:50 | `31cc377` | PR #55 (`fix/3.2.1-28-phase4-part7-meshing-streamer-alg06`) | `success` *(11/11 PASS)* | `47,718` | 11,481 | 74 | 116 | 13 |
| [`49053793310` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/49053793310) | 2026-12-13 01:57:21 | `418ff1f` | `main` (PR #55 merge) | `success` *(11/11 PASS)* | `61,695` | 11,481 | 57 | 152 | 19 |
| [`50208194267` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50208194267) | 2026-12-18 02:17:35 | `8fb658b` | PR #56 (`docs/3.2.1-records-reconciliation`) | `success` *(11/11 PASS)* | `61,061` | 11,481 | 52 | 152 | 19 |
| [`50210946781` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50210946781) | 2026-12-18 02:38:12 | `acd04b2` | `main` (PR #56 merge) | `success` *(11/11 PASS)* | `61,928` | 11,481 | 86 | 158 | 19 |
| [`50217257926` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50217257926) | 2026-12-18 03:27:11 | `85cacfe` | PR #57 (`perf/3.2.1-windows-mesh-budget`) | `success` *(Win OK; TSan/fmt failed, cancelled)* | `54,540` | 11,481 | 62 | 154 | 19 |
| [`50220262148` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50220262148) | 2026-12-18 03:51:16 | `2a569e4` | PR #57 (`perf/3.2.1-windows-mesh-budget`) | `success` *(11/11 PASS)* | `54,764` | 11,481 | 60 | 157 | 19 |
| [`50224671468` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50224671468) | 2026-12-18 04:26:27 | `57739fc` | `main` (PR #57 merge) | `success` *(11/11 PASS)* | `37,652` | 11,481 | 112 | 96 | 12 |
| [`50229532226` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50229532226) | 2026-12-18 05:05:39 | `728a8e4` | PR #58 (`fix/3.2.1-gate3-fixed-chunks`) | `success` *(11/11 PASS)* | `49,416` | 11,481 | 51 | 94 | 12 |
| [`50233331313` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50233331313) | 2026-12-18 05:35:00 | `9c91393` | `main` (PR #58 merge) | `failure` *(mesh OK; `--compare-current` `sim1=233 > 182`)* | `72,830` | 11,481 | 65 | 233 | 16 |
| [`50240798880` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50240798880) | 2026-12-18 06:32:27 | `e2bc2fd` | PR #59 (`perf/3.2.1-sim-tick-hot-path`) | `success` *(10/11; `clang-tidy-18` failed)* | `56,683` | 11,481 | 72 | 96 | 19 |
| [`50243659672` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50243659672) | 2026-12-18 06:53:49 | `a7b9202` | PR #59 (`perf/3.2.1-sim-tick-hot-path`) | `success` *(11/11 PASS)* | `48,239` | 11,481 | 63 | 77 | 23 |
| [`50247693039` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50247693039) | 2026-12-18 07:23:18 | `d00e686` | `main` (PR #59 merge) | `success` *(11/11 PASS)* | `54,802` | 11,481 | 59 | 95 | 19 |
| [`50250453481` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50250453481) | 2026-12-18 07:43:22 | `5214602` | PR #60 (`fix/3.2.1-remove-alcove`) | `success` *(11/11 PASS)* | `51,889` | 11,475 | 60 | 93 | 19 |
| [`50256092439` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50256092439) | 2026-12-18 08:21:54 | `e529746` | `main` (PR #60 merge) | `success` *(11/11 PASS)* | `38,098` | 11,475 | 58 | 53 | 10 |
| [`50258934315` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50258934315) | 2026-12-18 08:40:36 | `601f03a` | PR #61 (`fix/3.2.1-generate-dungeon`) | `success` *(11/11 PASS)* | `68,557` | 11,585 | 69 | 91 | 16 |
| [`50262427036` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50262427036) | 2026-12-18 09:03:26 | `f792cde` | `main` (PR #61 merge) | `success` *(11/11 PASS)* | `51,899` | 11,585 | 56 | 100 | 19 |
| [`50265714998` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50265714998) | 2026-12-18 09:23:33 | `d817345` | PR #62 (`docs/3.2.1-records-reconciliation-2`) | `success` *(11/11 PASS)* | `43,393` | 11,585 | 62 | 77 | 14 |
| [`50272492991` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50272492991) | 2026-12-18 10:05:28 | `6fadff2` | `main` (PR #62 merge) | `success` *(11/11 PASS)* | `33,977` | 11,585 | 73 | 55 | 10 |
| [`50277976287` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50277976287) | 2026-12-18 10:39:08 | `27ffce6` | PR #63 (`docs/3.2.1-sample-audit-40`) | `success` *(11/11 PASS)* | `40,398` | 11,585 | 120 | 57 | 20 |
| [`50284474418` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50284474418) | 2026-12-18 11:19:42 | `5f9f85f` | `main` (PR #63 merge) | `success` *(11/11 PASS)* | `43,974` | 11,585 | 60 | 77 | 15 |
| [`50291490079` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50291490079) | 2026-12-18 12:04:35 | `7fba941` | PR #64 (`feat/3.2.1-grammar-solver-world`) | `success` *(11/11 PASS)* | `49,647` | 11,585 | 62 | 77 | 14 |
| [`50298146399` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50298146399) | 2026-12-18 12:46:02 | `8144315` | `main` (PR #64 merge) | `success` *(11/11 PASS)* | `49,689` | 11,585 | 78 | 78 | 22 |
| [`50302542000` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50302542000) | 2026-12-18 13:12:58 | `b493951` | PR #65 (`fix/3.2.1-gate3-remaining-searches`) | `success` *(11/11 PASS)* | `43,506` | 11,585 | 64 | 77 | 14 |
| [`50311461959` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50311461959) | 2026-12-18 14:05:36 | `d4562bc` | `main` (PR #65 merge) | `success` *(11/11 PASS)* | `36,101` | 11,585 | 71 | 58 | 11 |
| [`50321560351` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50321560351) | 2026-12-18 15:00:57 | `cfe668d` | PR #66 (`fix/3.2.1-parts1-2-build-fp-lock`) | `success` *(11/11 PASS)* | `35,561` | 11,585 | 73 | 58 | 11 |
| [`50325842285` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50325842285) | 2026-12-18 15:23:14 | `ba0443d` | `main` (PR #66 merge) | `success` *(11/11 PASS)* | `34,865` | 11,585 | 62 | 58 | 10 |
| [`50330293239` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50330293239) | 2026-12-18 15:46:28 | `f955b82` | PR #67 (`fix/3.2.1-parts1-3-math-camera`) | `success` *(11/11 PASS)* | `52,765` | 11,585 | 62 | 97 | 19 |
| [`50334586885` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50334586885) | 2026-12-18 16:09:11 | `c309082` | `main` (PR #67 merge) | `success` *(11/11 PASS)* | `51,706` | 11,585 | 87 | 97 | 19 |
| [`50341722768` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50341722768) | 2026-12-18 16:46:15 | `da44998` | PR #68 (`fix/3.2.1-part4-world-flux`) | `success` *(11/11 PASS)* | `43,596` | 11,585 | 77 | 78 | 14 |
| [`50346880458` (att 1)](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50346880458) | 2026-12-18 17:13:32 | `e321684` | `main` (PR #68 merge) | `success` *(11/11 PASS)* | `52,047` | 11,585 | 61 | 94 | 29 |

## 20-Trial Parallel-Matrix Runs (`WIN-20`, Non-Acceptance)

Triggered via `.github/workflows/verify-windows-mesh-budget.yml` ([run `48986630744`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48986630744)) on `main` commit `74be0e12847147e93ed7b0bb6e34f6c5694cb375`, running `islwe_bench.exe --runs 3` across `20` separate parallel-matrix `windows-2025` runner jobs (`11,477` LOD0 vertices, `/O2 /fp:strict`). Full JSON archived in [`windows_mesh_budget_20runs.json`](windows_mesh_budget_20runs.json). **Note:** parallel trials on one commit do **not** count as acceptance.

- **`count`:** `20/20` (`all_ok_under_85000 = true`, `median_under_65000 = true`)
- **`chunk_lod0_mesh_us` distribution:** `min = 31,905 us`, `median = 44,103.5 us`, `p95 (19th/20) = 53,711 us`, `max = 56,909 us`
- **PR #48 20-Trial Re-check (`WIN-20-PR48` on `025901b`, [`48998549015`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48998549015)):** `20/20 < 85,000 us` (`all_ok_under_85000 = true`), `min = 37,160 us`, `median = 49,932.5 us < 65,000 us` (`median_under_65000 = true`), `max = 58,103 us` (`11,477` verts); `sim_tick_avg_us` `<= 182 us` on `17/20` trials (`96..161 us`; `3` trials measured `188/235/236 us`).

| Trial | UTC | Runner Name | CPU SKU | `chunk_lod0_mesh_us` | `sim_tick_avg_us` | `audio_block_avg_us` | `ok` |
|---:|---|---|---|---:|---:|---:|---|
| T01 | 2026-12-12T14:42:44Z | `GitHub Actions 1000005355` | `INTEL(R) XEON(R) PLATINUM 8573C` | `47,805` | 154 | `17` | `true` |
| T02 | 2026-12-12T14:42:42Z | `GitHub Actions 1000005356` | `AMD EPYC 9V45 96-Core Processor` | `37,940` | 103 | `11` | `true` |
| T03 | 2026-12-12T14:42:43Z | `GitHub Actions 1000005353` | `INTEL(R) XEON(R) PLATINUM 8573C` | `47,021` | 159 | `17` | `true` |
| T04 | 2026-12-12T14:42:44Z | `GitHub Actions 1000005354` | `AMD EPYC 9V74 80-Core Processor` | `41,186` | 137 | `15` | `true` |
| T05 | 2026-12-12T14:42:55Z | `GitHub Actions 1000005357` | `AMD EPYC 9V45 96-Core Processor` | `34,140` | 100 | `11` | `true` |
| T06 | 2026-12-12T14:42:51Z | `GitHub Actions 1000005358` | `AMD EPYC 7763 64-Core Processor` | `51,604` | 158 | `28` | `true` |
| T07 | 2026-12-12T14:42:56Z | `GitHub Actions 1000005359` | `AMD EPYC 7763 64-Core Processor` | `48,958` | 162 | `19` | `true` |
| T08 | 2026-12-12T14:42:52Z | `GitHub Actions 1000005360` | `AMD EPYC 9V45 96-Core Processor` | `33,325` | 103 | `11` | `true` |
| T09 | 2026-12-12T14:43:06Z | `GitHub Actions 1000005361` | `AMD EPYC 9V45 96-Core Processor` | `31,905` | 93 | `10` | `true` |
| T10 | 2026-12-12T14:43:05Z | `GitHub Actions 1000005362` | `Intel(R) Xeon(R) 6973P-C` | `38,958` | 146 | `12` | `true` |
| T11 | 2026-12-12T14:43:07Z | `GitHub Actions 1000005363` | `AMD EPYC 7763 64-Core Processor` | `49,040` | 167 | `19` | `true` |
| T12 | 2026-12-12T14:43:12Z | `GitHub Actions 1000005364` | `AMD EPYC 7763 64-Core Processor` | `48,794` | 172 | `19` | `true` |
| T13 | 2026-12-12T14:43:15Z | `GitHub Actions 1000005365` | `AMD EPYC 9V74 80-Core Processor` | `41,063` | 134 | `15` | `true` |
| T14 | 2026-12-12T14:43:18Z | `GitHub Actions 1000005366` | `Intel(R) Xeon(R) 6973P-C` | `40,245` | 130 | `12` | `true` |
| T15 | 2026-12-12T14:43:21Z | `GitHub Actions 1000005367` | `Intel(R) Xeon(R) Platinum 8370C CPU @ 2.80GHz` | `48,030` | 162 | `17` | `true` |
| T16 | 2026-12-12T14:43:24Z | `GitHub Actions 1000005368` | `AMD EPYC 7763 64-Core Processor` | `56,909` | 155 | `19` | `true` |
| T17 | 2026-12-12T14:43:26Z | `GitHub Actions 1000005369` | `AMD EPYC 9V45 96-Core Processor` | `34,711` | 105 | `11` | `true` |
| T18 | 2026-12-12T14:43:30Z | `GitHub Actions 1000005370` | `AMD EPYC 9V74 80-Core Processor` | `40,921` | 132 | `15` | `true` |
| T19 | 2026-12-12T14:43:30Z | `GitHub Actions 1000005371` | `INTEL(R) XEON(R) PLATINUM 8573C` | `53,711` | 171 | `17` | `true` |
| T20 | 2026-12-12T14:43:39Z | `GitHub Actions 1000005372` | `Intel(R) Xeon(R) Platinum 8370C CPU @ 2.80GHz` | `47,789` | 169 | `17` | `true` |
