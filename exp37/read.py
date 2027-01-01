import sys, collections, statistics as st
# read.py <log>...: where the time of the start goes, by name; the median over the starts
runs = []
for f in sys.argv[1:]:
    t = [l.split() for l in open(f, errors='replace') if l.startswith('CLOCK ')]
    runs.append([(x[1], tuple(map(int, x[2:5])), *map(float, x[5:8]), x[8]) for x in t])
main = [next((l[5] for l in r if l[0] == 'teleport'), '') for r in runs]
names = sorted({l[0] for r in runs for l in r})
tele = [next(((l[2], l[3]) for l in r if l[0] == 'teleport' and l[3] > 1), (0, 0)) for r in runs]
ends = [max((a + b for a, b in [t]), default=0) for t in tele]
print('teleport: begins %.1f, takes %.1f' % (st.median(t[0] for t in tele), st.median(t[1] for t in tele)))
for n in names:
    rows = [[l for l in r if l[0] == n] for r in runs]
    print('%-11s %4d times, all threads %8.1f ms, main %8.1f ms, longest %6.1f' % (n, st.median(len(x) for x in rows), st.median(sum(l[4] for l in x) for x in rows), st.median(sum(l[3] for l in x if l[5] == m) for x, m in zip(rows, main)), st.median(max((l[3] for l in x), default=0) for x in rows)))
r = runs[0]
print('first start, what takes more than 1.5 ms of a thread or is a gather or a step, in order:')
for l in sorted(r, key=lambda l: l[2])[:400]:
    if l[4] > 1.5 or l[0] == 'gather': print('  %8.1f %7.2f ms (%6.2f cpu) %-10s %s %s' % (l[2], l[3], l[4], l[0], l[1], 'main' if l[5] == main[0] else 't' + l[5]))
