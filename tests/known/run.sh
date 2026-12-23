#!/usr/bin/env bash
# Programs that work better told the real Windows (src/vxpatch/known.h, a list): the
# service saves that setting for them when it sets them up, whatever version is
# reported to everybody else. The user's own setting, and a folder's, count more;
# a program that then refuses this Windows after all is told a newer one.
# Called by tests/run_wine.sh; also runs alone (after ./build.sh).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}/known
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
WINEBIN=$(command -v wine)
wine() { timeout 300 "$WINEBIN" "$@"; }
fail=0
check() { local n=$1; shift; if "$@"; then echo "PASS: $n"; else echo "FAIL: $n"; fail=$((fail+1)); fi; }

mkdir -p "$T"; rm -rf "$WINEPREFIX"; wineboot -i >/dev/null 2>&1
wine winecfg -v vista >/dev/null 2>&1       # (Wine says Windows 10 by default: the program would start by itself)
wineserver -w
AUTO=$ROOT/out/vista-x64/vxauto.exe
C=$WINEPREFIX/drive_c
mkdir -p "$C/obs/bin" "$C/own/bin" "$C/fold/bin"
# a program that cannot start on Vista by itself (its header asks for Windows 10)
printf '#include <windows.h>\nvoid start(void) { ExitProcess(0); }\n' > "$T/ten.c"
clang --target=x86_64-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows \
    -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows "$T/ten.c" -o "$C/obs/bin/obs64.exe" \
    -Wl,--entry=start -Wl,--subsystem,windows:10.0 -lkernel32 || { echo "FAIL: the test program was not built"; exit 1; }
for f in obs/bin/other.exe own/bin/obs64.exe fold/bin/obs64.exe; do cp "$C/obs/bin/obs64.exe" "$C/$f"; done
wine reg add 'HKLM\SOFTWARE\VistaExt' /v Enabled /t REG_DWORD /d 1 /f /reg:64 >/dev/null 2>&1
wine reg add 'HKLM\SOFTWARE\VistaExt' /v Auto /t REG_DWORD /d 1 /f /reg:64 >/dev/null 2>&1
wine reg add 'HKLM\SOFTWARE\VistaExt' /v Version /t REG_SZ /d WIN10 /f /reg:64 >/dev/null 2>&1
layer() { "$WINEBIN" reg query 'HKLM\SOFTWARE\VistaExt\Layers' /v "$1" /reg:64 2>/dev/null | tr -d '\r' | awk '$2 == "REG_SZ" || $3 == "REG_SZ" {print $NF}'; }

wine "$AUTO" /prepare 'C:\obs\bin\obs64.exe' >/dev/null 2>&1
check "a program of the list is told the real Windows" [ "$(layer 'C:\obs\bin\obs64.exe')" = REAL ]
wine "$AUTO" /prepare 'C:\obs\bin\other.exe' >/dev/null 2>&1
check "another one next to it gets no setting (the reported version counts)" [ -z "$(layer 'C:\obs\bin\other.exe')" ]
wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v 'C:\own\bin\obs64.exe' /t REG_SZ /d WIN11 /f /reg:64 >/dev/null 2>&1
wine "$AUTO" /prepare 'C:\own\bin\obs64.exe' >/dev/null 2>&1
check "the user's setting for it stays" [ "$(layer 'C:\own\bin\obs64.exe')" = WIN11 ]
wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v 'C:\fold\' /t REG_SZ /d WIN81 /f /reg:64 >/dev/null 2>&1
wine "$AUTO" /prepare 'C:\fold\bin\obs64.exe' >/dev/null 2>&1
check "so does the one for its folder" [ -z "$(layer 'C:\fold\bin\obs64.exe')" ]
wine "$AUTO" /refused 'C:\obs\bin\obs64.exe' 'This program requires Windows 10 or later.' >/dev/null 2>&1
check "it refuses this Windows after all: told a newer one" [ "$(layer 'C:\obs\bin\obs64.exe')" = WIN10 ]
wineserver -k 2>/dev/null

echo
[ $fail = 0 ] && echo "all checks of known programs passed" || echo "$fail check(s) of known programs failed"
exit $fail
