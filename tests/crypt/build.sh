#!/usr/bin/env bash
# crypttest.exe and dmaniptest.exe for x64 and x86 into <folder>/x64 and x86, for tests/vm/cases/crypt.cmd (Windows' real crypt32 is what counts).
set -euo pipefail
cd "$(dirname "$0")/../.."; O=${1:?output folder}
for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read arch winarch name <<<"$a"; mkdir -p "$O/$name"
    openssl req -x509 -newkey rsa:2048 -nodes -days 3000 -set_serial 7 -subj "/CN=A root nobody trusts" -keyout /dev/null -outform DER -out "$O/other.der" 2>/dev/null
    { echo 'static const unsigned char other_der[] = {'; xxd -i < "$O/other.der"; echo '};'; } > "$O/other.h"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    for t in crypttest dmaniptest; do
        clang --target=$arch-w64-windows-gnu -O1 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -D_ACRTIMP= -I"$O" -I/usr/include/wine/windows -I/usr/include/wine/msvcrt \
            -fuse-ld=lld -nostdlib -L/usr/lib/wine/$winarch-windows tests/crypt/$t.c -o "$O/$name/$t.exe" -Wl,--entry=$entry -Wl,--subsystem,console:6.0 \
            -lkernel32 -luser32 -lshell32 -lcrypt32 -lole32
    done
done
