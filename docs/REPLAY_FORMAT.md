# `ISLWE-REPLAY-V4` Session Replay Format

`ISLWE-REPLAY-V4` is the deterministic, BLAKE3-checksummed command-and-state replay container produced by `islwe_headless record` and `islwe_game --record-replay`, and verified by `islwe_headless replay --file` and `islwe_game --replay-file`.

> **Important scope note:** `ISLWE-REPLAY-V4` records **authoritative simulation commands and periodic world-state checkpoints**, not raw per-frame keyboard/mouse/gamepad input streams, and uses an **unkeyed BLAKE3-256 integrity checksum** (`session_blake3`) to detect accidental corruption or tampering — it is **not** a public-key or HMAC cryptographic signature.

> **What a replay leaves out:** creatures, loose things and heaps of rubble. They belong to the game that is played, not to the commands, and no creature lives in the world that a replay makes. All state hashes of a replay therefore cover the world without them (`World::HashScope::WithoutPopulation`).

> **Older replays:** a file with `"format": "ISLWE-REPLAY-V2"` or `"ISLWE-REPLAY-V3"` is refused with a message that names its version. Play it with the release that recorded it.

---

## 1. Canonical JSON Envelope

Every replay file is UTF-8 canonical JSON (lexicographically sorted object keys, no extraneous whitespace, trailing `\n`) emitted by `islwe::simulation::ReplaySession::to_canonical_json_checksummed` in [`libs/L5_simulation/src/living_world.cpp`](../libs/L5_simulation/src/living_world.cpp):

```json
{
  "payload": {
    "checkpoints": [
      { "at_tick": 18000, "state_hash": "<64-hex BLAKE3>" }
    ],
    "commands": [
      {
        "arg0": 16384,
        "arg1": 12320,
        "arg2": 15200,
        "arg3": 6029568,
        "at_tick": 6000,
        "cx": 0,
        "cy": 0,
        "cz": 0,
        "tag": "GAS",
        "type": "player_state"
      }
    ],
    "end_tick": 72000,
    "expected_final_hash": "<64-hex BLAKE3>",
    "fixed_step_ticks": 6000,
    "format": "ISLWE-REPLAY-V4",
    "gameplay_hash": "<64-hex BLAKE3>",
    "history_years": 200,
    "identity_hash": "<64-hex BLAKE3>",
    "master_seed_hex": "<32-hex 128-bit seed>",
    "preset_id": "default"
  },
  "session_blake3": "<64-hex BLAKE3 of canonical JSON of payload>"
}
```

### Outer Envelope Fields

| Field | Type | Description |
| :--- | :--- | :--- |
| `payload` | object | Canonical replay body containing world genesis parameters, recorded commands, intermediate state checkpoints, and expected hashes. |
| `session_blake3` | string (`64` hex chars) | Unkeyed BLAKE3-256 digest of `payload.to_canonical_json()`. Verified before parsing payload fields; any mismatch fails closed with `FailureKind::ChecksumFailure`. |

---

## 2. `payload` Fields

| Field | Type | Description |
| :--- | :--- | :--- |
| `format` | string | Must equal `"ISLWE-REPLAY-V4"`. |
| `master_seed_hex` | string (`32` hex chars) | 128-bit world master seed (`Seed128`). |
| `preset_id` | string | Rule-stack preset identifier (e.g., `"default"`, `"hardcore_karst"`, `"abyssal_expedition"`, `"peaceful_survey"`, `"determinism_reference"`). |
| `history_years` | integer (`1..5000`) | Pre-play genesis duration passed to `run_world_genesis(w, history_years)`. |
| `fixed_step_ticks` | integer (`120..1200000`) | Length of a fixed step in ticks of `1/120,000 s` (default `6000`, i.e., `50 ms` or `20 Hz`). |
| `end_tick` | integer | Final authoritative `WorldTime::ticks` value at session end, in ticks of `1/120,000 s`. |
| `identity_hash` | string (`64` hex chars) | BLAKE3-256 hash of resolved identity rules; must match the local preset on replay. |
| `gameplay_hash` | string (`64` hex chars) | BLAKE3-256 hash of resolved gameplay rules; must match the local preset on replay. |
| `expected_final_hash` | string (`64` hex chars) | Authoritative `World::compute_authoritative_hash(WithoutPopulation)` at `end_tick`. |
| `commands` | array of objects | Chronological list of authoritative `RecordedCommand` entries applied during the session. |
| `checkpoints` | array of objects *(optional)* | Intermediate `(at_tick, state_hash)` snapshots verified step-by-step during replay to pinpoint the first tick of any divergence. |

---

## 3. Command Schema (`commands[]`)

Each entry has integer fields `at_tick`, `arg0`, `arg1`, `arg2`, `arg3`, `cx`, `cy`, `cz`, string field `type`, and optional non-empty string `tag`. Supported `type` values implemented in `apply_recorded_command`:

| `type` | `arg0` | `arg1` | `arg2` | `arg3` | `cx, cy, cz` | `tag` | Effect |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `"craft"` | `hold_idx` | `recipe_id` | `0` | `0` | unused | unused | Executes mass-balanced recipe `recipe_id` at hold `hold_idx`. |
| `"sluice"` | `conduit_idx` | `aperture_u16` (`0..65535`) | `0` | `0` | unused | unused | Sets hydraulic conduit aperture and records it in `Dcal.sluice_apertures`. |
| `"excavate"` | `local_x_mm` | `local_y_mm` | `local_z_mm` | `radius_mm` (`128..8000`) | target chunk | unused | Appends a persistent `CarveSphere` `SdfEditDelta` to `Dcal.sdf_edits[chunk]`. |
| `"blaze"` | `local_x_mm` | `local_y_mm` | `local_z_mm` | `0` | target chunk | label (default `"ARROW_N"`) | Appends a `ChalkBlaze` marker with deterministic `StableId` to `Dcal.chalk_blazes`. |
| `"player_state"` | `x_mm` | `y_mm` | `z_mm` | packed: `posture \| (lantern_lit << 8) \| (hp << 16)` | chunk | unused | Updates authoritative `EntityKind::Player` position, posture, lantern state, and health in `E`. |
| `"surge"` | `chamber_idx` | `cell_x` | `cell_z` | `volume_mL` | target chunk | unused | Injects a conserved `FlashFloodGrid` surge impulse. |
| `"trap_expedition"` | `expedition_idx` | `0` | `0` | `0` | unused | unused | Marks an active expedition charter as trapped for rescue dispatch. |

---

## 4. Intermediate Checkpoints (`checkpoints[]`)

Each object in `checkpoints` contains:

| Field | Type | Description |
| :--- | :--- | :--- |
| `at_tick` | integer | Authoritative tick (`w.Omega.now.ticks`) at which `state_hash` was sampled; must satisfy `0 <= at_tick <= end_tick`. |
| `state_hash` | string (`64` hex chars) | Authoritative `World::compute_authoritative_hash(WithoutPopulation)` immediately after advancing to `at_tick` (and applying all commands with `cmd.at_tick <= at_tick`). |

During `run_verified_replay`:
1. `from_json_verified` recomputes `blake3_hash(payload.to_canonical_json())` and compares it to `session_blake3`.
2. `resolve_rule_stack(preset_id, master_seed)` must match both `identity_hash` and `gameplay_hash`.
3. `World::create` + `run_world_genesis(w, history_years)` initializes the authoritative world.
4. Checkpoints are sorted stably by `at_tick`; for each checkpoint, `ClockSession::advance_replay_to(w, cp.at_tick)` executes pending commands and fixed ticks, and compares `w.compute_authoritative_hash(WithoutPopulation)` against `cp.state_hash`. Any mismatch aborts immediately and reports the diverging tick.
5. Finally, `ClockSession::advance_replay_to(w, end_tick)` finishes the session and compares the final authoritative hash against `expected_final_hash`.

---

## 5. Recording & Verification CLI Examples

```bash
# Headless record & verify (emits checkpoints every 5 ticks)
islwe_headless record --seed 42 --ticks 20 --out session.replay.json
islwe_headless replay --file session.replay.json

# Game-level record & verify (also supports --no-gpu on GPU-less hosts)
islwe_game --play --no-gpu --frames 20 --seed 2026 --record-replay game.replay.json
islwe_game --replay-file game.replay.json
```
