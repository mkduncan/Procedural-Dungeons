# Live-Play Hashes Before and After the Senses of Creatures

- **Reason:** creatures notice the player only by sight, hearing and smell (`ALG-PERCEPTION-VISION-v3`, `-HEARING-v3`, `-CHEMICAL-v3`, `SPECIFICATION.md` 3.0.12), and go to where they noticed it. The player leaves a scent in every room, and what a creature believes is kept in the world. So walks and fights end differently.
- **Before:** CI run `52039756922` at `ddab716`, equal on Windows x64 MSVC and Linux x64 GCC 14.
- **After:** CI run `52066109782` at `34d3f29`, equal on Windows x64 MSVC and Linux x64 GCC 14. The full CI run before the merge compares all four targets.
- **Scope:** the lines come from `verify_live_play_determinism.py`: a scripted walk, and a scripted fight for five seeds, 600 world steps each. CI compares them between the targets; they are not pinned. `golden_hashes.json` does not change (70 of 70 keys).
- **Every fight still has a crossing, a dig and a hit.**

## `LIVE_PLAY_SEED_42`: moved

- `world_hash`: `d9df7249399b76711cc0ff31f4b2b363de080f3641cce6189e12445f462c2fb8` -> `87262755039b76c873ef63b9329266707ad9fa67185766e00b07a728b1696f02`
- `state_digest`: `f62f1dab96a9e1eef8cb33889941abfe0e4b3c71813b66dc9e9540caa3d427c8` -> `561fb6b7c1c117f7f55b04a86fae25a01f5ab57af7c2522b5e27c64d7a8155cd`
- `crossings`: `5` -> `6`

## `LIVE_FIGHT_SEED_42`: moved

- `world_hash`: `2443d5a926dee0511655365c8cbe1f0e78b0b8f91ee51e1f67833bc70cb36db5` -> `001ba39f6976c9e90f3d329193ff9c13b79113ac715aa16398656d8e37317f70`
- `state_digest`: `5dbc399e806ccb6bee89ebd958f87aaab6026a473c546843c7bebf242d422ad4` -> `c94ab93b2488c99abbb2e5f88b0f1cc0ebe5c53e9dbc5e7c0257e13a84a5a1e4`
- `crossings`: `1`
- `digs`: `10` -> `5`
- `hits`: `8`

## `LIVE_FIGHT_SEED_108`: moved

- `world_hash`: `a59c830993500fcfeacc34b0403cf9035efc7ce4dad5469781cedd1d54398b33` -> `4f4084dc3fdbbd7a787169189aaeda70b3da953a24c487db022502c5034c8b71`
- `state_digest`: `c79b99360a321a155e40b6f9e6502cc4f6eb1f7cf80d0aef71b9714bd5a5a0cd` -> `dbc5133072792242009f7bdea789314e2c1e2cc8d24ce6e33177a47c518f7c51`
- `crossings`: `1`
- `digs`: `27` -> `28`
- `hits`: `5`

## `LIVE_FIGHT_SEED_777`: moved

- `world_hash`: `c9d2b92b8a4b15ab8e9a65849bb90d9c01b0fc81c0f59a91ac98dca9e294a511` -> `d764fd02598605d922a4b8618edb1b417be3621077de7e603848307f17335c3b`
- `state_digest`: `76d6387afb5884c23b69e124b1b93fb0e1e8a6a8dab70031e703b9bac2418f46` -> `165e5896a5158693e966aab5d74f7e510bbed1eaaab1664cb9fad2d8bcab0ff5`
- `crossings`: `1`
- `digs`: `3`
- `hits`: `4`

## `LIVE_FIGHT_SEED_2026`: moved

- `world_hash`: `af36415cb447aeb4fd4237b5cd1058a2f777df295b15f34ae3c9345005cd1fa9` -> `f3a4351cf6ef1ac60490663f0e0228dfd014d0277dde1c6e3adede3c79eb1ba4`
- `state_digest`: `5a3560eb2f012716a6cf1e38f2ae3d7a151d18270919d0fd8d860c7a7a635fcb` -> `3859514930cca32b6f3b8bfd6ffbb01c7ed1904715fac3d279778c3df3c75f2c`
- `crossings`: `1` -> `13`
- `digs`: `36` -> `13`
- `hits`: `4`

## `LIVE_FIGHT_SEED_99999`: moved

- `world_hash`: `65b312a58d426774eba8942625c867451cf07a6cd641628d8d8c717de573208c` -> `95345f432d0752392b52524e119866a760f4fcf44630e0ec75eeee07d42b2fd9`
- `state_digest`: `dac1b9677d2b961f72c4ac641e2aae2af659833f6722cf688ea51a861c6a85e3` -> `378819dc95dd8c5621cdd968ef634c1916a939668bb4eb8c45b605cd4445f084`
- `crossings`: `3` -> `2`
- `digs`: `10` -> `12`
- `hits`: `7`
