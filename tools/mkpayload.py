"""Pack a folder onto the setup program: VistaExtSetup.exe = stub + entries
(u16 path length in UTF-16 units, UTF-16LE path, u32 size, data), an empty
entry, then the trailer b"VXPAYLD3" + u64 offset of the first entry + the
SHA-256 of everything before the trailer (setup refuses a damaged file).
A file identical to an earlier one (the six builds share most files) is
stored as size 0xFFFFFFFF + the earlier file's path (u16 length, UTF-16LE):
setup copies that one (src/setup/vxsetup.c).

    python3 tools/mkpayload.py <stub.exe> <folder> <out.exe>
"""
import hashlib, os, struct, sys

stub, folder, out = sys.argv[1:4]
data = open(stub, 'rb').read()
total_hash = hashlib.sha256()
with open(out, 'wb') as o:
    def write_chunk(chunk):
        o.write(chunk)
        total_hash.update(chunk)

    write_chunk(data)
    start = len(data)
    n = 0
    seen = {}
    unique = 0
    for root, dirs, files in os.walk(folder):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(root, f)
            rel = os.path.relpath(p, folder).replace('/', '\\')
            enc = rel.encode('utf-16-le')
            if len(enc) // 2 >= 260:
                sys.exit('path too long for setup (%d >= 260): %s' % (len(enc) // 2, rel))
            body = open(p, 'rb').read()
            if len(body) >= 0xFFFFFFFF:
                sys.exit('file too large (%d bytes): %s' % (len(body), rel))
            h = hashlib.sha256(body).digest()
            if h in seen:
                same = seen[h]
                write_chunk(struct.pack('<H', len(enc) // 2) + enc + struct.pack('<I', 0xFFFFFFFF) +
                            struct.pack('<H', len(same) // 2) + same)
            else:
                seen[h] = enc
                write_chunk(struct.pack('<H', len(enc) // 2) + enc + struct.pack('<I', len(body)) + body)
                unique += 1
            n += 1
    write_chunk(struct.pack('<H', 0))
    # SHA-256 of all before the trailer (the setup program itself and what is
    # packed onto it): setup checks it before it installs anything
    o.write(b'VXPAYLD3' + struct.pack('<Q', start) + total_hash.digest())
print('%s: %d files (%d stored, the rest copies), %.1f MB' % (out, n, unique, os.path.getsize(out) / 1e6))
