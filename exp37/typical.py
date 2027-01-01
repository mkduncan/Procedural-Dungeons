# typical.py <folder of stacks> <folder of games>: what the steps of middle length spend where, in microseconds a step
import collections
import glob
import re
import subprocess
import sys

results, games = sys.argv[1], sys.argv[2]
PARTS = ['step_play_fixed_movement', 'step_play_creatures', 'step_play_rooms', 'step_world_tick']
ROOTS = ['step_living_entities', 'step_play_creatures', 'update_player', 'step_play_rooms', 'assign_levels_locked']
HEAD = re.compile(r'^\s*(\S.*?)\s+(\d+)\s+(\d+\.\d+):')


def short(name):
    name = re.sub(r'\+0x[0-9a-f]+$', '', name).replace('islwe::', '').replace('(anonymous namespace)::', '')
    name = re.sub(r'std::(array|vector|function|shared_ptr|_Function_handler|map|allocator)<.*?>', r'\1', name)
    name = name.replace('runtime::InfiniteWorldStreamer::', 'IWS::').replace('runtime::detail::ChunkEvalAccelerator::', 'CEA::')
    return re.sub(r'\(.*$', '', name)[:70]


def samples(path):
    at, stack = None, []
    for line in open(path, errors='replace'):
        m = HEAD.match(line)
        if m:
            if at is not None and stack:
                yield at, stack
            at, stack = float(m.group(3)), []
            continue
        part = line.split(None, 1)
        if len(part) == 2 and re.fullmatch('[0-9a-f]+', part[0]):
            stack.append((int(part[0], 16), part[1].strip()))
    if at is not None and stack:
        yield at, stack


def steps(path):
    """One list of stacks (cut at the part, with the number of the part) for each step"""
    step, last = [], -1
    for _, s in samples(path):
        found = None
        for k, f in enumerate(PARTS):
            i = next((i for i, x in enumerate(s) if f in x[1]), None)
            if i is not None:
                found = (k, s[:i + 1])
                break
        if found is None:
            continue
        if found[0] < last:
            yield step
            step = []
        last = found[0]
        step.append(found)
    if step:
        yield step


def gather(name):
    chosen, every = [], []
    for path in sorted(glob.glob(f'{results}/{name}[1-4].txt')):
        mine = [s for s in steps(path) if len({k for k, _ in s}) >= 3]
        mine.sort(key=len)
        every += mine
        chosen += mine[len(mine) * 30 // 100:len(mine) * 70 // 100]
    n = max(len(chosen), 1)
    print(f'{name}: {len(every)} steps, {len(chosen)} of middle length with {sum(map(len, chosen)) * 200 // n} us, by part',
          [sum(1 for s in chosen for k, _ in s if k == p) * 200 // n for p in range(len(PARTS))])
    incl = [collections.Counter() for _ in PARTS]
    own = [collections.Counter() for _ in PARTS]
    lines = {r: collections.Counter() for r in ROOTS}
    for s in chosen:
        for k, stack in s:
            names = [short(x[1]) for x in stack]
            own[k][names[0]] += 1
            for x in set(names[:-1]):
                incl[k][x] += 1
            for r in ROOTS:
                at = [i for i, x in enumerate(stack) if r in x[1]]
                if at:
                    i = at[-1]
                    lines[r][stack[i][0] - (1 if i else 0)] += 1
    us = 200.0 / n
    return ([collections.Counter({f: v * us for f, v in c.items()}) for c in incl],
            [collections.Counter({f: v * us for f, v in c.items()}) for c in own],
            {r: by_line(name, c, us) for r, c in lines.items()})


def by_line(name, c, us):
    """Outermost place in the source of each address"""
    out = collections.Counter()
    todo = sorted(c)
    if not todo:
        return out
    text = subprocess.run(['addr2line', '-e', f'{games}/{name}-game', '-i', '-a'] + [hex(a) for a in todo],
                          capture_output=True, text=True).stdout
    addr, place = None, None
    for line in text.splitlines() + ['0x0']:
        if line.startswith('0x'):
            if addr is not None:
                out[place] += c[addr] * us
            addr, place = int(line, 16), None
        else:
            place = re.sub(r' \(discriminator.*', '', line).split('/')[-1]
    return out


def table(title, x, y, most):
    print('  ', title)
    for f in sorted(set(x) | set(y), key=lambda f: -max(x[f], y[f]))[:most]:
        print(f'   {x[f]:7.1f} {y[f]:7.1f} {y[f] - x[f]:+7.1f}  {f}')


b, h = gather('base'), gather('head')
for k, part in enumerate(PARTS):
    print(f'== {part}')
    table('with all that it calls', b[0][k], h[0][k], 45)
    table('by itself', b[1][k], h[1][k], 25)
for r in ROOTS:
    print(f'== lines of {r}, head')
    for f, v in h[2][r].most_common(60):
        print(f'   {v:7.1f}  {f}')
