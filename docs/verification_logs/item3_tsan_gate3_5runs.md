# Work Item 3: 5-Run ThreadSanitizer Gate 3 Timing Measurement (`main @ 50f384a`)

- **Parent `main` commit:** `50f384a49459318b012db3e139e950a7939d3bca`
- **Pull request:** Never-merged PR #110 (`probe/item3-tsan-gate3-5runs`, head `9e68a4f`, closed unmerged `2026-12-20T21:19Z`; remote & local branches deleted, commits retained at `refs/pull/110/head`)
- **Workflow run (`PROBE-110b`):** [`50678537205`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50678537205) (`completed`/`success`, `7/7` jobs: build `156378617676`, summarize `156385538449`, trials 1–5 listed below)
- **Triggering failure (`CI-109a`):** [`50673403664`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50673403664) (PR #109, docs-only `8c6cbe6`): `Linux x64 (Clang 18 ThreadSanitizer)` (`156362386880`) timed out on Gate 3 at `420.12 s` (not re-run).
- **Superseded / cancelled runs on PR #110:**
  - `CI-110` ([`50677415016`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50677415016), `697b9e1`): `cancelled` (redundant PR CI).
  - `PROBE-110a` ([`50677415084`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50677415084), `697b9e1`): `failure` (`1/7` passed, `5/7` failed on `sha256sum -c` relative path bug in probe script, `1/7` skipped; fixed in `9e68a4f`).
  - `CI-110b` ([`50678537174`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50678537174), `9e68a4f`): `cancelled` (redundant PR CI).
- **Build configuration (verbatim `ci.yml` `linux-tsan` flags):** `clang-18`/`clang++-18`, `-DCMAKE_BUILD_TYPE=Release`, `-DCMAKE_CXX_FLAGS="-stdlib=libc++ -O1 -g -fsanitize=thread -fno-omit-frame-pointer"`, `-DCMAKE_EXE_LINKER_FLAGS="-stdlib=libc++ -fsanitize=thread"`, `-DISLWE_HEADLESS_ONLY=OFF -DISLWE_ENABLE_GPU_TESTS=OFF`, `TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1`.
- **Binary SHA-256 (identical across all 5 trials):** `64ff414c4531504e08369b5cf1f9e7b468705c4bb41f58bfd78a3455be634591`

## 5-Run Timing Table

| Trial | Job ID | Runner | CPU Model | Elapsed (s) | Exit | Gate 3 Summary |
|---:|---|---|---|---:|---:|---|
| 1 | `156380279335` | `GitHub Actions 1000014973` | `Intel(R) Xeon(R) 6975P-C` | `296.03` | `0` | `121608/121608 assertions passed across 565 distinct check sites (0 failures)` |
| 2 | `156380279303` | `GitHub Actions 1000014984` | `Intel(R) Xeon(R) Platinum 8370C CPU @ 2.80GHz` | `442.60` | `0` | `121608/121608 assertions passed across 565 distinct check sites (0 failures)` |
| 3 | `156380279370` | `GitHub Actions 1000014994` | `Intel(R) Xeon(R) 6973P-C` | `295.54` | `0` | `121608/121608 assertions passed across 565 distinct check sites (0 failures)` |
| 4 | `156380279306` | `GitHub Actions 1000014986` | `AMD EPYC 9V45 96-Core Processor` | `251.79` | `0` | `121608/121608 assertions passed across 565 distinct check sites (0 failures)` |
| 5 | `156380279245` | `GitHub Actions 1000014970` | `Intel(R) Xeon(R) 6975P-C` | `299.62` | `0` | `121608/121608 assertions passed across 565 distinct check sites (0 failures)` |

## Derived Limit

- **Min:** `251.79 s`
- **Median:** `296.03 s`
- **Slowest (`max`):** `442.60 s` *(Trial 2 exceeds the old `420 s` limit by `22.60 s`, reproducing `CI-109a`'s `420.12 s` timeout without any code change)*
- **1.5 × slowest:** `663.90 s`
- **New TSan Gate 3 limit (`ceil`):** **`664 s`** (applied strictly when `CMAKE_CXX_FLAGS` matches `-fsanitize=thread` in `tests/islwe_tests/CMakeLists.txt`; non-TSan Gate 3 remains `420 s`, and Gates 1, 2, 4–7 remain `180 s`).
