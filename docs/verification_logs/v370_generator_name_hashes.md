# Hashes of New Worlds Before and After They Name the Generators of 3.7.0

- **Reason:** a new world carries `generator_epoch = 4` (§16.1.3 item 8), and the hashes of its identity, its rules and its steps take that number in. Rock, meshes and sound are the same: no `sdf`, `lod` or `audio` hash moves, in `headless_*` or in `game_*`. A world that was begun earlier keeps its number, and with it its hashes.
- **Before:** `v3.6.0`, equal on Windows x64 MSVC, Linux x64 GCC 14, Linux x64 Clang 18 and Linux ARM64 GCC 14.
- **After:** run `53088520793` at `c201f44`, Linux x64 GCC 14. The full CI run before the merge compares all four targets.

| Seed | Key | Before | After |
|---|---|---|---|
| 108 | `gameplay_hash` | `634dadf4f2ebcb9b0095c60a8103327c7ff347142b305b51e126588ecbddee46` | `5f31e5346298b8b35d99f49ddd670ebf74600d683401b77a41ff06b13976717d` |
| 108 | `genesis_hash` | `6d234187d54b7af611b2e250ba575a0f5eca378c30c5373b3b9a1d46bcb2b226` | `7f18b917d4bc6330a28a39e4cf6259261bbe63800323619945f2913ed46da7ad` |
| 108 | `identity_hash` | `220bcbd1f5b0dcf34c71a7bd12f411b3e64bc0c59a9d1fd70de13b6f2abb6244` | `64b0c5d5c01270bfc1b370578838c81037ccf1e2acdac69866013f5bf592a9c4` |
| 108 | `simulate_200_hash` | `a68c5afa83c491b118254080b4b920ce1d7882c32b87c52b9e18b5695a629290` | `b3ef43096434aecc25890cff8ecf7140045085e27f466f26f312d8929c614398` |
| 108 | `simulate_heavy_80_hash` | `bbe25e0644e96c1eb43822c7d8583f82f67df48af7044aaa9a3238f5f8443856` | `1c907b46457dbb6e611f1c6d30b231ce0a0e48c89e6273bca5d4f689c0ed1ae5` |
| 2026 | `gameplay_hash` | `c78595e9a571c2027cc6e4f26a521af8c597a0eeb24d05754dd6222976417752` | `5fbf26130e208bdb81f50b511f65c93724b2f2d343ecd3bb50463cf4996eaf20` |
| 2026 | `genesis_hash` | `fb14bffa2e9e736469e111a3c50bb643e2b6ac40cadcb043c92eaa83e6bb583b` | `71f9847201e4a5e0b330a65e67dfe468bab850a741280db7c5316103eacc0702` |
| 2026 | `identity_hash` | `05f10b08c5573f68a484823e52460a267e29adeb02b03abf0b9f6a4772e96e01` | `2abf689fcba76466b6adab2240cbf657e4b72c78ae90abd598cc00e99c8e03ea` |
| 2026 | `simulate_200_hash` | `2d4dd893089a7b2a91bdd3aa3ba121d70d4600c45a89e38b1d5752a3a98e33d8` | `98c9fea3578c91049519a7cc532a91c3f2da4013be3f171d06f8b73accecce52` |
| 2026 | `simulate_heavy_80_hash` | `3e67dae3acf41db6bb24d9627c83c79a830a3f3b3a20eda7a6b4f1e01c380f16` | `81524c24c6bbe7c9dfe2a96a54cee974af3493d575faf0a2c5ec2f6eaf8ca79c` |
| 42 | `gameplay_hash` | `b1cda3882426903e80c124c1020aef89ca46ea7972d320013fea47efab829b86` | `619b187301459f3a3d7e6e34f9f2e205659554f600cd8e2e7d71260465d4d038` |
| 42 | `genesis_hash` | `5f267739b5d74cdf0776ca5adf95db6d66106e0855ca602fc7b17d57f8949e64` | `36afa229dfd9bfad1e33f72e5a77330099a4315539e2cd82d2e20714942f97e0` |
| 42 | `identity_hash` | `12eaa313c331ff45c130630ca09af272e408bd32ad3c887ad9f79cf6f8199f4f` | `5a728f58eebff4dc5e312326eb4fb2b2e35f71179555e904b7f1e1c96acec7d9` |
| 42 | `simulate_200_hash` | `9312c24b0aacdc1031cbe876560d188e9dc31ad6c1d5bdca431b87b2998c2a9f` | `515b890edbbe43774151cbc7855ac8375fa3758225ffc8a3bdec1dfe9fb0b629` |
| 42 | `simulate_heavy_80_hash` | `1b34d027eb16dbea40435ce70a9688c6492a29f8d6be333197b7e1d4de1cd09c` | `83e0618f7594e4853604e25867162d91e471b336fcbfd42e6dedeb583eeed8f2` |
| 777 | `gameplay_hash` | `2b2eddf0d77629111deac3b2e8872a93246f65770b2ec143daa3837dcb4bf68b` | `6b56584daaeae051d8153b9e23ff6f22d9d1beab28209c1a0807eacbd63d43c3` |
| 777 | `genesis_hash` | `a724e3f3a3af38449dbe959e0a65f66910a6cbef0c4879310f03c450ec432711` | `bf0e6264a6fbb4e6ff67c6c32a9ba1174dfe0006e72fba27a08486c37609f270` |
| 777 | `identity_hash` | `6fff3175d84ecc190a833f5e1e7e0e38f0e0bda9ce0ed0e96615d0635b212a3d` | `3b4384721d1a778a309ccdb5dec9490090bf6780882d8d899e070d31c37d0f67` |
| 777 | `simulate_200_hash` | `588a4d4c9e82242a9fc7aa7bff89d42cacbcc25561aabe0904a630688b648ecd` | `c3f60c4b9d309198bd7400a1a371df4b139854d6347b6bcf708ecd90f9fe6fae` |
| 777 | `simulate_heavy_80_hash` | `783d3fdd37ebc6ae42d4e158fe7a1b347f73143ff72249d5cdbf14b00cbb2e6b` | `1a90d37dbd144d29c1a5fec4f358d1aa4ec958d03609ef1865e7daff19375843` |
| 99999 | `gameplay_hash` | `b0b9cb84713ca0e26a0ff014347b82841f89cc39aef66b9d70f70509fa414938` | `4ea324f6fb9ccc5287a427a21328048446098e87d89ed4b151efc839ced8ad98` |
| 99999 | `genesis_hash` | `cb428ad73196a67ced3b6c72ea1a319cc17d9c1cad399a0005b6a40cd83473bc` | `b46024a46bb032b0b32f41ef783365ed26384cb3eea9fe475c91767aefc2d435` |
| 99999 | `identity_hash` | `be30e11e922e5f2666d6a8238bd0729303ba7a14d0e80044cbc720c8f4505690` | `dae3925f357ab7a6c8e823c98d7edda4089d2055f579fc877a0a958f1b94aa2b` |
| 99999 | `simulate_200_hash` | `e4feb96f4bd4e4052594ddc813bbc025e67be6f726a2aa49c3eaf13198db211a` | `1921b2b71b5e6e070f401f9d2d7cb198c7ad480223fc20dec7b7e71010c1760f` |
| 99999 | `simulate_heavy_80_hash` | `5cab39d9a9acbfd296f6082c4792db330c75a1f230b786ed59faa7a7bed68766` | `fb946a6eecbd032253a1c115bcf5b941b54ff22ae42bd0951a0b0a5f2dfcd444` |
