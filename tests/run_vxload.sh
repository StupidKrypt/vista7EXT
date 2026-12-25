#!/usr/bin/env bash
# vxload's start under Wine (tests/vxloadtest.c), for every build: the Qt 6
# font step (vxload.c, qt6_font_env) case by case, each in a new process.
# Run ./build.sh first; with no display, under gamescope --backend headless.
# The hooks that patch Wine's ntdll are off (VX_NO_*): Wine's is not Windows'.
set -uo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}/vxload
export WINEPREFIX=${VX_TEST_PREFIX:-$ROOT/out/test/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
export VX_ANY_WINDOWS=1 VX_NO_CHILDHOOK=1 VX_NO_REGHOOK=1 VX_NO_MAPHOOK=1
mkdir -p "$T"
[ -d "$WINEPREFIX/drive_c" ] || wineboot -i >/dev/null 2>&1
command wine reg add 'HKCU\Software\Wine\WineDbg' /v ShowCrashDialog /t REG_DWORD /d 0 /f >/dev/null 2>&1
FAILS=0
for arch in x86_64 i686; do
    w=$([ $arch = x86_64 ] && echo x86_64 || echo i386)
    clang --target=$arch-w64-windows-gnu -O2 -ffreestanding -fno-builtin -mno-stack-arg-probe -I/usr/include/wine/windows \
        -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows \
        -Wl,--entry=mainCRTStartup -Wl,--subsystem,console -o "$T/vxloadtest-$arch.exe" tests/vxloadtest.c -lkernel32 ||
        { echo "FAIL: tests/vxloadtest.c does not build"; exit 1; }
done
key='HKLM\SOFTWARE\VistaExt\Memory'
reg() { command wine reg "$@" /reg:64 >/dev/null 2>&1; }      # (vxload reads the 64-bit view: KEY_WOW64_64KEY)
for b in vista-x86 vista-x64 win7-x86 win7-x64 win8-x86 win8-x64; do
    [ -f out/$b/vxload.dll ] || { echo "skip $b: not built"; continue; }
    exe=vxloadtest-$([ ${b#*-} = x64 ] && echo x86_64 || echo i686).exe
    D=$WINEPREFIX/drive_c/vxloadtest/$b
    rm -rf "$D"; mkdir -p "$D"; cp out/$b/vxload.dll "$T/$exe" "$D/"
    path="C:\\vxloadtest\\$b\\$exe"
    one() {  # <case> <registered 0/1> <Qt6Gui.dll 0/1> <value the parent gives, - none> <value expected>
        if [ $2 = 1 ]; then reg add "$key" /v "$path" /t REG_SZ /d run /f; else reg delete "$key" /v "$path" /f; fi
        if [ $3 = 1 ]; then : > "$D/Qt6Gui.dll"; else rm -f "$D/Qt6Gui.dll"; fi
        if [ "$4" = - ]; then unset VXLT_QT; else export VXLT_QT="$4"; fi    # (Wine drops QT_* from Linux)
        local got want="peb=$5 msvcrt=$5 prov=yes"
        got=$(cd "$D" && timeout 60 wine "$exe" 2>/dev/null | tr -d '\r' | tail -1)
        if [ "$got" = "$want" ]; then echo "ok   $b: $1"; else echo "FAIL $b: $1: got [$got] want [$want]"; FAILS=$((FAILS + 1)); fi
    }
    # the build for another Windows (after an upgrade of Windows): nothing
    unset VX_ANY_WINDOWS
    one "a build for another Windows: nothing"        1 1 -                             "(unset)"
    export VX_ANY_WINDOWS=1
    long=windows:$(printf 'a%.0s' $(seq 1 300))
    one "not registered: nothing"                    0 1 -                             "(unset)"
    one "no Qt6Gui.dll: nothing"                     1 0 -                             "(unset)"
    one "Qt 6, none: set"                            1 1 -                             "windows:fontengine=gdi"
    one "Qt 6, windows: added"                       1 1 windows                       "windows:fontengine=gdi"
    one "Qt 6, windows:<options>: added"             1 1 windows:darkmode=2            "windows:darkmode=2:fontengine=gdi"
    one "Qt 6, its own engine: kept"                 1 1 windows:fontengine=freetype   "windows:fontengine=freetype"
    one "Qt 6, its own engine, then more: kept"      1 1 windows:fontengine=directwrite,nohintstyle "windows:fontengine=directwrite,nohintstyle"
    one "Qt 6, another platform: kept"               1 1 offscreen                     "offscreen"
    one "Qt 6, windowsx: kept"                       1 1 windowsx                      "windowsx"
    one "Qt 6, longer than vxload reads: kept"       1 1 "$long"                       "$long"
    one "Qt 6, empty: kept"                          1 1 ""                            ""
    reg delete "$key" /v "$path" /f
done
unset VXLT_QT
if [ $FAILS = 0 ]; then echo "ALL VXLOAD TESTS PASSED"; else echo "$FAILS VXLOAD TEST(S) FAILED"; exit 1; fi
