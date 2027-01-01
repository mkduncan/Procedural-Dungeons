# Hashes of the Far Rock Before and After Its Border Closes

- **Reason:** a chunk in the second level of detail (cells of 2.048 m) now has one more row of cells on its far sides, so that it ends where the next chunk begins, and a flange that goes down into the rock along its six sides, so that no gap shows where it meets a chunk with cells of 1.024 m (§7.4). Only `lod1` hashes move, 10 in all. Rock (`sdf`), the near meshes (`lod0`), the farthest (`lod2`) and sound are the same.
- **Before:** `v3.6.0`, equal on Windows x64 MSVC, Linux x64 GCC 14, Linux x64 Clang 18 and Linux ARM64 GCC 14.
- **After:** run `53111192737` at `2260dec`, Windows x64 MSVC. The full CI run before the merge compares all four targets.

| Seed | Key | Before | After |
|---|---|---|---|
| 108 | `game_lod1_hash` | `3e0115a04a25802d4865793141c91934d47ccbb722b928b052374a6d43ec1973` | `ecb5e311e3cfd40f759db9eb8c90ccec3ee5ac4a6bddcc951a56da102b640ae5` |
| 108 | `headless_lod1_hash` | `3e0115a04a25802d4865793141c91934d47ccbb722b928b052374a6d43ec1973` | `ecb5e311e3cfd40f759db9eb8c90ccec3ee5ac4a6bddcc951a56da102b640ae5` |
| 2026 | `game_lod1_hash` | `2739360f293352f2cee1d750c6e466c45b9eed6cee95714270d7eb60eaeba045` | `db2aa91addd2ca1b7e83e419e75501fa8bdcf3963c7ac082b01ca9b13e788a6b` |
| 2026 | `headless_lod1_hash` | `2739360f293352f2cee1d750c6e466c45b9eed6cee95714270d7eb60eaeba045` | `db2aa91addd2ca1b7e83e419e75501fa8bdcf3963c7ac082b01ca9b13e788a6b` |
| 42 | `game_lod1_hash` | `644a35c64a90f256a25c7a737079403de8a69534cff171db4beb5365c250055d` | `b41e6dec6040d42258d22c5858ba76de22dbe257a171e1fe659eea638bff6688` |
| 42 | `headless_lod1_hash` | `644a35c64a90f256a25c7a737079403de8a69534cff171db4beb5365c250055d` | `b41e6dec6040d42258d22c5858ba76de22dbe257a171e1fe659eea638bff6688` |
| 777 | `game_lod1_hash` | `d66af4d0bd33bdb92a74ea29da2715d0a8f00a8c12a4abf275453a4557f31414` | `68b400f18264799c849280b203bc5e13edf38d96b8376712914993e671bf9728` |
| 777 | `headless_lod1_hash` | `d66af4d0bd33bdb92a74ea29da2715d0a8f00a8c12a4abf275453a4557f31414` | `68b400f18264799c849280b203bc5e13edf38d96b8376712914993e671bf9728` |
| 99999 | `game_lod1_hash` | `0d694b850969c72ced4e0533f26a20f593c4914631d9e7acbc0a435e1cf76c3b` | `2f65149454e4bd3f538f6f000fdc7aabf2bf4935e7cfffdaa24b3a9654b64ad2` |
| 99999 | `headless_lod1_hash` | `0d694b850969c72ced4e0533f26a20f593c4914631d9e7acbc0a435e1cf76c3b` | `2f65149454e4bd3f538f6f000fdc7aabf2bf4935e7cfffdaa24b3a9654b64ad2` |
