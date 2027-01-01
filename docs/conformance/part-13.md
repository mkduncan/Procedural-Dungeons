# Part 13 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.21`)

> Requirements of [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.21`), one to a row. What the statuses mean stands in [`CONFORMANCE.md`](../CONFORMANCE.md#status-taxonomy).

## §13.1 Deterministic Non-ML 3D Asset Synthesis Pipeline (`L5_media::geometry` + `Manifold`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `13.1-R1` | `§13.1` | Vendored Ring-1 `Manifold` (`MANIFOLD_PAR=OFF`) sub-mm CSG booleans + `2–8 mm` local DC grids, LSCM CG UVs (`4`-texel gutter), cotangent-Laplacian 4-bone heat skinning, XPBD cloth, Bridson space colonization + L-systems, `ALG-ASSET-COLLISION-DISPATCH-v3`, watertightness across all 28 recipes (incl. `species.echo_stalker`) | `third_party/`, `libs/L5_media/src/geometry_assets.cpp`, `tests/islwe_tests/gate_7_media_audio_voice_bidi.cpp` | **open:** `Manifold 4.0.0` is vendored and used for the pieces of a fall only. `L5_media` makes `27` recipes, and the stalker, the 28th, is put together in `L8_runtime`; no gate proves that all are watertight, and `ALG-ASSET-COLLISION-DISPATCH-v3` is not built. | `open` |

## §13.2 Twelve Coupled Causal PBR Material Classes & Sparse Virtual Texturing (`SVT`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `13.2-R1` | `§13.2` | Shared 8-layer causal PBR stack (`ALG-PBR-LAYERED-v3`), 12 classes + `GlacialIce` (`IOR 1.310`), and `128×128` (`+4` px gutter) `BC7`/`KTX-Software` (`RGBA8` fallback) SVT page baking with GPU feedback & timeline-semaphore LRU | `libs/L5_media/src/materials.cpp`, `libs/L7_render_vk/` | Baseline 12 procedural `64×64` PBR classes + `GlacialIce` slot (`mat[12]` added in `CI-29`) pass `gate_7`, while full `ALG-PBR-LAYERED-v3` 8-layer synthesis, `KTX-Software` / `BasisU` vendoring, `128×128` SVT tile baker & GPU feedback streaming remain open (Phase 8 / Phase 10) | `open` |
