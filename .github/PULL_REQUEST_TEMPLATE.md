## Summary

Briefly describe what changed and why.

## Verification

- [ ] Built cleanly with zero warnings (`determinism` preset: `/W4 /WX` or `-Wall -Wextra -Wpedantic -Werror`)
- [ ] Passed per-gate `ctest` suite (`Gates 1-7`, plus `Gate 8` if rendering was modified)
- [ ] Verified world determinism (`islwe_game --determinism-check --threads 4` and fixed-seed `islwe_headless` hashes unchanged, or intentional hash change explained below)
- [ ] Updated documentation (`README.md`, `docs/ARCHITECTURE.md`, `docs/STATUS.md`, `CHANGELOG.md`) if applicable

## Determinism Impact

- [ ] No change to authoritative world hashes
- [ ] Intentional hash change (explain cause and list old vs. new seed `42` genesis hash below)
