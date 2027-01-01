# Hashes of New Worlds Before and After What Is Drawn of a Place Stops a Body

- **Reason:** in worlds of 3.7.0 the frames, rails and banks of a mine, and the buildings and bridges of a settlement, stand where the floor is level and no way is, and their bodies come from the same description as their meshes (§10.3). So the meshes of some rooms differ, and creatures walk round what stands there. The rock is the same: no `sdf` and no `lod2` hash moves. Worlds of 3.6.0 and older keep their hashes.
- **Before:** the tree of #201 at `c5e4d9c`, equal on Windows x64 MSVC and Linux x64 GCC 14.
- **After:** run `53133459372` at `83bff36`, Linux x64 GCC 14. The full CI run before the merge compares all four targets.

## `golden_hashes.json`: 12 of 70 keys

| Seed | Key | Before | After |
|---|---|---|---|
| 2026 | `game_lod0_hash` | `f051df3bb1c8926e01b603f983484c373cbf45034a76133181f07ad4e1ba6688` | `f79b9ab32c10bed3784e10d81011c5064bab6ad6a9806de05fc7a1b1609e7e8b` |
| 2026 | `game_lod1_hash` | `db2aa91addd2ca1b7e83e419e75501fa8bdcf3963c7ac082b01ca9b13e788a6b` | `791ebdc466320d5bae81bf3d5e8d3c67497b37da21df74bfeaabc92fb92dbacd` |
| 2026 | `headless_lod0_hash` | `f051df3bb1c8926e01b603f983484c373cbf45034a76133181f07ad4e1ba6688` | `f79b9ab32c10bed3784e10d81011c5064bab6ad6a9806de05fc7a1b1609e7e8b` |
| 2026 | `headless_lod1_hash` | `db2aa91addd2ca1b7e83e419e75501fa8bdcf3963c7ac082b01ca9b13e788a6b` | `791ebdc466320d5bae81bf3d5e8d3c67497b37da21df74bfeaabc92fb92dbacd` |
| 42 | `game_lod0_hash` | `59e1e0b85dd2b3afc0248dd4ba3efc250fa5849d6331cc075ce1179a4b1fa0be` | `4d58cb8bed70cc2d698edf1be3f58277fe6986b2778770584de7d463a7919426` |
| 42 | `game_lod1_hash` | `b41e6dec6040d42258d22c5858ba76de22dbe257a171e1fe659eea638bff6688` | `1413aa2440eb3d5798f500133d1d523eb2a18eddc7e211b8c06085d6f5f91724` |
| 42 | `headless_lod0_hash` | `59e1e0b85dd2b3afc0248dd4ba3efc250fa5849d6331cc075ce1179a4b1fa0be` | `4d58cb8bed70cc2d698edf1be3f58277fe6986b2778770584de7d463a7919426` |
| 42 | `headless_lod1_hash` | `b41e6dec6040d42258d22c5858ba76de22dbe257a171e1fe659eea638bff6688` | `1413aa2440eb3d5798f500133d1d523eb2a18eddc7e211b8c06085d6f5f91724` |
| 777 | `game_lod0_hash` | `f6a41a305ff21c007312707a01cdfe935df02070c6b6dcbc8f700935acb59b04` | `d7a06587e4aaa049c8b90855ddcc1c38f602012f6d1b781cb00eaae85a4f7d16` |
| 777 | `game_lod1_hash` | `68b400f18264799c849280b203bc5e13edf38d96b8376712914993e671bf9728` | `80ba1b7fcaa0b7a03079795a467fe19de324e618f0982f7231fd3a27cb72ec65` |
| 777 | `headless_lod0_hash` | `f6a41a305ff21c007312707a01cdfe935df02070c6b6dcbc8f700935acb59b04` | `d7a06587e4aaa049c8b90855ddcc1c38f602012f6d1b781cb00eaae85a4f7d16` |
| 777 | `headless_lod1_hash` | `68b400f18264799c849280b203bc5e13edf38d96b8376712914993e671bf9728` | `80ba1b7fcaa0b7a03079795a467fe19de324e618f0982f7231fd3a27cb72ec65` |

## Live play

From `verify_live_play_determinism.py` at the head of this change (run `53139124369`): a scripted walk, and a scripted fight for five seeds, 600 world steps each. CI compares them between the targets; they are not pinned. The fight of seed 42 is not listed: with the places alone its player does not leave the room within these steps, which the check asks for, and with the roofs it does.

| Script | Hash | After |
|---|---|---|
| `LIVE_PLAY_SEED_42` | `world_hash` | `fb46b3f4f16f0b1a8cb6e0e1ec54eefa816e0505bcc208215d64e84798f861da` |
| `LIVE_PLAY_SEED_42` | `state_digest` | `433dd18e1540a6234a1a7ee0604d8cd95a8de1212fb4131c8fb90495a226fadd` |
| `LIVE_FIGHT_SEED_108` | `world_hash` | `54a5850fd339bac2fa5931dc177f892599805080e99d0f62d5aed0ef8dcfee3d` |
| `LIVE_FIGHT_SEED_108` | `state_digest` | `73b86a8c64b412527c8ff3886067abcad9e8bba0ea8251126f626850ae66ca17` |
| `LIVE_FIGHT_SEED_777` | `world_hash` | `dc29beedd2269424016ecb5be2fdc9c848939f5575ef1b696a6a8fb5c5835d1c` |
| `LIVE_FIGHT_SEED_777` | `state_digest` | `10134b2f51a3fac561a8a6e2882444c0545129119605753cd31867fa80202f88` |
| `LIVE_FIGHT_SEED_2026` | `world_hash` | `28ed90cb11907efe14305d6dc165d8fa7ff00c75fee3910e797c61d6319e694c` |
| `LIVE_FIGHT_SEED_2026` | `state_digest` | `23d5fe409fbcf6a8ef580eeae89bf778caadb9ccfb3db367e1b5d28fab73bb5f` |
| `LIVE_FIGHT_SEED_99999` | `world_hash` | `9bf014911b9a6ada282613a14c2506cc4d23fd6384d6b879ce0ce54f9934d65d` |
| `LIVE_FIGHT_SEED_99999` | `state_digest` | `09c43102f958f31c655c062cfbf4a682a70f5012d7cda3e229f5a23a648c2b11` |

## Other values

- The pinned state of a gate halfway up in seed 3 (check 4.45): `750015 us, creatures 2551136233, props 1903576917` -> `750015 us, creatures 1296692300, props 1903576917`.
- 10 of 23 reference pictures of Gate 8 were out of tolerance and are made anew on Lavapipe: `05_delver_mine_256x144.ppm`, `07_flooded_grotto_256x144.ppm`, `08_deep_cavern_256x144.ppm`, `13_mine_cart_npc_256x144.ppm`, `14_underwater_siphon_256x144.ppm`, `15_echo_stalker_256x144.ppm`, `18_mine_hoist_256x144.ppm`, `19_settlement_256x144.ppm`, `20_hit_bite_144x96.ppm`, `21_hit_dart_144x96.ppm`.
