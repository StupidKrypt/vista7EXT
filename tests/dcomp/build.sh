#!/usr/bin/env bash
# dcomptest.exe for a Windows: tests/dcomp/build.sh <out folder>  (x64/ and x86/ in it)
set -euo pipefail
cd "$(dirname "$0")/../.."
O=${1:?output folder}
for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read arch winarch name <<<"$a"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    mkdir -p "$O/$name"
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=0 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/dcomp/dcomptest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$O/$name/dcomptest.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console:6.0 \
        -Wl,--major-os-version,6 -Wl,--minor-os-version,0 -lkernel32 -lntdll -luser32 -lgdi32 -ladvapi32 -lshell32
done
