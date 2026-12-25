#!/usr/bin/env bash
# builds tests/backport/cabimp.c into out/backport/cd/<arch>/imp, with each build's vxpatch.exe, for tests/vm/cases/cab.cmd
set -euo pipefail
cd "$(dirname "$0")/../.."; T=out/backport
for a in x86_64:x86_64:x64:i386:x86-64 i686:i386:x86:i386; do
    IFS=: read -r arch w name m <<<"$a"; D=$T/cd/$name/imp; mkdir -p "$D" "$T/$name/obj"; d=$T/$name/obj/cabimp.def
    printf 'LIBRARY cabinet.dll\nEXPORTS\nCreateCompressor@12\nCompress@24\nCreateDecompressor@12\nDecompress@24\n' > "$d"
    [ $name = x64 ] && sed -i 's/@.*//' "$d"
    llvm-dlltool -m "$m" -k -d "$d" -l "$T/$name/obj/libcabimp.a"
    clang --target=$arch-w64-windows-gnu -O1 -ffreestanding -fno-builtin -mno-stack-arg-probe -I/usr/include/wine/windows -I/usr/include/wine/msvcrt \
        -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 -o "$D/cabimp.exe" \
        tests/backport/cabimp.c "$T/$name/obj/libcabimp.a" -lkernel32
    for os in vista win7; do mkdir -p "$D/$os"; cp out/$os-$name/vxpatch.exe "$D/$os/"; done
done
