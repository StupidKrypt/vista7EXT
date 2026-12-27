#!/usr/bin/env bash
# Fonts a program adds itself, whose name VistaExt had given another font before (gdivx.c). Needs python's fontTools.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/gdifont; fail=0
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rm -rf "$T"; mkdir -p "$T"; F=$(find /usr/share/fonts -iname 'LiberationMono-Regular.ttf' | head -1)
python3 -c 'import fontTools' 2>/dev/null && [ -n "$F" ] || { echo "SKIP: no fontTools or Liberation Mono"; exit 0; }
python3 - "$F" "$T/c.ttf" <<'P' || exit 1
import sys
from fontTools.ttLib import TTFont
f = TTFont(sys.argv[1])
for n in f['name'].names:
    if n.nameID in (1, 4, 16): n.string = 'Cascadia Code'
    if n.nameID == 6: n.string = 'CascadiaCode'
f.save(sys.argv[2])
P
wineboot -i >/dev/null 2>&1
for a in x64:x86_64:x86_64 x86:i686:i386; do IFS=: read arch t w <<<"$a"; mkdir -p "$T/$arch"
    clang --target=$t-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -DVX_OS=601 \
        -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows tests/gdifont/gdifont.c out/obj/win7-$arch/{console.o,libvxcommon.a,chkstk.o} -o "$T/$arch/gdifont.exe" \
        -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 -lgdi32 -luser32 -lkernel32 -ladvapi32 -lshell32 || { echo "FAIL: does not build"; exit 1; }
    for os in vista win7; do cp out/$os-$arch/gdivx.dll "$T/$arch/"; echo "$os-$arch"; timeout 60 wine "$T/$arch/gdifont.exe" "Z:$T/$arch/gdivx.dll" "Z:$T/c.ttf" 2>/dev/null | tr -d '\r'; [ ${PIPESTATUS[0]} = 0 ] || fail=1; done
done
wineserver -k 2>/dev/null; exit $fail
