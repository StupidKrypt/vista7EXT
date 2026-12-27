#!/usr/bin/env bash
# Names hidden in logs and reports (src/common/private.c), also of accounts made while the service runs.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/private; fail=0
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w
for a in x64:x86_64:x86_64 x86:i686:i386; do IFS=: read arch t w <<<"$a"; OBJ=out/obj/win7-$arch
    clang --target=$t-w64-windows-gnu -O2 -Wall -Wno-unused-parameter -fno-builtin -ffreestanding -fno-stack-protector -I/usr/include/wine/windows -I/usr/include/wine/msvcrt \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -DVX_OS=601 -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows tests/private/privtest.c $OBJ/console.o "$OBJ/libvxcommon.a" $OBJ/chkstk.o \
        -o "$T/privtest-$arch.exe" -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 -ladvapi32 -lkernel32 -lshell32 -luser32 || { echo "FAIL: does not build"; exit 1; }
    timeout 60 wine reg delete 'HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\ProfileList' /f /reg:64 >/dev/null 2>&1
    timeout 60 wine "$T/privtest-$arch.exe" 2>/dev/null | tr -d '\r'; r=${PIPESTATUS[0]}; [ $r = 0 ] || fail=1
done
wineserver -k 2>/dev/null; exit $fail
