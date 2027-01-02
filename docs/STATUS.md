# Status

How far version `3.7.0` is from [`SPECIFICATION.md`](../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0 (version 3.0.21)`), on one page. [`docs/CONFORMANCE.md`](CONFORMANCE.md) has the details, requirement by requirement, and says what the words below mean. [`docs/VERIFICATION.md`](VERIFICATION.md) lists every CI run. The [README](../README.md) says what a player meets.

## In Numbers

- **Claim (§1.1):** `SpecificationClosed`: Appendix B of the specification has `0` open items. The repository does **not** claim `ConformancePassing` or `CommercialAccepted`.
- **Units** (`121`: sections, gates and panels, scenes, algorithms): **`4` `verified`** (`§3.3`, `GATE-1`, `S02`, `ALG-NAV-VOLUME-SPARSE3D-v3`), `0` `implemented`, **`111` `open`**, `3` `hardware-gated`, `3` `deferred`.
- **Requirements** (`477` rows in sixteen files): **`210` `verified`**, **`255` `open`**, `9` `deferred`, `3` `hardware-gated`.

On `2027-01-01` the meaning of `verified` became stricter: a player must meet the thing in a normal game, and a test must fail when it breaks. `61` rows and `8` units went back to `open` by that. The others keep the status that they got under the older meaning until they have been looked at again.

## Part by Part

| Part | What is there | What is missing | Verified rows |
| :--- | :--- | :--- | :---: |
| [1](conformance/part-01.md) Charter, conventions, libraries | Conventions, the ban list, the lock file, a build manifest | Six of eleven libraries; a showcase with six views; most limits of the hardware tiers | `40` of `78` |
| [2](conformance/part-02.md) Compilers and layout | Strict floating point, layers checked at configuration, five build configurations, offline shaders | What later libraries and shaders bring with them | `24` of `34` |
| [3](conformance/part-03.md) Mathematics and identity | Whole-number and fixed-point arithmetic with known answers, hashes, random numbers, exact geometry, JSON | Names for Regions, Districts and events that the game uses | `48` of `63` |
| [4](conformance/part-04.md) State of the world | `23` channels, receipts that keep every balance, the same result on 1, 4 and 8 threads | Several channels are not used as written; each of the nine stages of a step has a gap | `9` of `27` |
| [5](conformance/part-05.md) Geology | Twelve rocks, six depths, provinces, six kinds of ore, tremors | Faults, folds, dikes and beds that can be seen in the rock: a chunk asks once, at its middle | `9` of `16` |
| [6](conformance/part-06.md) Caves | Dripstones rooted in rock; every part of the world can be reached | The cave networks of a Region are computed and not carved. Every chunk has one room | `7` of `27` |
| [7](conformance/part-07.md) Surface and streaming | A closed surface without seams between chunks of one level, loading in the background | Fine rock near the player, clusters, a view beyond `96 m`, rooms that do not belong to a chunk | `6` of `26` |
| [8](conformance/part-08.md) Water | Weirs, sluices and surges that lose no millilitre, acid water, ice | Rivers and flooded passages in the rooms; nearly all of this is numbers only | `9` of `20` |
| [9](conformance/part-09.md) Air, fire, rock | Eight gases in three zones, the safety lamp, blasts, roofs that break into pieces | No draught between level rooms; a heap holds its volume only roughly | `22` of `33` |
| [10](conformance/part-10.md) Dungeons, mines, settlements | Plans by grammar, gates that open from both sides, things that are solid where they are drawn | Places larger than a chunk, locks inside a dungeon, mines along their ore | `2` of `14` |
| [11](conformance/part-11.md) Peoples, animals, trade | Goods and recipes that keep every gram; creatures that see, hear, smell and stay as they were left | History, food web, prices and trade in the rooms; people with a home, work and memory | `1` of `13` |
| [12](conformance/part-12.md) Bodies and ways | Six ways to move; ways over real ground, also between layers of rooms | Skeletons, feet on the ground, falls of bodies, climbs and ladders as ways, creatures that avoid each other | `6` of `14` |
| [13](conformance/part-13.md) Things and materials | `27` recipes for objects, `12` materials | The `28`th recipe, proof that all are watertight, layered materials, virtual textures | `0` of `2` |
| [14](conformance/part-14.md) Picture | One forward shader with GGX, the shadow of the lamp, the C interface for backends | Darkness, bounced light, clear water, the visibility buffer and all that builds on it | `0` of `7` |
| [15](conformance/part-15.md) Sound, voice, text | Sounds, echo, music, a formant voice with `744` words (provenance unconfirmed), Arabic shaping, marks of hits | Echo by the real room, directions above and below, vector fonts, `SDL3`, most of §15.5 | `1` of `7` |
| [16](conformance/part-16.md) Saves, tools, gates | Saves that survive a crash, conversion of old ones, creatures and things in them | Replays of a played game, 16 of 18 scenes, 34 of 36 algorithms | `26` of `96` |

Phases 5 to 12 of §16.5 are open. Parts of Phases 5, 6, 7 and 9 were built before the phases in front of them were complete.

## Tests

The full run of release 3.7.0 is run [`53187455687`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53187455687) on commit `c69f530`, whose files are those of `v3.7.0` (`15` of `15` jobs). With the tests that came after it, a run executes **`252,847`** assertions at `4,405` places in the tests:

- Gate 1 (`1,126` at `382`), Gate 2 (`722` at `84`), Gate 3 (`124,638` at `653`), Gate 4 (`117,700` at `1,256`)
- Gate 5 (`1,466` at `461`), Gate 6 (`1,993` at `713`), Gate 7 (`1,941` at `656`), Gate 8 (`3,261` at `200`)

- **One world on four targets:** `70` of `70` hashes over the seeds `42`, `108`, `777`, `2026` and `99999` are the same on Windows (MSVC), Linux (GCC 14 and Clang 18) and ARM64.
- **Budgets:** All four builds enforce the limits of §16.3.1 for the simulation, the meshing, the sound, memory and stalls. The time of a frame is not among them, because CI has no graphics card.
- **Also in a full run:** address, leak, undefined-behaviour and thread sanitizers, ten fuzz targets, static analysis, coverage, the Vulkan validation layers, every gate of 200 worlds from both sides, and the packaged game started and played in a window. The fuzz targets also run for longer every week.

## What CI Cannot Show

- [ ] **Speed on graphics cards:** The `60 Hz` of tier `A1` and the times of `A0` (§1.3, §16.5). CI draws on Mesa Lavapipe, a software renderer. Phase 11 stays locked until Phase 10 has passed on `A1` hardware.
- [ ] **A Linux desktop:** Sound from real loudspeakers, a USB gamepad, and Wayland and XCB with a person in front of them (§15.6).
- [ ] **Panels of testers (§16.4):** Picture and experience, sound and music, and the first session with the aids of §15.5. They are needed for `CommercialAccepted`.
