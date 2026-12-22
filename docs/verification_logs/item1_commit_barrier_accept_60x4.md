# Item 1 Acceptance (60x4) & Revert Proof Summary

| Target | `verify-budgets` | `cb_p99` min/med/p95/max (us) | `cb_max` min/med/p95/max (us) | Gate 3 (fix) | Gate 3 (revert kills `3.37b`) |
|---|---:|---|---|---|---|
| `windows-msvc` | 60/60 | 10/17.5/34/60 | 168/216.0/349/383 | PASS (76.765s) | KILLED (rc=1, 72.187s) |
| `linux-gcc` | 60/60 | 15/17.0/27/34 | 203/219.0/240/253 | PASS (86.255s) | KILLED (rc=1, 86.309s) |
| `linux-clang` | 60/60 | 15/17.0/24/27 | 181/195.0/208/219 | PASS (81.073s) | KILLED (rc=1, 81.349s) |
| `linux-arm64` | 60/60 | 17/19.0/32/36 | 194/205.0/232/237 | PASS (79.773s) | KILLED (rc=1, 79.734s) |

## Revert Failure Lines

- `windows-msvc`: ['[FAIL] D:\\a\\Procedural-Dungeons\\Procedural-Dungeons\\tests\\islwe_tests\\gate_3_sdf_surfacenets.cpp:5979: new_r1 == 1u (3.37b: async commit barrier must amortize pending spawns to at most 1 chunk per frame (got 26))']
- `linux-gcc`: ['[FAIL] /home/runner/work/Procedural-Dungeons/Procedural-Dungeons/tests/islwe_tests/gate_3_sdf_surfacenets.cpp:5977: new_r1 == 1u (3.37b: async commit barrier must amortize pending spawns to at most 1 chunk per frame (got 26))']
- `linux-clang`: ['[FAIL] /home/runner/work/Procedural-Dungeons/Procedural-Dungeons/tests/islwe_tests/gate_3_sdf_surfacenets.cpp:5979: new_r1 == 1u (3.37b: async commit barrier must amortize pending spawns to at most 1 chunk per frame (got 26))']
- `linux-arm64`: ['[FAIL] /home/runner/work/Procedural-Dungeons/Procedural-Dungeons/tests/islwe_tests/gate_3_sdf_surfacenets.cpp:5977: new_r1 == 1u (3.37b: async commit barrier must amortize pending spawns to at most 1 chunk per frame (got 26))']
