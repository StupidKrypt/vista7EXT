#!/usr/bin/env python3
"""Which of VistaExt's functions replace one that this Windows has itself?
Each of those must be on purpose. Usage: tools/overlaps.py [out] (after build.sh)"""
import glob, importlib.util, os, re, sys
here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('gen', os.path.join(here, 'gen.py'))
gen = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gen)
out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, '..', 'out')
for os_ in ('vista', 'win7', 'win8'):
    for arch, bits in (('x64', '64'), ('x86', '32')):
        for d in sorted(glob.glob('%s/obj/%s-%s/*.def' % (out, os_, arch))):
            comp = os.path.basename(d)[:-4]
            base = gen.BASE.get(comp)
            if not base:
                continue
            own = {m.group(1) for l in open(d) if (m := re.match(r'\s+(\w+)=vx[c]?_', l))}
            both = sorted(own & gen.real_exports(base, '%s-%s' % (os_, bits)))
            if both:
                print('%s-%s %s: %s' % (os_, arch, comp, ' '.join(both)))
