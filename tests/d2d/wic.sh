#!/usr/bin/env bash
# WIC's imaging factory by the class Windows 8 gave it, on Vista and 7
# (src/olevx/newclass.c): see wictest.c. Wine has the class: it is taken out of the
# registry, as on Vista, and put back. Called by tests/run_wine.sh; also runs alone.
set -euo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/d2d/wic
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
mkdir -p "$T"
[ -d "$WINEPREFIX/drive_c/windows/system32" ] || { wineboot -i >/dev/null 2>&1; wineserver -w; }
CLASSES='{317d06e8-5f24-433d-bdf7-79ce68d8abc2} {e018945b-aa86-4008-9bd4-6777a1e40c11}'
key() { echo "HKLM\\Software\\Classes\\CLSID\\$1"; }
put_back() {
    for c in $CLASSES; do for v in 32 64; do [ -f "$T/$c-$v.reg" ] && wine reg import "$(winepath -w "$T/$c-$v.reg" 2>/dev/null)" /reg:$v >/dev/null 2>&1; done; done
    return 0
}
for c in $CLASSES; do for v in 32 64; do
    rm -f "$T/$c-$v.reg"
    # (Wine 11 has no class for the second one: nothing to put back)
    wine reg export "$(key "$c")" "$(winepath -w "$T/$c-$v.reg" 2>/dev/null)" /y /reg:$v >/dev/null 2>&1 || true
done; done
[ -f "$T/${CLASSES%% *}-64.reg" ] || { echo "this Wine has no WICImagingFactory2"; exit 1; }
trap put_back EXIT
rc=0
for b in vista-x64:x86_64:x86_64 vista-x86:i686:i386 win7-x64:x86_64:x86_64 win7-x86:i686:i386; do
    IFS=: read out arch winarch <<<"$b"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/d2d/wictest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$T/wictest-$winarch.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -lole32 -luuid -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
    D=$(winepath -w "$PWD/out/$out/olevx.dll" 2>/dev/null)
    for c in $CLASSES; do for v in 32 64; do wine reg delete "$(key "$c")" /f /reg:$v >/dev/null 2>&1 || true; done; done
    echo "WIC's class of Windows 8, $out, on a Windows without it:"
    timeout 60 wine "$T/wictest-$winarch.exe" "$D" without || rc=1
    put_back
    echo "WIC's class of Windows 8, $out, on a Windows with it (7 with KB2670838):"
    timeout 60 wine "$T/wictest-$winarch.exe" "$D" with || rc=1
done
exit $rc
