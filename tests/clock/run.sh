#!/usr/bin/env bash
# QueryPerformanceCounter from the processor's counter (src/kernelvx/qpc.c) against a slow timer made for the test; both sizes.
set -uo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/clock; mkdir -p "$T"; fail=0
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
for a in x86_64 i686; do
    w=x86_64; e=mainCRTStartup; [ $a = i686 ] && { w=i386; e=_mainCRTStartup; }
    for bits in 25 15; do
    clang --target=$a-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 -DSTRETCH_BITS=$bits -D_ACRTIMP= -D_ACRTIMP_ALT= \
        -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows tests/clock/clocktest.c src/common/common.c src/common/trace.c \
        src/common/pin.c src/common/format.c -o "$T/clock-$a-$bits.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$e -Wl,--subsystem,console \
        -lmsvcrt -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32 || exit 1
    done
    for m in 25 "25 none" 15; do set -- $m; timeout 100 wine "$T/clock-$a-$1.exe" ${2:-} 2>/dev/null | tr -d '\r' > "$T/$a.txt"; r=${PIPESTATUS[0]}; cat "$T/$a.txt"; [ "$r" = 0 ] || { echo "FAIL: $a $m ($r)"; fail=1; }; done
done
exit $fail
