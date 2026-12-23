#!/usr/bin/env bash
# real.c with the d2d1.dll, WARP and Direct3D of Vista (Platform Update), 7 and 7 with KB2670838 under Wine. Microsoft's
# files are not part of the repository: $VX_SYS/<windows>/Windows/System32 (default out/apps/sys); without them nothing
# is tested here (tests/vm/cases/d2d.cmd has the same on the real Windows).
set -euo pipefail
cd "$(dirname "$0")/../.."
S=${VX_SYS:-$PWD/out/apps/sys}; T=${TESTDIR:-$PWD/out/test}/d2d/real
[ -d "$S/win7x64" ] || { echo "Direct2D with Microsoft's own files: not there, not tested"; exit 0; }
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all
DLLS="d2d1 d3d11 dxgi d3d10warp d3d10_1 d3d10_1core d3d10 d3d10core windowscodecs"
export WINEDLLOVERRIDES="$(tr ' ' , <<<"$DLLS")=n;dwrite=n,b;winedbg.exe=d;mscoree,mshtml="
rc=0
for b in vista64-deps:vista-x64:x86_64:x86_64:System32 win7x64:win7-x64:x86_64:x86_64:System32 win7x64-deps:win7-x64:x86_64:x86_64:System32 \
         vista64-deps:vista-x86:i686:i386:SysWOW64 win7x64:win7-x86:i686:i386:SysWOW64 win7x64-deps:win7-x86:i686:i386:SysWOW64; do
    IFS=: read win out arch winarch dir <<<"$b"
    W=$T/$win-$winarch; rm -rf "$W"; mkdir -p "$W"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/d2d/real.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$W/real.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -lole32 -luuid -lkernel32 -lntdll -luser32 -lgdi32 -ladvapi32 -lshell32
    cp "out/$out/d2vx.dll" "$W/"
    for f in $DLLS dwrite; do
        g=$(find "$S/$win/Windows/$dir" -maxdepth 1 -iname "$f.dll" | head -1)
        [ -z "$g" ] || cp "$g" "$W/$f.dll"
    done
    echo "Direct2D with $win's own files, $out:"
    [ -f "$W/d2d1.dll" ] || { echo "        (no d2d1.dll there: skipped)"; continue; }
    (cd "$W"; timeout 60 wine real.exe d2vx.dll) || rc=1
done
exit $rc
