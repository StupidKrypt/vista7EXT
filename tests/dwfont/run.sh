#!/usr/bin/env bash
# fonttest.c with the DirectWrite companions of the Vista and 7 builds under Wine (after ./build.sh).
# fonttest.exe lies in out/dwfont/<x64|x86>/ afterwards, for the VMs.
set -uo pipefail
cd "$(dirname "$0")/../.."
export WINEPREFIX=${WINEPREFIX:-$PWD/out/test/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rc=0
for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read arch winarch name <<<"$a"; O=out/dwfont/$name; mkdir -p $O
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O1 -w -fno-builtin -ffreestanding -D_ACRTIMP= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/dwfont/fonttest.c -o $O/fonttest.exe -Wl,--entry=$entry -Wl,--subsystem,console:6.0 -lkernel32 -luser32 -lshell32 || exit 1
    for os in vista win7; do echo "== $os $name"; timeout 60 wine $O/fonttest.exe "$(winepath -w ${VXOUT:-out}/$os-$name/dwrvx.dll)" | tr -d '\r'; r=${PIPESTATUS[0]}; [ $r = 0 ] || { echo "FAIL: exit $r"; rc=1; }; done
done
exit $rc
