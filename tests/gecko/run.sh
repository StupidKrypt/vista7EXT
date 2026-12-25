#!/usr/bin/env bash
# What VistaExt answers Gecko (Firefox, Thunderbird) so that its sandbox can stay on:
#   gatetest     Gecko's "Windows 10, build N or later?" (kernelvx/version.c)
#   openkeytest  ntdll!NtOpenKeyEx on Vista (vxload/os_vista_openkeyex.c)
# Mechanics under Wine only; pages are tested in the VMs (tests/vm/cases/gecko.cmd).
# Run ./build.sh first; with no display, under gamescope --backend headless.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}/gecko
export WINEPREFIX=${VX_TEST_PREFIX:-$ROOT/out/test/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
export VX_ANY_WINDOWS=1 VX_NO_CHILDHOOK=1 VX_NO_REGHOOK=1 VX_NO_MAPHOOK=1          # (Wine's ntdll is not Windows')
mkdir -p "$T"
[ -d "$WINEPREFIX/drive_c" ] || wineboot -i >/dev/null 2>&1
FAILS=0
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got [$2] want [$3]"; FAILS=$((FAILS + 1)); fi; }
reg() { command wine reg "$@" /reg:64 >/dev/null 2>&1; }
for a in x86_64:x64 i686:x86; do
    c=${a%:*} s=${a#*:} w=$([ $c = x86_64 ] && echo x86_64 || echo i386)
    for t in gatetest openkeytest sbxlist; do
        clang --target=$c-w64-windows-gnu -O2 -Wall -ffreestanding -fno-builtin -mno-stack-arg-probe -D_WIN32_WINNT=0x0A00 \
            -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib \
            -L/usr/lib/wine/$w-windows -Wl,--entry=mainCRTStartup -Wl,--subsystem,console -o "$T/$t-$s.exe" $([ $t = sbxlist ] && echo tests/vm || echo tests/gecko)/$t.c -ladvapi32 -lkernel32 $([ $t = sbxlist ] && echo -lntdll -lpsapi -luser32) ||
            { echo "FAIL: $t.c does not build"; exit 1; }
    done
done
for b in ${VX_BUILDS:-vista-x64 vista-x86 win7-x64 win7-x86 win8-x64 win8-x86}; do
    [ -f out/$b/kernelvx.dll ] || { echo "skip $b: not built"; continue; }
    s=${b#*-}
    D=$WINEPREFIX/drive_c/geckotest/$b; rm -rf "$D"; mkdir -p "$D"
    cp out/$b/*.dll "$D/"; rm -f "$D/vxload.dll"; cp "$T/gatetest-$s.exe" "$D/gatetest.exe"
    app="C:\\geckotest\\$b\\gatetest.exe"
    # its import of kernel32 goes to kernelvx, as vxload does it in memory (the names are equally long)
    LC_ALL=C sed -i 's/kernel32\.dll/kernelvx.dll/I' "$D/gatetest.exe"
    gate() {  # <what> <setting> <xul.dll 0/1> <expected line>
        reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "$app" /d "$2" /f
        if [ $3 = 1 ]; then : > "$D/xul.dll"; else rm -f "$D/xul.dll"; fi
        check "$b: $1" "$(cd "$D" && timeout 60 wine gatetest.exe 2>/dev/null | tr -d '\r' | tail -1)" "$4"
    }
    gate "Windows 10, not Gecko: every build of 22H2"           WIN10 0 "ver=10.0.19045 gates=11110 ten=1 old=1 below=0 off=0"
    gate "Windows 10, Gecko: the first Windows 10, sandbox on"  WIN10 1 "ver=10.0.19045 gates=10000 ten=1 old=1 below=1 off=0"
    gate "Windows 11, not Gecko"                                WIN11 0 "ver=10.0.22631 gates=11111 ten=1 old=1 below=0 off=0"
    gate "Windows 11, Gecko: the same"                          WIN11 1 "ver=10.0.22631 gates=10000 ten=1 old=1 below=1 off=0"
    gate "Windows 7, Gecko: no Windows 10 at all"               WIN7  1 "ver=6.1.7601 gates=00000 ten=0 old=1 below=1 off=0"
    MOZ_DISABLE_GPU_SANDBOX=1 gate "a switch the user set stays" WIN10 1 "ver=10.0.19045 gates=10000 ten=1 old=1 below=1 off=1"
    reg delete 'HKLM\SOFTWARE\VistaExt\Layers' /v "$app" /f
    # vxload: only Vista's build adds the name
    cp out/$b/vxload.dll "$D/"; cp "$T/openkeytest-$s.exe" "$D/openkeytest.exe"
    app="C:\\geckotest\\$b\\openkeytest.exe"
    if [ "${b%-*}" = vista ]; then runs=": keep:keep"; else runs="off:off"; fi
    reg add 'HKLM\SOFTWARE\VistaExt\Memory' /v "$app" /t REG_SZ /d run /f
    for r in $runs; do
        echo "$b: openkeytest ${r%:*}"
        (cd "$D" && timeout 60 wine openkeytest.exe ${r%:*} 2>/dev/null | tr -d '\r'; exit ${PIPESTATUS[0]}); check "$b: NtOpenKeyEx ${r%:*}" $? 0
    done
    reg delete 'HKLM\SOFTWARE\VistaExt\Memory' /v "$app" /f
    if [ "${b%-*}" = vista ]; then
        (cd "$D" && timeout 60 wine openkeytest.exe off 2>/dev/null | tr -d '\r'; exit ${PIPESTATUS[0]}); check "$b: a program VistaExt does not run" $? 0
    fi
done
if [ $FAILS = 0 ]; then echo "ALL GECKO TESTS PASSED"; else echo "$FAILS GECKO TEST(S) FAILED"; exit 1; fi
