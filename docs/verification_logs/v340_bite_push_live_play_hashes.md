# Live-Play Hashes Before and After the Throw by a Bite

- **Reason:** a predator's bite now moves the player (`SPECIFICATION.md` 3.0.10, §12.1 item 8). Before, the push was lost in the next movement step.
- **Before:** CI run `51856556410` (`v3.3.3`), equal on Windows x64 MSVC, Linux x64 GCC 14, Linux x64 Clang 18 and Linux ARM64 GCC 14.
- **After:** CI run `51998031745` at `7649dbd`, equal on Windows x64 MSVC and Linux x64 GCC 14. The full CI run before the merge compares all four targets.
- **Scope:** the lines come from `verify_live_play_determinism.py`: a scripted walk, and a scripted fight for five seeds, 600 world steps each. CI compares them between the targets; they are not pinned. `golden_hashes.json` does not change.
- **Only the walk moves.** Its player is bitten in step 425. The five fights stay as they are, so they hold no bite that the player survives.

## `LIVE_PLAY_SEED_42`: moved

- `world_hash`: `df5dd3c5372bc6be6af9e3a6a8267cf2b83cfbdbd3fda7a1b0b08f33e8d0b76d` -> `256a7e9f5c784d23a8c008812e5256dc44b0f29eba6144b4982545f4764cd9a5`
- `state_digest`: `c12f2def57919fd4e474a2cca0f07a80b837276a21074616d23d954c226e46d7` -> `0c0189ae1160f65d61f604713531ff7bff627cecc722ff87b06bcf6ef1246538`
- `crossings`: `7`

## `LIVE_FIGHT_SEED_42`: unchanged

- `world_hash`: `3564eeef6994b2f6d1b7a064cd7ebd0a07ad4422276290b93ec222233199c78c`
- `state_digest`: `ce7ba1b0f4220471220d5b83d94554f3945d0fc3e3e497adfa48ddbc4ab9d674`
- `crossings`: `1`
- `digs`: `10`
- `hits`: `10`

## `LIVE_FIGHT_SEED_108`: unchanged

- `world_hash`: `a21813c5ecf2c55294e3c264262ae3b3080fecace90148c7b499d941a4ef62db`
- `state_digest`: `6288450073ed11c89611d248671959cb4e424275817d51eacf589741a14656ce`
- `crossings`: `2`
- `digs`: `7`
- `hits`: `4`

## `LIVE_FIGHT_SEED_777`: unchanged

- `world_hash`: `24a2cfa8a0872503f6e022e0cafa2c40b3d23bdb5cf25549a7c39e5271033ab9`
- `state_digest`: `d9bc7af0d3df00852b2624c8d22757f84942bd045e0aeb67dfcd1144ac8221a0`
- `crossings`: `1`
- `digs`: `23`
- `hits`: `10`

## `LIVE_FIGHT_SEED_2026`: unchanged

- `world_hash`: `3f5a295a3c1d2335eb9d87ec64836df14ab93cbe0ed7975ec289eb1c22fc763d`
- `state_digest`: `d06df1b46910127cf4a7947221645bc749db50d826f779a7d524166a0c7178c2`
- `crossings`: `1`
- `digs`: `30`
- `hits`: `3`

## `LIVE_FIGHT_SEED_99999`: unchanged

- `world_hash`: `eade565cca469069b433ce382efd7fdf9ef85b8d7eecd15195f07165f2a6d1e0`
- `state_digest`: `89fc0c65789d56bc1df2ddbf5bb102c75e9e77d2fd85963f78c9d48e28cb422a`
- `crossings`: `2`
- `digs`: `12`
- `hits`: `5`
