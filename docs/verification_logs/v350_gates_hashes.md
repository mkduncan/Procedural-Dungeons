# Hashes Before and After the Repairs Around Gates

- **Reason:** the way to every gate can be walked on foot from both sides, doors no longer break through it, and nothing lies over an open drop shaft (`gates_and_levers.cpp`, checks 4.43 and 4.46). So the rock of some chunks and the places of some things are different. Every thing also has an id that only its own chunk has, and the digests contain the ids.
- **Before:** CI run `52434220797` at `c549d4b` (the tree of `v3.4.2`), equal on Windows x64 MSVC, Linux x64 GCC 14, Linux x64 Clang 18 and Linux ARM64 GCC 14.
- **After:** run `52667826886` at `3f0138a`, Linux x64 GCC 14. The full CI run before the merge compares all four targets.

## `golden_hashes.json`: 22 of 70 keys

All of them are hashes of terrain. `genesis`, `identity`, `simulate`, `gameplay` and `audio` hashes do not move. With seeds 42, 108 and 99999 only the coarsest level moves, which reaches further than the others.

| Seed | Key | Before | After |
|---|---|---|---|
| 42 | `headless_lod2_hash` | `c514387ab8377206b5ba0ba9b3eadb569bb62c509baddd61a89c2d1774055468` | `51c54a6c612ba7ef5764e63faa614778f1161c2779ec758b5b9706718ce7f522` |
| 42 | `game_lod2_hash` | `c514387ab8377206b5ba0ba9b3eadb569bb62c509baddd61a89c2d1774055468` | `51c54a6c612ba7ef5764e63faa614778f1161c2779ec758b5b9706718ce7f522` |
| 108 | `headless_lod2_hash` | `703d82e7cf6b197d6edb5c09489da547fd6ec5fbca861323bcd965d7cbba6098` | `c5bad0dc05d34d478a4fb0a2f26073df8d67b8da9f1cef1b7f7a71ab9092b0e5` |
| 108 | `game_lod2_hash` | `703d82e7cf6b197d6edb5c09489da547fd6ec5fbca861323bcd965d7cbba6098` | `c5bad0dc05d34d478a4fb0a2f26073df8d67b8da9f1cef1b7f7a71ab9092b0e5` |
| 777 | `headless_sdf_hash` | `25b8f158e61d07dfeab4f3bed0e406112f811f0cb2600a1f8afad1a44f829632` | `29c742c89a57f4336b8b8af788a832b302ac6260054be4a9335588a7c6400315` |
| 777 | `headless_lod0_hash` | `77df7ade763c9ee83cedf2a43685e530ca620d72d870ee7ad5fde637d04a7adf` | `f6a41a305ff21c007312707a01cdfe935df02070c6b6dcbc8f700935acb59b04` |
| 777 | `headless_lod1_hash` | `abc59002a382bbae88ab735b37d62af7c4c136aae7eb10728218e8c1fbc396b7` | `d66af4d0bd33bdb92a74ea29da2715d0a8f00a8c12a4abf275453a4557f31414` |
| 777 | `headless_lod2_hash` | `e6cbaff16420fcae1bcc17b72588a69afd274af43bdfe179ab8c39eff8e0577e` | `d5d773ddb50721aacdc33fdb32488e64603fe9ab97930d9847f92bbc76bdcaf4` |
| 777 | `game_sdf_hash` | `25b8f158e61d07dfeab4f3bed0e406112f811f0cb2600a1f8afad1a44f829632` | `29c742c89a57f4336b8b8af788a832b302ac6260054be4a9335588a7c6400315` |
| 777 | `game_lod0_hash` | `77df7ade763c9ee83cedf2a43685e530ca620d72d870ee7ad5fde637d04a7adf` | `f6a41a305ff21c007312707a01cdfe935df02070c6b6dcbc8f700935acb59b04` |
| 777 | `game_lod1_hash` | `abc59002a382bbae88ab735b37d62af7c4c136aae7eb10728218e8c1fbc396b7` | `d66af4d0bd33bdb92a74ea29da2715d0a8f00a8c12a4abf275453a4557f31414` |
| 777 | `game_lod2_hash` | `e6cbaff16420fcae1bcc17b72588a69afd274af43bdfe179ab8c39eff8e0577e` | `d5d773ddb50721aacdc33fdb32488e64603fe9ab97930d9847f92bbc76bdcaf4` |
| 2026 | `headless_sdf_hash` | `e84a0b4f92dc1ee9b97650636c0d1fd4dab9bdf82e61ffc269e35d9a1dd34230` | `e7f960b98d6d44004581e1ea266b7a422413273f17ae92b82bda9d63adec53aa` |
| 2026 | `headless_lod0_hash` | `7c944ee096977942e2219da4d990f0c2911444262e7a5d0c31db506222574a93` | `f051df3bb1c8926e01b603f983484c373cbf45034a76133181f07ad4e1ba6688` |
| 2026 | `headless_lod1_hash` | `c5c2a7d8cc653bef0f0edd6f3f099e4411dcba96fd91c1ee87260be0ac13331d` | `2739360f293352f2cee1d750c6e466c45b9eed6cee95714270d7eb60eaeba045` |
| 2026 | `headless_lod2_hash` | `850593cf9a68249c9d86b45f3dc38aa6645bbefe684a213a41f9da3713f3eecd` | `8a4560aa4bf37e429b3bfb654fbbdd0271c2c17333b7fdd0eca8d6890d4b841a` |
| 2026 | `game_sdf_hash` | `e84a0b4f92dc1ee9b97650636c0d1fd4dab9bdf82e61ffc269e35d9a1dd34230` | `e7f960b98d6d44004581e1ea266b7a422413273f17ae92b82bda9d63adec53aa` |
| 2026 | `game_lod0_hash` | `7c944ee096977942e2219da4d990f0c2911444262e7a5d0c31db506222574a93` | `f051df3bb1c8926e01b603f983484c373cbf45034a76133181f07ad4e1ba6688` |
| 2026 | `game_lod1_hash` | `c5c2a7d8cc653bef0f0edd6f3f099e4411dcba96fd91c1ee87260be0ac13331d` | `2739360f293352f2cee1d750c6e466c45b9eed6cee95714270d7eb60eaeba045` |
| 2026 | `game_lod2_hash` | `850593cf9a68249c9d86b45f3dc38aa6645bbefe684a213a41f9da3713f3eecd` | `8a4560aa4bf37e429b3bfb654fbbdd0271c2c17333b7fdd0eca8d6890d4b841a` |
| 99999 | `headless_lod2_hash` | `53108bb46de163b7e10b22aa656a950411f97e96b0e9d24234fe19c1a17445ec` | `ad2bf69c808ffb55e645e2c288cc640b9a19606f50477f43db681b4378c3ed46` |
| 99999 | `game_lod2_hash` | `53108bb46de163b7e10b22aa656a950411f97e96b0e9d24234fe19c1a17445ec` | `ad2bf69c808ffb55e645e2c288cc640b9a19606f50477f43db681b4378c3ed46` |

## Live play

From `verify_live_play_determinism.py`: a scripted walk, and a scripted fight for five seeds, 600 world steps each. CI compares them between the targets; they are not pinned. The numbers of crossings, digs and hits are the same as before.

| Script | Hash | Before | After |
|---|---|---|---|
| `LIVE_PLAY_SEED_42` | `world_hash` | `87262755039b76c873ef63b9329266707ad9fa67185766e00b07a728b1696f02` | not moved |
| `LIVE_PLAY_SEED_42` | `state_digest` | `561fb6b7c1c117f7f55b04a86fae25a01f5ab57af7c2522b5e27c64d7a8155cd` | not moved |
| `LIVE_FIGHT_SEED_42` | `world_hash` | `001ba39f6976c9e90f3d329193ff9c13b79113ac715aa16398656d8e37317f70` | `a21f5801e1564fc240a260499784cf2c43395db13fdeb230f046ab72e2cb73ff` |
| `LIVE_FIGHT_SEED_42` | `state_digest` | `7d8ae38a7d3bccf6940845347184bf8f31cbfb3ebd7266eacc8f72ed8a3bdeed` | `86dae3b4a30fac30eac212f1a386a7e10054ae67549b74392b5933682b6d8eba` |
| `LIVE_FIGHT_SEED_108` | `world_hash` | `e741f220a99483a4479c820120ab0c6bc466a2bc61b16807932c1c5349e6a58b` | `183009760f49e4e0500c36eff932c26b16812dffb41e30db833cd78735afe979` |
| `LIVE_FIGHT_SEED_108` | `state_digest` | `9b40de7b361b036ce6413d951da849ded6014a3669c57f499306407cf0ff0220` | `ae5a55b66412c10679c3d932c2588686582cd0ca7c6d5f3527ce1aa0dd7f0117` |
| `LIVE_FIGHT_SEED_777` | `world_hash` | `d764fd02598605d922a4b8618edb1b417be3621077de7e603848307f17335c3b` | `0388cb41b4f05dfec4e6ab68382a84bc0d4bc9ecf857a50888affa1e7991d3b9` |
| `LIVE_FIGHT_SEED_777` | `state_digest` | `2ecb3f005d6c6727427b6e35d154e48c97baccc60f9e69099d032f08f6ae9038` | `dcd9b4974a2018ffbf2be72f291804b6126349120db47572f7cc35fc29d7de0f` |
| `LIVE_FIGHT_SEED_2026` | `world_hash` | `f3a4351cf6ef1ac60490663f0e0228dfd014d0277dde1c6e3adede3c79eb1ba4` | `b24bda8a50d413b81068a11d0072aae99d4fb649ed31bfff6160b7d368c277ee` |
| `LIVE_FIGHT_SEED_2026` | `state_digest` | `5f3facee32102fe51d3ecd101f5960171b12073c70c50a73e55eda5e597c1ce9` | `d87b0b6b551e8445073a5509e698656a218473d2c7e61a280bf4b1e45c783cd4` |
| `LIVE_FIGHT_SEED_99999` | `world_hash` | `95345f432d0752392b52524e119866a760f4fcf44630e0ec75eeee07d42b2fd9` | `6246c6a29278e70e419b2bde5aa4b51a1beac7cd94c2d83309e2ae115ac51a19` |
| `LIVE_FIGHT_SEED_99999` | `state_digest` | `32e29cb702616c93873a3d18275899dfce7213778a219503b581ae594640a450` | `dc2fd70fc77346def245d5ae97d40beae0240c41f64b7906b2dd88673eeb0ac1` |

The pinned state of a gate halfway up in seed 3 (check 4.45) moves with the ids: `creatures 3815163301` -> `creatures 2551136233`; the gate and the props do not.
