"""pecheck.py <file> <machine x64|x86> <version a.b.c.d>
Exit 0 when the file is a PE file of that machine type whose version resource
(VS_FIXEDFILEINFO) has that file version; otherwise print why and exit 1."""
import struct
import sys

path, machine, want = sys.argv[1:4]
try:
    d = open(path, 'rb').read()
except OSError as e:
    print('%s: %s' % (path, e.strerror))
    sys.exit(1)
e = struct.unpack_from('<I', d, 0x3C)[0] if len(d) > 0x40 else 0
if d[e:e + 4] != b'PE\0\0':
    print('%s: not a PE file' % path)
    sys.exit(1)
m = struct.unpack_from('<H', d, e + 4)[0]
if m != {'x64': 0x8664, 'x86': 0x14C}[machine]:
    print('%s: machine 0x%x, wanted %s' % (path, m, machine))
    sys.exit(1)
i = d.find(struct.pack('<I', 0xFEEF04BD))
if i < 0:
    print('%s: no version resource' % path)
    sys.exit(1)
ms, ls = struct.unpack_from('<II', d, i + 8)
got = '%d.%d.%d.%d' % (ms >> 16, ms & 0xFFFF, ls >> 16, ls & 0xFFFF)
if got != want:
    print('%s: version %s, wanted %s' % (path, got, want))
    sys.exit(1)
