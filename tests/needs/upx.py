"""Makes a program that looks like one packed with UPX (LZMA): its own import table has the unpacker's few functions, the
real list is inside the packed data. It is only read, never run.
  upx.py <out.exe> <x64|x86> <how> <dll:function,function> ...     how: ok, torn (data damaged), wild (offsets nowhere)"""
import lzma, struct, sys, zlib
out, arch, how, libs = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4:]
w64 = arch == 'x64'; ptr = 8 if w64 else 4
def header(secs, imp, dirsize=40):
    opt = struct.pack('<HBBIIIII', 0x20b if w64 else 0x10b, 14, 0, 0, 0, 0, 0x2000, 0x1000)
    opt += struct.pack('<Q', 0x140000000) if w64 else struct.pack('<II', 0, 0x400000)
    opt += struct.pack('<IIHHHHHHIIIIHH', 0x1000, 0x200, 6, 0, 0, 0, 6, 0, 0, 0x4000, 0x400, 0, 2, 0)
    opt += struct.pack('<QQQQ' if w64 else '<IIII', 0x100000, 0x1000, 0x100000, 0x1000) + struct.pack('<II', 0, 16)
    opt += struct.pack('<IIII', 0, 0, imp, dirsize) + bytes(14 * 8)
    h = b'PE\0\0' + struct.pack('<HHIIIHH', 0x8664 if w64 else 0x14c, len(secs), 0, 0, 0, len(opt), 0x22) + opt
    for n, va, vs, raw, rs in secs: h += struct.pack('<8sIIIIIIHHI', n, vs, va, rs, raw, 0, 0, 0, 0, 0xE0000060)
    return h
IMP = 0x3000                                     # the section with the unpacker's own import table
names = [(l.split(':')[0], l.split(':')[1].split(',')) for l in libs]
body = bytearray(20 * 2); at = {}
def put(b):
    o = len(body); body.extend(b); return o
stub = ['LoadLibraryA', 'GetProcAddress']
for n in ['KERNEL32.DLL'] + [d for d, _ in names]: at[n] = put(n.encode() + b'\0')
hints = [put(b'\0\0' + s.encode() + b'\0') for s in stub]
while len(body) % 8: body.append(0)
thunk = put(b''.join(struct.pack('<Q' if w64 else '<I', IMP + h) for h in hints) + bytes(ptr))
struct.pack_into('<5I', body, 0, 0, 0, 0, IMP + at['KERNEL32.DLL'], IMP + thunk)
# what is packed: code, the import list, the program's own headers, where those are
plain = bytearray(b'\xcc' * 0x3000); ci = len(plain)
for d, fs in names:
    plain += struct.pack('<II', at[d] if how != 'wild' else 0x7fffff00, 0x2000)
    for f in fs:
        plain += b'\xff' + struct.pack('<H', int(f[1:])) if f[0] == '#' else b'\x01' + f.encode() + b'\0'
    plain += b'\0'
plain += struct.pack('<II', 0, 0)
skip = len(plain)
plain += header([(b'.text', 0x1000, 0x1000, 0, 0), (b'.rdata', 0x2000, 0x1000, 0, 0)], 0x2000, 200)
plain += struct.pack('<II', ci if how != 'wild' else 0xfffffff0, 0) + struct.pack('<I', skip)
packed = bytes([(3 << 3) | 2, 3]) + lzma.compress(bytes(plain), format=lzma.FORMAT_RAW,
    filters=[{'id': lzma.FILTER_LZMA1, 'dict_size': 1 << 20, 'lc': 3, 'lp': 0, 'pb': 2}])
if how == 'torn': packed = packed[:len(packed) // 2] + bytes(len(packed) - len(packed) // 2)
mark = b'UPX!' + bytes([13, 36 if w64 else 9, 14, 9]) + struct.pack('<5I', zlib.adler32(plain), zlib.adler32(packed),
    len(plain), len(packed), 0) + bytes(4)
raw = lambda n: (n + 0x1ff) & ~0x1ff
r1 = raw(len(packed)); r2 = raw(len(body))
h = header([(b'UPX0', 0x1000, 0x1000, 0x400, 0), (b'UPX1', 0x2000, 0x1000, 0x400, r1), (b'.rsrc', IMP, 0x1000, 0x400 + r1, r2)], IMP)
f = b'MZ' + bytes(58) + struct.pack('<I', 0x40) + h
f = f.ljust(0x400 - 32, b'\0') + mark + packed.ljust(r1, b'\0') + bytes(body).ljust(r2, b'\0')
open(out, 'wb').write(f)
