#!/usr/bin/env bash
# The warning about games with an anti-cheat: see gamestest.c (made-up games, no real one). Called by tests/run_wine.sh.
set -uo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/games; mkdir -p "$T"
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
[ -d "$WINEPREFIX/drive_c" ] || wineboot -i >/dev/null 2>&1
rc=0
wine reg delete "HKCU\\Software\\VistaExt\\Tray\\Games" /f >/dev/null 2>&1     # an earlier run's "Don't warn me again"
for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read arch winarch an <<<"$a"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/games/gamestest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$T/gamestest-$an.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32 || exit 1
    echo "Games with an anti-cheat, $an:"
    rm -rf "$WINEPREFIX/drive_c/t-$an"; mkdir -p "$WINEPREFIX/drive_c/t-$an"
    timeout 150 wine "$T/gamestest-$an.exe" "$(winepath -w "out/vista-$an/vxtray.exe" 2>/dev/null)" "C:\\t-$an" || rc=1
    wineserver -k 2>/dev/null || true
done
exit $rc
