#!/usr/bin/env bash
# vxsound.exe (x64) and vxsound32.exe into $1
set -euo pipefail
cd "$(dirname "$0")/../../.."
O=$(realpath -m "${1:?out}")
for A in x86_64:x86_64: i686:i386:32; do
    IFS=: read -r arch winarch n <<<"$A"; mkdir -p "$O/obj$n"
    CF=(--target=$arch-w64-windows-gnu -O2 -Wall -Wno-unused-function -ffreestanding -fno-builtin -mno-stack-arg-probe -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT=)
    [ $arch = x86_64 ] && CF+=(-fasynchronous-unwind-tables)
    for c in src/common/{console,common,trace,pin,format}.c tests/hw/cs2sound/vxsound.c; do clang "${CF[@]}" -c "$c" -o "$O/obj$n/$(basename "$c" .c).o"; done
    clang --target=$arch-w64-windows-gnu -fuse-ld=lld -nostdlib -L/usr/lib/wine/$winarch-windows -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 \
        -Xlinker --stack -Xlinker 0x100000,0x40000 -o "$O/vxsound$n.exe" "$O/obj$n"/*.o -ladvapi32 -lkernel32 -luser32 -lshell32 -lole32
done
