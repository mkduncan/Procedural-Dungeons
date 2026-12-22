# Item 3 Proof: 4/4 Voxel-Sampling Revert Kills & 50/50 Linux Packaged Playtests

- **Overall:** `PASS`
- **Voxel-sampling revert kills:** `4/4`
- **Linux packaged 600-frame playtests:** `50/50` passed (`0` failed)

## Voxel-Sampling Revert (`libs/L2_geometry/src/sparse_volume.cpp:362-366`)

| Target | Baseline RC | Revert RC | `4.37(c)` | `5h/(4R)` | Killed | Revert Summary |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| `windows-msvc` | `0` | `1` | `True` | `True` | `True` | `Gate 4 (geology_hydro_gas_structure_dungeons): 117378/117388 assertions passed across 1078 distinct check sites (10 failures)` |
| `linux-gcc` | `0` | `1` | `True` | `True` | `True` | `Gate 4 (geology_hydro_gas_structure_dungeons): 117378/117388 assertions passed across 1078 distinct check sites (10 failures)` |
| `linux-clang` | `0` | `1` | `True` | `True` | `True` | `Gate 4 (geology_hydro_gas_structure_dungeons): 117378/117388 assertions passed across 1078 distinct check sites (10 failures)` |
| `linux-arm64` | `0` | `1` | `True` | `True` | `True` | `Gate 4 (geology_hydro_gas_structure_dungeons): 117378/117388 assertions passed across 1078 distinct check sites (10 failures)` |

## Linux Packaged 600-Frame Loopback Playtests (2×25 Shards)

| Shard | Passed | Failed | Min (s) | Median (s) | Max (s) |
| :---: | :---: | :---: | :---: | :---: | :---: |
| `1` | `25` | `0` | `53.47` | `57.39` | `60.73` |
| `2` | `25` | `0` | `50.76` | `54.55` | `62.00` |
