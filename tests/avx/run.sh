#!/usr/bin/env bash
# AVX in software (src/kernelvx/avxemu.c) against this PC's processor: see avxtest.c. Called by tests/run_wine.sh.
set -euo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/avx
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
mkdir -p "$T/dlls"
rc=0
for a in x86_64:x86_64 i686:i386; do
    IFS=: read arch winarch <<<"$a"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/avx/avxtest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$T/avxtest-$winarch.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
    # a DLL whose code is as even as encrypted code, and one with an anti-cheat's name
    head -c 131072 /dev/urandom > "$T/enc.bin"
    for n in enc BEClient_test; do
        clang --target=$arch-w64-windows-gnu -fuse-ld=lld -nostdlib -shared -I"$T" -Wa,-I"$T" $( [ $arch = i686 ] && echo -Wa,-defsym,X86=1 ) tests/avx/$( [ $n = enc ] && echo enc.s || echo plain.s ) -o "$T/dlls/$n-$winarch.dll"
    done
    echo "AVX in software, $arch:"
    (cd "$T" && timeout 300 wine "./avxtest-$winarch.exe" "$@") || rc=1
done
exit $rc
