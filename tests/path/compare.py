#!/usr/bin/env python3
"""compare.py <windows8.txt.gz> <ours.txt>: PathCch* of src/kernelvx/path.c
against the recorded answers of Windows 8's kernelbase.dll (x64). Every
difference must be one of those path.c lists in its first comment."""
import collections, gzip, sys

real = gzip.open(sys.argv[1], 'rt').read().split('\n')
ours = open(sys.argv[2]).read().split('\n')
answers = {}
for line in real:
    f = line.split('|')
    if len(f) == 7: answers[tuple(f[:4])] = f[4:]


def kind(w, v):
    """why ours (v) may differ from Windows 8 (w); None: it may not"""
    fn, flags, path, more = w[:4]
    noflag = answers.get((fn, '00000000', path, more))
    if fn == 'Canonicalize-small': return 'no room for the final backslash'
    if fn == 'Canonicalize-fits' and w[4] == '8007007a' and v[4] == '00000000': return 'fits after shortening'
    if w[4] == '800700ce' and v[4] == '00000000': return 'fits after shortening'
    if flags == '00000001' and noflag == v[4:]: return '".." beyond the start with ALLOW_LONG_PATHS'
    if fn == 'RenameExtension-small' and w[4] == v[4] and v[5] == path: return 'extension does not fit'
    if 'Extension' in fn and w[4] == '80070057' and len(path) >= 260: return 'extension of a path over MAX_PATH'
    if fn.startswith('Alloc'):
        for fl in (flags, '00000000'):
            e = answers.get((fn[5:] + 'Ex', fl, path, more))
            if e and e[:2] == v[4:6]: return 'PathAlloc*: no room for the final backslash'
    return None


count, bad = collections.Counter(), 0
for w, v in zip(real, ours):
    if w == v: continue
    k = kind(w.split('|'), v.split('|'))
    if k: count[k] += 1; continue
    bad += 1
    if bad <= 20: print('  Windows 8: %s\n  VistaExt:  %s' % (w, v))
if len(real) != len(ours): print('  %d answers, wanted %d' % (len(ours), len(real))); bad += 1
print('%d calls, %d wrong, %d different on purpose' % (len(real) - 1, bad, sum(count.values())))
sys.exit(bad != 0)
