#!/usr/bin/env bash
# GetAddrInfoExW without waiting (src/ws2vx/ws2vx.c): see lookuptest.c.
# Called by tests/run_wine.sh; also runs alone.
set -euo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/lookup
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
mkdir -p "$T"
rc=0
for a in x86_64:x86_64 i686:i386; do
    IFS=: read arch winarch <<<"$a"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/lookup/lookuptest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$T/lookup-$winarch.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -lws2_32 -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
    echo "GetAddrInfoEx, $winarch:"
    timeout 300 wine "$T/lookup-$winarch.exe" || rc=1
done
exit $rc
