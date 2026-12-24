#!/usr/bin/env python3
"""A companion marked VX_FEW (src/common/companions.h) gets a program's imports
and GetProcAddress lookups only for the names in VX_FEW_ADDED. Every name it
has that this Windows' own DLL lacks must therefore be listed there: otherwise
VistaExt has the function and still never sends a program to it.

    tools/fewcheck.py [os ...]      (vista win7 win8; default: those built)
Exit 1 on a name that is missing from the list."""
import os, re, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from peexp import PE
import gen

def lists(vxos):
    src = '#include "src/common/companions.h"\nFEWLIST VX_COMPANIONS_FEW\nADDED VX_FEW_ADDED\n'
    pre = subprocess.run(['clang', '-E', '-P', '-DVX_OS=%d' % vxos, '-x', 'c', '-'], input=src, cwd=ROOT,
                         capture_output=True, text=True, check=True).stdout.splitlines()
    few = next(l for l in pre if l.startswith('FEWLIST'))
    added = next(l for l in pre if l.startswith('ADDED'))
    # (VX_FEW is a number once preprocessed: any third argument but 0)
    pairs = [(o, c) for o, c, f in re.findall(r'VX_COMPANION\((\w+), (\w+), (\w+)\)', few) if f != '0']
    return pairs, set(re.findall(r'"(\w+)"', added))

def main():
    oses = sys.argv[1:] or [o for o in ('vista', 'win7', 'win8') if os.path.isdir(os.path.join(ROOT, 'out', o + '-x64'))]
    bad = 0
    for os_ in oses:
        pairs, added = lists({'vista': 600, 'win7': 601, 'win8': 602}[os_])
        if not pairs:
            print('fewcheck: no VX_FEW companions read for %s (companions.h changed?)' % os_)
            return 1
        for arch, bits in (('x86', '32'), ('x64', '64')):
            for orig, comp in pairs:
                p = os.path.join(ROOT, 'out', '%s-%s' % (os_, arch), comp + '.dll')
                if not os.path.exists(p):
                    continue
                real = set()
                for dll in (*gen.MULTI[comp], 'sechost') if comp in gen.MULTI else (orig,):
                    real |= gen.real_exports(dll, '%s-%s' % (os_ if dll != 'sechost' else 'win7', bits)) or set()
                miss = sorted(n for n in set(PE(p).exports()) - real - added if not n.startswith(('Dll', '_')))
                if miss:
                    bad += 1
                    print('fewcheck: %s-%s %s.dll -> %s.dll has, but VX_FEW_ADDED lacks: %s' % (os_, arch, orig, comp, ' '.join(miss)))
    return 1 if bad else 0

if __name__ == '__main__':
    sys.exit(main())
