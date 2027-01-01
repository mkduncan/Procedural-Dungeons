# Hashes of New Worlds Before and After One Sampler Says What the Air Is

- **Reason:** a flare, a brazier and the spark of a hammer ask what the air is in the cell where they are, in the room of the player too (§9.2), and a thrown flare burns in the layer of air in which it was thrown. So the steps of a world with a flare in it give other hashes. No rock and no mesh changes.
- **Before:** the hashes of `v370_roofs_hashes.md`.
- **After:** run `53133985536` at `dbcaae2`, Linux x64 GCC 14. The full CI run before the merge compares all four targets.

## `golden_hashes.json`: 0 of 70 keys

None of the keys moves: no scripted history of these seeds lights a flare in firedamp.

## Live play

From `verify_live_play_determinism.py` at the head of this change (run `53139124369`): a scripted walk, and a scripted fight for five seeds, 600 world steps each. CI compares them between the targets; they are not pinned.

| Script | Hash | Before | After |
|---|---|---|---|
| `LIVE_PLAY_SEED_42` | `world_hash` | `00431f4ce8446c8bc174c48a352865614b0fcbf240016df8eb7e613b41ebb14e` | `201c16091877c709b874aa2000f29a515a920cd706a23a9503c1a5b759880386` |
| `LIVE_PLAY_SEED_42` | `state_digest` | `e8a839daa05bfc85682d83b8d3c48d739b84a989a166ef94c0f4ef923732d18a` | `9b30ec9e8852803da922b7bb4bf7e5ab1317f95befa5f6a5541d5f0888fa40a1` |
| `LIVE_FIGHT_SEED_42` | `world_hash` | `def694474b38c936c9428557dc03df23932a81ade48b9045891a5e631edf7c36` | `50c0191fec2f70e27f2f04507ec9669b5bbab6cfd23e42b85a00a768cf6d1eaf` |
| `LIVE_FIGHT_SEED_42` | `state_digest` | `53ed53391b7c4f8fb2ebb8a80e99d516c8186da266f21993c316abda4b7b4bdb` | `45b09f2b6cb98155da432fa52835b78859eb5640ff426eeb3ae3baccfc274265` |
| `LIVE_FIGHT_SEED_108` | `world_hash` | `24497719b1cd3a510614f62cbc58a76693ea33ef0340640d9555ed2cd1e86ccc` | `b0fe1038beb5b1a90edb80ba1fbab5b79de5c49377d6f84e5c443ed422ed1038` |
| `LIVE_FIGHT_SEED_108` | `state_digest` | `e05d86e8349682a695862012c2e814c64b01746b85ef7a41373ee6f842e188d8` | `b0d833cb914a59a3259c434825622dd864e81189ea9c1bc69fcb8bf05483a886` |
| `LIVE_FIGHT_SEED_777` | `world_hash` | `47c387efaa1ceb63fa2619f9f546c3d7ae3decba5e71f60be058d289eb591a35` | `47c387efaa1ceb63fa2619f9f546c3d7ae3decba5e71f60be058d289eb591a35` |
| `LIVE_FIGHT_SEED_777` | `state_digest` | `1c77635069cba3c56d5446f4e290f2db6aaa1719aa197261047b8c3d10b36807` | `1c77635069cba3c56d5446f4e290f2db6aaa1719aa197261047b8c3d10b36807` |
| `LIVE_FIGHT_SEED_2026` | `world_hash` | `5ec77beb1ece34c2e044ae7917940a0bdfb0bcb43bd1653b5fa60f68dfa2798e` | `64732283eddde1ca7d01f3c9553c005f3327affd43cfa507b04268a7cd5b2cc2` |
| `LIVE_FIGHT_SEED_2026` | `state_digest` | `dc99507fc5f1362cb859ae34d44fd617709fe9f51617b9028b3e34019ff2a54b` | `6754767c2784901b04ac1f45fb0a436f08ee5857ce76200a69d041bb26996e46` |
| `LIVE_FIGHT_SEED_99999` | `world_hash` | `954e2fe4925107e33819e4e4f11f4bfa20e5ae09894c6951c053f10bb2afa8fc` | `54a70c51b102f9bf2cd9e80416f77643ac3bd6901c6d9da1ac72ab2ec4694e2c` |
| `LIVE_FIGHT_SEED_99999` | `state_digest` | `06ab9de888545c060c9e56ac6539c018267c7049010af3dcb5aeee0eb6ad9e39` | `ae6c4935f0a4a16f3caa3567107cb06dcb9edfa6b3e50fef4cf62c6f1846e9f5` |

## Other values

- The pinned state of a gate halfway up in seed 3 (check 4.45): `750015 us, creatures 1296692300, props 1903576917` does not move.
- All 23 reference pictures of Gate 8 are within tolerance and stay as they are.
