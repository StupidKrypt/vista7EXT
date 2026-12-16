"""Read the API-set schema of a Windows installation (apisetschema.dll,
section .apiset): which api-ms-win-* / ext-ms-win-* names exist on it and
which DLL each one goes to.

    python3 tools/apiset.py <System32>/apisetschema.dll [name]

Formats (no Microsoft documentation exists; layouts as described by Geoff
Chappell's "API Set Schema" study and used by Wine/ReactOS loaders):
  version 2 (Windows 7): ULONG Version, Count; then Count entries
      {NameOffset, NameLength, DataOffset}; names are UTF-16 without the
      "api-" prefix and ".dll"; data {Count; {NameOffset, NameLength,
      ValueOffset, ValueLength}...} (value = host DLL, empty = none)
  Windows 8 RTM (build 9200) uses version 2 too (checked in its
  apisetschema.dll: 356 sets, api- and ext- sets both without the prefix);
  an earlier note here said 4 - that was not checked against a real file.
  version 4 (Windows 8.1, per Geoff Chappell; checked against 8.1's own file
  on 2026-12-11: names without prefix, entry flag 2 = ext-): ULONG Version, Size, Flags, Count; entries
      {Flags, NameOffset, NameLength, AliasOffset, AliasLength, DataOffset};
      data {Flags, Count; {Flags, NameOffset, NameLength, ValueOffset,
      ValueLength}...}
Vista has no schema: none of these names exist there.
Returns {name in lower case without ".dll" (e.g. "api-ms-win-core-synch-l1-2-0"): host dll or ""}.
"""
import struct
import sys


def section(path, want=b'.apiset'):
    d = open(path, 'rb').read()
    e = struct.unpack_from('<I', d, 0x3C)[0]
    nsec = struct.unpack_from('<H', d, e + 6)[0]
    optsz = struct.unpack_from('<H', d, e + 20)[0]
    s = e + 24 + optsz
    for i in range(nsec):
        h = s + 40 * i
        if d[h:h + 8].rstrip(b'\0') == want:
            vs, va, rs, raw = struct.unpack_from('<IIII', d, h + 8)
            return d[raw:raw + max(vs, rs)]
    raise ValueError('%s: no %s section' % (path, want))


def u16(d, off, ln):
    return d[off:off + ln].decode('utf-16-le')


def _pick_default_host_v2(d, do):
    vc = struct.unpack_from('<I', d, do)[0]
    host = ''
    for j in range(vc):
        _, nl, vo, vl = struct.unpack_from('<IIII', d, do + 4 + 16 * j)
        if nl == 0 and vl:
            return u16(d, vo, vl).lower()
        if not host and vl:
            host = u16(d, vo, vl).lower()
    return host


def _pick_default_host_v4_v6(d, do, start, stride):
    vc = struct.unpack_from('<I', d, do + start)[0]
    host = ''
    for j in range(vc):
        _, _, nl, vo, vl = struct.unpack_from('<IIIII', d, do + start + 4 + stride * j)
        if nl == 0 and vl:
            return u16(d, vo, vl).lower()
        if not host and vl:
            host = u16(d, vo, vl).lower()
    return host


def schema(path):
    d = section(path)
    ver = struct.unpack_from('<I', d, 0)[0]
    out = {}
    if ver == 2:
        count = struct.unpack_from('<I', d, 4)[0]
        for i in range(count):
            no, nl, do = struct.unpack_from('<III', d, 8 + 12 * i)
            name = u16(d, no, nl).lower()
            if not name.startswith(('api-', 'ext-')):
                name = 'api-' + name
            out[name] = _pick_default_host_v2(d, do)
    elif ver == 4:
        count = struct.unpack_from('<I', d, 12)[0]
        for i in range(count):
            fl, no, nl, _, _, do = struct.unpack_from('<IIIIII', d, 16 + 24 * i)
            name = u16(d, no, nl).lower()
            if not name.startswith(('api-', 'ext-')):
                name = ('ext-' if fl & 2 else 'api-') + name      # flag 2: an ext- set
            out[name] = _pick_default_host_v4_v6(d, do, 4, 20)
    elif ver == 6:
        count, entry_off = struct.unpack_from('<II', d, 12)
        for i in range(count):
            _, no, nl, _, vo, vc = struct.unpack_from('<IIIIII', d, entry_off + 24 * i)
            name = u16(d, no, nl).lower()
            if not name.startswith(('api-', 'ext-')):
                name = 'api-' + name
            host = ''
            for j in range(vc):
                _, _, anl, avo, avl = struct.unpack_from('<IIIII', d, vo + 20 * j)
                if anl == 0 and avl:
                    host = u16(d, avo, avl).lower()
                    break
                if not host and avl:
                    host = u16(d, avo, avl).lower()
            out[name] = host
    else:
        raise ValueError('%s: schema version %d not handled' % (path, ver))
    return out


def lookup(sch, dll):
    """host for an imported api-set name ("api-ms-win-core-synch-l1-2-0.dll"),
    None if this Windows has no such set. Windows matches the name without its
    last "-N" (the minor version) up to the version the schema has."""
    n = dll.lower()
    if n.endswith('.dll'):
        n = n[:-4]
    if n in sch:
        return sch[n]
    # v2 schema (Win8 RTM) omits the api-/ext- prefix so ext- entries are stored as api-
    if n.startswith('ext-') and not any(k.startswith('ext-') for k in sch):
        alt = 'api-' + n[4:]
        if alt in sch:
            return sch[alt]
        n = alt
    base, sep, minor = n.rpartition('-')
    if sep and minor.isdigit():
        want = int(minor)
        prefix = base + '-'
        best = None
        best_ver = -1
        for k in sch:
            if k.startswith(prefix):
                tail = k[len(prefix):]
                if tail.isdigit() and int(tail) >= want and int(tail) > best_ver:
                    best_ver = int(tail)
                    best = sch[k]
        if best is not None:
            return best
    return None


if __name__ == '__main__':
    s = schema(sys.argv[1])
    if len(sys.argv) > 2:
        print(lookup(s, sys.argv[2]))
    else:
        for k in sorted(s):
            print(k, s[k])
        print(len(s), 'sets', file=sys.stderr)
