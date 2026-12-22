# Item 4 Revert Proof: 2/2 Frustum-Culling Kills & 3/3 Gas-Flux Kills

- **Overall:** `PASS`
- **Halved-radius culling revert kills (Gate 8 Lavapipe):** `2/2`
- **R0<->R4 SpatialGasGrid ConservationGate revert kills (Gate 5):** `3/3`

| Target | Base G5 RC | Base G8 RC | Cull Rev RC | Cull Killed | Gas Rev RC | Gas Killed |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| `linux-gcc` | `0` | `0` | `1` | `True` | `-6` | `True` |
| `linux-clang` | `0` | `0` | `1` | `True` | `-6` | `True` |
| `windows-msvc` | `0` | `n/a` | `n/a` | `n/a` | `3221226505` | `True` |
