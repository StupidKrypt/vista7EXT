"""Index of VistaExt's API-set copies, for vxload (src/vxload).

    python3 -I tools/apisetindex.py <build>/apisets <build>/apisets/vxapisets.idx

vxload needs, in every program VistaExt runs, the list of VistaExt's API-set
copies (for the API-set map on Windows 7 and 8) and each copy's export names
(an import goes to a copy only if it exports every function imported). Without
this file it lists System32 and opens and maps each copy it needs; with it, one
mapping answers both. Installed next to the copies (install.cmd, *.idx);
it carries VistaExt's marker, so install, the on/off switch and uninstall
treat it like VistaExt's DLLs.

Layout (little-endian):
  0   "VXAPIIDX", u32 version (1), u32 count
  16  "\\nVistaExt-owned-file\\n" padded to 24 bytes
  40  count x { u32 name_off, u32 name_len, u32 nexp, u32 exp_off }, sorted
      by name (bytes, the names lower case)
  ... names (ASCII, NUL-terminated), export tables (nexp u32 offsets of
      NUL-terminated ASCII names, sorted by bytes), the strings
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from peexp import PE   # noqa: E402

MARK = b'\nVistaExt-owned-file\n'


def main(src, out):
    copies = []
    for f in sorted(os.listdir(src)):
        n = f.lower()
        if not n.endswith('.dll') or not n.startswith(('vxs-', 'vxe-')):
            continue
        names = sorted(k.encode('ascii') for k in (PE(os.path.join(src, f)).exports() or {}))
        copies.append((n.encode('ascii'), names))
    copies.sort(key=lambda c: c[0])
    head = b'VXAPIIDX' + struct.pack('<II', 1, len(copies)) + MARK.ljust(24, b'\0')
    table_at = len(head)
    blob = bytearray()
    base = table_at + 16 * len(copies)
    entries = []
    for name, exps in copies:
        noff = base + len(blob)
        blob += name + b'\0'
        while len(blob) % 4:
            blob += b'\0'
        toff = base + len(blob)
        blob += b'\0' * (4 * len(exps))
        offs = []
        for e in exps:
            offs.append(base + len(blob))
            blob += e + b'\0'
        struct.pack_into('<%dI' % len(exps), blob, toff - base, *offs)
        while len(blob) % 4:
            blob += b'\0'
        entries.append(struct.pack('<IIII', noff, len(name), len(exps), toff))
    data = head + b''.join(entries) + bytes(blob)
    with open(out, 'wb') as o:
        o.write(data)
    print('%s: %d copies, %d bytes' % (out, len(copies), len(data)))


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
