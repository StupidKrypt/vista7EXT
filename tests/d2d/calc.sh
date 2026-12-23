#!/usr/bin/env bash
# The functions Windows 8, 8.1 and 10 added to d2d1.dll (src/d2vx/d2vx.c): see calctest.c.
set -euo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/d2d/calc
# (Wine's d2d1.dll has all of them: VX_NO_NATIVE has VistaExt's own used)
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d" VX_NO_NATIVE=1
mkdir -p "$T"
rc=0
for b in vista-x64:x86_64:x86_64 vista-x86:i686:i386 win7-x64:x86_64:x86_64 win7-x86:i686:i386; do
    IFS=: read out arch winarch <<<"$b"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/d2d/calctest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$T/calctest-$winarch.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -luuid -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
    echo "Direct2D's newer functions, $out:"
    timeout 60 wine "$T/calctest-$winarch.exe" "$(winepath -w "$PWD/out/$out/d2vx.dll" 2>/dev/null)" || rc=1
done
exit $rc
