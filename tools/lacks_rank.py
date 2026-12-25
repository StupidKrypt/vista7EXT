#!/usr/bin/env python3
"""One list of what VistaExt lacks, for every Windows, ranked by how many real programs use it.

    python3 -I tools/lacks_rank.py <out.md> <out.csv> <uses.json> <imports.json> vista=<lacks.csv> 7=<lacks.csv> 8=<...> 8.1=<...>

lacks.csv: made by "vxctl lacks" on that Windows, with VistaExt installed. uses.json:
{function: [programs whose files import it or have its name written in them]}.
imports.json: {function: {program: "start" (a file of it does not load without) or "needed" (loaded when needed)}}.
"""
import collections
import csv
import json
import sys

md, table, uses, imports, *lists = sys.argv[1:]
uses = json.load(open(uses))
imports = json.load(open(imports))
blocks = lambda n: sorted(a for a, h in imports.get(n, {}).items() if h == 'start')
order = [a.split('=', 1)[0] for a in lists]
info, lacks = {}, collections.defaultdict(list)
for a in lists:
    v, path = a.split('=', 1)
    for r in csv.DictReader(open(path, encoding='utf-8-sig', newline='')):
        info[r['function']] = r
        lacks[r['function']].append(v)
rows = sorted(info, key=lambda n: (-len(blocks(n)), -len(uses.get(n, [])), info[n]['DLL'], n))
newer = [n for n in rows if info[n]['first Windows']]
old = [n for n in rows if not info[n]['first Windows']]
with open(table, 'w', encoding='utf-8-sig', newline='') as f:
    w = csv.writer(f)
    w.writerow(['function', 'DLL', 'first Windows', 'missing on', 'programs that use it', 'a file does not load without it in', 'what for', 'description', 'which programs'])
    for n in rows:
        r = info[n]
        w.writerow([n, r['DLL'], r['first Windows'], ', '.join(lacks[n]), len(uses.get(n, [])), ', '.join(blocks(n)), r['what for'], r['description'], ', '.join(uses.get(n, []))])


def cell(s):
    return s.replace('|', '\\|')


with open(md, 'w', encoding='utf-8') as f:
    p = lambda *a: print(*a, file=f)
    p('# What VistaExt lacks\n')
    p('Functions of newer Windows that are missing with VistaExt installed, measured on real Windows with `vxctl lacks`, '
      'and in how many of the sample programs their name is found. Most programs ask for such a function by name and go on without it.\n')
    p('| Windows | missing, from newer Windows | missing, first Windows not documented |\n|---|---|---|')
    for v in order:
        p('| %s | %d | %d |' % (v, sum(v in lacks[n] for n in newer), sum(v in lacks[n] for n in old)))
    p('\n## A file of a program does not load without it\n\n| Function | DLL | Since | Missing on | Programs |\n|---|---|---|---|---|')
    for n in rows:
        if blocks(n):
            r = info[n]
            p('| `%s` | %s | %s | %s | %s |' % (n, r['DLL'], r['first Windows'] or '?', ', '.join(lacks[n]), ', '.join(blocks(n))))
    p('\n## Used by the sample programs\n\n| Programs | Function | DLL | Since | Missing on | What for |\n|---|---|---|---|---|---|')
    for n in newer + old:
        if uses.get(n):
            r = info[n]
            p('| %d | `%s` | %s | %s | %s | %s |' % (len(uses[n]), n, r['DLL'], r['first Windows'] or '?', ', '.join(lacks[n]), cell(r['what for'])))
    p('\n## By feature: from newer Windows, all of them\n')
    by = collections.defaultdict(list)
    for n in newer:
        by[info[n]['what for']].append(n)
    for a in sorted(by, key=lambda a: -len(by[a])):
        p('- **%s** (%d): %s' % (a, len(by[a]), ', '.join('`%s`' % n for n in sorted(by[a]))))
    p('\nFunction data: [MicrosoftDocs/sdk-api](https://github.com/MicrosoftDocs/sdk-api), (c) Microsoft Corporation, '
      '[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).')
print(len(newer), 'from newer Windows;', len(old), 'undated;', sum(bool(uses.get(n)) for n in newer), 'and', sum(bool(uses.get(n)) for n in old), 'used by a program')
