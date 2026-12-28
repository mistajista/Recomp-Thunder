#!/usr/bin/env python3
"""Checks that the translator in the program (gamecode.c) writes the same code as the Python tools.
usage: check_gamecode.py <dir with *_rec.c from gen6809.py/gen6301.py> <dir with the program's cpu1.c cpu2.c mcu.c>"""
import sys, re
def norm(p):
    s = open(p).read(); s = s[s.index('dispatch:'):]
    s = re.sub(r'/\*.*?\*/', '', s); return [l.strip() for l in s.split('\n') if l.strip()]
bad = 0
for c in ('cpu1', 'cpu2', 'mcu'):
    a, b = norm(f'{sys.argv[1]}/{c}_rec.c'), norm(f'{sys.argv[2]}/{c}.c')
    a = [re.sub(r'\s+', ' ', x) for x in a]; b = [re.sub(r'\s+', ' ', x) for x in b]
    d = [(k, x, y) for k, (x, y) in enumerate(zip(a, b)) if x != y]; ok = a == b; bad |= not ok
    print(c, 'identical' if ok else f'DIFFERENT ({len(d)} lines, lengths {len(a)}/{len(b)})', d[:3], len(a), 'lines')
sys.exit(bad)
