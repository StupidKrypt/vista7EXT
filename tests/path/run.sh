#!/usr/bin/env bash
# The PathCch* functions of src/kernelvx/path.c against a table of what
# Windows 8's own DLL answered (windows8.txt.gz, recorded 2026-12-03 from
# kernelbase.dll 6.2, x64). Wine only runs the program: none of the tested
# code is Wine's. Called by tests/run_wine.sh; also runs alone.
set -euo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/path
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
mkdir -p "$T"
rc=0
for a in x86_64:x86_64 i686:i386; do
    IFS=: read arch winarch <<<"$a"
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/path/pathtest.c src/common/common.c src/common/trace.c src/common/pin.c \
        -o "$T/path-$winarch.exe" -Wl,--gc-sections -ffunction-sections -Wl,--entry=$([ $arch = i686 ] && echo _start || echo start) \
        -Wl,--subsystem,console -Wl,--stack,0x400000 -lkernel32 -lntdll -luser32 -ladvapi32
    timeout 300 wine "$T/path-$winarch.exe" > "$T/path-$winarch.txt"
    echo "PathCch, $winarch:"
    python3 -I tests/path/compare.py tests/path/windows8.txt.gz "$T/path-$winarch.txt" || rc=1
done
exit $rc
