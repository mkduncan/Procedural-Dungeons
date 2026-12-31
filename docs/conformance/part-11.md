# Part 11 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.19`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.19`).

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
| `11.4-R1a` | `§11.4` | Vision (`ALG-PERCEPTION-VISION-v3`): reach follows light and line of sight (`0 m` in dark for sighted); chasing sighted predator slows to `2.6 m/s` only when seeing a lit lamp (else `4.4 m/s`, blind `4.2 m/s`); flare dazzle within `6.5 m` needs clear line | `libs/L5_simulation/src/perception.cpp`, `libs/L8_runtime/src/infinite_world_entities.cpp` | `gate_5` `5.5b`, `5.5e`, `5.5h` (lamp speed), `5.5i` (clear-line flare dazzle); `gate_3` `3.32m` | `verified` |
| `11.4-R1b` | `§11.4` | Hearing (`ALG-PERCEPTION-HEARING-v3`): sound power per band through openings, weakened by bends, shut gates and walls, carried by `mycelial_cord`; blind stalker mimicry within `24 m` needs an open-air sound way | `libs/L5_simulation/src/perception.cpp`, `libs/L8_runtime/src/infinite_world_sound.cpp`, `libs/L8_runtime/src/infinite_world_entities.cpp` | `gate_5` `5.5c`, `5.5f`, `5.5g`, `5.5j` (no mimicry through sealed rock); `gate_3` `3.32n` | `verified` |
| `11.4-R1c` | `§11.4` | Smell (`ALG-PERCEPTION-CHEMICAL-v3`): scent carried downwind by the airflow of `Hcal` | `libs/L5_simulation/src/perception.cpp`, `libs/L5_simulation/src/hydro_gas_fire.cpp`, `libs/L8_runtime/src/infinite_world_entities.cpp` | `gate_5` `5.5d`: only downwind, never stronger than its source; `gate_4` `4.39`: a stalker follows it upwind, and learns nothing when the wind blows the other way | `verified` |
| `11.4-R1d` | `§11.4` | Parchment maps hold what their author believes, also where a collapse or flood has changed the way since | `libs/L5_simulation/src/living_world.cpp` | `gate_5` shows a map outdated by a moved artifact, not by a collapse or flood (Phase 6) | `open` |
| `11.4-R1e` | `§11.4` | An overdue guild party is followed by a rescue expedition with lamp, piton, rope and medicine along the filed route | `libs/L5_simulation/src/living_world.cpp` | `gate_5`: sent from the stock of the hold and moved from chunk to chunk of the filed list, whether or not a way leads there (Phase 6) | `open` |
| `11.4-R2a` | `§11.4` | Single-owner `R0`–`R4` realization in `World::E` with `FluxReceipt` conservation and hysteresis (`ALG-REALIZATION-ASSIGN-v3`) | `libs/L3_world/include/islwe/world/population.hpp`, `libs/L5_simulation/src/realization.cpp`, `libs/L8_runtime/src/infinite_world_levels.cpp` | `World::E.population` is the only owner of creatures, things and heaps (`gate_6` `6.AC`); levels, bonus at `8,191`/`8,192`/`8,193`, full budgets, ties, 1,000 walks over a border, 1,000 changes with `0 mg` left, and nobody comes or goes within `40 m` (`gate_5` `5.19`) | `verified` |
| `11.4-R2b` | `§11.4` | `§11.4.1`: every clock driver advances the one `120 kHz` simulation, with a bounded catch-up and without dropped steps (`SlowWorld`) | `libs/L5_simulation/src/living_world.cpp` | Ceiling of `1,200,000` ticks verified in `gate_5` (PR #28); the drivers are not checked one by one (Phase 6) | `open` |
