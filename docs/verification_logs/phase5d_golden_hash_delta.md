# Phase 5D Golden Hash Delta (`feat/3.3.0-5d-water-1000t-gas-fire-davy`)

- **Base commit:** `main @ 6a0ee5b` (`SPECIFICATION.md` `3.0.6`)
- **Spec amendment:** `SPECIFICATION.md` `3.0.7` (Part 9 gas species slot reconciliation, exact molar/enthalpy stoichiometry, rock/ice wall thermal conduction PDE, Davy lamp `>= 5.0% CH4` state)
- **Moved keys:** **`15 / 70`** (`genesis_hash`, `simulate_200_hash`, `simulate_heavy_80_hash` across all 5 canonical seeds `42, 108, 777, 2026, 99999`).
- **Unchanged keys:** **`55 / 70`** (`identity_hash`, `gameplay_hash`, `headless_sdf_hash`, `headless_lod0_hash`, `headless_lod1_hash`, `headless_lod2_hash`, `audio_mix_hash`, `game_sdf_hash`, `game_lod0_hash`, `game_lod1_hash`, `game_lod2_hash` across all 5 seeds).
- **Root cause:**
  1. `HydroChamberNode` now carries and hashes `wall_temperature_mK`, `gas_heat_rem_mJ`, and `wall_heat_rem_mJ`, and `SpatialGasGrid` carries and hashes `thermal_mJ` (`World::compute_authoritative_hash()`), moving `genesis_hash`, `simulate_200_hash`, and `simulate_heavy_80_hash`.
  2. `GasSpecies` slots 6–7 were reconciled to §9.1 (`6 = H2O_vapor` `18.02 g/mol -> Zone 2`, `7 = Radon_Spores` `222.00 g/mol -> Zone 0`), and `make_hydro_chamber` initializes ambient `H2O_vapor` and `wall_temperature_mK = temperature_mK`.
  3. Stage 6 (`step_world_tick`) now emits `GasMicromoles` and `EnergyMilliJ(3)` `FluxReceipt`s and executes conservative `step_thermal_conduction` plus exact stoichiometric fire/deflagration and 6-face `SpatialGasGrid` transport, advancing `next_flux_tx_ordinal` and authoritative gas/thermal state.

| Seed | Key | Before (`6a0ee5b`) | After (`Phase 5D`) |
| ---: | :--- | :--- | :--- |
| `42` | `genesis_hash` | `08eefd87f43f34964d5404e04b37c45333680ecb0b89a7c3fd1d1cf03d633448` | `5f267739b5d74cdf0776ca5adf95db6d66106e0855ca602fc7b17d57f8949e64` |
| `42` | `simulate_200_hash` | `bcfcfd4afb564ae4a7d9a97581a64ca76722ebfef3ab5b8af5cb60fab9476547` | `9312c24b0aacdc1031cbe876560d188e9dc31ad6c1d5bdca431b87b2998c2a9f` |
| `42` | `simulate_heavy_80_hash` | `385aba10a8f34a8bb94f45be8f4f3df418a46410e26dbfa4b7e81433af971cef` | `eab3b665dfb6ec80073597bd90138a325c63bc062e4de5b779b115ef0b6f814b` |
| `108` | `genesis_hash` | `f24fc619bed7db9c5169cdbb210f30ced88c54a7adff4d7699fdb1fb4b9143eb` | `6d234187d54b7af611b2e250ba575a0f5eca378c30c5373b3b9a1d46bcb2b226` |
| `108` | `simulate_200_hash` | `691af5f9b18e75f9036bee2bb0fdf53cc3c40f92724eb4e306f8cf9384a8f2be` | `a68c5afa83c491b118254080b4b920ce1d7882c32b87c52b9e18b5695a629290` |
| `108` | `simulate_heavy_80_hash` | `125151ccefb510bf8d2d0324fa580996ecfeaf005c2f4a20b58fcb252583f298` | `560a7e8b084f60944dc13da8dbe18af3c2587bec2435f3fec6784697fff39e08` |
| `777` | `genesis_hash` | `719e51b7b310856981a9eab16b46cc1f8c4b85144a0d4df9d45dea03fbd596fe` | `a724e3f3a3af38449dbe959e0a65f66910a6cbef0c4879310f03c450ec432711` |
| `777` | `simulate_200_hash` | `d2218ff9154c32ac1f3d282832178a7fd023227efeac5f58d24cd6da8f2a58bb` | `588a4d4c9e82242a9fc7aa7bff89d42cacbcc25561aabe0904a630688b648ecd` |
| `777` | `simulate_heavy_80_hash` | `3a116da4a71e5279f05325a45b6655262170effecafa041c89e1b87b72f508ba` | `cbff94f975a345682b12587d28682a8990b568d188c1852e41b865720c15d56c` |
| `2026` | `genesis_hash` | `3a57ce55eaef4d41f7df67c646266555be1b641519f8adc4b1503a42646d0290` | `fb14bffa2e9e736469e111a3c50bb643e2b6ac40cadcb043c92eaa83e6bb583b` |
| `2026` | `simulate_200_hash` | `84d0daa7756efbf1b7166a7b7832146571363e4fb98d8c3416fc04e78b5dc19a` | `2d4dd893089a7b2a91bdd3aa3ba121d70d4600c45a89e38b1d5752a3a98e33d8` |
| `2026` | `simulate_heavy_80_hash` | `e03cfe3fdc7a24a6b8ffbcf8f286cb7b4fb1cebe395be3ff91b8b9e9af2884ce` | `4043456b6831535f14492f6af0dbff71aa8455fe82d03781df832a8150277c9b` |
| `99999` | `genesis_hash` | `1f6947c2d241a37d39a09a2b71747d647ac5ad2201b83c874ca7055afa3774c2` | `cb428ad73196a67ced3b6c72ea1a319cc17d9c1cad399a0005b6a40cd83473bc` |
| `99999` | `simulate_200_hash` | `3ca9566271443fd2a174a918b3ff65b9dffc647b157ff990bf8a6ba5579b5429` | `e4feb96f4bd4e4052594ddc813bbc025e67be6f726a2aa49c3eaf13198db211a` |
| `99999` | `simulate_heavy_80_hash` | `86697e281a3e72a71ef3633078aaad54614b9617f5495643dabef216c1298c6a` | `ce52075a3a180d88b6990f5b4862f17f3363922b5878436787af4d8da02aa11f` |
