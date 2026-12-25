#!/usr/bin/env bash
# builds out/plant/{x86,x64}/{victim.exe,kernelvx.dll,uservx.dll} for tests/vm/cases/plant.cmd
set -euo pipefail
cd "$(dirname "$0")/../../.."
for a in x86 x64; do
    [ $a = x64 ] && t=x86_64 m=i386:x86-64 w=x86_64 || { t=i686; m=i386; w=i386; }
    O=out/plant/$a; mkdir -p $O
    cc=(clang --target=$t-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows
        -I/usr/include/wine/msvcrt -D_ACRTIMP= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows)
    e=start; d=start; [ $a = x86 ] && e=_start d=_start@12
    "${cc[@]}" tests/vm/plant/victim.c -o $O/victim.exe -Wl,--entry=${e#_} -Wl,--subsystem,console:6.0 -lkernel32
    for v in 6.0:old 10.0:new; do "${cc[@]}" tests/vm/plant/same.c -o $O/same-${v#*:}.exe -Wl,--entry=${e#_} -Wl,--subsystem,console:${v%:*} -lkernel32; done
    { echo EXPORTS; for f in CreateFileW CloseHandle $(python3 -I tools/peexp.py $O/victim.exe imports | grep '^    ' | awk '{print $NF}'); do echo "  $f = KERNEL32.$f"; done; } > $O/k.def
    "${cc[@]}" -shared tests/vm/plant/planted.c $O/k.def -o $O/kernelvx.dll -Wl,--entry=${d#_} -lkernel32
    "${cc[@]}" -shared tests/vm/plant/planted.c -o $O/uservx.dll -Wl,--entry=${d#_} -lkernel32
done
