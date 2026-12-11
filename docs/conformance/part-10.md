# Part 10 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`).

## §10.1 Attributed Architectural Grammars & Bounded Bidirectional Constraint Solver

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `10.1-R1` | `§10.1` | `expand_attributed_grammar` over `(SemanticProgram root, MotifDefinition[], SolveBudget, WorldSnapshot)` with child preconditions, `max_global_count`, `rock_id` bounds, socket clearance, and canonical tie-break | `libs/L4_generation/include/islwe/generation/constraint_coordinator.hpp`, `src/constraint_coordinator.cpp` | **0 runtime callers**; hardcoded 4-node star stub cycling motifs across cultures, skips child preconditions, accepts invalid `rock_id`, ignores `max_global_count == 1`, leaks partial reservations (`3.2.1` catch-up) | `open` |
| `10.1-R2` | `§10.1` | Bounded bidirectional `ConstraintCoordinator` over hypergraph `G=(V,E)`, spatial reservations `A`, `Hard`/`Soft` `LockChannel`, worklist sort key, Part 4 `EffectProposal` barrier commit, and `apply_motif_transform` | `libs/L4_generation/src/constraint_coordinator.cpp` | **0 runtime callers**; drops `Soft` locks, omits secondary sort key & Part 4 barrier commit, has 2 `std::clamp` UB bugs, non-lexicographic soft opt, incomplete hard propagation, dummy `apply_motif_transform` (`3.2.1` catch-up) | `open` |

## §10.2 Multi-Story Non-Softlockable Dungeons (`ALG-DUNGEON-GRAMMAR-v3`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `10.2-R1` | `§10.2` | 3D BSP dungeon (`kMinRoom=(6000,4200,6000)`, walls `800 mm`, slabs `600 mm`, `<=28` leaves, `gate_count <= 4`, `builder_culture`, `ChasmBridge`, occluded `850 mm` secret vault, trap provenance/decay, `n*16*2` non-softlock proof) | `libs/L4_generation/include/islwe/generation/constructed_spaces.hpp`, `src/constructed_spaces.cpp` | `gate_4` (`4.6, 4.7`); misses `builder_culture` & `gate_count <= 4` (hardcoded max 2), `BridgeCrossing` vs `ChasmBridge`, secret vault openly connected in graph, traps lack provenance/decay (`3.2.1` catch-up) | `open` |
| `10.2-R2` | `§10.2` | Multi-story dungeon realization in `islwe_game` / `islwe_headless` (all rooms, levers, sluice wheels, gate unlocking, positioned traps & secret vaults) | `libs/L8_runtime/src/infinite_world_{planning,spawning,interactions}.cpp` | Runtime carves only 6 flattened rooms (discarding rooms `6..31` & multi-story Z), ignores `placed_in_room`, never spawns levers/sluice gates or unlocks gates, trap wedging works with 0 pitons (`3.2.1` catch-up) | `open` |

## §10.3 Historical Mines, Hydraulic Works & Multi-District Subterranean Cities

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `10.3-R1` | `§10.3` | `plan_historical_mine_v3` (`OreEstimate`, `tech_tier`, grade-constrained `<=8%` A* haulage, counterweight hoist, ventilation brattices, gravity soughs, minecart brakes) reached in runtime | `libs/L4_generation/src/constructed_spaces.cpp`, `libs/L8_runtime/src/infinite_world_{planning,entities}.cpp` | **0 runtime callers** (runtime calls v2 `plan_mine`); fake post-hoc `OreEstimate`, no A* corridor, `level_delta_y == 0` tautological rail grade, missing `tech_tier`, no runtime brattices/soughs/brakes (`3.2.1` catch-up) | `open` |
| `10.3-R2` | `§10.3` | `grow_settlement_epochs` & `reoccupy_settlement_epoch` (`District envelope`, `G_walk`, `river_arcs`, Bridson `k=30`, utility growth, 8 districts, epoch growth events) reached in runtime | `libs/L4_generation/src/constructed_spaces.cpp`, `libs/L8_runtime/src/infinite_world_planning.cpp`, `libs/L5_simulation/src/living_world.cpp` | **0 runtime callers** (runtime calls v2 `plan_settlement`); flat 2D plane, `kSizes` enum-indexing bug corrupting 4/8 district sizes, `reoccupy` `101%6==5` motif bug, fixed round-robin order, no epoch growth events (`3.2.1` catch-up) | `open` |
