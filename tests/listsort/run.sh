#!/usr/bin/env bash
# Sorting of the list "Registered apps & folders" in VistaExt's window: see
# listsorttest.c. Called by tests/run_wine.sh; also runs alone (after ./build.sh).
# Its own Wine prefix: the test writes entries into HKLM.
set -euo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/listsort
export TZ=America/New_York      # the list shows "Added" in local time
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
mkdir -p "$T"
[ -d "$WINEPREFIX/drive_c" ] || wineboot -i >/dev/null 2>&1
rc=0
for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read arch winarch archname <<<"$a"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/listsort/listsorttest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$T/listsort-$winarch.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
    echo "List sorting, $winarch:"
    timeout 120 wine "$T/listsort-$winarch.exe" "$(winepath -w "out/vista-$archname/vxcenter.exe")" "$(winepath -w "out/vista-$archname/vxctl.exe")" || rc=1
    wineserver -k 2>/dev/null || true
done
exit $rc
