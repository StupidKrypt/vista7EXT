#!/usr/bin/env bash
# Standard handles that are none (std.c). BUILD=1: only builds (for tests/vm/case.sh one).
set -euo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/stdhandles; mkdir -p "$T"; rc=0
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
for a in x86_64:x86_64 i686:i386; do IFS=: read arch wa <<<"$a"; e=mainCRTStartup; [ $arch = i686 ] && e=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 -D_ACRTIMP= -D_ACRTIMP_ALT= \
        -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/$wa-windows tests/stdhandles/std.c \
        src/common/{console,common,trace,pin,format}.c -o "$T/std-$wa.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$e -Wl,--subsystem,console:6.0 \
        -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
    [ -n "${BUILD:-}" ] || timeout 60 wine "$T/std-$wa.exe" || rc=1
done
exit $rc
