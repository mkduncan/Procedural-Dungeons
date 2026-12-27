# Live-Play Hashes Before and After the Routes of Creatures

- **Reason:** creatures go round rock on the routes of `ALG-NAV-HIER-ASTAR-v3`, and fish, salamanders and bats travel (`ALG-NAV-VOLUME-SPARSE3D-v3`, `SPECIFICATION.md` 3.0.11). So they stand elsewhere, and walks and fights end differently.
- **Before:** CI run `52006492945` at `dfdc1ca`, equal on Windows x64 MSVC, Linux x64 GCC 14, Linux x64 Clang 18 and Linux ARM64 GCC 14.
- **After:** CI run `52039756922` at `ddab716`, equal on Windows x64 MSVC and Linux x64 GCC 14. The full CI run before the merge compares all four targets.
- **Scope:** the lines come from `verify_live_play_determinism.py`: a scripted walk, and a scripted fight for five seeds, 600 world steps each. CI compares them between the targets; they are not pinned. `golden_hashes.json` does not change.
- **Every fight still has a crossing, a dig and a hit.** No creature plans a way outside the world.

## `LIVE_PLAY_SEED_42`: moved

- `world_hash`: `256a7e9f5c784d23a8c008812e5256dc44b0f29eba6144b4982545f4764cd9a5` -> `d9df7249399b76711cc0ff31f4b2b363de080f3641cce6189e12445f462c2fb8`
- `state_digest`: `0c0189ae1160f65d61f604713531ff7bff627cecc722ff87b06bcf6ef1246538` -> `f62f1dab96a9e1eef8cb33889941abfe0e4b3c71813b66dc9e9540caa3d427c8`
- `crossings`: `7` -> `5`

## `LIVE_FIGHT_SEED_42`: moved

- `world_hash`: `3564eeef6994b2f6d1b7a064cd7ebd0a07ad4422276290b93ec222233199c78c` -> `2443d5a926dee0511655365c8cbe1f0e78b0b8f91ee51e1f67833bc70cb36db5`
- `state_digest`: `ce7ba1b0f4220471220d5b83d94554f3945d0fc3e3e497adfa48ddbc4ab9d674` -> `5dbc399e806ccb6bee89ebd958f87aaab6026a473c546843c7bebf242d422ad4`
- `crossings`: `1`
- `digs`: `10`
- `hits`: `10` -> `8`

## `LIVE_FIGHT_SEED_108`: moved

- `world_hash`: `a21813c5ecf2c55294e3c264262ae3b3080fecace90148c7b499d941a4ef62db` -> `a59c830993500fcfeacc34b0403cf9035efc7ce4dad5469781cedd1d54398b33`
- `state_digest`: `6288450073ed11c89611d248671959cb4e424275817d51eacf589741a14656ce` -> `c79b99360a321a155e40b6f9e6502cc4f6eb1f7cf80d0aef71b9714bd5a5a0cd`
- `crossings`: `2` -> `1`
- `digs`: `7` -> `27`
- `hits`: `4` -> `5`

## `LIVE_FIGHT_SEED_777`: moved

- `world_hash`: `24a2cfa8a0872503f6e022e0cafa2c40b3d23bdb5cf25549a7c39e5271033ab9` -> `c9d2b92b8a4b15ab8e9a65849bb90d9c01b0fc81c0f59a91ac98dca9e294a511`
- `state_digest`: `d9bc7af0d3df00852b2624c8d22757f84942bd045e0aeb67dfcd1144ac8221a0` -> `76d6387afb5884c23b69e124b1b93fb0e1e8a6a8dab70031e703b9bac2418f46`
- `crossings`: `1`
- `digs`: `23` -> `3`
- `hits`: `10` -> `4`

## `LIVE_FIGHT_SEED_2026`: moved

- `world_hash`: `3f5a295a3c1d2335eb9d87ec64836df14ab93cbe0ed7975ec289eb1c22fc763d` -> `af36415cb447aeb4fd4237b5cd1058a2f777df295b15f34ae3c9345005cd1fa9`
- `state_digest`: `d06df1b46910127cf4a7947221645bc749db50d826f779a7d524166a0c7178c2` -> `5a3560eb2f012716a6cf1e38f2ae3d7a151d18270919d0fd8d860c7a7a635fcb`
- `crossings`: `1`
- `digs`: `30` -> `36`
- `hits`: `3` -> `4`

## `LIVE_FIGHT_SEED_99999`: moved

- `world_hash`: `eade565cca469069b433ce382efd7fdf9ef85b8d7eecd15195f07165f2a6d1e0` -> `65b312a58d426774eba8942625c867451cf07a6cd641628d8d8c717de573208c`
- `state_digest`: `89fc0c65789d56bc1df2ddbf5bb102c75e9e77d2fd85963f78c9d48e28cb422a` -> `dac1b9677d2b961f72c4ac641e2aae2af659833f6722cf688ea51a861c6a85e3`
- `crossings`: `2` -> `3`
- `digs`: `12` -> `10`
- `hits`: `5` -> `7`
