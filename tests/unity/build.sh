#!/bin/bash
# build.sh <folder>: unity.exe and its UnityPlayer.dll for x64 and x86, in <folder>/x64 and <folder>/x86
S=$(cd "$(dirname "$0")" && pwd); O=${1:?folder}
for a in x86_64 i686; do
    d=x64 l=x86_64 e=DllMainCRTStartup; [ $a = i686 ] && d=x86 l=i386 e=_DllMainCRTStartup@12
    mkdir -p "$O/$d"
    c="clang --target=$a-w64-windows-gnu -O2 -ffreestanding -fno-builtin -mno-stack-arg-probe -fno-stack-protector -Wall -Wno-unused -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$l-windows"
    $c -shared -o "$O/$d/UnityPlayer.dll" "$S/player.c" -Wl,--entry=${e#_} -Wl,--subsystem,windows:6.0 -lkernel32 || exit 1
    $c -o "$O/$d/unity.exe" "$S/unity.c" -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 -lkernel32 -luser32 || exit 1
done
