#!/usr/bin/env python3
"""apisetseen.py - the (API set, function) pairs real programs import, from
gap scans (tools/gapscan.py JSON), into third_party/apiset-imports.txt.

gen.py apisets reads that list: a function a program imports through a set
that One-Core-API's spec of it leaves out (or a set it has no spec of) is
forwarded to wherever this Windows or VistaExt has that function.

usage: apisetseen.py OUT.txt SCAN.json [SCAN.json ...]   (adds to OUT's pairs)"""
import json, os, sys


def main():
    out, scans = sys.argv[1], sys.argv[2:]
    pairs = set()
    if os.path.exists(out):
        for line in open(out):
            if line.strip() and not line.startswith('#'):
                s, f = line.split()[:2]
                pairs.add((s, f))
    for p in scans:
        for x in json.load(open(p)):
            d, f = x['dll'].lower(), x.get('func')
            if not f or f.startswith('#') or not d.startswith(('api-ms-', 'ext-ms-')) or d.startswith('api-ms-win-crt-'):
                continue
            pairs.add((d[:-4] if d.endswith('.dll') else d, f))
    with open(out, 'w') as o:
        o.write('# API set, function: what real programs import through API sets (by name, from\n'
                '# their import tables; tools/apisetseen.py from tools/gapscan.py scans).\n'
                '# gen.py apisets forwards each one the set lacks to where this Windows or\n'
                '# VistaExt has it, when it has it.\n')
        for s, f in sorted(pairs):
            o.write('%s %s\n' % (s, f))
    print('%d pairs in %s' % (len(pairs), out))


if __name__ == '__main__':
    main()
