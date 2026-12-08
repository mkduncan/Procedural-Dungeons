# Verification Log — Procedural Dungeons (ISLWE)

This file is the authoritative record of local builds, test runs, golden-hash checks, benchmarks, delegated owner decisions, and outward-facing approvals while GitHub Actions CI is disabled (`actions/permissions` = `{"enabled": false}`).

**Rules enforced for every entry below:**
- Every recorded run executes on a **clean, committed Git tree** (`git status --porcelain` empty). Runs on uncommitted trees do not count.
- Full command outputs are saved under `build/logs/` (ignored directory) and referenced by path.
- Every pass/fail/skip count and benchmark figure is transcribed verbatim from its recorded log; failures are recorded honestly without softening.
- Timing and benchmark measurements from this laptop are **provisional** (Intel Core i5-1135G7 / Intel Iris Xe, Windows 10 Pro build 19045; machine has prior 2026-12-06 compression-load bugcheck history).

---

## Environment & Toolchains

- **Host OS:** Microsoft Windows 10 Pro `10.0.19045` (x64)
- **CPU:** Intel Core i5-1135G7 (4 cores / 8 logical processors) — parallelism capped at `-j 4` for builds and `-j 2` for heavy test suites.
- **GPU / Vulkan Driver:** Intel(R) Iris(R) Xe Graphics, driver `101.7092`, Vulkan API `1.4.323`.
- **Vulkan SDK:** `C:\VulkanSDK\1.4.350.0` (headers/loader/tools present; **Khronos validation layer `VK_LAYER_KHRONOS_validation` is NOT installed** on this host, so local Windows GPU runs execute with `validation=false`).
- **Compilers installed locally:**
  - MSVC `19.51.36263` for x64 (Visual Studio 18 Community, toolset `14.51.36231`, Windows SDK `10.0.26100.0`)
  - LLVM `clang-cl` / `clang++` `23.1.6` (`x86_64-pc-windows-msvc`)
- **Build tools:** CMake `4.4.4`, Ninja `1.13.2`, Python `3.12.10`.
- **GitHub Actions CI:** Disabled (`gh api repos/mkduncan/Procedural-Dungeons/actions/permissions` -> `{"enabled":false,"sha_pinning_required":false}`). Last CI run was `47707519951` on `07e07c6` (`v2.2.0`, 2026-12-06).

---

## Owner decisions (delegated)

On **2026-12-07**, the repository owner delegated all open owner decisions from the second-pass review to the agent under the constraint: *no weakened tests, floors, or specifications, and no claim without a recorded run.*

| # | Decision Topic | Chosen Option | Rationale |
|---|---|---|---|
| 1 | **`v2.3.0` GitHub release** | **(a) Edit `v2.3.0` release notes** (removing/correcting every false or unsupported claim flagged in Review 2 and stating plainly that `v2.3.0` was built locally on Windows 10 x64 without CI, with no Linux tarball and binaries linked ~10 min before `7dff850`), **and (c) supersede with locally verified `v2.3.1`** once every release condition passes on a clean committed tree. | Never replace published assets in place and never move tag `v2.3.0`. Editing the existing release notes corrects the false public record immediately within explicit owner permission #4; superseding with a clean-tree verified `v2.3.1` restores an honest Latest release. |
| 2 | **Retroactive acceptance of `main` at `7dff850` and `v2.3.0` without CI** | **Accepted retroactively as the unverified historical baseline**, logged explicitly as having bypassed PR, CI, and `docs/VERIFICATION.md`. | Published history on `main` is never rewritten. Recording the gap transparently prevents confusion and establishes a clean audit boundary before `fix/2.3.1`. |
| 3 | **Repository settings (branch protection, PVR, `delete_branch_on_merge`)** | **Keep `private-vulnerability-reporting: enabled` and `delete_branch_on_merge: true`**, keep GitHub Actions **disabled (`enabled: false`)**, and leave branch protection **unset** while Actions is off. | Both PVR and `delete_branch_on_merge` improve repository hygiene/security; branch protection requiring status checks is forbidden while CI is disabled, and no settings changes are made without need. |
| 4a.1 | **Spec §1.2 (`binary32` carve-out for collision)** | **Revert weakening.** Restore strict integer / `Q16.16` / `binary64` numeric discipline for authoritative world generation, physics, collision, and simulation (including `apps/game` authoritative collision). | Calling the authoritative collision field "presentation" weakens Axiom 1 / §1.2. Upgrading authoritative collision evaluation to `binary64`/integer millimetres satisfies the unweakened spec. |
| 4a.2 | **Spec §5.1 (8 world channels made optional derivable caches)** | **Revert "optional" weakening.** Keep their original `Derivable` classification only with mandatory runtime population and a verified `drop_derivable_caches()` -> rebuild identity test. | Channels cannot be declared derivable caches without proving they are populated and deterministically reconstructible. |
| 4a.3 | **Spec §15.2 & §9.3.3 (hard-coded origin archetypes & settlement coords)** | **Revert weakening.** Do not codify hard-coded showcase chunk coordinates `(0,0,1)/(1,0,1)` as normative replacements for causal seed-derived placement. | Turning a temporary showcase layout into a specification requirement violates Rule 13/19 and splits visible settlements from causal genesis holds. |
| 4b | **Other `de350ed` spec weakenings** (`(or full inner ring)`, skirts `"visually mask"`, optional `commit_fn`, `>= 16 -> >= 2`, `SubmergedDive`/silt loosening, §19.2 narrowed target & undated `~17 FPS`, §15.1 `"within active quality-tier cache budget"` / false `"up to 160 Ultra"`, deleted `eval_world_sdf_3d` listing) | **Revert all weakenings.** Retain only non-weakening mathematical/factual defect fixes from audit F-items (`N2`/`O2` bulk-air buoyancy exemption; `binary64`/integer-mm snapped seam domain alongside float32 ULP note; `identity_hash` and `gameplay_hash` both unchanged across tiers; per-chunk static GPU buffers; Alef Maksura right-joining note). | Enforces the owner's strict no-weakening rule while keeping genuine mathematical corrections where original text was self-contradictory. |
| 4c | **Contradictory `de350ed` spec edits** (cave precedence, regime temp base, fault grid/folds, mixing law, `T_ign`, `P_baro`, yielding support, `ClockMode`/`dt_ms`, checkpoint hash/`TxBegin`/`TxCommit`/`Tombstone`/`LzBlock`, §16.4 readback, §17.1–17.3 input/QA/silent underflow, §14.4 Klatt stages/formants, §14.2 diffraction, §18 `--slice`/`--inspect-presentation`) | **Eliminate every spec-vs-code contradiction** by fixing code to satisfy the unweakened specification, or correcting strictly stale/self-contradictory spec text only where code implements the physically/mathematically sound design (each recorded explicitly). | A specification that contradicts its own implementation is a conformance defect (Rule 19). |
| 5 | **Bidi scope (`islwe_text` & §14.5)** | **(a) Implement full UAX #9 Bidi** (X1–X10 explicit embeddings/overrides/isolates/BN, LRM/RLM, full L1, complete N0 with 63-depth BD16 cap + following NSMs, corrected Unicode character classes fixing D9, and comprehensive UAX #9 conformance vectors in Gate 7). | Upholds §14.5 without weakening the specification to a subset, while staying 100% zero-dependency C++23. |
| 6 | **Speech lexicon provenance (`voice_klatt.cpp:22` & §14.4.3)** | **Revert `"author-curated, original ... no third-party dictionary"` everywhere to `"provenance unconfirmed"`.** | `CHANGELOG.md` (v2.1.0) calls the 744-word table `"CMU-stressed"` and no provenance audit against CMUdict has been completed; making an unproven originality/licensing claim violates Rule 12. |
| 7 | **v2.2.0 (`WLD2`/`PLS1`) save compatibility policy** | **(a) Refuse mismatched or legacy all-zero `generator_bundle_hash` saves with a clear incompatibility error** (and update `README.md`, `CONTRIBUTING.md`, and `CHANGELOG.md` honestly per Rule 7). | Terrain generation changed after v2.2.0; silently loading old saves applies `Dcal` edits at wrong coordinates in regenerated rock. Explicit refusal protects player data integrity. |

---

## Owner Outward-Facing Permissions

| Date | Permitted Action(s) | Scope / Conditions | Commit(s) |
|---|---|---|---|
| 2026-12-07 | Retroactive recording of `main` at `7dff850`, `v2.3.0` local release, `private-vulnerability-reporting: enabled`, `delete_branch_on_merge: true` | Historical baseline record only; no history rewrite; no asset replacement; no moving `v2.3.0`. | `7dff850` |
| 2026-12-07 | Edit existing `v2.3.0` GitHub release notes | Only to remove or correct claims Review 2 listed as false; every edit listed in final report. | `v2.3.0` (`7dff850`) |
| 2026-12-07 | Merge `fix/2.3.1` -> `main`, push `main` (FF or merge commit), delete merged `fix/2.3.1`, close/merge open PRs (none open) | Only if the full test suite passes on the exact merged commit and is recorded here; verify GitHub Actions is `"enabled": false` before every push. | Pending final verified commit |
| 2026-12-07 | Create new version tag `v2.3.1` and GitHub Release | Only if full suite passes on exact tagged commit (recorded here), artefacts built from a clean tree with SHA-256 recorded here, release notes contain only verified facts and state built/tested locally without CI, and Actions is `"enabled": false`. | Pending final verified commit |

---

## Recorded Verification Runs

*(Runs are appended chronologically after each clean, committed tree verification. Every run lists exact commit SHA, exact command, toolchain, machine, date, duration, counts, and log path.)*

| Run ID | Date (Local) | Commit | Scope / Preset | Toolchain | Duration | Result (Pass / Fail / Skip) | Log Path | Notes |
|---|---|---|---|---|---|---|---|---|
| `B-01` | 2026-12-07 | `b8ec867` | `determinism` build (`ISLWE_ENABLE_GPU_TESTS=ON`) | MSVC `19.51.36263` x64, Ninja `1.13.2` (`-j 4`) | `197.0 s` | **PASS** (`rc=0`) | `build/logs/baseline_b8ec867_determinism_build.log` | Clean tree; identical C++/GLSL/CMake to `7dff850`. |
| `B-02` | 2026-12-07 | `b8ec867` | `ctest --preset determinism -j 2 --output-on-failure -V` | MSVC `19.51.36263` x64, Intel Iris Xe Vulkan `1.4.323` (`validation=false`) | `89.4 s` | **PASS 8/8** (`7,504/7,504` assertions, `1,424` sites, `0` fail, `0` skip) | `build/logs/baseline_b8ec867_determinism_ctest.log` | Per-gate: G1 `308/217`, G2 `34/34`, G3 `477/265` (`88.44 s`), G4 `5119/260`, G5 `195/88`, G6 `330/213`, G7 `865/257`, G8 `176/90` (`30.82 s`, `validation=false`). |
| `B-03` | 2026-12-07 | `b8ec867` | `python scripts/verify_golden_hashes.py --build-dir build/determinism` | MSVC `19.51.36263` x64, Python `3.12.10` | `48.8 s` | **PASS 70/70** (`5` seeds, `0` fail) | `build/logs/baseline_b8ec867_determinism_goldens.log` | Strict mode (no missing/extra keys). |
| `B-04` | 2026-12-07 | `b8ec867` | `build/determinism/apps/bench/islwe_bench.exe --runs 1` | MSVC `19.51.36263` x64 (provisional laptop) | `0.3 s` | **PASS (`ok=true`)** | `build/logs/baseline_b8ec867_determinism_bench.log` | `chunk_lod0_mesh_us=84140` (`12200` verts, margin `+860 µs`), `sim_tick_avg_us=65`, `audio_block_avg_us=18`, `audio_underflows=0`. |
| `B-05` | 2026-12-07 | `b8ec867` | `release` build (`ISLWE_ENABLE_GPU_TESTS=ON`) | MSVC `19.51.36263` x64 (`-j 4`) | `176.5 s` | **PASS** (`rc=0`) | `build/logs/baseline_b8ec867_release_build.log` | Clean tree. |
| `B-06` | 2026-12-07 | `b8ec867` | `ctest --preset release -j 2 --output-on-failure -V` | MSVC `19.51.36263` x64, Iris Xe (`validation=false`) | `101.8 s` | **PASS 8/8** (`7,504/7,504` assertions, `1,424` sites, `0` fail, `0` skip) | `build/logs/baseline_b8ec867_release_ctest.log` | Gate 3 `101.52 s`, Gate 8 `27.66 s`. |
| `B-07` | 2026-12-07 | `b8ec867` | `python scripts/verify_golden_hashes.py --build-dir build/release` | MSVC `19.51.36263` x64 | `53.5 s` | **PASS 70/70** (`5` seeds, `0` fail) | `build/logs/baseline_b8ec867_release_goldens.log` | Bit-identical to `determinism`. |
| `B-08` | 2026-12-07 | `b8ec867` | `build/release/apps/game/islwe_game.exe --verify-budgets --runs 1 --frames 20 --threads 4` | MSVC `19.51.36263` x64 (provisional laptop) | `3.4 s` | **PASS (`ok=true`)** | `build/logs/baseline_b8ec867_release_verify_budgets.log` | `sim_tick_avg_us=249`, `working_set_bytes=89231360`, `estimated_vram_bytes=32782560`, `main_thread_mesh_stalls=0`, `audio_underflows=0`. |
| `B-09` | 2026-12-07 | `b8ec867` | `build/release/apps/bench/islwe_bench.exe --runs 1` | MSVC `19.51.36263` x64 (provisional laptop) | `0.5 s` | **FAIL (`rc=1`, `ok=false`)** | `build/logs/baseline_b8ec867_release_bench.log` | **Failure:** `chunk_lod0_mesh_us=178597` (`12200` verts) exceeded `85000 µs` budget (`margin=-93597 µs`). |
| `B-10` | 2026-12-07 | `b8ec867` | `dev` build (`ISLWE_ENABLE_GPU_TESTS=ON`) | MSVC `19.51.36263` x64 (`/Od`, `-j 4`) | `145.8 s` | **PASS** (`rc=0`) | `build/logs/baseline_b8ec867_dev_build.log` | Clean tree. |
| `B-11` | 2026-12-07 | `b8ec867` | `ctest --preset dev -j 2 --output-on-failure -V` | MSVC `19.51.36263` x64 (`/Od`, Iris Xe `validation=false`) | `355.6 s` | **FAIL 6/8 passed, 2/8 failed** | `build/logs/baseline_b8ec867_dev_ctest.log` | **Failures:** `gate_3_sdf_surfacenets_portal_lattice` (`Timeout 180.03 s`); `gate_7_media_audio_klatt_bidi` (`864/865`, failed at `gate_7_media_audio_voice_bidi.cpp:1466: dev.pump(0u) == 0u` — defect `D15`). |
| `B-12` | 2026-12-07 | `b8ec867` | `python scripts/verify_golden_hashes.py --build-dir build/dev` | MSVC `19.51.36263` x64 (`/Od`) | `526.9 s` | **PASS 70/70** (`5` seeds, `0` fail) | `build/logs/baseline_b8ec867_dev_goldens.log` | Bit-identical to `determinism` and `release`. |
| `B-13` | 2026-12-07 | `b8ec867` | `headless` build (`ISLWE_HEADLESS_ONLY=ON`) | MSVC `19.51.36263` x64 (`-j 4`) | `142.8 s` | **FAIL (`rc=-1`, LNK1120)** | `build/logs/baseline_b8ec867_headless_build.log` | **Failure:** `islwe_tests.exe` unresolved externals `find_memory_type_host`, `validate_resize_extent`, `validate_screenshot_readback` in `gate_7_media_audio_voice_bidi.cpp` (missing `ISLWE_HEADLESS_ONLY` guards). `islwe_headless` and `islwe_bench` linked. |
| `B-14` | 2026-12-07 | `b8ec867` | `ctest --preset headless -j 2 --output-on-failure -V` | MSVC `19.51.36263` x64 | `0.9 s` | **FAIL 0/7 Not Run** | `build/logs/baseline_b8ec867_headless_ctest.log` | Blocked by `B-13` link failure of `islwe_tests.exe`. |
| `B-15` | 2026-12-07 | `b8ec867` | `python scripts/verify_golden_hashes.py --build-dir build/headless --headless-only` | MSVC `19.51.36263` x64 | `49.6 s` | **PASS 50/50** (`20 game_*` skipped in `--headless-only`) | `build/logs/baseline_b8ec867_headless_goldens.log` | Explicitly reports `50/50` headless keys only. |
| `B-16` | 2026-12-07 | `b8ec867` | `python scripts/check_hygiene_and_determinism.py` | Python `3.12.10` | `1.6 s` | **PASS** (`rc=0`) | `build/logs/baseline_b8ec867_determinism_hygiene.log` | Before lint widening (`geom_helpers.hpp`, `internal.hpp`, `main.cpp` not yet covered). |
| `B-17` | 2026-12-07 | `b8ec867` | `cmake -B build/clang_det ... clang-cl` build | LLVM `clang-cl 23.1.6` + VS 18 STL `14.51.36231` | `77.0 s` | **FAIL (`rc=1`)** | `build/logs/baseline_b8ec867_clangcl_det_build.log` | **Failure:** VS 18 STL `<xutility>(320)` `static_assert` in `std::_Find_vectorized` on 24B `ChunkCoord3D` under `clang-cl 23.1.6`. |
| `V-01` | 2026-12-07 | `418cdb1` | Standalone MSVC `/Od` vs `/O2 /fp:strict` `floor_div` repro (`tests/repro/msvc_1951_floor_div_o2.cpp`) | MSVC `19.51.36263` x64 | `2.0 s` | **REPRODUCED (`N7` proved)** | `build/logs/repro_msvc_1951_floor_div_o2.log` | `/Od`: `old=0, new=0` (`rc=0`). `/O2 /fp:strict`: `old=4` (`-1024->-5, -768->-4, -512->-3, -256->-2`, `rc=1`) via `movzx ecx, al; sub rcx, 256` without testing `al==0`; unsigned `new=0`. |
| `V-02` | 2026-12-07 | `fab3162`, `39cabf4`, `a352f76` | Detached scratch-worktree `hash-geometry` comparison across all 5 seeds (`42, 108, 777, 2026, 99999`) | MSVC `19.51.36263` x64 (`Determinism`, `-j 4`) | `~550 s` | **DISPROVED `39cabf4` bit-identity (`D10`)** | `build/logs/mesh_compare_fab3162_39cabf4_a352f76_summary.log` | `sdf_hash` / `sdf_geology_hash` identical across all 3 commits; `fab3162 -> 39cabf4` changed `game_lod0`, `game_lod1`, and `headless_lod0` on **all 5 seeds** and changed vertex counts on seeds `42, 108, 2026, 99999` (e.g., seed `108` headless `8651->8669`, seed `2026` game `53417->53467`). `39cabf4 -> a352f76` changed `lod0/1/2` on all 5 seeds (Asymptotic Decider topology fix). |
