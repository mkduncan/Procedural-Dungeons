# fold.py <base> <head>: what three runs spend in each function, in ms, of the main thread and of all others
import collections
import re
import sys


def read(path):
    incl = {True: collections.Counter(), False: collections.Counter()}
    own = {True: collections.Counter(), False: collections.Counter()}
    total = collections.Counter()
    main, stack = None, []

    def short(name):
        name = re.sub(r'\+0x[0-9a-f]+$', '', name).replace('islwe::', '').replace('(anonymous namespace)::', '')
        name = re.sub(r'std::(array|vector|function|shared_ptr|_Function_handler|map|allocator)<.*?>', r'\1', name)
        return name[:150]

    def close():
        nonlocal stack
        if main is not None and stack:
            total[main] += 1
            own[main][stack[0]] += 1
            for f in set(stack):
                incl[main][f] += 1
        stack = []

    for line in open(path, errors='replace'):
        if line.strip() == '':
            close()
            continue
        if not line.startswith((' ', '\t')) or re.match(r'\s*\S+\s+\d+/\d+\s*$', line):
            close()
            m = re.search(r'(\d+)/(\d+)', line)
            main = m.group(1) == m.group(2) if m else True
            continue
        part = line.split(None, 1)
        if len(part) == 2:
            stack.append(short(part[1].strip()))
    close()
    return incl, own, total


b, h = read(sys.argv[1]), read(sys.argv[2])
for main in (True, False):
    print('-- main thread' if main else '-- the workers', 'base', b[2][main], 'head', h[2][main], 'ms in three runs')
    for what, title, most in ((0, 'with all that it calls', 75), (1, 'by itself', 45)):
        print('  ', title)
        x, y = b[what][main], h[what][main]
        keys = sorted(set(x) | set(y), key=lambda k: -max(x[k], y[k]))[:most]
        for k in sorted(keys, key=lambda k: -(y[k] - x[k])):
            print(f'   {x[k]:7d} {y[k]:7d} {y[k] - x[k]:+7d}  {k}')
