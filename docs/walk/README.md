# What a player meets: the walk and the census

From release `3.7.0` on, each release is measured by what a player meets in it, and not by what the code can do. Three instruments do that, in CI, on a build of the release:

- **The walk:** the game plays itself for an hour of its time, with the keys and the mouse of a player. It goes through passages that it has not seen, digs, talks with people, looks after its lamp, and crosses from one part of the world into the next on the same streaming path as in play. Meanwhile it counts what a player would notice, in the picture and in the rock, and not in the plans behind them. The worlds are always `42`, `777` and `2026`.
- **The light tour,** from `3.8.0` on, reads the light in the picture before exposure and tone curve, in 40 places of world `42`: where no light reaches, behind rock, on the same wall from both sides of the border between two parts of the world, and from one second to the next. It goes without the lamp and without the display.
- **The census:** counts what 200 worlds are like around their start: how much of the rock is solid, where the floors are, how far it is to the nearest chamber, who lives there and what they say.

## The figures of each release

Where there are three figures, they are those of the worlds `42`, `777` and `2026`.

<!-- figures -->
| What a player meets | 3.6.0 | 3.7.0 |
|---|---|---|
| Parts of the world that are solid rock | 0 of 48600 (0.00 %) | 0 of 48600 (0.00 %) |
| Longest way without a chamber 12 m wide | 61 m (56 to 118) in all worlds of the census; 53 to 184 m on the walk | 61 m (56 to 118) in all worlds of the census; 70 to 138 m on the walk |
| Heights of floors | 65 % (62 to 68) of all floor lies within 0.75 m of one height in its part, 10.8 m (10.8 to 11.0) over its lower edge | 65 % (61 to 68) of all floor lies within 0.75 m of one height in its part, 10.8 m (10.8 to 11.0) over its lower edge |
| Farthest rock in the picture | 87 m | 87 to 95 m |
| Light with the lamp off | the darkest picture has 23 to 64 of 255 on average, and 100.0 % of it is not black | the darkest picture has 20 to 30 of 255 on average, and 99.9 % of it is not black |
| Nearest great cavern | 2751 m (1302 to 7338), 2020 m (1384 to 6363) up or down | 2751 m (1302 to 7338), 2020 m (1384 to 6363) up or down |
| Largest dungeon, mine and settlement in one part of the world | dungeon 29 x 19 m, 33 m high; mine 13 x 10 m, 16 m high; settlement 16 x 16 m, 4 m high | dungeon 29 x 19 m, 33 m high; mine 14 x 12 m, 33 m high; settlement 24 x 24 m, 33 m high |
| Persons, their names and their sentences | 62 to 83 met on the walk, with 5 names and 5 sentences; in all worlds of the census together 5 and 5 | 45 to 91 met on the walk, with 5 names and 12 to 14 sentences; in all worlds of the census together 5 and 19 |
| Echo, in narrow passages and in halls | 2.16 to 4.80 s | 2.16 to 4.80 s |
| Bodies that do not look where they go | 93.6 to 94.3 % of their steps | 2.6 to 3.5 % of their steps |
| Bodies that jump between two frames | 32.6 % of their frames | 0.1 % of their frames |
| Frames with a part of the world missing in view, in the first 630 s | 3.5 to 5.1 % | 4.1 to 4.6 % |
| Frames without the part around the player, in the first 630 s | 123; 186; 276 | 0; 0; 0 |
| Pictures with a hole in the world, of one pixel or more | 51; 86; 103 of 1612; the largest hole takes 27.77 %; 57.69 %; 41.09 % of its picture | 27; 68; 60 of 1612; the largest hole takes 0.01 %; 0.05 %; 0.02 % of its picture |
| Roofs that fall as soon as they are there | 37 of 1034; 74 of 698; 98 of 724 | 0 of 560; 0 of 1129; 0 of 1115 |
| Heaps of rock that hang in the air | 37 of 178; 74 of 170; 94 of 197 | 0 of 84; 0 of 208; 0 of 147 |
| Things in the air | 69; 48; 50 | 22; 70; 49 |
| Places where one walks through something drawn | 90; 72; 144 | 18; 24; 48 |
| Places where nothing drawn stops one | 14; 6; 4 | 4; 1; 3 |
| Memory | 3366 to 5565 MiB after 20 minutes, 158.7 to 307.5 MiB more each minute | 440 to 470 MiB after 60 minutes, -0.1 to 1.3 MiB more each minute |
| Open space that was laid out over more than one part of the world | none but the great caverns *(from the code)* | none but the great caverns *(from the code)* |
| Lights that cast a shadow | the lamp, and not on Low *(from the code)* | the lamp, and not on Low *(from the code)* |
| Rivers that one can follow | none *(from the code)* | none *(from the code)* |
| Bodies with a skeleton | none *(from the code)* | none *(from the code)* |
<!-- end of figures -->

How they came about:

<!-- runs -->
- **3.6.0:** the release with this measurement added, on the free runners of GitHub with software Vulkan, on Low. It fills 5.5 GiB of memory in 20 minutes, so an hour of it does not fit into such a computer. The hours (run [`53115904591`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53115904591)) therefore have the repair of the memory that comes with `3.7.0`, which changes nothing else that a player meets. The memory is that of walks of 20 minutes without the repair (run [`53089195952`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53089195952)). Census: run [`53103586293`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53103586293). Pictures: run [`53101109023`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53101109023).
- **3.7.0:** the hours and the census are of the commit `58ee120` (run [`53173188050`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53173188050)), on the free runners of GitHub with software Vulkan, on Low; the two hours in `42` agree in all 151 figures. After it the code of the game changed only for rooms that a great cavern reaches: they get no pillar, and no old fall of rock, where the cavern has taken their roof away (`f378fe4`). No part of the world that the hours entered and none that the census looked at lies within a kilometre of a great cavern, and the first five minutes in each of the three worlds end in the same state of the world on both commits (runs [`53176010231`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53176010231) and [`53184276384`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53184276384)). The pictures are of the later commit (run [`53183981890`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53183981890)).
<!-- end of runs -->

What the figures of `3.7.0` do not say by themselves:

- **Bodies that do not look where they go:** what is left are nearly all fish and salamanders. They bend while they swim, and the walk takes the front of a body from its shape. By the turn with which they are drawn, 10 of 62,807 steps are more than 10 degrees off (run [`53106806011`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53106806011)).
- **World `42`:** 20 of the 60 minutes passed in one settlement, into which the player had climbed from below. It does not look for ways that need climbing, so it jumped and dug there. That is why it met fewer parts of the world and fewer persons than with `3.6.0`. The table below says "0" for the places that it did not get out of, because the walk notices only who stays within a metre and a half.
- **Parts of the world that are missing in view** are far away, mostly 64 to 96 m, behind the haze. On Low there is room for the meshes of 48 parts, and 27 of them are always the ones around the player. What one sees beyond them has to share the rest, as in `3.6.0`. With room for 96, as on High, it is 1.5 instead of 6.0 % of the frames in 20 minutes of world `2026`, and 0.9 instead of 1.8 % in `777` (run [`53179652975`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53179652975)). The 12.7 % of world `42` are those 20 minutes: one part, 88 m away.
- **Holes in the world:** the largest one of the three hours takes 0.05 % of its picture. In another walk of 20 minutes one took 17 % for about a third of a second, where the player pressed its head into a bulge of flowstone and looked at the rock from behind (run [`53179652975`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53179652975)). `3.6.0` comes to 37 % in 20 minutes of the same world (run [`53181739565`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53181739565)).
- **The player hangs at the rock** in 8 places of the three hours, where it was 3 with `3.6.0`, and for 9 seconds at most (run [`53179567156`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53179567156)). At the edge of a ledge its body has no room to fall, and the floor is sought only under its middle. The rule is that of `3.6.0`. The table counts one place several times.
- **Mines:** the census finds 17 for 21 in each world, and the largest group takes 8 blocks for 18. `3.6.0` put six solid posts into every mine, also where none were to be seen. Now only what one sees is solid, and a frame that would bar a passage is left out.
- **Things in the air** are as many as before for each part of the world that the player entered: 0.25 to 0.35, after 0.34 to 0.39.

### The walk, world by world

<!-- walks -->
| 3.7.0, by world | 42 | 777 | 2026 |
|---|---|---|---|
| way | 8682 m in 60 min, 85 chunks, 838 m from the start, 218 digs, 1 of 110 goals given up | 11401 m in 60 min, 200 chunks, 1052 m from the start, 48 digs, 2 of 373 goals given up | 11341 m in 60 min, 197 chunks, 1169 m from the start, 140 digs, 4 of 334 goals given up |
| places where the player hangs at the rock and does not fall | 3 | 18 | 27 |
| places that the player did not get out of | 0 | 1 | 0 |
| without oil for the lamp | 0.72 % of the way | 0.00 % of the way | 0.00 % of the way |
| longest way without a hall 12 m wide | 138 m; 0 m before the first | 74 m; 1 m before the first | 70 m; 1 m before the first |
| chunks entered, by kind | AncientDungeon 20, CrystalRift 5, DelverMine 16, LavaTubeGallery 11, NaturalCavern 19, SeleniteGeode 3, SubterraneanSettlement 11 | AncientDungeon 31, CrystalRift 1, DelverMine 43, LavaTubeGallery 34, NaturalCavern 57, SeleniteGeode 6, SubterraneanSettlement 28 | AncientDungeon 27, CrystalRift 29, DelverMine 35, FloodedGrotto 2, LavaTubeGallery 1, NaturalCavern 62, SeleniteGeode 10, SubterraneanSettlement 31 |
| persons met | 45, with 5 names and 12 sentences; at most 2 of one name in sight | 88, with 5 names and 14 sentences; at most 2 of one name in sight | 91, with 5 names and 12 sentences; at most 2 of one name in sight |
| echo | 4.80 to 4.80 s under 4 m wide (998 times), 4.80 to 4.80 s in halls (5748 times), 4.80 to 4.80 s elsewhere (454 times) | 2.78 to 4.80 s under 4 m wide (771 times), 2.16 to 4.80 s in halls (5791 times), 2.78 to 4.80 s elsewhere (638 times) | 2.78 to 4.80 s under 4 m wide (1082 times), 2.78 to 4.80 s in halls (5518 times), 2.78 to 4.80 s elsewhere (600 times) |
| lamp off: the darkest of the pictures | mean 21.6 of 255; at least 99.9 % of the pixels not black (67 pictures) | mean 19.8 of 255; at least 100.0 % of the pixels not black (50 pictures) | mean 29.7 of 255; at least 100.0 % of the pixels not black (50 pictures) |
| paced: frames with a chunk missing in view | 1540 of 37800 (4.07 %); longest gap 105 frames | 1583 of 37800 (4.19 %); longest gap 270 frames | 1756 of 37800 (4.65 %); longest gap 265 frames |
| paced: chunks missing, by reason | upload 4, in work 40, not asked for 1497; around the player 0, vanished 0; to the west 734, to the east 320 | upload 0, in work 69, not asked for 1514; around the player 0, vanished 0; to the west 648, to the east 454 | upload 8, in work 53, not asked for 1695; around the player 0, vanished 0; to the west 304, to the east 1243 |
| paced: clear pixels | 17 in 3 of 127 pictures, at most 11 (0.00 %) | 608 in 6 of 127 pictures, at most 496 (0.05 %) | 0 in 0 of 127 pictures, at most 0 (0.00 %) |
| paced: lines of sight that go through rock | 21 of 73152 | 52 of 73152 | 66 of 73152 |
| paced: farthest rock, drawn and seen | 95 m, 87 m | 95 m, 71 m | 95 m, 95 m |
| paced: front of a body more than 10 degrees off its way | 6130 of 208215 steps (2.94 %), shape unknown 0 | 5568 of 188536 steps (2.95 %), shape unknown 0 | 6684 of 201415 steps (3.32 %), shape unknown 0 |
| paced: the same by way | n 0.56 %, ne 3.62 %, e 6.10 %, se 1.58 %, s 0.95 %, sw 2.76 %, w 6.35 %, nw 1.50 % | n 2.49 %, ne 3.05 %, e 5.00 %, se 1.86 %, s 2.26 %, sw 2.23 %, w 5.66 %, nw 1.83 % | n 0.91 %, ne 2.98 %, e 6.56 %, se 1.92 %, s 1.61 %, sw 3.49 %, w 6.31 %, nw 2.19 % |
| paced: jumps of bodies between frames | 771 of 594993 | 573 of 534575 | 834 of 574093 |
| paced: places where one walks through something drawn | built or grown 2, loose thing 1, plant 2, trap 1 | built or grown 7, plant 1 | built or grown 2, loose thing 19, plant 1, rock 2 |
| paced: places where nothing drawn stops one | 2 | 0 | 0 |
| paced: places solid within 6 m, where nothing is drawn | 18 (630 looks) | 26 (630 looks) | 33 (630 looks) |
| paced: places drawn within 6 m, where nothing is solid | built or grown 33, rock 2 | built or grown 38, rock 7 | built or grown 25, rock 7 |
| paced: deaths | 0 | 0 | 0 |
| settled: frames with a chunk missing in view | 22680 of 178200 (12.73 %); longest gap 180 frames | 8113 of 178200 (4.55 %); longest gap 172 frames | 8800 of 178200 (4.94 %); longest gap 165 frames |
| settled: chunks missing, by reason | upload 29, in work 0, not asked for 22781; around the player 0, vanished 1; to the west 1708, to the east 337 | upload 87, in work 0, not asked for 8027; around the player 0, vanished 0; to the west 1991, to the east 2690 | upload 113, in work 0, not asked for 8688; around the player 0, vanished 1; to the west 3545, to the east 1807 |
| settled: clear pixels | 554 in 24 of 1485 pictures, at most 91 (0.01 %) | 2358 in 62 of 1485 pictures, at most 239 (0.03 %) | 2464 in 60 of 1485 pictures, at most 159 (0.02 %) |
| settled: lines of sight that go through rock | 178 of 855360 | 854 of 855360 | 656 of 855360 |
| settled: farthest rock, drawn and seen | 95 m, 87 m | 95 m, 95 m | 95 m, 95 m |
| settled: front of a body more than 10 degrees off its way | 33250 of 928197 steps (3.58 %), shape unknown 0 | 21902 of 886697 steps (2.47 %), shape unknown 0 | 27974 of 926433 steps (3.02 %), shape unknown 0 |
| settled: the same by way | n 0.78 %, ne 2.37 %, e 6.69 %, se 3.23 %, s 0.76 %, sw 2.70 %, w 6.48 %, nw 3.44 % | n 0.66 %, ne 2.34 %, e 6.40 %, se 1.14 %, s 0.64 %, sw 2.25 %, w 5.75 %, nw 1.08 % | n 1.33 %, ne 2.62 %, e 5.33 %, se 2.01 %, s 1.40 %, sw 2.59 %, w 5.53 %, nw 2.16 % |
| settled: jumps of bodies between frames | 2389 of 2643563 | 3026 of 2539509 | 2839 of 2715145 |
| settled: places where one walks through something drawn | built or grown 7, plant 3, rock 2 | built or grown 6, lever 1, plant 6, thing to take 1, trap 2 | built or grown 14, lever 1, plant 9 |
| settled: places where nothing drawn stops one | 2 | 1 | 3 |
| settled: places solid within 6 m, where nothing is drawn | 44 (2969 looks) | 115 (2970 looks) | 170 (2969 looks) |
| settled: places drawn within 6 m, where nothing is solid | built or grown 49, rock 11 | built or grown 121, rock 33 | built or grown 155, rock 30 |
| settled: deaths | 1 | 0 | 1 |
| roofs that fell by themselves | 0 when they joined, 3 later, of 560; 4 near a dig | 0 when they joined, 3 later, of 1129; 3 near a dig | 0 when they joined, 3 later, of 1115; 7 near a dig |
| heaps of rock in the air | 0 of 84 | 0 of 208 | 0 of 147 |
| pieces of rock that touch nothing | 3 | 8 | 28 |
| things in the air | boulder 2, crate 1, sluice wheel 1, thing to take 18 | crate 2, plant 1, thing to take 67 | crate 1, thing to take 48 |
| drawn parts in the air | 0 in 57 chunks | 0 in 163 chunks | 0 in 165 chunks |
| memory | 169 MiB at first, 440 MiB at the end, -0.1 MiB a minute after the first five | 166 MiB at first, 470 MiB at the end, 1.0 MiB a minute after the first five | 170 MiB at first, 463 MiB at the end, 1.3 MiB a minute after the first five |
| pace | 630 s of the game took 645 s; first complete view after 2 frames, 0.0 s | 630 s of the game took 658 s; first complete view after 2 frames, 0.1 s | 630 s of the game took 646 s; first complete view after 3 frames, 1.1 s |
<!-- end of walks -->

### The census

A figure, and in brackets the least and the most among the worlds.

<!-- census -->
| What the worlds are like | 3.6.0 | 3.7.0 |
|---|---|---|
| worlds | 200, 243 blocks around the start of each | 200, 243 blocks around the start of each |
| blocks that are solid rock | 0 of 48600 (0.00 %) | 0 of 48600 (0.00 %) |
| open share of the rock | 13.9 % (12.9 to 14.8) | 13.8 % (12.9 to 14.8) |
| open space that is under water | 1.7 % (1.0 to 2.5) | 1.7 % (1.0 to 2.5) |
| commonest height of a floor in its block | 10.8 m (10.8 to 11.0) | 10.8 m (10.8 to 11.0) |
| floor within 0.75 m of that height | 65 % (62 to 68) | 65 % (61 to 68) |
| slopes of the floor, in degrees | to 5 38 %, to 15 29 %, to 30 18 %, to 45 5 %, steeper 11 % | to 5 37 %, to 15 29 %, to 30 18 %, to 45 5 %, steeper 11 % |
| longest way without a chamber 12 m wide | 61 m (56 to 118) | 61 m (56 to 118) |
| way from a floor to the nearest chamber, on average | 1.0 m (0.8 to 1.3) | 1.0 m (0.8 to 1.3) |
| blocks with a chamber | 48600 of 48600 (100.00 %) | 48600 of 48600 (100.00 %) |
| kinds of blocks | NaturalCavern 20.76 %, DelverMine 18.32 %, SubterraneanSettlement 15.84 %, AncientDungeon 15.71 %, LavaTubeGallery 14.62 %, CrystalRift 6.41 %, SeleniteGeode 4.81 %, FloodedGrotto 3.44 %, AbyssalVentChamber 0.09 % | NaturalCavern 20.76 %, DelverMine 18.32 %, SubterraneanSettlement 15.84 %, AncientDungeon 15.71 %, LavaTubeGallery 14.62 %, CrystalRift 6.41 %, SeleniteGeode 4.81 %, FloodedGrotto 3.44 %, AbyssalVentChamber 0.09 % |
| nearest great cavern | 2751 m (1302 to 7338), 2020 m (1384 to 6363) up or down | 2751 m (1302 to 7338), 2020 m (1384 to 6363) up or down |
| dungeons | 24 in each world; in one block at most 29 x 19 m, 33 m high; with its neighbours at most 174 x 84 m, 56 m high, in 13 blocks | 24 in each world; in one block at most 29 x 19 m, 33 m high; with its neighbours at most 175 x 84 m, 56 m high, in 13 blocks |
| mines | 21 in each world; in one block at most 13 x 10 m, 16 m high; with its neighbours at most 140 x 241 m, 88 m high, in 18 blocks | 17 in each world; in one block at most 14 x 12 m, 33 m high; with its neighbours at most 45 x 177 m, 33 m high, in 8 blocks |
| settlements | 17 in each world; in one block at most 16 x 16 m, 4 m high; with its neighbours at most 278 x 147 m, 66 m high, in 25 blocks | 17 in each world; in one block at most 24 x 24 m, 33 m high; with its neighbours at most 277 x 150 m, 66 m high, in 25 blocks |
| persons | 172 (139 to 217) | 172 (139 to 217) |
| different names and sentences, in all worlds together | 5 and 5 | 5 and 19 |
<!-- end of census -->

## Eight pictures from the same places

They are taken by [`scripts/walk_pictures.py`](../../scripts/walk_pictures.py), 1280×720, on High, with software Vulkan. Each place is the middle of one part of a world (32.768 m), so a picture shows other rock there when a release makes worlds in a new way.

<!-- pictures -->
| | 3.6.0 | 3.7.0 |
|---|---|---|
| World 42, where one begins | ![World 42, where one begins](3.6.0/1-start-42.jpg) | ![World 42, where one begins](3.7.0/1-start-42.jpg) |
| World 777, where one begins | ![World 777, where one begins](3.6.0/2-start-777.jpg) | ![World 777, where one begins](3.7.0/2-start-777.jpg) |
| World 2026, where one begins | ![World 2026, where one begins](3.6.0/3-start-2026.jpg) | ![World 2026, where one begins](3.7.0/3-start-2026.jpg) |
| World 42, a dungeon | ![World 42, a dungeon](3.6.0/4-dungeon.jpg) | ![World 42, a dungeon](3.7.0/4-dungeon.jpg) |
| World 42, a mine | ![World 42, a mine](3.6.0/5-mine.jpg) | ![World 42, a mine](3.7.0/5-mine.jpg) |
| World 42, a natural cavern | ![World 42, a natural cavern](3.6.0/6-cavern.jpg) | ![World 42, a natural cavern](3.7.0/6-cavern.jpg) |
| The same place with the lamp off | ![The same place with the lamp off](3.6.0/7-cavern-lamp-off.jpg) | ![The same place with the lamp off](3.7.0/7-cavern-lamp-off.jpg) |
| World 42, in the nearest great cavern | ![1.8 km above the start: floors, houses and water hang in the air](3.6.0/8-great-cavern.jpg)<br>1.8 km above the start: floors, houses and water hang in the air | ![1.8 km above the start: floors, houses and water hang in the air](3.7.0/8-great-cavern.jpg)<br>1.8 km above the start: floors, houses and water hang in the air |
<!-- end of pictures -->

## What the walk counts

| Figure | How it is counted |
|---|---|
| A part of the world in view without its mesh | Four times a second, 144 lines go from the eye through the picture, up to 96 m, to see which parts are in view. In every frame, those of them that are not drawn and that have something to draw are missing. The report says whether the mesh waited for its upload, was being made, or nobody had asked for it |
| Pixels of the clear colour | From a picture every five seconds, later every two: nothing was drawn there, and the colour that the picture is cleared with is left. Haze is told from it by a second picture, of the depths. It shows where a mesh is missing, and where the eye stands behind a wall that is drawn although it is no longer there, as in a narrow hole that one has dug |
| Bodies that do not look where they go | The front of a body is found in the triangles that are drawn for it: they are compared with the same body at rest. It is wrong when it differs by more than 10 degrees from the way of this step |
| Bodies that jump | There are three frames in each step of the world, so a body should go a third of its way in each. It jumps when it goes more than half of it in one |
| Roofs that fell | By whether they fell within two steps after their part of the world joined, later, or within 14 m and a minute of a place that was dug |
| Rock in the air | A heap of rubble with a gap under each part of it; a piece of the mesh that is rock and has air on all its sides |
| Things in the air | A thing in sight, up to 32 m away, with more than 0.5 m of air below it at three looks, one second apart. What flies, swims or hangs by its nature is left out |
| Walked through something drawn | The line of the body, at three heights, went through a triangle |
| Stopped by nothing drawn | The player wants to go on and does not for six steps, and no triangle is within reach in front of the body |
| Solid and not drawn, drawn and not solid | Once a second, 24 lines around the player at the height of the knees and of the chest, up to 6 m. What is solid has no triangle within half a metre, or what is drawn has nothing solid within 0.3 m |
| Places that the player does not get out of | A minute and a half within two steps of one place, with jumps and digs. Then it goes back to its last checkpoint, as after a death |
| The echo | The time the sound takes to die away by 60 dB, as the player hears it, where the space is narrower than 4 m, in halls at least 12 m wide, and elsewhere |
| The lamp off | For five seconds every two minutes: how bright the picture is, from 0 to 255, and how much of it is not black |
| The farthest rock in the picture | The last distance at which at least 20 pixels in the middle of a picture can be told from the haze. From 95 m on, all distances look the same in the picture of the depths |
| Memory | What the system says that the program holds, every ten seconds |
| A step of the world | How long the machine works on one of the 20 steps of a second, on average over each five minutes, without the picture and without what the walk itself counts. A build for tests computes a hash of the whole world once a second, to check itself; that takes longer in a larger world, no player's build does it, and it is kept apart (`check_us`) |

The first 630 seconds (`paced` in the table of the worlds) run at the pace of the clock. Meshes come there as soon as they come to a player. After that (`settled`) the walk goes as fast as it can, and waits for each mesh, so that **two walks in one world give the same figures** on any machine. Only counts of pixels and lines of sight may differ, by ten at most among the thousand million of an hour, because lamps flicker and plants sway by the clock. CI walks twice in the world `42` and compares.

**Faults put in on purpose.** `--walk-fault` turns bodies by a quarter, draws them aside in one of three frames, leaves out the part around the player, weakens the roofs, hangs a stone into the air, draws a wall that is not there, or leaves the walls around the player out of the picture. Each pull request that changes the walk shows that it counts every one of them.

What the walk does not see: whether a sound or a text is good, whether a place looks as it should, and how fast the game is on a graphics card.

## Running them

```
islwe_game --play --seed 42 --quality low --walk 3600 --walk-paced 630 --walk-out out
islwe_worldtool census --start 1 --count 200 > census.jsonl

python scripts/walk_report.py table out/walk.json          # what a player meets
python scripts/walk_report.py notes out/walk.json          # where each fault was seen
python scripts/walk_report.py same a/walk.json b/walk.json # whether two walks agree
python scripts/walk_report.py steady out/walk.json         # whether a step takes longer at the end than at the start
python scripts/walk_report.py census census.jsonl          # what the worlds are like
python scripts/walk_report.py home out/walk.json           # with --walk-home 10: the ways back to a lit room without the lamp
```

`--walk` needs a device that draws; software Vulkan is enough. Five minutes of the game take about as long, an hour about 40 minutes. In CI it is the workflow [`Walk and census`](../../.github/workflows/walk.yml), started by hand for a release. There a step may take at most 1.2 times as long in the last five minutes of an hour as in the first. Its artifacts, unpacked into one folder for the walks and one for the census, then give this page a new column:

```
python scripts/walk_page.py keep 3.7.0 walks census/census.jsonl   # docs/walk/3.7.0/, without the notes
python scripts/walk_page.py write                                  # the tables of this page
```

The eight pictures go beside them, and `release.json`, written by hand, says how the figures came about and holds what no instrument measures.
