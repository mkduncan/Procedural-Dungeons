# who.py <base> <head>: inside the steps only, what movement and creatures spend where, and who calls the distances
import collections
import re
import sys


def short(name):
    name = re.sub(r'\+0x[0-9a-f]+$', '', name).replace('islwe::', '').replace('(anonymous namespace)::', '')
    name = re.sub(r'std::(array|vector|function|shared_ptr|_Function_handler|map|allocator)<.*?>', r'\1', name)
    name = name.replace('runtime::InfiniteWorldStreamer::', 'IWS::').replace('runtime::detail::ChunkEvalAccelerator::', 'CEA::')
    return re.sub(r'\(.*$', '', name)[:60]


def stacks(path):
    stack = []
    for line in open(path, errors='replace'):
        if line.strip() == '':
            if stack:
                yield stack
            stack = []
            continue
        if not line.startswith((' ', '\t')) or re.match(r'\s*\S+\s+\d+/\d+\s*$', line):
            if stack:
                yield stack
            stack = []
            continue
        part = line.split(None, 1)
        if len(part) == 2:
            stack.append(short(part[1].strip()))
    if stack:
        yield stack


PARTS = {'movement': 'step_play_fixed_movement', 'creatures': 'step_play_creatures', 'rooms': 'step_play_rooms',
         'world tick': 'step_world_tick', 'sync edits': 'sync_world_edits_from_dcal'}
LEAVES = ('IWS::gather_neighbors_3x3x3_for_domain', 'IWS::eval_collision_sdf_mm', 'IWS::eval_world_sdf_global_mm',
          'CEA::eval_plans_mm_d', 'CEA::eval_mm_d_impl')


def count(path):
    incl = {k: collections.Counter() for k in PARTS}
    own = {k: collections.Counter() for k in PARTS}
    total = collections.Counter()
    calls = {k: collections.Counter() for k in PARTS}
    for s in stacks(path):
        for k, f in PARTS.items():
            at = next((i for i, x in enumerate(s) if f in x), None)
            if at is None:
                continue
            inner = s[:at]
            total[k] += 1
            own[k][inner[0] if inner else 'itself'] += 1
            for x in set(inner):
                incl[k][x] += 1
            for leaf in LEAVES:
                i = next((n for n, x in enumerate(inner) if leaf in x), None)
                if i is None:
                    continue
                path_up = [x for x in inner[i + 1:] if '_M_invoke' not in x and leaf not in x][:4]
                calls[k][leaf + ' <- ' + ' <- '.join(path_up)] += 1
            break
    return incl, own, total, calls


b, h = count(sys.argv[1]), count(sys.argv[2])
for k in PARTS:
    print(f'== {k}: base {b[2][k]} head {h[2][k]} ms in three runs')
    for what, title, most in ((0, 'with all that it calls', 40), (1, 'by itself', 25), (3, 'called by', 30)):
        print('  ', title)
        x, y = b[what][k], h[what][k]
        for f in sorted(set(x) | set(y), key=lambda f: -max(x[f], y[f]))[:most]:
            print(f'   {x[f]:7d} {y[f]:7d} {y[f] - x[f]:+7d}  {f}')
