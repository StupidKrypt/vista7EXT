# make.py <folder>: made-up NSIS installers (a small program, then the header with its strings, then the files)
import struct, sys, zlib, os, lzma
sys.path.insert(0, 'tools')
def exe():
    pe = bytearray(0x400); pe[0:2] = b'MZ'; struct.pack_into('<I', pe, 0x3c, 0x80)
    pe[0x80:0x84] = b'PE\0\0'; struct.pack_into('<HHIIIHH', pe, 0x84, 0x14c, 1, 0, 0, 0, 0xe0, 0x102)
    struct.pack_into('<H', pe, 0x98, 0x10b)
    struct.pack_into('<IIII', pe, 0x98 + 16, 0x1000, 0x1000, 0x1000, 0x400000); struct.pack_into('<II', pe, 0x98 + 32, 0x1000, 0x200)
    struct.pack_into('<HHHHHH', pe, 0x98 + 40, 4, 0, 0, 0, 4, 0); struct.pack_into('<II', pe, 0x98 + 56, 0x2000, 0x400)
    struct.pack_into('<H', pe, 0x98 + 68, 2); struct.pack_into('<I', pe, 0x98 + 92, 16)
    s = 0x98 + 0xe0; pe[s:s + 5] = b'.text'; struct.pack_into('<IIII', pe, s + 8, 0x200, 0x1000, 0x200, 0x200); struct.pack_into('<I', pe, s + 36, 0x60000020)
    return bytes(pe)
def lz(d, end=True):     # as NSIS writes it: the settings, the dictionary's size, the data
    c = lzma.LZMACompressor(format=lzma.FORMAT_RAW, filters=[{'id': lzma.FILTER_LZMA1, 'dict_size': 1 << 23, 'lc': 3, 'lp': 0, 'pb': 2}])
    return b'\x5d\0\0\x80\0' + c.compress(d) + c.flush()
def raw(d): c = zlib.compressobj(9, zlib.DEFLATED, -15); return c.compress(d) + c.flush()
def unpacks(p):
    try: zlib.decompress(bytes(p), -15); return True
    except zlib.error: return False
def nsis(words, electron=True, how='deflate', size=None, cut=None, before=0, wide=True):
    strs = b''.join(((w + '\0').encode('utf-16le' if wide else 'latin1')) for w in ['$PLUGINSDIR', 'ProgramFilesDir'] + words + ['Installing'])
    h = os.urandom(300) + strs + bytes(4000)
    if how == 'deflate': p = raw(h); first = struct.pack('<I', len(p) | 1 << 31) + p
    elif how == 'plain': first = struct.pack('<I', len(h)) + h
    elif how == 'lzma': p = lz(h); first = struct.pack('<I', len(p) | 1 << 31) + p
    elif how in ('whole', 'filter', 'torn'):
        first = lz(struct.pack('<I', len(h)) + h + os.urandom(50000))
        if how == 'filter': first = b'\1' + first
        if how == 'torn': first = first[:900]
    elif how == 'solid': first = b'\x5d\0\0\x80\0' + os.urandom(len(h) // 2)
    elif how == 'damaged':
        p = bytearray(raw(h)); p[len(p) // 2] ^= 0x55; p[40] ^= 0xff; first = struct.pack('<I', len(p) | 1 << 31) + bytes(p)
        if unpacks(p): return nsis(words, electron, how, size, cut, before, wide)      # (one in four: only other letters)
    elif how == 'liar': p = raw(h); first = struct.pack('<I', 0xfffffff0) + p
    files = b''
    for f in ([b'MZ' + os.urandom(3000)] + ([b"7z\xbc\xaf\x27\x1c" + os.urandom(20000)] if electron else [os.urandom(20000)])):
        files += struct.pack('<I', len(f)) + f
    body = first + files
    d = exe() + bytes(before) + struct.pack('<I', 0) + b'\xef\xbe\xad\xdeNullsoftInst' + struct.pack('<II', size if size is not None else len(h), 28 + len(body)) + body
    return d[:cut] if cut else d
def bundle(words, where=0, comp=1, damage=False, cut=0, mark=b'.wixburn', files=2):
    # a WiX bundle: a program with a section that says where its cabinet lies; the text comes after <where> bytes
    body = (os.urandom(3000) + bytes(29000) + b'<String>something of the bundle</String>' * 400)
    body = (body * 9)[:where] + words.encode('latin1') + b'\0' * 9 + os.urandom(2000)
    blocks, back = b'', b''
    parts = [body[i:i + 32768] for i in range(0, len(body), 32768)]
    for part in parts:
        c = zlib.compressobj(9, zlib.DEFLATED, -15, 9, zlib.Z_DEFAULT_STRATEGY, back) if back else zlib.compressobj(9, zlib.DEFLATED, -15)
        z = b'CK' + c.compress(part) + c.flush(); back = part
        if damage: z = z[:8] + bytes([z[8] ^ 0xff]) + z[9:30]
        blocks += struct.pack('<IHH', 0, len(z), len(part)) + z
    head = struct.pack('<IIH', len(body), 0, 0) + bytes(6) + b'0\0'
    first = 36 + 8 + len(head)
    cab = b'MSCF' + struct.pack('<IIIIIBBHHHHH', 0, first + len(blocks), 0, 44, 0, 3, 1, 1, 1, 0, 0, 0) + struct.pack('<IHH', first, len(parts), comp) + head + blocks
    d = bytearray(exe() + bytes(0x200)); struct.pack_into('<H', d, 0x86, 2)
    n = 0x98 + 0xe0 + 40; d[n:n + 8] = mark; struct.pack_into('<IIII', d, n + 8, 0x40, 0x2000, 0x200, 0x400)
    struct.pack_into('<I', d, 0x98 + 56, 0x3000)
    struct.pack_into('<IIIIIIII', d, 0x400, 0xf14300, 2, 0, 0, 0, 0, len(d), 0)
    d = bytes(d) + cab
    return d[:len(d) - cut] if cut else d
def inno(need, kind=1, damage=False, cut=None, before=(7, 0, 0, 0), table=True):
    # an Inno Setup installer: the table in the program says where the header is; its texts, how many of each thing, then
    # two Windows versions: the oldest it takes, and the one it no longer takes (each: 9x, NT, service pack)
    h = b''.join(struct.pack('<I', len(t) * 2) + t.encode('utf-16le') for t in ['Program', 'Program 1.0', 'Someone', TEXT[:20000]])
    h += struct.pack('<17I', 1, 0, 0, 0, 0, 0, 0, 40, *before, 0, 3, 0, 1, 0) + struct.pack('<IHBBHIIH', 0, need[2], need[1], need[0], 0, 0, 0, 0)
    h += struct.pack('<IIII', 0x64, 0, 1, 0) + os.urandom(20000)
    p = lz(h)
    if damage: p = p[:300] + bytes(len(p) - 300)
    parts = b''.join(struct.pack('<I', zlib.crc32(p[i:i + 4096])) + p[i:i + 4096] for i in range(0, len(p), 4096))
    size = struct.pack('<Q' if kind == 3 else '<I', len(parts))
    head = b'Inno Setup Setup Data (6.%d.0)'.ljust(64, b'\0') % (4 if kind == 1 else 5)
    if kind > 1: head += os.urandom(4) + b'\0' + bytes(16) + struct.pack('<I', 220000) + bytes(28)         # (what is encrypted, how)
    head += struct.pack('<I', zlib.crc32(size + b'\1')) + size + b'\1' + parts
    d = bytearray(exe()); at = 0x400 + 5000
    t = b'rDlPtS\xcd\xe6\xd7\x7b\x0b\x2a'
    if kind == 1: t += struct.pack('<8I', 1, at + len(head), 0x400, 5000, 0, at, at + len(head), 0)
    else: t += struct.pack('<IQQIIQQI', 2, at + len(head), 0x400, 5000, 0, at, at + len(head), 0)
    if table: d[0x200:0x200 + len(t)] = t
    d = bytes(d) + os.urandom(5000) + head + os.urandom(3000)
    return d[:cut] if cut else d
TEXT = ' '.join('%d and %s, again and again' % (i * i % 977, 'abcdefgh'[i % 7:]) for i in range(3000))      # (long: repeated pieces, near and far)
OLD = 'Windows 8.1 or later is required to continue installation'
W7, W10 = 'Windows 7 and above is required', 'Windows 10 and above is required'
F = {
    'electron7.exe': nsis([W7]), 'electron10.exe': nsis([W10]), 'electron8.exe': nsis(['Windows 8 and above is required']),
    'plain10.exe': nsis([W10], how='plain'), 'other10.exe': nsis(['This program requires Windows 10 or later'], electron=False),
    'other7.exe': nsis(['The sidebar gadget requires Windows 7 or later'], electron=False),
    'signal.exe': nsis(['Signal Desktop no longer works on this computer. To use Signal Desktop again, update your computer\u2019s version of Windows.']),
    'signalno.exe': nsis(['Signal Desktop no longer works on this computer. Update your version of Windows.'], electron=False),
    'versions.exe': nsis(['Your version of Windows: ', 'The old version of Windows Defender']),
    'ansi10.exe': nsis([W10], wide=False), 'far10.exe': nsis([W10], before=0x8000),
    'nothing.exe': nsis(['Windows 10', 'is required']), 'solid.exe': nsis([W10], how='solid'), 'damaged.exe': nsis([W10], how='damaged'),
    'lzma10.exe': nsis([W10], how='lzma'), 'whole10.exe': nsis([TEXT, W10], electron=False, how='whole'), 'filter10.exe': nsis([W10], electron=False, how='filter'),
    'remark.exe': nsis([TEXT, 'Disable the path length limit (260 characters, requires Windows 10 1607 or later)'], electron=False, how='whole'),
    'after.exe': nsis(['This installer requires at least Windows 10 (1809) / Windows Server 2019.'], electron=False, how='whole'),
    'inno10.exe': inno((10, 0, 18362)), 'inno65.exe': inno((10, 0, 18362), kind=2), 'inno67.exe': inno((10, 0, 0), kind=3),
    'innosix.exe': inno((10, 0, 0), before=(0, 0, 6, 0)), 'inno5.exe': inno((5, 1, 0)), 'innobad.exe': inno((10, 0, 0), damage=True),
    'innocut.exe': inno((10, 0, 0), cut=0x400 + 5000 + 90), 'innonone.exe': inno((10, 0, 0), table=False), 'inno8.exe': inno((6, 2, 0)),
    'whole7.exe': nsis([W7], electron=False, how='whole'), 'torn.exe': nsis([TEXT, W10], electron=False, how='torn'),
    'liar.exe': nsis([W10], how='liar'), 'huge.exe': nsis([W10], size=0xffffffff), 'small.exe': nsis([W10], size=5),
    'cut.exe': nsis([W10], cut=0x400 + 100), 'cuthead.exe': nsis([W10], cut=0x400 + 20), 'program.exe': exe(),
    'burn8.exe': bundle(OLD), 'burnfar.exe': bundle(OLD, where=200000), 'burn10.exe': bundle('At least Windows 10 is required'),
    'burnno.exe': bundle('Detected Windows 10 or later'), 'burnlzx.exe': bundle(OLD, comp=0x1503), 'burnbad.exe': bundle(OLD, damage=True),
    'burncut.exe': bundle(OLD, where=100000, cut=20000), 'burnless.exe': bundle(OLD, mark=b'.wixless'),
}
for n, d in F.items(): open(os.path.join(sys.argv[1], n), 'wb').write(d)
