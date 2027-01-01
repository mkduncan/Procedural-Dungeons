"""starts_run.py <games> <times>: starts of each game in turns, and when what was done, medians"""
import collections, json, os, pathlib, re, statistics as st, subprocess, sys
games, times = pathlib.Path(sys.argv[1]), int(sys.argv[2])
V = json.loads(os.environ["VARIANTS"])
at, all_ = collections.defaultdict(lambda: collections.defaultdict(list)), collections.defaultdict(list)
shown = set()
gather = collections.defaultdict(list)
gathers = collections.defaultdict(list)
for i in range(times):
    for seed in (42, 777, 2026):
        for name, game, env in (V if i % 2 == 0 else V[::-1]):
            log = subprocess.run([str(games / game / "islwe_game"), "--play", "--seed", str(seed), "--quality", "low", "--walk-out", "out", "--walk", "6", "--walk-paced", "6",
                                  "--walk-fault", "none"], env={**os.environ, **env}, capture_output=True, text=True)
            if log.returncode: print(log.stdout[-3000:], log.stderr[-3000:]); sys.exit(1)
            p = json.load(open("out/walk.json"))["pace"]
            all_[(seed, name)].append((p["first_complete_view_ms"], p["first_complete_view_frames"]))
            lines = re.findall(r"^(AT .*|DRAWS .*)$", log.stdout, re.M)
            for k, l in enumerate(re.findall(r"^GATHER .*$", log.stdout, re.M)[:12]): gathers[(seed, name, k)].append([float(x) for x in re.findall(r"\d+(?:\.\d+)?", l)])
            last, done = None, False
            for l in lines:
                if not (m := re.match(r"AT ([\d.]+) ms step (\d+) frame \d+ (.*)", l)): continue
                if m[3] in ("gathered 2", "gathered 3") and int(m[2]) >= 60 and last: gather[(seed, name)].append(float(m[1]) - last)
                last = float(m[1])
            lines = [l for l in lines if (m := re.search(r"frame (\d+)", l)) and int(m[1]) < 12 or l.startswith("DRAWS")][:50]
            if (seed, name) not in shown:
                shown.add((seed, name)); print(f"== {name} {seed}"); print("\n".join(lines))
            for l in lines:
                if m := re.match(r"AT ([\d.]+) ms (.*)", l): at[(seed, name)][m[2]].append(float(m[1]))
for (seed, name), v in sorted(all_.items(), key=lambda x: (x[0][0], [a for a, *_ in V].index(x[0][1]))):
    print(f"START {seed} {name:24} median {st.median(a for a, _ in v):6.1f} ms, {min(a for a, _ in v):.0f} to {max(a for a, _ in v):.0f}, frames {sorted(b for _, b in v)}")
for k, v in sorted(gather.items()): print(f"START gathering a picture after three seconds {k}: mean {st.mean(v):.2f} ms, median {st.median(v):.2f}, longest {max(v):.2f}, {len(v)} of them")
for seed in (42, 777, 2026):
    keys = []
    for name, *_ in V: keys += [k for k in at[(seed, name)] if k not in keys]
    print(f"WHEN {seed}: " + " | ".join(n for n, *_ in V))
    for k in keys: print(f"WHEN   {k:32} " + " ".join(f"{st.median(at[(seed, n)][k]):8.1f}" if at[(seed, n)][k] else "       -" for n, *_ in V))
for (seed, name, k), v in sorted(gathers.items()):
    m = [st.median(c) for c in zip(*v)]
    print(f"PICTURE {seed} {name:22} {k:2}: select {m[0]:5.1f} sort {m[1]:5.1f} uploads {m[2]:5.1f} ms of {m[3]:.0f} with {m[4]:6.0f} KiB, rest {m[5]:5.1f} ms with {m[6]:.0f} vertices")
