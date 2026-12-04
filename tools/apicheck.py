"""Does every VistaExt file load on the Windows it is built for?

    python3 -I tools/apicheck.py [--all]

For each build out/<os>-<arch> (vista, win7, win8; x86, x64) and each copy
of that Windows' system folders in out/apps/sys (<os>x64: bare, and
<os>x64-deps: with the updates the VM tests install, KB2533623 and the C
runtime), every .exe and .dll of the build is checked the way the loader
resolves it:
  - static imports: each DLL must be found (Windows' system folder, or
    VistaExt's own files, which install next to Windows' in System32) and
    each function must resolve, following forwarders and, on 7 and 8, the
    API-set schema. A missing one means the file does not load at all.
  - delay imports: reported apart (the code may check before calling).
  - export forwarders of VistaExt's DLLs: each must resolve too; a
    forwarder to a function Windows lacks breaks every program importing it.
32-bit builds are checked against SysWOW64 (the 32-bit DLLs of 64-bit
Windows; 32-bit Windows' own System32 has the same exports, not checked
here). Windows 8 is checked as 8 (RTM); 8.1 is not available here.
Exit 1 if a static import or a forwarder does not resolve.

    python3 -I tools/apicheck.py --fixes

writes third_party/forward-fixes/<os>-<arch>.txt: each forwarder of a
VistaExt DLL that does not resolve on that Windows (bare, without updates),
with what tools/gen.py exports instead: for a function of an API set that
Windows' own schema resolves, Windows' own host ("kernelbase.IsCharBlankW"
- a program VistaExt runs then gets exactly what it gets without VistaExt);
otherwise nothing ("-"): VistaExt then does not claim the function, so vxload
and vxpatch leave that import to Windows. Added to what is in the file.
Rebuild afterwards.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from peexp import PE           # noqa: E402
import apiset                  # noqa: E402
import gen                     # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SYS = os.path.join(ROOT, 'out', 'apps', 'sys')
TARGETS = [('vista', ['vista64', 'vista64-deps']), ('win7', ['win7x64', 'win7x64-deps']), ('win8', ['win8x64'])]


class View:
    def __init__(self, sysname, bits, os_):
        base = os.path.join(SYS, sysname, 'Windows')
        self.dir = os.path.join(base, 'System32' if bits == 64 else 'SysWOW64')
        self.files = {f.lower(): os.path.join(self.dir, f) for f in os.listdir(self.dir)}
        sch = os.path.join(base, 'System32', 'apisetschema.dll')
        self.schema = apiset.schema(sch) if os_ != 'vista' and os.path.exists(sch) else {}
        self.cache = {}

    def exports(self, path):
        if path not in self.cache:
            try:
                self.cache[path] = PE(path).exports()
            except Exception:
                self.cache[path] = None
        return self.cache[path]


def resolve(view, own, dll, func, depth=0):
    """None if it resolves, else a reason"""
    d = dll.lower()
    if '.' not in d:
        d += '.dll'
    path = None
    if d.startswith(('api-', 'ext-')) and view.schema:
        h = apiset.lookup(view.schema, d)
        if h:
            path = view.files.get(h.lower())
    if not path:
        path = own.get(d) or view.files.get(d)
    if not path:
        return 'no %s' % d
    if func is None or func.startswith('#'):
        return None
    ex = view.exports(path)
    if ex is None:
        return 'cannot read %s' % d
    if func not in ex:
        return '%s lacks %s' % (d, func)
    fwd = ex[func]
    if fwd and '.' in fwd and depth < 8:
        fd, ff = fwd.rsplit('.', 1)
        if ff.startswith('#'):
            return None
        r = resolve(view, own, fd, ff, depth + 1)
        if r:
            return 'forwarded to %s: %s' % (fwd, r)
    return None


ARCHS = {'x86': 'i686', 'x64': 'x86_64'}
FIXDIR = os.path.join(ROOT, 'third_party', 'forward-fixes')


def write_fixes():
    """one pass over the bare system copies; see the module comment"""
    os.makedirs(FIXDIR, exist_ok=True)
    for os_, sysnames in TARGETS:
        for arch, bits in (('x86', 32), ('x64', 64)):
            build = os.path.join(ROOT, 'out', '%s-%s' % (os_, arch))
            if not os.path.isdir(build):
                continue
            own = {}
            files = []
            for dp, dns, fs in os.walk(build):
                dns[:] = [d for d in dns if d != 'vxapi']          # the stale 1.2 folder
                for f in fs:
                    if f.lower().endswith('.dll'):
                        own.setdefault(f.lower(), os.path.join(dp, f))
                        files.append(os.path.join(dp, f))
            view = View(sysnames[0], bits, os_)
            others = [View(sn, bits, os_) for sn in sysnames[1:]]
            lines = []
            sets = gen.sets_of(ARCHS[arch])
            for p in sorted(files):
                fn = os.path.basename(p).lower()
                try:
                    exps = PE(p).exports() or {}
                except Exception:
                    continue
                for name, target in sorted(exps.items()):
                    if not target or '.' not in target:
                        continue
                    fd, ff = target.rsplit('.', 1)
                    if ff.startswith('#') or resolve(view, own, fd, ff) is None:
                        continue
                    # only what no copy of this Windows has: a name an update
                    # adds (the updated copy) must stay for updated PCs
                    if any(resolve(v, own, fd, ff) is None for v in others):
                        continue
                    new = '-'
                    if fn == 'vxapi.dll' and view.schema:
                        for setname in sets.get(name, ()):
                            host = apiset.lookup(view.schema, setname)
                            if host and resolve(view, {}, setname, name) is None:
                                new = '%s.%s' % (os.path.splitext(host)[0], name)
                                break
                    lines.append('%s %s %s' % (fn, name, new))
            out = os.path.join(FIXDIR, '%s-%s.txt' % (os_, arch))
            # what was found before stays: the build already leaves that out, so
            # it does not show up again (delete the file to start afresh)
            if os.path.exists(out):
                lines += [l.strip() for l in open(out) if l.split() and l[0] != '#' and l.split()[0] in own]
            lines = sorted(set(lines))
            with open(out, 'w') as o:
                o.write('# tools/apicheck.py --fixes (from %s): <file> <export> <new forward target, or - to leave it out>\n'
                        % sysnames[0])
                o.write(''.join(l + '\n' for l in lines))
            print('%s: %d forwarder fix(es)' % (out, len(lines)))
    return 0


def main():
    if '--fixes' in sys.argv:
        return write_fixes()
    show_all = '--all' in sys.argv
    bad = 0
    for os_, sysnames in TARGETS:
        for arch, bits in (('x86', 32), ('x64', 64)):
            build = os.path.join(ROOT, 'out', '%s-%s' % (os_, arch))
            if not os.path.isdir(build):
                continue
            own = {}
            files = []
            for dp, dns, fs in os.walk(build):
                dns[:] = [d for d in dns if d != 'vxapi']          # the stale 1.2 folder
                for f in fs:
                    if f.lower().endswith(('.dll', '.exe')):
                        own.setdefault(f.lower(), os.path.join(dp, f))
                        files.append(os.path.join(dp, f))
            for sysname in sysnames:
                view = View(sysname, bits, os_)
                static, delay, fwd = [], [], []
                for p in files:
                    try:
                        pe = PE(p)
                    except Exception:
                        continue
                    rel = os.path.relpath(p, build)
                    for dll, names in pe.imports():
                        for n in names or [None]:
                            r = resolve(view, own, dll, n)
                            if r:
                                static.append('%s: %s!%s (%s)' % (rel, dll, n, r))
                    for dll, names in pe.delay_imports():
                        for n in names or [None]:
                            r = resolve(view, own, dll, n)
                            if r:
                                delay.append('%s: %s!%s (%s)' % (rel, dll, n, r))
                    if p.lower().endswith('.dll'):
                        for name, target in (pe.exports() or {}).items():
                            if target and '.' in target:
                                fd, ff = target.rsplit('.', 1)
                                if ff.startswith('#'):
                                    continue
                                r = resolve(view, own, fd, ff)
                                if r:
                                    fwd.append('%s: %s -> %s (%s)' % (rel, name, target, r))
                print('== %s-%s on %s: %d static, %d forwarder problem(s); %d delay import(s) Windows lacks'
                      % (os_, arch, sysname, len(static), len(fwd), len(delay)))
                for line in static + fwd:
                    print('   STATIC/FWD ' + line)
                for line in (delay if show_all else delay[:15]):
                    print('   delay ' + line)
                if not show_all and len(delay) > 15:
                    print('   ... (%d more delay imports; --all lists them)' % (len(delay) - 15))
                bad += len(static) + len(fwd)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
