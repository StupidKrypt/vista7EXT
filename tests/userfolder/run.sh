#!/usr/bin/env bash
# A folder the user registered themselves (VistaExt's window, vxctl add:
# Meta source "manual") gets VistaExt for every program in it, also where
# VistaExt keeps out of its own accord (game and anti-cheat folders): the
# user's choice counts. Without it, such a folder is left alone as before.
# Through `vxauto /prepare <exe>`, the decision a newly arrived program gets.
# Called by tests/run_wine.sh; also runs alone (after ./build.sh).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}/userfolder
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
WINEBIN=$(command -v wine)
wine() { timeout 300 "$WINEBIN" "$@"; }
fail=0
check() { local n=$1; shift; if "$@"; then echo "PASS: $n"; else echo "FAIL: $n"; fail=$((fail+1)); fi; }

mkdir -p "$T"; rm -rf "$WINEPREFIX"; wineboot -i >/dev/null 2>&1
wine winecfg -v vista >/dev/null 2>&1       # (Wine says Windows 10 by default: the program would start by itself)
wineserver -w
AUTO=$ROOT/out/vista-x64/vxauto.exe
G=$WINEPREFIX/drive_c/games/G
mkdir -p "$G"
: > "$G/BEClient_x64.dll"                       # marks an anti-cheat game's folder (places.c)
# a program whose header asks for Windows 10: it needs VistaExt on Vista
printf '#include <windows.h>\nvoid start(void) { ExitProcess(0); }\n' > "$T/ten.c"
clang --target=x86_64-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
    -L/usr/lib/wine/x86_64-windows "$T/ten.c" -o "$G/game.exe" -Wl,--entry=start -Wl,--subsystem,console:10.0 -lkernel32
cp "$G/game.exe" "$G/other.exe" || { echo "FAIL: the test program was not built"; exit 1; }
mkdir -p "$WINEPREFIX/drive_c/plain"; cp "$G/game.exe" "$WINEPREFIX/drive_c/plain/p.exe"

wine reg add 'HKLM\SOFTWARE\VistaExt' /v Enabled /t REG_DWORD /d 1 /f /reg:64 >/dev/null 2>&1
wine reg add 'HKLM\SOFTWARE\VistaExt' /v Auto /t REG_DWORD /d 1 /f /reg:64 >/dev/null 2>&1

wine "$AUTO" /prepare 'C:\plain\p.exe' >"$T/prepc.txt" 2>&1
check "control: the same program in a plain folder is set up (1)" grep -qx "1" <(tr -d '\r' <"$T/prepc.txt")
wine "$AUTO" /prepare 'C:\games\G\game.exe' >"$T/prep0.txt" 2>&1
cat "$T/prep0.txt" | tr -d '\r' | tail -2
check "not registered by the user: an anti-cheat folder is left alone (0)" grep -qx "0" <(tr -d '\r' <"$T/prep0.txt")

# the user registers the folder (as VistaExt's window and vxctl add write it)
wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v 'C:\games\G\' /t REG_SZ /d WIN10 /f /reg:64 >/dev/null 2>&1
wine reg add 'HKLM\SOFTWARE\VistaExt\Meta' /v 'C:\games\G\' /t REG_SZ /d 'G|2026-12-21 00:00:00|manual|folder' /f /reg:64 >/dev/null 2>&1
wine "$AUTO" /prepare 'C:\games\G\other.exe' >"$T/prep1.txt" 2>&1
cat "$T/prep1.txt" | tr -d '\r' | tail -2
check "registered by the user: a program in it is set up (1)" grep -qx "1" <(tr -d '\r' <"$T/prep1.txt")
check "registered by the user: it is in VistaExt's list" bash -c \
    "'$WINEBIN' reg query 'HKLM\\SOFTWARE\\VistaExt\\Memory' /reg:64 2>/dev/null | grep -qi 'other.exe'"
wineserver -k 2>/dev/null

echo
[ $fail = 0 ] && echo "all user-folder checks passed" || echo "$fail user-folder check(s) failed"
exit $fail
