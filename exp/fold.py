"""fold.py <perf.data> <binary> <root symbol part> <name> <perf script options...>: where the samples under a function
lie: by the two functions below it, by the function they are in, and by the line; and the stacks, folded and packed."""
import bisect, collections, gzip, re, subprocess, sys
data, binary, root, name, *opts = sys.argv[1:]
nm = {}
for l in subprocess.run(["nm", binary], capture_output=True, text=True).stdout.splitlines():
    p = l.split()
    if len(p) == 3 and p[1] in "tTwWuV": nm.setdefault(p[2], int(p[0], 16))
p = subprocess.Popen(["perf", "script", "-i", data, "--no-inline", "--no-demangle", "-F", "ip,sym,symoff", *opts],
                     stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, errors="replace")
stacks, leaves, every, under = collections.Counter(), collections.Counter(), 0, 0
def done(st):
    global every, under
    if not st: return
    every += 1
    at = next((i for i in range(len(st) - 1, -1, -1) if root in st[i][0]), None)
    if at is None: return
    under += 1
    stacks[";".join(s for s, _ in reversed(st[:at + 1]))] += 1
    top = next(((s, o) for s, o in st[:at + 1] if s in nm), None)
    if top: leaves[top] += 1
st = []
for l in p.stdout:
    l = l.strip()
    if not l:
        done(st); st = []; continue
    m = re.match(r"[0-9a-f]+\s+(.*?)(?:\+0x([0-9a-f]+))?$", l)
    if m: st.append((m[1], int(m[2] or "0", 16)))
done(st)
def plain(names):
    o = subprocess.run(["c++filt"], input="\n".join(names), capture_output=True, text=True).stdout.split("\n")
    return dict(zip(names, o))
every = max(every, 1)
print(f"{name}: {every} samples, {under} under {root} = {100 * under / every:.1f} %")
names = plain(sorted({s for k in stacks for s in k.split(";")}))
def short(s): return re.sub(r"islwe::|\(anonymous namespace\)::|simulation::|\(.*", "", names.get(s, s))[:70]
one, two, leaf = collections.Counter(), collections.Counter(), collections.Counter()
for k, c in stacks.items():
    f = k.split(";")
    one[short(f[1]) if len(f) > 1 else "itself"] += c
    two[" > ".join(short(x) for x in f[1:3]) or "itself"] += c
    leaf[short(f[-1])] += c
for title, t, n in (("by the function below", one, 40), ("by the two below", two, 60), ("by the function it is in", leaf, 70)):
    print("--", title)
    for k, c in t.most_common(n): print(f"{100 * c / under:6.2f}% {c:6d}  {k}")
adr = [(s, o, c) for (s, o), c in leaves.most_common(4000)]
out = subprocess.run(["addr2line", "-a", "-i", "-e", binary], input="\n".join(hex(nm[s] + o) for s, o, _ in adr),
                     capture_output=True, text=True).stdout.split("\n")
groups, cur = [], None
for l in out:
    if l.startswith("0x"): cur = []; groups.append(cur)
    elif cur is not None and l: cur.append(l.split("/")[-1].split(" ")[0])
by = collections.Counter()
for (s, o, c), g in zip(adr, groups):
    own = next((x for x in g if re.match(r"(hydro_gas|living_|flux_|world_|step_l|job_s|structure|rock|ecology|economy|entity)", x)), g[0] if g else "?")
    by[(own, g[0] if g else "?", short(s))] += c
print("-- by line (of ours, innermost, function)")
for (own, inner, s), c in by.most_common(150): print(f"{100 * c / under:6.2f}% {c:6d}  {own:36s} {inner:36s} {s[:50]}")
with gzip.open(f"out/{name}.folded.gz", "wt") as f:
    for k, c in stacks.most_common(): f.write(";".join(short(x) for x in k.split(";")) + f" {c}\n")
