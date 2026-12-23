#!/bin/bash
# build.sh <folder>: gfxtest.exe for x64 and x86, in <folder>/x64 and <folder>/x86
S=$(cd "$(dirname "$0")" && pwd); O=${1:?folder}
for a in x86_64 i686; do
    d=x64 l=x86_64; [ $a = i686 ] && d=x86 l=i386
    mkdir -p "$O/$d"
    clang --target=$a-w64-windows-gnu -O2 -ffreestanding -fno-builtin -mno-stack-arg-probe -fno-stack-protector -Wall -Wno-missing-braces -Wno-unused \
        -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$l-windows -o "$O/$d/gfxtest.exe" "$S/gfxtest.c" \
        -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 -lkernel32 -luser32 -lgdi32 -lole32 -luuid || exit 1
done
