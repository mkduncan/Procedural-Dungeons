# What a player meets: the walk and the census

From release `3.7.0` on, each release is measured by what a player meets in it, and not by what the code can do. Two instruments do that, in CI, on a build of the release:

- **The walk:** the game plays itself for an hour of its time, with the keys and the mouse of a player. It goes through passages that it has not seen, digs, talks with people, looks after its lamp, and crosses from one part of the world into the next on the same streaming path as in play. Meanwhile it counts what a player would notice, in the picture and in the rock, and not in the plans behind them. The worlds are always `42`, `777` and `2026`.
- **The census:** counts what 200 worlds are like around their start: how much of the rock is solid, where the floors are, how far it is to the nearest chamber, who lives there and what they say.

## The figures of each release

Where there are three figures, they are those of the worlds `42`, `777` and `2026`.

<!-- figures -->
| What a player meets | 3.6.0 |
|---|---|
| Parts of the world that are solid rock | 0 of 48600 (0.00 %) |
| Longest way without a chamber 12 m wide | 61 m (56 to 118) in all worlds of the census; 53 to 184 m on the walk |
| Heights of floors | 65 % (62 to 68) of all floor lies within 0.75 m of one height in its part, 10.8 m (10.8 to 11.0) over its lower edge |
| Farthest rock in the picture | 87 m |
| Light with the lamp off | the darkest picture has 23 to 64 of 255 on average, and 100.0 % of it is not black |
| Nearest great cavern | 2751 m (1302 to 7338), 2020 m (1384 to 6363) up or down |
| Largest dungeon, mine and settlement in one part of the world | dungeon 29 x 19 m, 33 m high; mine 13 x 10 m, 16 m high; settlement 16 x 16 m, 4 m high |
| Persons, their names and their sentences | 62 to 83 met on the walk, with 5 names and 5 sentences; in all worlds of the census together 5 and 5 |
| Echo, in narrow passages and in halls | 2.16 to 4.80 s |
| Bodies that do not look where they go | 93.6 to 94.3 % of their steps |
| Bodies that jump between two frames | 32.6 % of their frames |
| Frames with a part of the world missing in view, in the first 630 s | 3.5 to 5.1 % |
| Frames without the part around the player, in the first 630 s | 123; 186; 276 |
| Pictures with a hole in the world, of one pixel or more | 51; 86; 103 of 1612; the largest hole takes 28 %; 58 %; 41 % of its picture |
| Roofs that fall as soon as they are there | 37 of 1034; 74 of 698; 98 of 724 |
| Heaps of rock that hang in the air | 37 of 178; 74 of 170; 94 of 197 |
| Things in the air | 69; 48; 50 |
| Places where one walks through something drawn | 90; 72; 144 |
| Places where nothing drawn stops one | 14; 6; 4 |
| Memory | 3366 to 5565 MiB after 20 minutes, 159 to 307 MiB more each minute |
| Open space that was laid out over more than one part of the world | none but the great caverns *(from the code)* |
| Lights that cast a shadow | the lamp, and not on Low *(from the code)* |
| Rivers that one can follow | none *(from the code)* |
| Bodies with a skeleton | none *(from the code)* |
<!-- end of figures -->

How they came about:

<!-- runs -->
- **3.6.0:** the release with this measurement added, on the free runners of GitHub with software Vulkan, on Low. It fills 5.5 GiB of memory in 20 minutes, so an hour of it does not fit into such a computer. The hours (run [`53115904591`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53115904591)) therefore have the repair of the memory that comes with `3.7.0`, which changes nothing else that a player meets. The memory is that of walks of 20 minutes without the repair (run [`53089195952`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53089195952)). Census: run [`53103586293`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53103586293). Pictures: run [`53101109023`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53101109023).
<!-- end of runs -->

### The walk, world by world

<!-- walks -->
| 3.6.0, by world | 42 | 777 | 2026 |
|---|---|---|---|
| way | 10761 m in 60 min, 177 chunks, 1237 m from the start, 28 digs, 2 of 276 goals given up | 9936 m in 60 min, 140 chunks, 456 m from the start, 219 digs, 14 of 387 goals given up | 10845 m in 60 min, 136 chunks, 649 m from the start, 167 digs, 5 of 439 goals given up |
| places where the player hangs at the rock and does not fall | 3 | 0 | 5 |
| places that the player did not get out of | 0 | 1 | 0 |
| without oil for the lamp | 0.00 % of the way | 0.00 % of the way | 0.00 % of the way |
| longest way without a hall 12 m wide | 89 m; 1 m before the first | 184 m; 1 m before the first | 53 m; 1 m before the first |
| chunks entered, by kind | AncientDungeon 30, CrystalRift 1, DelverMine 35, LavaTubeGallery 24, NaturalCavern 47, SeleniteGeode 6, SubterraneanSettlement 34 | AncientDungeon 22, DelverMine 35, FloodedGrotto 10, LavaTubeGallery 23, NaturalCavern 24, SeleniteGeode 11, SubterraneanSettlement 15 | AncientDungeon 27, CrystalRift 14, DelverMine 26, NaturalCavern 36, SeleniteGeode 9, SubterraneanSettlement 24 |
| persons met | 80, with 5 names and 5 sentences; at most 2 of one name in sight | 62, with 5 names and 5 sentences; at most 2 of one name in sight | 83, with 5 names and 5 sentences; at most 2 of one name in sight |
| echo | 4.80 to 4.80 s under 4 m wide (1118 times), 4.80 to 4.80 s in halls (5294 times), 4.80 to 4.80 s elsewhere (788 times) | 2.16 to 4.80 s under 4 m wide (1597 times), 2.78 to 4.80 s in halls (4681 times), 2.78 to 4.80 s elsewhere (922 times) | 2.16 to 4.80 s under 4 m wide (668 times), 2.16 to 4.80 s in halls (5984 times), 2.16 to 4.80 s elsewhere (548 times) |
| lamp off: the darkest of the pictures | mean 64.0 of 255; at least 100.0 % of the pixels not black (50 pictures) | mean 22.6 of 255; at least 100.0 % of the pixels not black (50 pictures) | mean 34.3 of 255; at least 100.0 % of the pixels not black (50 pictures) |
| paced: frames with a chunk missing in view | 1922 of 37800 (5.08 %); longest gap 210 frames | 1329 of 37800 (3.52 %); longest gap 76 frames | 1798 of 37800 (4.76 %); longest gap 121 frames |
| paced: chunks missing, by reason | upload 6, in work 179, not asked for 1746; around the player 123, vanished 35; to the west 842, to the east 294 | upload 91, in work 267, not asked for 1003; around the player 186, vanished 65; to the west 149, to the east 763 | upload 134, in work 443, not asked for 1308; around the player 276, vanished 89; to the west 396, to the east 418 |
| paced: clear pixels | 255914 in 4 of 127 pictures, at most 255898 (27.77 %) | 106 in 5 of 127 pictures, at most 58 (0.01 %) | 638875 in 9 of 127 pictures, at most 378643 (41.09 %) |
| paced: lines of sight that go through rock | 43 of 73152 | 18 of 73152 | 85 of 73152 |
| paced: farthest rock, drawn and seen | 95 m, 87 m | 95 m, 63 m | 95 m, 81 m |
| paced: front of a body more than 10 degrees off its way | 183979 of 195933 steps (93.90 %), shape unknown 0 | 207247 of 218729 steps (94.75 %), shape unknown 0 | 177021 of 188564 steps (93.88 %), shape unknown 0 |
| paced: the same by way | n 73.40 %, ne 97.89 %, e 96.86 %, se 97.54 %, s 82.23 %, sw 97.19 %, w 99.11 %, nw 97.88 % | n 81.66 %, ne 97.61 %, e 97.64 %, se 98.33 %, s 83.68 %, sw 96.65 %, w 97.93 %, nw 98.33 % | n 74.46 %, ne 95.82 %, e 98.20 %, se 98.84 %, s 85.45 %, sw 95.67 %, w 97.97 %, nw 98.43 % |
| paced: jumps of bodies between frames | 181094 of 555139 | 205833 of 630321 | 178264 of 547381 |
| paced: places where one walks through something drawn | built or grown 2, loose thing 1, rock 1 | built or grown 18, loose thing 1, rock 1 | built or grown 22, loose thing 6, plant 1 |
| paced: places where nothing drawn stops one | 2 | 1 | 1 |
| paced: places solid within 6 m, where nothing is drawn | 21 (630 looks) | 68 (630 looks) | 108 (630 looks) |
| paced: places drawn within 6 m, where nothing is solid | built or grown 63, rock 4 | built or grown 110, rock 7 | built or grown 242, rock 10 |
| paced: deaths | 0 | 0 | 0 |
| settled: frames with a chunk missing in view | 7438 of 178200 (4.17 %); longest gap 181 frames | 5781 of 178200 (3.24 %); longest gap 202 frames | 6973 of 178200 (3.91 %); longest gap 165 frames |
| settled: chunks missing, by reason | upload 175, in work 0, not asked for 7263; around the player 0, vanished 1; to the west 2830, to the east 1748 | upload 229, in work 0, not asked for 5552; around the player 0, vanished 0; to the west 1636, to the east 1576 | upload 851, in work 0, not asked for 6122; around the player 0, vanished 0; to the west 2746, to the east 1444 |
| settled: clear pixels | 26316 in 47 of 1485 pictures, at most 23635 (2.56 %) | 3698787 in 81 of 1485 pictures, at most 531662 (57.69 %) | 1583977 in 94 of 1485 pictures, at most 359694 (39.03 %) |
| settled: lines of sight that go through rock | 800 of 855360 | 6106 of 855360 | 3748 of 855360 |
| settled: farthest rock, drawn and seen | 95 m, 87 m | 95 m, 87 m | 95 m, 87 m |
| settled: front of a body more than 10 degrees off its way | 836605 of 891440 steps (93.85 %), shape unknown 0 | 922125 of 978279 steps (94.26 %), shape unknown 0 | 860725 of 919549 steps (93.60 %), shape unknown 0 |
| settled: the same by way | n 71.66 %, ne 97.83 %, e 98.30 %, se 98.73 %, s 83.14 %, sw 97.41 %, w 99.37 %, nw 94.90 % | n 74.69 %, ne 97.67 %, e 97.27 %, se 98.71 %, s 82.38 %, sw 96.53 %, w 98.96 %, nw 99.08 % | n 74.54 %, ne 95.79 %, e 98.65 %, se 99.14 %, s 84.04 %, sw 95.56 %, w 97.70 %, nw 98.21 % |
| settled: jumps of bodies between frames | 823596 of 2524896 | 915355 of 2807362 | 876763 of 2685700 |
| settled: places where one walks through something drawn | built or grown 67, loose thing 6, plant 11, trap 2 | built or grown 36, echo stalker 1, isopod 2, loose thing 2, plant 10, rock 1 | built or grown 99, isopod 1, lever 1, loose thing 10, plant 3, rock 1 |
| settled: places where nothing drawn stops one | 12 | 5 | 3 |
| settled: places solid within 6 m, where nothing is drawn | 272 (2969 looks) | 234 (2970 looks) | 381 (2970 looks) |
| settled: places drawn within 6 m, where nothing is solid | built or grown 512, rock 32 | built or grown 448, rock 26 | built or grown 589, rock 37 |
| settled: deaths | 1 | 0 | 0 |
| roofs that fell by themselves | 37 when they joined, 1 later, of 1034; 7 near a dig | 74 when they joined, 6 later, of 698; 4 near a dig | 98 when they joined, 10 later, of 724; 6 near a dig |
| heaps of rock in the air | 37 of 178 | 74 of 170 | 94 of 197 |
| pieces of rock that touch nothing | 12 | 22 | 43 |
| things in the air | minecart 9, plant 1, sluice wheel 1, thing to take 58 | boulder 1, crate 1, minecart 6, plant 1, thing to take 39 | minecart 9, plant 2, thing to take 39 |
| drawn parts in the air | 0 in 153 chunks | 0 in 109 chunks | 0 in 122 chunks |
| memory | 162 MiB at first, 5565 MiB at the end, 307.5 MiB a minute after the first five | 162 MiB at first, 5527 MiB at the end, 304.6 MiB a minute after the first five | 164 MiB at first, 3366 MiB at the end, 158.7 MiB a minute after the first five |
| pace | 630 s of the game took 648 s; first complete view after 2 frames, 0.1 s | 630 s of the game took 648 s; first complete view after 2 frames, 0.1 s | 630 s of the game took 655 s; first complete view after 6 frames, 1.3 s |
<!-- end of walks -->

### The census

A figure, and in brackets the least and the most among the worlds.

<!-- census -->
| What the worlds are like | 3.6.0 |
|---|---|
| worlds | 200, 243 blocks around the start of each |
| blocks that are solid rock | 0 of 48600 (0.00 %) |
| open share of the rock | 13.9 % (12.9 to 14.8) |
| open space that is under water | 1.7 % (1.0 to 2.5) |
| commonest height of a floor in its block | 10.8 m (10.8 to 11.0) |
| floor within 0.75 m of that height | 65 % (62 to 68) |
| slopes of the floor, in degrees | to 5 38 %, to 15 29 %, to 30 18 %, to 45 5 %, steeper 11 % |
| longest way without a chamber 12 m wide | 61 m (56 to 118) |
| way from a floor to the nearest chamber, on average | 1.0 m (0.8 to 1.3) |
| blocks with a chamber | 48600 of 48600 (100.00 %) |
| kinds of blocks | NaturalCavern 20.76 %, DelverMine 18.32 %, SubterraneanSettlement 15.84 %, AncientDungeon 15.71 %, LavaTubeGallery 14.62 %, CrystalRift 6.41 %, SeleniteGeode 4.81 %, FloodedGrotto 3.44 %, AbyssalVentChamber 0.09 % |
| nearest great cavern | 2751 m (1302 to 7338), 2020 m (1384 to 6363) up or down |
| dungeons | 24 in each world; in one block at most 29 x 19 m, 33 m high; with its neighbours at most 174 x 84 m, 56 m high, in 13 blocks |
| mines | 21 in each world; in one block at most 13 x 10 m, 16 m high; with its neighbours at most 140 x 241 m, 88 m high, in 18 blocks |
| settlements | 17 in each world; in one block at most 16 x 16 m, 4 m high; with its neighbours at most 278 x 147 m, 66 m high, in 25 blocks |
| persons | 172 (139 to 217) |
| different names and sentences, in all worlds together | 5 and 5 |
<!-- end of census -->

## Eight pictures from the same places

They are taken by [`scripts/walk_pictures.py`](../../scripts/walk_pictures.py), 1280×720, on High, with software Vulkan. Each place is the middle of one part of a world (32.768 m), so a picture shows other rock there when a release makes worlds in a new way.

<!-- pictures -->
| | 3.6.0 |
|---|---|
| World 42, where one begins | ![World 42, where one begins](3.6.0/1-start-42.jpg) |
| World 777, where one begins | ![World 777, where one begins](3.6.0/2-start-777.jpg) |
| World 2026, where one begins | ![World 2026, where one begins](3.6.0/3-start-2026.jpg) |
| World 42, a dungeon | ![World 42, a dungeon](3.6.0/4-dungeon.jpg) |
| World 42, a mine | ![World 42, a mine](3.6.0/5-mine.jpg) |
| World 42, a natural cavern | ![World 42, a natural cavern](3.6.0/6-cavern.jpg) |
| The same place with the lamp off | ![The same place with the lamp off](3.6.0/7-cavern-lamp-off.jpg) |
| World 42, in the nearest great cavern | ![1,785 m below the start: floors, houses and water hang in the air](3.6.0/8-great-cavern.jpg)<br>1,785 m below the start: floors, houses and water hang in the air |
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
python scripts/walk_report.py census census.jsonl          # what the worlds are like
```

`--walk` needs a device that draws; software Vulkan is enough. Five minutes of the game take about as long, an hour about 40 minutes. In CI it is the workflow [`Walk and census`](../../.github/workflows/walk.yml), started by hand for a release. Its artifacts, unpacked into one folder for the walks and one for the census, then give this page a new column:

```
python scripts/walk_page.py keep 3.7.0 walks census/census.jsonl   # docs/walk/3.7.0/, without the notes
python scripts/walk_page.py write                                  # the tables of this page
```

The eight pictures go beside them, and `release.json`, written by hand, says how the figures came about and holds what no instrument measures.
