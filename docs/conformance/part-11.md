# Part 11 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.10`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.10`).

## §11.1 Finite Genesis Envelope & Lazy `HistoricalFrontier` Civilizations (`Theta`, `Sigma`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `11.1-R1` | `§11.1` | 9-phase `100–500 yr` Historical Genesis Envelope (`T_playable <= 8 s / 25 s`), lazy `FrontierContract`s & zero-tolerance retrospective projection, `EventStub` compaction | `libs/L5_simulation/src/living_world.cpp`, `libs/L3_world/include/islwe/world/channels.hpp` | `FrontierContract` & `EventStub` structs exist in `L3_world`, and genesis runs baseline v2 epochs without `FrontierContract` evaluation or `EventStub` compaction (Phase 6) | `open` |
| `11.1-R2` | `§11.1` | >= 3 cultures (`delver`, `deepfolk`, `wardens`) with phonotactic WFST/morpheme name grammars (`ALG-CULTURE-NAME-GRAMMAR-v3`), `ALG-TERRITORY-INFLUENCE-v3`, `EventInterpretation`s, and bounded `ALG-DIRECTOR-OPPORTUNITY-v3` | `libs/L5_simulation/src/living_world.cpp` | Phonotactic name grammar, territory influence Dijkstra, competing `EventInterpretation`s, and `NarrativeDirector` unimplemented (Phase 6) | `open` |

## §11.2 Sunlight-Free 12-Species Troglomorphic Biosphere (`Lambda`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `11.2-R1` | `§11.2` | Canonical 12-species aphotic catalog (`species.chemo_mat`..`species.echo_stalker`, zero solar input) | `libs/L5_simulation/src/living_world.cpp` | `gate_5` + `verify_doc_counts.py` in 11/11 CI | `verified` |
| `11.2-R2` | `§11.2` | Mandated dynamics (`ALG-ECO-POP-BOUNDED-v3` carrying capacity $K_{s,r}$ + Philox rounding, `ALG-ECO-FOODWEB-FLOW-v3` trophic matrix + simultaneous pre-tick flow + proportional rationing + $\eta \le 0.15$, `ALG-ECO-SUCCESSION-v3`, `FluxReceipt` `BiomassMg`, and `Lambda`-coupled spawning across Regimes 0–5) | `libs/L5_simulation/src/living_world.cpp`, `libs/L8_runtime/src/infinite_world_{spawning,entities}.cpp` | All 3 mandated algorithms unimplemented; `step_ecology` mutates in-place without $K$/trophic matrix/succession/`FluxReceipt`; `islwe_game` omits 3 species, spawns non-canonical creature, simulates Regime 0 only (Phase 6) | `open` |

## §11.3 Strictly Gram-Conserved 18-Good / 12-Recipe Economy (`Xi`) & Provenance

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `11.3-R1` | `§11.3` | Canonical 18-good & 12-recipe gram-conserved catalogs (`unit_mass_g`, `120 kHz` durations, `sum_in_g == sum_out_g`) | `libs/L5_simulation/src/living_world.cpp` | `gate_5` + `verify_doc_counts.py` in 11/11 CI | `verified` |
| `11.3-R2` | `§11.3` | `FluxReceipt` coupling across recipes/caravans & exact `CO2` remainder accounting (`44 g == 1,000,000 µmol`), `ALG-MARKET-DAMPED-SCARCITY-v3`, `ALG-ECON-TRADE-ROUTE-v3` over $\Gamma_N$ (`MinecartEntity` + `CaravanCohort`), disputed `ProvenanceRecord` ownership, no ex-nihilo runtime pickup | `libs/L5_simulation/src/living_world.cpp`, `libs/L3_world/include/islwe/world/channels.hpp`, `libs/L8_runtime/src/infinite_world_interactions.cpp` | Zero `FluxReceipt` emission; `CO2` loses `272.73 µmol/kg` via truncation; `ALG-MARKET-*` & `ALG-ECON-*` unimplemented (caravans use Manhattan); `ProvenanceRecord` lacks disputed ownership & pickup sync; `"pickup_good"` mints ex nihilo (Phase 6) | `open` |

## §11.4 Tri-Modal Sensory AI, Epistemic Cartography, Rescue Charters & `R0`–`R4` Realization

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `11.4-R1` | `§11.4` | Tri-modal perception (`ALG-PERCEPTION-VISION-v3`, `HEARING`, `CHEMICAL`), epistemic `parchment_map` staleness, overdue guild rescue expeditions | `libs/L5_simulation/src/living_world.cpp`, `libs/L8_runtime/src/infinite_world_entities.cpp` | Photonic/acoustic/olfactory AI contracts & `Kappa` `ObservationEvidence[]` unimplemented (`echo_stalker` never receives wind flux); baseline maps & rescues exist (Phase 6) | `open` |
| `11.4-R2` | `§11.4` | `§11.4`, `§11.4.1`: Single-owner `R0`–`R4` realization in `World::E` with `FluxReceipt` conservation & hysteresis (`ALG-REALIZATION-ASSIGN-v3`), unified `ClockSession` (`1.2M`-tick ceiling, `SlowWorld`) | `libs/L3_world/include/islwe/world/channels.hpp`, `libs/L5_simulation/src/living_world.cpp`, `libs/L8_runtime/` | `ClockSession` `1,200,000`-tick ceiling verified in `gate_5` (PR #28); streamer-owned creatures/props/talus live outside `World::E` until single-owner `R0`–`R4` migration completes (Phase 6) | `open` |
