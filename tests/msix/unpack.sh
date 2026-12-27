#!/usr/bin/env bash
# The unpacker of msifix (src/msifix/zip.c) against python's: blocks of every kind, repeats of every distance, sizes round 64 KB.
# UNPACK_TIME=<file.msix>: also how long that one takes; ZIPC=<other zip.c> to compare two.
set -uo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/unpack; mkdir -p "$T"; fail=0
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
sed 's#"msix.h"#"../../src/msifix/msix.h"#' "${ZIPC:-src/msifix/zip.c}" > tests/msix/.zip.c; trap 'rm -f tests/msix/.zip.c' EXIT
clang --target=x86_64-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 -D_ACRTIMP= -D_ACRTIMP_ALT= \
    -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows tests/msix/unpack.c tests/msix/.zip.c src/common/inflate.c src/common/console.c \
    src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c -o "$T/unpack.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=mainCRTStartup \
    -Wl,--subsystem,console -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32 || exit 1
python3 -I - "$T/a.zip" "$T/want.txt" <<'P' || exit 1
import random, sys, zlib, zipfile
R = random.Random(7); out = []
def data(kind, n):
    if kind == 0: return R.randbytes(n)                                     # does not pack
    if kind == 1: return bytes([R.randrange(256)]) * n                      # one byte, repeated
    if kind == 2: p = R.randbytes(R.randrange(2, 300)); return (p * (n // len(p) + 1))[:n]
    b = bytearray(R.randbytes(64))                                          # repeats from everywhere in the last 32 KB
    while len(b) < n:
        if R.random() < .3: b += R.randbytes(R.randrange(1, 40))
        else:
            back = R.randrange(1, min(len(b), 32768) + 1); k = R.randrange(3, 600)
            for _ in range(k): b.append(b[-back])
    return bytes(b[:n])
with zipfile.ZipFile(sys.argv[1], 'w') as z:
    for i in range(160):
        n = R.choice([0, 1, 2, 5, 100, 32768, 65535, 65536, 65537, 131072, R.randrange(1, 400000)])
        d = data(i % 4, n); z.writestr(zipfile.ZipInfo(f'f{i}'), d, zipfile.ZIP_DEFLATED if i % 11 else zipfile.ZIP_STORED, R.choice([1, 6, 9]))
        out.append(f'f{i} {n} {zlib.crc32(d):08x} 0')
open(sys.argv[2], 'w').write('\n'.join(out) + '\n')
P
timeout 100 wine "$T/unpack.exe" "Z:$T/a.zip" 2>/dev/null | tr -d '\r' | grep '^f' > "$T/got.txt"
if cmp -s "$T/want.txt" "$T/got.txt"; then echo "PASS: 160 files of every kind are unpacked as python does"; else echo "FAIL: unpacked files differ"; diff "$T/want.txt" "$T/got.txt" | head -5; fail=1; fi
[ -z "${UNPACK_TIME:-}" ] || for i in 1 2; do timeout 300 wine "$T/unpack.exe" "Z:$(realpath "$UNPACK_TIME")" time 2>/dev/null; done
exit $fail
