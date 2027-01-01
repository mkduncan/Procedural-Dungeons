# Hashes of New Worlds Before and After Their Roofs Hold

- **Reason:** in worlds of 3.7.0 a room whose roof is too wide for its rock has a pillar, or an open dome above an old fall, and heaps from the time before the world began lie on the floor (§9.3 item 3). So the rock of such rooms differs, and a roof that fell in the first step of a room falls no more. Worlds of 3.6.0 and older keep their hashes.
- **Before:** the hashes of `v370_places_hashes.md`.
- **After:** run `53133685795` at `baa9ffb`, Linux x64 GCC 14. The full CI run before the merge compares all four targets.

## `golden_hashes.json`: 15 of 70 keys

| Seed | Key | Before | After |
|---|---|---|---|
| 108 | `genesis_hash` | `7f18b917d4bc6330a28a39e4cf6259261bbe63800323619945f2913ed46da7ad` | `bb322d48ea3947c3d6016e5c29be72f06f3976e9ee696a828b1f8f1ead4b9745` |
| 108 | `simulate_200_hash` | `b3ef43096434aecc25890cff8ecf7140045085e27f466f26f312d8929c614398` | `76980dc93efd476956252689ceb27eaaaf4e99310f115aa2dffa6a9c3ee19cc2` |
| 108 | `simulate_heavy_80_hash` | `1c907b46457dbb6e611f1c6d30b231ce0a0e48c89e6273bca5d4f689c0ed1ae5` | `7b85d982c824e69c0173beb753eb8c4557076a651c885ab685789ee7ce9798a2` |
| 2026 | `genesis_hash` | `71f9847201e4a5e0b330a65e67dfe468bab850a741280db7c5316103eacc0702` | `7c8c52c636cfe20d19311ad1558a46bfbf627ac4c3138aec13b46450233cb89a` |
| 2026 | `simulate_200_hash` | `98c9fea3578c91049519a7cc532a91c3f2da4013be3f171d06f8b73accecce52` | `05820397cab7925e5dd4e023b856d65ba015193b9703d720cd06367fa82df037` |
| 2026 | `simulate_heavy_80_hash` | `81524c24c6bbe7c9dfe2a96a54cee974af3493d575faf0a2c5ec2f6eaf8ca79c` | `ab97ba4665f2c2d04d5860f59557d28e12b4a7e23a82ea638b53d93a3f1623a5` |
| 42 | `genesis_hash` | `36afa229dfd9bfad1e33f72e5a77330099a4315539e2cd82d2e20714942f97e0` | `21f5ec9b46b271a9158bf3fd4180d06943b642e9b553e99a8341c7a86fa12110` |
| 42 | `simulate_200_hash` | `515b890edbbe43774151cbc7855ac8375fa3758225ffc8a3bdec1dfe9fb0b629` | `4790dbc0068fcaa73949ae0b2146a48cccdf517d07b118d82af7639aaea2d9f4` |
| 42 | `simulate_heavy_80_hash` | `83e0618f7594e4853604e25867162d91e471b336fcbfd42e6dedeb583eeed8f2` | `4d6f72af721ce83176607e7e4322875fd04a273a5ec41903e1d60d74cd756f51` |
| 777 | `genesis_hash` | `bf0e6264a6fbb4e6ff67c6c32a9ba1174dfe0006e72fba27a08486c37609f270` | `6c4b4a6bb66aa39366583740be2c2cdf217d0507b4a4c14ac1d3bfe717116f29` |
| 777 | `simulate_200_hash` | `c3f60c4b9d309198bd7400a1a371df4b139854d6347b6bcf708ecd90f9fe6fae` | `c8dc97832c4edf73a4e9edb96d4a6f78ff4e69a094a5f917cd7474fdfcad143c` |
| 777 | `simulate_heavy_80_hash` | `1a90d37dbd144d29c1a5fec4f358d1aa4ec958d03609ef1865e7daff19375843` | `ec954dc5be7ec69ccf944ae7176ae96c69b69a06d9a7ad9d7775a06d601b3186` |
| 99999 | `genesis_hash` | `b46024a46bb032b0b32f41ef783365ed26384cb3eea9fe475c91767aefc2d435` | `6d255981d33277e8f7466e8b9be2e2fb049f128f1b1449c80e9da750f34775f1` |
| 99999 | `simulate_200_hash` | `1921b2b71b5e6e070f401f9d2d7cb198c7ad480223fc20dec7b7e71010c1760f` | `1947473d6fe09152176384003516c41f6178c6b13b37710cc582e4d2828d8d9d` |
| 99999 | `simulate_heavy_80_hash` | `fb946a6eecbd032253a1c115bcf5b941b54ff22ae42bd0951a0b0a5f2dfcd444` | `f40f707b1ddc11eab59ee469c3e307077ff23b65c195355c648d751c296b4ab2` |

## Live play

From `verify_live_play_determinism.py` at the head of this change (run `53139124369`): a scripted walk, and a scripted fight for five seeds, 600 world steps each. CI compares them between the targets; they are not pinned.

| Script | Hash | Before | After |
|---|---|---|---|
| `LIVE_PLAY_SEED_42` | `world_hash` | `fb46b3f4f16f0b1a8cb6e0e1ec54eefa816e0505bcc208215d64e84798f861da` | `00431f4ce8446c8bc174c48a352865614b0fcbf240016df8eb7e613b41ebb14e` |
| `LIVE_PLAY_SEED_42` | `state_digest` | `433dd18e1540a6234a1a7ee0604d8cd95a8de1212fb4131c8fb90495a226fadd` | `e8a839daa05bfc85682d83b8d3c48d739b84a989a166ef94c0f4ef923732d18a` |
| `LIVE_FIGHT_SEED_42` | `world_hash` | - | `def694474b38c936c9428557dc03df23932a81ade48b9045891a5e631edf7c36` |
| `LIVE_FIGHT_SEED_42` | `state_digest` | - | `53ed53391b7c4f8fb2ebb8a80e99d516c8186da266f21993c316abda4b7b4bdb` |
| `LIVE_FIGHT_SEED_108` | `world_hash` | `54a5850fd339bac2fa5931dc177f892599805080e99d0f62d5aed0ef8dcfee3d` | `24497719b1cd3a510614f62cbc58a76693ea33ef0340640d9555ed2cd1e86ccc` |
| `LIVE_FIGHT_SEED_108` | `state_digest` | `73b86a8c64b412527c8ff3886067abcad9e8bba0ea8251126f626850ae66ca17` | `e05d86e8349682a695862012c2e814c64b01746b85ef7a41373ee6f842e188d8` |
| `LIVE_FIGHT_SEED_777` | `world_hash` | `dc29beedd2269424016ecb5be2fdc9c848939f5575ef1b696a6a8fb5c5835d1c` | `47c387efaa1ceb63fa2619f9f546c3d7ae3decba5e71f60be058d289eb591a35` |
| `LIVE_FIGHT_SEED_777` | `state_digest` | `10134b2f51a3fac561a8a6e2882444c0545129119605753cd31867fa80202f88` | `1c77635069cba3c56d5446f4e290f2db6aaa1719aa197261047b8c3d10b36807` |
| `LIVE_FIGHT_SEED_2026` | `world_hash` | `28ed90cb11907efe14305d6dc165d8fa7ff00c75fee3910e797c61d6319e694c` | `5ec77beb1ece34c2e044ae7917940a0bdfb0bcb43bd1653b5fa60f68dfa2798e` |
| `LIVE_FIGHT_SEED_2026` | `state_digest` | `23d5fe409fbcf6a8ef580eeae89bf778caadb9ccfb3db367e1b5d28fab73bb5f` | `dc99507fc5f1362cb859ae34d44fd617709fe9f51617b9028b3e34019ff2a54b` |
| `LIVE_FIGHT_SEED_99999` | `world_hash` | `9bf014911b9a6ada282613a14c2506cc4d23fd6384d6b879ce0ce54f9934d65d` | `954e2fe4925107e33819e4e4f11f4bfa20e5ae09894c6951c053f10bb2afa8fc` |
| `LIVE_FIGHT_SEED_99999` | `state_digest` | `09c43102f958f31c655c062cfbf4a682a70f5012d7cda3e229f5a23a648c2b11` | `06ab9de888545c060c9e56ac6539c018267c7049010af3dcb5aeee0eb6ad9e39` |

## Other values

- The pinned state of a gate halfway up in seed 3 (check 4.45): `750015 us, creatures 1296692300, props 1903576917` does not move.
- 2 of 23 reference pictures of Gate 8 were out of tolerance and are made anew on Lavapipe: `06_crystal_rift_256x144.ppm`, `07_flooded_grotto_256x144.ppm`.
