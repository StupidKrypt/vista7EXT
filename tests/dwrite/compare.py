#!/usr/bin/env python3
"""compare.py <reference> <output> [name]: differences between two outputs of dwdump.

Text must be equal, numbers within 0.02, pixels within an error (root mean square over
the pixels either of them has) by kind: what this Windows draws itself should be
the same, grayscale made of ClearType's differs (6 samples across a pixel, not 8)."""
import re, sys

LIMIT = {'aliased': 0, 'ct': 0, 'gray': 30}

def read(path):
    out, sect = [], ''
    for line in open(path, encoding='latin-1').read().splitlines():
        if line.startswith('BEGIN'): sect = line
        if not line.startswith(('INFO', 'OK')): out.append((sect, line))
    return out

def pixels(a, b):
    if a[2:4] != b[2:4]: return 999.0
    x, y = bytes.fromhex(a[4]), bytes.fromhex(b[4])
    d = [(p - q) ** 2 for p, q in zip(x, y) if (p, q) not in ((0, 0), (255, 255))]
    return (sum(d) / len(d)) ** .5 if d else 0.0

def main():
    ref, got = read(sys.argv[1]), read(sys.argv[2])
    name = sys.argv[3] if len(sys.argv) > 3 else sys.argv[2]
    bad, worst, ok = [], {}, 0
    if not got or not got[-1][1].startswith('END'): bad.append('stopped after: ' + (got[-1][0] + ' / ' + got[-1][1][:150] if got else 'nothing'))
    for sect in dict.fromkeys(s for s, _ in ref):
        if sect == 'BEGIN d2d': continue
        r, g = ([l for s, l in x if s == sect and not l.startswith('BAD')] for x in (ref, got))
        if not g: bad.append(sect + ': missing'); continue
        for i in range(max(len(r), len(g))):
            a, b = r[i] if i < len(r) else '(nothing)', g[i] if i < len(g) else '(nothing)'
            if a.startswith('END') or b.startswith('END'): continue
            if a.startswith('PIX') and b.startswith('PIX'):
                e = pixels(a.split(' '), b.split(' ')); kind = a.split(' ')[1]; k = kind.split('-')[0]
                worst[kind.rsplit('-', 2)[0]] = max(e, worst.get(kind.rsplit('-', 2)[0], 0))
                same = a.split(' ')[1] == b.split(' ')[1] and e <= LIMIT[k]
                a, b = kind, 'error %.1f' % e
            elif a.startswith('NUM') and b.startswith('NUM'):
                n = r'-?\d+(?:\.\d+)?'
                same = re.sub(n, '', a) == re.sub(n, '', b) and all(abs(float(x) - float(y)) <= .02 for x, y in zip(re.findall(n, a), re.findall(n, b)))
            else: same = a == b
            if same: ok += 1
            else: bad.append('%s\n    wanted %s\n    got    %s' % (sect, a[:400], b[:400]))
    bad += [l for s, l in got if l.startswith('BAD')]
    print('%s: %d the same, %d different; pixel errors %s' % (name, ok, len(bad), ' '.join('%s %.1f' % x for x in worst.items())))
    for x in bad: print('  ' + x)
    sys.exit(bool(bad))
main()
