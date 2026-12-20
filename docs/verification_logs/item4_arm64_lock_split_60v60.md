# Item 4: ARM64 Cache-Lock Split 60 vs 60 Measurement

- **Pull request:** Never-merged PR #105 (`probe/item4-arm64-lock-split`, head `dc84bdb`, closed unmerged; branch deleted, commits retained at `refs/pull/105/head`)
- **Workflow run:** [`50598681301`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/50598681301) (`completed`/`success`, `8/8` jobs: build `156128448011`, shards `1`–`6` `156129365364`, `156129365389`, `156129365404`, `156129365360`, `156129365357`, `156129365339`, summarize `156131147227`)
- **Measured result:** With `JobSystem(..., low_priority_workers = true)` kept active on both sides and only PR #87's `ready_mtx_`, `cert_mtx_`, and `plan_access_seqs_` reverted, `without_split` passed `60/60` (`0` misses) and `with_split` passed `60/60` (`0` misses), two-sided Fisher's exact `p = 1`; `commit_barrier_p99_us` median was `70.0 us` without split vs `70.5 us` with split (Mann-Whitney U `p = 0.924579`); and `commit_barrier_max_us` median was `183.0 us` without split vs `202.5 us` with split (**~10% higher per-check maximum with the split**, Mann-Whitney U `p = 1.0846e-05`).
- **Parent `main` commit:** `ad6f6aa19894d802dc6509ffbc731cec5e4b4dd6`
- **Probe commit:** `addd5ea8eb1049d6a5cf9b573741233171bdd481`
- **with_split SHA-256:** `c12063b92b0a48d92077d950fc3fa0c8010e8569c4a0089a4c8a3f5f3fed3f97`
- **without_split SHA-256:** `9728974e3356220df30a4fd426b0030ff72b0503dc9b9b73fb4dbc2d741be760`
- **Compiler:** `g++-14 (Ubuntu 14.2.0-4ubuntu2~24.04.2) 14.2.0`
- **Command:** `islwe_game --verify-budgets --runs 3 --frames 20 --threads 4 --offscreen-render` (`LP_NUM_THREADS=2`)
- **Isolation:** Reverted ONLY PR #87 (`3ca653b`) `ready_mtx_`, `cert_mtx_`, and `plan_access_seqs_`; kept `JobSystem(..., low_priority_workers = true)` enabled.

## Pass / Miss Counts

| Variant | Total | Passed (`rc==0 && ok==true`) | Missed |
|---|---:|---:|---:|
| `without_split` | 60 | 60 | 0 |
| `with_split` | 60 | 60 | 0 |

- **Two-sided Fisher's exact test p-value (misses):** `1`
- **Mann-Whitney U (`commit_barrier_p99_us`):** `U_without=1782.0`, `z=-0.0947`, `p=0.924579`
- **Mann-Whitney U (`commit_barrier_max_us`):** `U_without=962.0`, `z=-4.3996`, `p=1.0846e-05`
- **Mann-Whitney U (`sim_tick_avg_us`):** `U_without=1721.0`, `z=-0.415`, `p=0.678106`

## Timing Summary (us)

| Metric | Variant | Min | Median | P95 | Max |
|---|---|---:|---:|---:|---:|
| `commit_barrier_p99_us` | `without_split` | 57 | 70.0 | 96 | 244 |
| `commit_barrier_p99_us` | `with_split` | 56 | 70.5 | 87 | 97 |
| `commit_barrier_max_us` | `without_split` | 110 | 183.0 | 219 | 317 |
| `commit_barrier_max_us` | `with_split` | 115 | 202.5 | 225 | 257 |
| `sim_tick_avg_us` | `without_split` | 132 | 179.0 | 189 | 197 |
| `sim_tick_avg_us` | `with_split` | 132 | 180.5 | 191 | 195 |
| `sim_tick_max_us` | `without_split` | 538 | 676.5 | 719 | 3161 |
| `sim_tick_max_us` | `with_split` | 539 | 676.5 | 693 | 702 |

## All 120 Trials

| Shard | Pair | Pos | Variant | Runner | `rc` | `ok` | `passed` | `sim_tick_avg_us` | `sim_tick_max_us` | `cb_p99` | `cb_max` |
|---:|---:|---:|---|---|---:|---|---|---:|---:|---:|---:|
| 1 | 1 | 1 | `without_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 182 | 663 | 69 | 182 |
| 1 | 1 | 2 | `with_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 186 | 673 | 79 | 225 |
| 1 | 2 | 1 | `with_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 188 | 679 | 69 | 204 |
| 1 | 2 | 2 | `without_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 187 | 687 | 71 | 209 |
| 1 | 3 | 1 | `without_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 188 | 686 | 75 | 194 |
| 1 | 3 | 2 | `with_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 188 | 674 | 70 | 222 |
| 1 | 4 | 1 | `with_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 181 | 691 | 77 | 191 |
| 1 | 4 | 2 | `without_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 181 | 673 | 70 | 182 |
| 1 | 5 | 1 | `without_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 179 | 656 | 69 | 186 |
| 1 | 5 | 2 | `with_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 182 | 678 | 68 | 194 |
| 1 | 6 | 1 | `with_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 185 | 696 | 66 | 200 |
| 1 | 6 | 2 | `without_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 180 | 662 | 67 | 221 |
| 1 | 7 | 1 | `without_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 186 | 674 | 67 | 178 |
| 1 | 7 | 2 | `with_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 185 | 665 | 69 | 225 |
| 1 | 8 | 1 | `with_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 176 | 675 | 69 | 212 |
| 1 | 8 | 2 | `without_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 181 | 673 | 70 | 189 |
| 1 | 9 | 1 | `without_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 175 | 675 | 67 | 183 |
| 1 | 9 | 2 | `with_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 173 | 676 | 68 | 190 |
| 1 | 10 | 1 | `with_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 171 | 654 | 78 | 190 |
| 1 | 10 | 2 | `without_split` | `GitHub Actions 1000013564` | 0 | `True` | `True` | 174 | 658 | 70 | 182 |
| 2 | 1 | 1 | `with_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 177 | 683 | 64 | 211 |
| 2 | 1 | 2 | `without_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 178 | 692 | 88 | 177 |
| 2 | 2 | 1 | `without_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 173 | 677 | 244 | 244 |
| 2 | 2 | 2 | `with_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 184 | 682 | 72 | 198 |
| 2 | 3 | 1 | `with_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 177 | 683 | 74 | 196 |
| 2 | 3 | 2 | `without_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 195 | 3160 | 88 | 176 |
| 2 | 4 | 1 | `without_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 174 | 663 | 96 | 179 |
| 2 | 4 | 2 | `with_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 178 | 690 | 82 | 191 |
| 2 | 5 | 1 | `with_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 184 | 681 | 72 | 208 |
| 2 | 5 | 2 | `without_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 184 | 690 | 67 | 180 |
| 2 | 6 | 1 | `without_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 177 | 677 | 75 | 189 |
| 2 | 6 | 2 | `with_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 184 | 677 | 72 | 206 |
| 2 | 7 | 1 | `with_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 175 | 679 | 68 | 198 |
| 2 | 7 | 2 | `without_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 178 | 669 | 70 | 182 |
| 2 | 8 | 1 | `without_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 176 | 663 | 70 | 191 |
| 2 | 8 | 2 | `with_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 175 | 676 | 72 | 213 |
| 2 | 9 | 1 | `with_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 170 | 692 | 69 | 202 |
| 2 | 9 | 2 | `without_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 167 | 680 | 69 | 201 |
| 2 | 10 | 1 | `without_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 197 | 3161 | 71 | 178 |
| 2 | 10 | 2 | `with_split` | `GitHub Actions 1000013565` | 0 | `True` | `True` | 168 | 680 | 69 | 194 |
| 3 | 1 | 1 | `without_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 188 | 684 | 70 | 182 |
| 3 | 1 | 2 | `with_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 176 | 676 | 87 | 205 |
| 3 | 2 | 1 | `with_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 172 | 690 | 69 | 194 |
| 3 | 2 | 2 | `without_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 184 | 671 | 71 | 189 |
| 3 | 3 | 1 | `without_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 187 | 675 | 70 | 174 |
| 3 | 3 | 2 | `with_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 177 | 684 | 66 | 213 |
| 3 | 4 | 1 | `with_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 178 | 674 | 76 | 188 |
| 3 | 4 | 2 | `without_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 183 | 657 | 71 | 180 |
| 3 | 5 | 1 | `without_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 179 | 680 | 82 | 189 |
| 3 | 5 | 2 | `with_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 181 | 679 | 74 | 209 |
| 3 | 6 | 1 | `with_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 192 | 681 | 68 | 216 |
| 3 | 6 | 2 | `without_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 177 | 678 | 114 | 214 |
| 3 | 7 | 1 | `without_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 189 | 683 | 77 | 317 |
| 3 | 7 | 2 | `with_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 195 | 693 | 74 | 257 |
| 3 | 8 | 1 | `with_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 191 | 674 | 74 | 223 |
| 3 | 8 | 2 | `without_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 182 | 676 | 70 | 205 |
| 3 | 9 | 1 | `without_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 175 | 689 | 75 | 203 |
| 3 | 9 | 2 | `with_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 173 | 685 | 72 | 213 |
| 3 | 10 | 1 | `with_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 177 | 657 | 66 | 190 |
| 3 | 10 | 2 | `without_split` | `GitHub Actions 1000013567` | 0 | `True` | `True` | 187 | 671 | 69 | 201 |
| 4 | 1 | 1 | `with_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 137 | 552 | 57 | 119 |
| 4 | 1 | 2 | `without_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 134 | 538 | 66 | 110 |
| 4 | 2 | 1 | `without_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 132 | 541 | 58 | 115 |
| 4 | 2 | 2 | `with_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 132 | 557 | 60 | 115 |
| 4 | 3 | 1 | `with_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 137 | 543 | 62 | 124 |
| 4 | 3 | 2 | `without_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 134 | 552 | 62 | 121 |
| 4 | 4 | 1 | `without_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 135 | 548 | 67 | 111 |
| 4 | 4 | 2 | `with_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 135 | 552 | 58 | 119 |
| 4 | 5 | 1 | `with_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 134 | 551 | 58 | 121 |
| 4 | 5 | 2 | `without_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 135 | 541 | 62 | 111 |
| 4 | 6 | 1 | `without_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 133 | 546 | 58 | 118 |
| 4 | 6 | 2 | `with_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 134 | 544 | 64 | 120 |
| 4 | 7 | 1 | `with_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 136 | 554 | 60 | 126 |
| 4 | 7 | 2 | `without_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 136 | 542 | 58 | 114 |
| 4 | 8 | 1 | `without_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 134 | 542 | 61 | 115 |
| 4 | 8 | 2 | `with_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 134 | 539 | 61 | 124 |
| 4 | 9 | 1 | `with_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 134 | 543 | 58 | 127 |
| 4 | 9 | 2 | `without_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 134 | 555 | 59 | 110 |
| 4 | 10 | 1 | `without_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 135 | 558 | 57 | 119 |
| 4 | 10 | 2 | `with_split` | `GitHub Actions 1000013566` | 0 | `True` | `True` | 133 | 542 | 56 | 128 |
| 5 | 1 | 1 | `without_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 187 | 676 | 67 | 202 |
| 5 | 1 | 2 | `with_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 184 | 691 | 74 | 200 |
| 5 | 2 | 1 | `with_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 185 | 654 | 70 | 202 |
| 5 | 2 | 2 | `without_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 183 | 673 | 94 | 188 |
| 5 | 3 | 1 | `without_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 183 | 680 | 68 | 186 |
| 5 | 3 | 2 | `with_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 180 | 661 | 71 | 204 |
| 5 | 4 | 1 | `with_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 182 | 664 | 69 | 194 |
| 5 | 4 | 2 | `without_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 169 | 679 | 68 | 200 |
| 5 | 5 | 1 | `without_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 174 | 681 | 66 | 188 |
| 5 | 5 | 2 | `with_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 179 | 661 | 66 | 205 |
| 5 | 6 | 1 | `with_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 176 | 681 | 91 | 232 |
| 5 | 6 | 2 | `without_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 177 | 687 | 69 | 182 |
| 5 | 7 | 1 | `without_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 178 | 2218 | 81 | 219 |
| 5 | 7 | 2 | `with_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 181 | 663 | 97 | 215 |
| 5 | 8 | 1 | `with_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 184 | 702 | 87 | 212 |
| 5 | 8 | 2 | `without_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 187 | 674 | 71 | 186 |
| 5 | 9 | 1 | `without_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 182 | 719 | 69 | 193 |
| 5 | 9 | 2 | `with_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 183 | 673 | 73 | 195 |
| 5 | 10 | 1 | `with_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 182 | 690 | 93 | 220 |
| 5 | 10 | 2 | `without_split` | `GitHub Actions 1000013568` | 0 | `True` | `True` | 191 | 684 | 96 | 201 |
| 6 | 1 | 1 | `with_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 186 | 669 | 68 | 203 |
| 6 | 1 | 2 | `without_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 175 | 671 | 67 | 177 |
| 6 | 2 | 1 | `without_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 180 | 684 | 68 | 167 |
| 6 | 2 | 2 | `with_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 180 | 692 | 68 | 201 |
| 6 | 3 | 1 | `with_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 181 | 686 | 82 | 207 |
| 6 | 3 | 2 | `without_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 185 | 696 | 84 | 180 |
| 6 | 4 | 1 | `without_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 182 | 677 | 74 | 183 |
| 6 | 4 | 2 | `with_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 181 | 680 | 72 | 214 |
| 6 | 5 | 1 | `with_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 192 | 688 | 73 | 232 |
| 6 | 5 | 2 | `without_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 179 | 679 | 69 | 208 |
| 6 | 6 | 1 | `without_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 182 | 682 | 125 | 179 |
| 6 | 6 | 2 | `with_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 191 | 678 | 77 | 213 |
| 6 | 7 | 1 | `with_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 190 | 670 | 79 | 220 |
| 6 | 7 | 2 | `without_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 179 | 685 | 72 | 199 |
| 6 | 8 | 1 | `without_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 180 | 679 | 81 | 181 |
| 6 | 8 | 2 | `with_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 186 | 674 | 78 | 221 |
| 6 | 9 | 1 | `with_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 190 | 690 | 72 | 202 |
| 6 | 9 | 2 | `without_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 178 | 680 | 70 | 195 |
| 6 | 10 | 1 | `without_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 181 | 688 | 70 | 190 |
| 6 | 10 | 2 | `with_split` | `GitHub Actions 1000013563` | 0 | `True` | `True` | 191 | 699 | 84 | 212 |
