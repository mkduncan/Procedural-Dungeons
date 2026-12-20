# Laptop Start-Up Reproduction (`v3.2.1` & `v3.2.2` Windows Zips) & Post-Fix Verification

- **Date (UTC):** `2026-12-20` (`00:59Z`–`01:18Z`)
- **Host / OS:** Windows 10 Pro `10.0.19045` x64, Intel Core i5-1135G7 (4C/8T)
- **GPU / Driver:** `Intel(R) Iris(R) Xe Graphics`, driver `32.0.101.7095` (`driver_info="101.7095"`), Vulkan API `1.4.323`, loader `1.4.313`
- **Validation Layer Tooling (uncommitted scratch only):** LunarG Vulkan SDK `1.4.363.1` (`copy_only=1`, SHA-256 `c02932bd9a968b22d404536108adaacac908c081cd6b0113f5bfefc523dd0a6a`) providing `VK_LAYER_KHRONOS_validation` and `VK_LAYER_LUNARG_monitor` via `VK_LAYER_PATH`; Mesa Lavapipe `26.3.2` (`mesa-lavapipe-x64-26.3.2.7z`, SHA-256 `2fc7f2f952d981b34284b6531765e18d242aad3f9053d6742cf59ab7d3c5466b`).
- **Status:** Diagnostic reproduction & local post-fix verification only (not CI-of-record for performance budgets). The owner's load report remains **open / unconfirmed** until the owner tests the next release zip on their machine and confirms it loads.

## 1. Pre-Fix Reproduction (Published `v3.2.1` and `v3.2.2` Windows Zips, 4×60 s Runs)

Each published release zip was extracted to its own folder and launched as a user would — both directly (`bin\islwe_game.exe`, zero arguments) and via `play_game.cmd` — for 60 seconds with `VK_LAYER_KHRONOS_validation` and `VK_LAYER_LUNARG_monitor` enabled via `VK_LAYER_PATH`.

| Run ID | Started (UTC) | Elapsed | Early Exit? | Exit Code | First Window | First Frame | Est. Frames | Est. Mean FPS (val on) | Validation Errors | Unique VUID(s) |
|---|---|---:|:---:|---:|---:|---:|---:|---:|---:|---|
| `v3.2.1_noargs` | `2026-12-20T00:59:17Z` | `2,671 ms` | **Yes** | `0` | `2,667 ms` *(console only; no game window)* | `-1 ms` | `0` | `0` | `0` | — *(stdout ran JSON `{"mode":"smoke","ok":true,...}` and exited)* |
| `v3.2.1_play_cmd` | `2026-12-20T00:59:20Z` | `61,149 ms` | No | `0` | `69 ms` | `2,861 ms` | `277` | `4.94` | `1` | `1x VUID-vkQueueSubmit2-semaphore-03868` |
| `v3.2.2_noargs` | `2026-12-20T01:00:21Z` | `60,890 ms` | No | `0` | **`3,048 ms`** *(> 2 s)* | `3,673 ms` | `311` | `5.57` | `1` | `1x VUID-vkQueueSubmit2-semaphore-03868` |
| `v3.2.2_play_cmd` | `2026-12-20T01:01:22Z` | `61,340 ms` | No | `0` | **`2,294 ms`** *(> 2 s)* | `2,982 ms` | `356` | `6.21` | `1` | `1x VUID-vkQueueSubmit2-semaphore-03868` |

*Note: The frame counts (`277`, `311`, `356`) and frame rates (`4.94`–`6.21`, ~5–6 FPS) above are **estimates** gathered with Khronos validation layers enabled, **not** performance measurements.*

Additional diagnostic checks on `v3.2.2`:
- Non-validation screenshots (`v321_f1.bmp`, `v322_f1.bmp`, `v322_f120.bmp`, `v322_noplay_f1.bmp`): all `1440×900`, mean brightness `113–123`, visually verified 3D dungeon/settlement frames.
- `v3.2.2` on Windows Mesa Lavapipe `26.3.2`: `--frames 5 --screenshot` (`7.5 s`, mean `123.74`, triggered `UNASSIGNED-non-acquired-swapchain-image-used` under validation), `--frames 20` (`22.1 s`, `LP_NUM_THREADS=4`, `rc=0`), and forced invalid ICD (`rc=1`, `[islwe_game] Vulkan initialization failed: vkCreateInstance failed`).

## 2. Root Causes Identified & Item 6 Decision

1. **`v3.2.1` no-argument launch ran JSON `--smoke` and exited** (`2,671 ms`, `0` frames, no game window).
2. **`v3.2.2` opened its window after `2.29–3.05 s`** (`> 2,000 ms` threshold) because world genesis, audio synthesis, and starting chunk generation ran before `plat.init()`.
3. **Single `sem_done` semaphore reused across swapchain images** caused `VUID-vkQueueSubmit2-semaphore-03868` on every windowed run (both `v3.2.1` and `v3.2.2`).
4. **Windowed screenshot readback ran after `vkQueuePresentKHR`**, causing `UNASSIGNED-non-acquired-swapchain-image-used` under validation.
5. **No non-console visibility for start-up failures** (no `%LOCALAPPDATA%\ProceduralDungeons\startup.log` and no fatal error `MessageBoxW`).

**Item 6 decision:** `v3.2.2` **does** start, open a window, and render 3D frames on Windows (`v3.2.2_noargs` and `v3.2.2_play_cmd` both ran 60 s with `311`–`356` frames and `exit_code=0`). Therefore no `v3.2.3` hotfix branch is cut from tag `v3.2.2`; Work Items 1–5 ship together in `v3.3.0` on `main`.

## 3. Post-Fix Local Verification (`fix/3.3.0-item1-startup-window-windows-ci`)

Built locally with MSVC `19.52.37032.0` (`determinism` preset, `-j 4`, Vulkan SDK `1.4.363.1`), `70/70` golden hashes unchanged (`verify_golden_hashes.py`):

1. **Intel Iris Xe — zero-argument `islwe_game.exe` (`ISLWE_VK_VALIDATION=1`, `ISLWE_REQUIRE_VK_VALIDATION=1`, default `%LOCALAPPDATA%\ProceduralDungeons\startup.log`):**
   - `phase=window status=ok backend=win32 width=1440 height=900 dpi_scale=1.00` at **`+123 ms`** (`< 2,000 ms`)
   - `phase=vulkan_device status=ok device="Intel(R) Iris(R) Xe Graphics" driver="Intel Corporation" driver_info="101.7095" api=1.4.323 software=0 vk13_req=1` at `+204 ms`
   - `phase=swapchain` `+321 ms`, `phase=loading_screen` `+335 ms`, `phase=first_chunk` `+2,235 ms`, `phase=first_frame` `+2,521 ms`
   - Clean `CloseMainWindow()` exit: `phase=exit status=ok exit_code=0 frames_rendered=18 reason="normal_exit"` at `+4,312 ms`
   - **`0` Vulkan validation errors** (`VUID-vkQueueSubmit2-semaphore-03868` resolved); passed `scripts/verify_packaged_launch.py`.

2. **Intel Iris Xe — windowed screenshot (`--play --frames 3 --screenshot`, `ISLWE_VK_VALIDATION=1`, `ISLWE_REQUIRE_VK_VALIDATION=1`):**
   - `phase=window` at **`+107 ms`**, `exit_code=0`, `frames_rendered=3`, **`0` Vulkan validation errors** (`UNASSIGNED-non-acquired-swapchain-image-used` resolved).
   - `OK BMP iris_shot_f3.bmp: 1440x900 mean_luma=131.22 non_black_frac=1.0000`.

3. **Packaged Windows release zip on Mesa Lavapipe `26.3.2` (`scripts/package_windows_release.ps1 -SmokeTest -Frames 20`, total wall time `27.6 s`, `rc=0`):**
   - **(a) No-arg `bin\islwe_game.exe` (`ISLWE_VK_VALIDATION=1`, default `%LOCALAPPDATA%\ProceduralDungeons\startup.log`):** `window` at **`+109 ms`**, `device="llvmpipe (LLVM 23.1.7, 256 bits)" driver="llvmpipe" driver_info="Mesa 26.3.2 (LLVM 23.1.7)"`, `loading_screen` `+551 ms`, `first_chunk` `+2,454 ms`, `first_frame` `+4,038 ms`, `exit_code=0`, `frames_rendered=3`, **`0` Vulkan validation errors**.
   - **(b) `play_game.cmd --frames 20 --screenshot`:** `window` `+125 ms`, `first_frame` `+4,106 ms`, `exit_code=0`, `frames_rendered=20` at `+16,287 ms` (`~0.64 s/frame` -> `~81 s` estimated for `120` frames in CI), `OK BMP play_frame.bmp: 1440x900 mean_luma=133.06 non_black_frac=1.0000`.
   - **(c) Forced invalid Vulkan ICD (`VK_DRIVER_FILES`/`VK_ICD_FILENAMES` -> nonexistent file):** `phase=vulkan_instance status=error error="vkCreateInstance failed"`, `phase=exit status=error exit_code=1 frames_rendered=0`, stderr `[islwe_game] Fatal startup error (vulkan_instance): vkCreateInstance failed`.
