#!/usr/bin/env bash
# Direct2D's "hardware only" where there is no 3D driver (src/d2vx/d2vx.c): see
# d2dtest.c and fake.c. Called by tests/run_wine.sh; also runs alone.
set -euo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/d2d/hw
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d;d2d1,d3d10_1=n"
rc=0
for b in vista-x64:x86_64:x86_64 vista-x86:i686:i386 win7-x64:x86_64:x86_64 win7-x86:i686:i386; do
    IFS=: read out arch winarch <<<"$b"
    W=$T/$out; rm -rf "$W"; mkdir -p "$W"
    entry=mainCRTStartup; dentry=DllMainCRTStartup; at=
    [ $arch = i686 ] && { entry=_mainCRTStartup; dentry=DllMainCRTStartup@12; at=@16; }
    CF=(--target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib
        -L/usr/lib/wine/$winarch-windows)
    printf 'LIBRARY d2d1.dll\nEXPORTS\n  D2D1CreateFactory=fake_D2D1CreateFactory%s @1\n' "$at" > "$W/d2d1.def"
    printf 'LIBRARY d3d10_1.dll\nEXPORTS\n  D3D10CreateDevice1=fake_D3D10CreateDevice1%s\n' "${at:+@28}" > "$W/d3d10_1.def"
    clang "${CF[@]}" -shared tests/d2d/fake.c "$W/d2d1.def" -o "$W/d2d1.dll" -Wl,--entry=$dentry -lkernel32 -lntdll -luuid
    clang "${CF[@]}" -shared tests/d2d/fake.c "$W/d3d10_1.def" -o "$W/d3d10_1.dll" -Wl,--entry=$dentry -lkernel32 -lntdll -luuid
    # the test links to the fake one, so that it is there before d2vx.dll
    clang "${CF[@]}" tests/d2d/d2dtest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$W/d2dtest.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -luuid -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
    echo "Direct2D's hardware only without a 3D driver, $out:"
    if [ ! -f "out/$out/d2vx.dll" ]; then echo "  FAIL  no d2vx.dll in this build"; rc=1; continue; fi
    cp "out/$out/d2vx.dll" "$W/"
    timeout 60 wine "$W/d2dtest.exe" "$(winepath -w "$W/d2vx.dll" 2>/dev/null)" || rc=1
done
exit $rc
