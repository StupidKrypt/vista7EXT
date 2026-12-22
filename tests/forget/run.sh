#!/usr/bin/env bash
# The clean-up after removed programs (vxp_forget). Called by tests/run_wine.sh;
# also runs alone (after ./build.sh).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/forget; B=${1:-win7-x64}; OBJ=$ROOT/out/obj/$B
case $B in vista*) os=600 ;; win7*) os=601 ;; *) os=602 ;; esac
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
mkdir -p "$T"; rm -rf "$WINEPREFIX"; wineboot -i >/dev/null 2>&1; wineserver -w
clang --target=x86_64-w64-windows-gnu -O2 -w -ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe -DVX_OS=$os -D_ACRTIMP= -D_ACRTIMP_ALT= \
    -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 \
    tests/forget/forgettest.c src/common/console.c "$OBJ/libvxpatch.a" "$OBJ/libvxcommon.a" -o "$T/forgettest-$B.exe" \
    -ladvapi32 -lkernel32 -luser32 -lshell32 -lntdll -lversion -lole32 -luuid -lwintrust -lcrypt32 -lshlwapi 2>"$T/build.txt" || { echo "FAIL: forgettest does not build"; head -5 "$T/build.txt"; exit 1; }
mkdir -p "$WINEPREFIX/drive_c/u" "$WINEPREFIX/drive_c/other"; ln -s ../other "$WINEPREFIX/drive_c/u/link"
timeout 60 wine "$T/forgettest-$B.exe" wine 2>/dev/null | tr -d '\r'; exit ${PIPESTATUS[0]}
