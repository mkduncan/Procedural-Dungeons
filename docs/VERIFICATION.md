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
| *(baseline pending)* | — | — | — | — | — | — | — | Baseline runs on clean committed tree follow immediately after Step 2 script fixes. |
