# Hashes of Two Tiles Before and After the Slopes Between Layers of Rooms

- **Reason:** a tile of the walkable ground now holds the places where its ground goes on in the room above or below (`WalkTile::slopes`, §12.3.1), and `WalkTile::hash()` takes them in. Small pieces of ground whose only way on is up or down are kept as polygons of one cell each instead of being left out.
- **Before:** `v3.5.0`, equal on Windows x64 MSVC, Linux x64 GCC 14, Linux x64 Clang 18 and Linux ARM64 GCC 14.
- **After:** runs `52941923584` at `3160a5e` and `52948508116` at `babf5c9`, both Linux x64 GCC 14. The full CI run before the merge compares all four targets.

| Check | Tile | Before | After |
|---|---|---|---|
| 4.56 | the first tile of the first hills | `f81a3ff0a482f7f062220cc2744c9ffc1a55a569610c0206348f8e26b60693af` | `f195abb4f3c192a878d91f5421bf5ac443c9100f9a13384f102b953e1dd59952` |
| 4.58 | room (0, 0, 0) of seed 42 | `c1dced91cd0a3fdc9ec63463779e7e55b52d37623e2bc36cea1ac5733dcf0f53` | `cbc766d2dd19b9dfa40e7b501153fe5cfee1474fce11d389dc56b406845f954d` |
