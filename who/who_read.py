"""who_read.py <who_holds.txt> <game>: the places that hold memory, with names, what they held early and late"""
import re, subprocess, sys
txt, game = sys.argv[1:3]
lines = open(txt).read().splitlines()
samples = [int(x) for x in lines[0].split()[1:]]
bins = [i for i, n in enumerate(samples) if n]
rows, addrs = [], set()
for l in lines[1:]:
    at, figures = l[5:].split(" |")
    at = at.split()
    rows.append((at, [[float(x) for x in f.split("/")] for f in figures.split()]))
    addrs |= {a for a in at if a.startswith("game+")}
addrs = sorted(addrs)
name = {}
if addrs:
    inp = "\n".join(hex(int(a[5:], 16) - 1) for a in addrs)
    out = subprocess.run(["addr2line", "-f", "-C", "-i", "-a", "-e", game], input=inp, capture_output=True, text=True, check=True).stdout.splitlines()
    cur, k = None, -1
    for l in out:
        if re.fullmatch(r"0x[0-9a-f]+", l):
            k += 1; cur = name.setdefault(addrs[k], []); continue
        cur.append(l)
def say(a):
    if a not in name: return a
    f = name[a]; parts = []
    for fn, at in zip(f[::2], f[1::2]):
        fn = re.sub(r"<[^<>]*>", "", re.sub(r"<[^<>]*>", "", re.sub(r"<[^<>]*>", "", fn))); fn = re.sub(r"\(.*", "", fn)
        if at.startswith("/usr/") or "/c++/" in at: continue
        parts.append(f"{fn} {at.rsplit('/', 1)[-1]}")
    return " < ".join(parts) or "std"
print("bins of 3 minutes:", len(bins), samples)
E0, L0 = [b for b in range(len(bins)) if 2 <= b <= 3], list(range(len(bins) - 4, len(bins)))
mean = lambda fs, which, k: sum(fs[b][k] for b in which if b < len(fs)) / len(which)
tot = {}
res = []
for at, fs in rows:
    e, l = (mean(fs, E0, 0), mean(fs, E0, 1)), (mean(fs, L0, 0), mean(fs, L0, 1))
    n = (mean(fs, E0, 2), mean(fs, L0, 2))
    owner = "game" if at and at[0].startswith("game+") else (at[0].split("+")[0] if at else "?")
    t = tot.setdefault(owner, [0.0] * 4); t[0] += e[0]; t[1] += e[1]; t[2] += l[0]; t[3] += l[1]
    res.append((sum(l) - sum(e), e, l, n, at))
M = 1048576
print("owner: small early, big early, small late, big late, grew (MiB)")
for o, t in sorted(tot.items(), key=lambda x: -sum(x[1])):
    print(f"  {o:28} " + " ".join(f"{x / M:8.2f}" for x in t) + f" {(t[2] + t[3] - t[0] - t[1]) / M:8.2f}")
merged = {}
for d, e, l, n, at in res:
    key = tuple(x for x in (say(a) for a in at) if x != "std") or ("std",)
    m = merged.setdefault(key, [0.0] * 6)
    for i, x in enumerate((*e, *l, *n)): m[i] += x
def table(title, order):
    print(title)
    for key, m in sorted(merged.items(), key=order)[:45]:
        print(f"  {(m[2] + m[3] - m[0] - m[1]) / M:7.2f} | {m[0] / M:6.2f} {m[1] / M:6.2f} -> {m[2] / M:6.2f} {m[3] / M:6.2f} | n {m[4]:8.0f} -> {m[5]:8.0f} | " + " <- ".join(key)[:420])
table("GREW MOST (grew | small big -> small big | blocks)", lambda x: -(x[1][2] + x[1][3] - x[1][0] - x[1][1]))
table("SHRANK MOST", lambda x: x[1][2] + x[1][3] - x[1][0] - x[1][1])
table("HOLD MOST, LATE", lambda x: -(x[1][2] + x[1][3]))
