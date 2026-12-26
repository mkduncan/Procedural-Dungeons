# Part 14 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.11`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.11`). Note: Optional vendor upscaler/denoiser plugins beyond the required C11/C++23 `UPG_BACKEND_V1_H` ABI header and compile test are deferred under owner Decision 5.

## §14.1 Explicit-Hazard Render Graph & Descriptor ABI (`L7_render_vk`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `14.1-R1` | `§14.1` | Ring-1 `volk` + `VMA` topological Render Graph (`VK_KHR_synchronization2`, `VK_KHR_dynamic_rendering`, zero `vkDeviceWaitIdle`, Sets `0..4` matching `visbuffer_shade.comp`, `VK_ERROR_DEVICE_LOST` recovery) | `libs/L7_render_vk/src/renderer_{init,frame}.cpp` | Forward renderer passes `gate_8`; `volk`, `VMA`, Render Graph, and Sets `0..4` VisBuffer descriptor ABI open (Phase 10) | `open` |

## §14.2 Frame Pipeline & 64-Bit Visibility-Buffer Bit Packing

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `14.2-R1` | `§14.2` | GPU Cluster-DAG cut (`<=33.5M` visible clusters), 64-bit VisBuffer (`VK_KHR_shader_atomic_int64` `R64_UINT` + reversed-Z `D32_SFLOAT` / `RG32_UINT` two-pass fallback), Clustered 3D lights, VSM, TAAU | `libs/L7_render_vk/`, `libs/L2_geometry/src/cluster_dag.cpp` | CPU VisBuffer packing verified in `gate_3`; GPU Cluster-DAG cut, VisBuffer raster, VSM, and TAAU open (Phase 10) | `open` |

## §14.3 Subterranean Surface Shading, True Darkness, GI & Optical Water

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `14.3-R1` | `§14.3` | `ALG-RENDER-BRDF-GGX-v3` (Turquin multi-scatter + separable Smith + water clearcoat), exact `0.0` unlit radiance, 3-cascade Clipmap Probe GI (`A0`/`A1`), `160×90×64` froxels, Snell's Window (`48.6°`), offline `A4` `REFIMG` (`1024 spp` MIS) | `libs/L7_render_vk/shaders/presentation.frag` | Forward shader has hardcoded ambient floor & `96 m` fog curtain; Probe GI, froxels, and offline `A4` `REFIMG` oracle open (Phase 10) | `open` |
| `14.3-R2` | `§14.3` | `A2` Hybrid RT (ReSTIR DI, octahedral RT DDGI, RT reflections) & `A3` real-time wavefront path tracer | None (absent from repository) | Locked behind Phase 10 `A1` hardware evidence (Phase 11) | `open` |

## §14.4 Verbatim GLSL 460 Visibility-Buffer Material-Resolve & Subterranean Lighting Compute Shader (`visbuffer_shade.comp`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `14.4-R1` | `§14.4` | Verbatim `visbuffer_shade.comp` compiled offline to SPIR-V (`kSpirv_visbuffer_shade_comp[]`) and bound in `L7_render_vk` (`sync_spec.py` checked) | `libs/L7_render_vk/` (file not yet added) | `sync_spec.py` ready to check verbatim block once landed in Phase 10 | `open` |

## §14.5 Optional 64-Bit Vendor Backend C11 / C++23 ABI (`UPG_BACKEND_V1_H`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `14.5-R1` | `§14.5` | Verbatim 75-line `upg_backend_v1.h` (`UpgBackendCapsV1` 16B, `UpgFrameV1` 64B, `UpgBackendV1` 48B, `upg_backend_get_v1`, all 11 static layout assertions) | `libs/L0_core/include/islwe/core/upg_backend_v1.h` | `scripts/sync_spec.py --check` (`0` diffs vs `§14.5`) + 11 `_Static_assert`s in `upg_backend_c11_test.c` (runtime vendor upscaler backends deferred per Decision 5; tracked in `1.4-R3c`) | `verified` |
| `14.5-R2` | `§14.5` | Strict ISO C11 (`-std=c11`, C extensions OFF, `/WX`/`-Werror`) and ISO C++23 compilation & static layout verification of `upg_backend_v1.h` | `tests/islwe_tests/upg_backend_c11_test.c`, `tests/islwe_tests/gate_1_crypto_math_config.cpp` | `islwe_upg_c11_abi` (`-std=c11`, `C_EXTENSIONS OFF`, `/WX`/`-Werror`) + `gate_1_crypto_math_config.cpp` (`-std=c++23` `#include "islwe/core/upg_backend_v1.h"`, 11 static layout assertions) pass in 11/11 CI (runtime vendor upscalers deferred per Decision 5; `-Wconversion`/sanitizer C-target checks tracked in `2.1-R5b`/`2.1-R5c`/`2.1-R6b`) | `verified` |
