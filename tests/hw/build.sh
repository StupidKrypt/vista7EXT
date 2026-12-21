#!/usr/bin/env bash
# Builds the hardware kit's helper (vxhwcheck.exe) and the program its test
# watches (hwprobe.exe) for x64 and x86 into <out>/x64 and <out>/x86.
set -uo pipefail
cd "$(dirname "$0")/../.."
OUTD=${1:?usage: tests/hw/build.sh <out folder>}
W=/usr/include/wine
for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read -r arch winarch an <<<"$a"
    O=$OUTD/$an; mkdir -p "$O"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    pentry=start; [ $arch = i686 ] && pentry=_start
    CF=(--target=$arch-w64-windows-gnu -O2 -w -ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe
        -DVX_OS=600 -D_ACRTIMP= -D_ACRTIMP_ALT= -I$W/windows -I$W/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/$winarch-windows)
    rm -f "$O/vxhwcheck.exe" "$O/hwprobe.exe"
    clang "${CF[@]}" tests/hw/vxhwcheck.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$O/vxhwcheck.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console:6.0 \
        -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32 -lversion -lpsapi -lbcrypt || exit 1
    clang "${CF[@]}" tests/hw/hwprobe.c -o "$O/hwprobe.exe" -Wl,--entry=$pentry -Wl,--subsystem,windows:6.0 -lkernel32 -luser32 || exit 1
done
