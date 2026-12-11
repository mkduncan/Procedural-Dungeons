# Part 03 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`).

## §3.1 Core Status, Error, Identity, and `120 kHz` Chronology (`namespace islwe`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `3.1-R1` | `§3.1` | `FailureKind` (`uint8_t` `0..13`), `Error`, `Result<T>` (`std::expected<T, Error>`) | `libs/L0_core/include/islwe/core/types.hpp` | `gate_1` asserts default `Error{}.kind == InternalInvariant` and every `FailureKind` enumerator `0..13` verbatim in 11/11 CI | `verified` |
| `3.1-R2` | `§3.1` | `StableId`, aliases (`ObjectId`, `WorldId`, `BranchId`, `ProvinceId`, `RegionId`, `DistrictId`, `Blake3Hash`, `Seed128`, `WorldKey`), LE encoders | `libs/L0_core/include/islwe/core/types.hpp` | `gate_1`, `gate_5`, `gate_6`, `check_hygiene_and_determinism.py` in 11/11 CI | `verified` |
| `3.1-R3` | `§3.1` | `120 kHz` chronology (`120,000`, `120`, `2,000`, `6,000`), `WorldTime`, `WorldDuration`, `GeologicAgeYears`, `EventId`, integer `mK` temperatures | `libs/L0_core/include/islwe/core/types.hpp`, `apps/islwe_game/main.cpp`, `libs/L5_simulation/src/living_world.cpp` | `gate_1` tests `advance_world_time`/`elapsed_world_duration`, `GeologicAgeYears`, `EventId`, `kPhysicsStepTicks60Hz`; reached on `islwe_game` (`60 Hz` movement) & genesis (`Omega.genesis_age`, `WorldEvent::event_id`) | `verified` |
| `3.1-R4` | `§3.1` | Procedural `StableId` derivation (`blake3_keyed_hash(WorldKey, domain_tag \|\| kind_u16 \|\| scope_16B \|\| ordinal_u64 \|\| collision_ordinal_u32)`) & `StableIdRegistry` | `libs/L0_core/include/islwe/core/crypto.hpp`, `src/crypto.cpp`, `libs/L3_world/src/channels.cpp`, `libs/L5_simulation/src/living_world.cpp` | `gate_1` pins verbatim `compute_stable_id_v3_digest`/`derive_stable_id_v3` KAT + collision retry; reached by `World::create` & living-world genesis (`id_registry`) | `verified` |
| `3.1-R5` | `§3.1` | `JobSystem` (`1..64` workers, `--threads 1` synchronous, `parallel_for_deterministic(count, eval_fn, commit_fn)`) | `libs/L0_core/include/islwe/core/job_system.hpp`, `src/job_system.cpp`, `libs/L5_simulation/src/rock_mechanics.cpp` | `gate_1` (`1T==2T==4T==8T` + `ScopedDeterministicFp` under FTZ/DAZ in `commit_fn`), `linux-tsan`; reached by `step_rock_mechanics` | `verified` |

## §3.2 Checked 64/128/256-Bit Arithmetic, Exact Integer Roots & Floor Division

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `3.2-R1` | `§3.2` | Checked signed 64-bit arithmetic (`checked_add_i64`, `checked_sub_i64`, `checked_mul_i64`, `checked_neg_i64`) without UB | `libs/L0_core/include/islwe/core/checked_math.hpp` | `gate_1` directly tests `checked_add_i64`/`checked_sub_i64`/`checked_mul_i64`/`checked_neg_i64` (normal + overflow bounds) in 11/11 CI | `verified` |
| `3.2-R2` | `§3.2` | `WideInt128 { uint64_t lo, hi; }` ops, 128-step restoring `wide_divmod_s` (`div0 -> {0,0}`), and 16-byte LE serialization | `libs/L0_core/include/islwe/core/checked_math.hpp` | `gate_1` verifies `wide_divmod_s` (div0, signed truncation, `INT128_MIN / -2`) & `wide128_to_le_bytes`/`wide128_from_le_bytes` round-trip in 11/11 CI | `verified` |
| `3.2-R3` | `§3.2` | `WideInt256` exact signed 256-bit add/sub/mul for exact `3×3` determinant predicates | `libs/L0_core/include/islwe/core/checked_math.hpp`, `libs/L1_math/src/predicates.cpp` | `gate_1` (`775–780`), `gate_2` (`66–73`) in 11/11 CI | `verified` |
| `3.2-R4` | `§3.2` | Exact integer square roots (`isqrt64`, `isqrt128`) and canonical floor division/modulus (`floor_div`, `floor_mod`) | `libs/L0_core/include/islwe/core/checked_math.hpp` | `gate_1` (`161–185, 523–529`), `gate_2` (`26–29`) in 11/11 CI | `verified` |

## §3.3 Fixed-Point `Q16.16` and Overflow-Free Deterministic Transcendentals (`L1_math`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `3.3-R1` | `§3.3` | `mul_q16`, `div_q16` (round-to-nearest-even), single `UnitRatioU16` type | `libs/L1_math/include/islwe/math/fixed_point.hpp`, `libs/L0_core/include/islwe/core/types.hpp` | `gate_1` asserts `std::is_same_v<islwe::UnitRatioU16, islwe::math::UnitRatioU16>`, `mul_q16` 128-bit slow path, & RNE ties on `div_q16` | `verified` |
| `3.3-R2` | `§3.3` | `§3.3`, `§3.3.1`: Verbatim `sin_q16`, `cos_q16`, `atan2_q16`, `exp2_q16`, `exp_q16`, `sigmoid_u16`, and all 21 mandatory §3.3.1 KAT vectors | `libs/L1_math/include/islwe/math/fixed_point.hpp`, `libs/L5_simulation/src/living_world.cpp`, `tests/islwe_tests/gate_1_crypto_math_config.cpp` | `gate_1` asserts all 21 §3.3.1 KAT vectors verbatim (incl. `sin_q16(-102944)`, `atan2_q16(0,0)`, `atan2_q16(INT64_MIN,0)`, `exp2_q16(983040)`); `sigmoid_u16` reached in `living_world.cpp` | `verified` |

## §3.4 Verbatim First-Party Cryptographic & Counter-PRNG Primitives (`L0_core`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `3.4-R1` | `§3.4` | Verbatim warning-clean `CRC-32C` (Castagnoli, `crc32c("123456789") == 0xE3069283u`) | `libs/L0_core/include/islwe/core/crypto.hpp` | `gate_1` (`46–47`) in 11/11 CI | `verified` |
| `3.4-R2` | `§3.4` | Complete first-party `BLAKE3-256` (`blake3_hash`, `blake3_keyed_hash`, `blake3_derive_key`, multi-chunk Merkle reduction) | `libs/L0_core/src/crypto.cpp` | `gate_1` (`50–100`) single- & multi-chunk/keyed/derive_key KATs in 11/11 CI | `verified` |
| `3.4-R3` | `§3.4` | `"ISLWE/MASTER-SEED-KEY/v1"`, domain-addressed `Philox-4x32-10` streams (`u64_le`/`u32_le`), verbatim `philox4x32_10`, `increment_philox_counter`, `uniform_int`, `bernoulli` | `libs/L0_core/include/islwe/core/crypto.hpp`, `src/crypto.cpp`, `tests/islwe_tests/gate_1_crypto_math_config.cpp` | `gate_1` verifies verbatim §3.4.3 `uniform_int(0u/1u)` counter advance (`c[0]==1`), `bernoulli`, `"ISLWE/MASTER-SEED-KEY/v1"`, & `u64_le`/`u32_le` streams in 11/11 CI | `verified` |

## §3.5 Exact Power-of-Two Unbounded 3D Spatial Hierarchy & Origin Rebasing

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `3.5-R1` | `§3.5` | Exact power-of-two hierarchy constants (`kHeroContourCellMm=256`, `kContourCellMm=1024`, `kDistrictExtentMm=524288`, `kRegionExtentMm=4194304`), `RegionCoord3D`, `DistrictCoord3D`, `OriginAnchor`, `BrickKey`, zero-FP conversions | `libs/L0_core/include/islwe/core/spatial.hpp`, `libs/L2_geometry/include/islwe/geometry/sparse_volume.hpp` | `gate_2` tests §3.5 hierarchy constants, zero-FP conversions (`chunk_to_district`, `district_to_region`, `world_position_to_*`), `OriginAnchor`, & `BrickKey` in 11/11 CI | `verified` |
| `3.5-R2` | `§3.5` | `normalize_world_position` & `chunk_to_world_center` overflow-safe Euclidean carry/borrow | `libs/L0_core/include/islwe/core/spatial.hpp`, `libs/L8_runtime/src/infinite_world_meshing.cpp` | `gate_1`, `gate_2` (`normalize_world_position` overflow + negative borrow); `infinite_world_meshing.cpp` checks return Result on player movement | `verified` |
| `3.5-R3` | `§3.5` | `rebase_origin_mm(origin, target)` returning `Result<Vec3Mm>` failing closed with `FailureKind::Overflow` when `\|Δmacro\| > 2^33` | `libs/L0_core/include/islwe/core/spatial.hpp`, `libs/L8_runtime/src/infinite_world_meshing.cpp` | `gate_2` verifies `rebase_origin_mm(WorldPosition, WorldPosition)` signed carry/borrow & `FailureKind::Overflow` when `\|Δmacro\| > 2^33`; reached in `update_player` | `verified` |

## §3.6 Multi-Scale 3D Lattice Noise, Worley Fields, Exact Predicates & Config Stack

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `3.6-R1` | `§3.6` | First-party 3D lattice noise (`grad_noise3_q16`, `value_noise3_q16`, `fbm_gradient_noise3`, `worley3_q16`) keyed via `derive_philox_stream(world_key, "ISLWE/NOISE", salt)` | `libs/L1_math/include/islwe/math/noise.hpp`, `src/noise.cpp` | `gate_1` verifies full 32B `WorldKey` sensitivity (byte `[31]` flip alters all 4 evaluators) & RNE `div_q16` in `fbm_gradient_noise3`; reached across terrain/worldgen | `verified` |
| `3.6-R2` | `§3.6` | Exact 256-bit `orient2d_mm` / `orient3d_mm` predicates + SoS tie-breaking by ascending `StableId` for 3D Bowyer-Watson Delaunay | `libs/L1_math/include/islwe/math/predicates.hpp`, `src/predicates.cpp`, `libs/L5_simulation/src/living_world.cpp` | `gate_1` (`10^15 mm` `orient3d_mm` + SoS) & `gate_2` (`orient2d_mm`, `orient3d_mm`, `insphere_mm`, `orient3d_sos_mm`, `insphere_sos_mm`, 3-permutation `delaunay_tetrahedralize_3d`); reached in `run_world_genesis` | `verified` |
| `3.6-R3` | `§3.6` | Strict UTF-8 validation & Canonical JSON (`to_canonical_json`, `parse_json`, `ParserLimits`, `parse_toml`) | `libs/L0_core/include/islwe/core/utf8_json.hpp`, `src/utf8_json.cpp` | `gate_1` tests `ParserLimits` (`16 GiB`/`256 MiB`, tight depth/byte bounds), `Utf8Invalid` (`>U+10FFFF` & `\uD800`), `/` non-escaping, float/duplicate-key rejection, & strict TOML escapes/duplicates | `verified` |
| `3.6-R4` | `§3.6` | Disjoint `identity_hash`, `gameplay_hash`, and `presentation_hash` (`A0–A4`, `render_scale`, `upscaler`, `audio_device`, `ui_scale`, `locale`) & strict TOML overrides | `libs/L1_config/include/islwe/config/config.hpp`, `src/config.cpp`, `apps/islwe_game/` | `gate_1` tests `generator_epoch=3`, `A0..A4` + `upscaler`/`audio_device`/`render_scale_q8` invariance & fail-closed TOML rejections; wired via `islwe_game` `--rules-toml`/`--hardware-tier` | `verified` |
