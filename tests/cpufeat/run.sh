#!/usr/bin/env bash
# Which instructions an error report says the processor lacks, and which
# Windows has turned off (src/vxauto/cpufeat.h): see cpufeattest.c.
# Called by tests/run_wine.sh; also runs alone.
set -euo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/cpufeat
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
mkdir -p "$T"
[ -d "$WINEPREFIX/drive_c" ] || wineboot -i >/dev/null 2>&1
clang --target=x86_64-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
    -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
    -L/usr/lib/wine/x86_64-windows tests/cpufeat/cpufeattest.c src/common/console.c src/common/common.c src/common/trace.c \
    src/common/pin.c src/common/format.c -o "$T/cpufeat.exe" -ffunction-sections -Wl,--gc-sections \
    -Wl,--entry=mainCRTStartup -Wl,--subsystem,console -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
timeout 60 wine "$T/cpufeat.exe"
