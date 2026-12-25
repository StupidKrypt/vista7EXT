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
# the mark lies in the game's folder, its programs often in one below (SVC-3)
mkdir -p "$G/Binaries/Win64"; cp "$G/game.exe" "$G/Binaries/Win64/deep.exe"
wine "$AUTO" /prepare 'C:\games\G\Binaries\Win64\deep.exe' >"$T/prep2.txt" 2>&1
check "a program two folders below the anti-cheat's file is left alone (0)" grep -qx "0" <(tr -d '\r' <"$T/prep2.txt")
mkdir -p "$WINEPREFIX/drive_c/lib/steamapps/common/X/bin"; cp "$G/game.exe" "$WINEPREFIX/drive_c/lib/steamapps/common/X/bin/st.exe"
wine "$AUTO" /prepare 'C:\lib\steamapps\common\X\bin\st.exe' >"$T/prep3.txt" 2>&1
check "a program anywhere below steamapps is left alone (0)" grep -qx "0" <(tr -d '\r' <"$T/prep3.txt")
# Multi Theft Auto and what is made from it: its anti-cheat is MTA\netc.dll, the program that starts it lies above
mkdir -p "$WINEPREFIX/drive_c/games/M/MTA"; cp "$G/game.exe" "$WINEPREFIX/drive_c/games/M/Multi Theft Auto.exe"; cp "$G/game.exe" "$WINEPREFIX/drive_c/games/M/MTA/in.exe"
: > "$WINEPREFIX/drive_c/games/M/MTA/netc.dll"
wine "$AUTO" /prepare 'C:\games\M\Multi Theft Auto.exe' >"$T/prep5.txt" 2>&1
check "Multi Theft Auto (its anti-cheat is MTA\\netc.dll) is left alone (0)" grep -qx "0" <(tr -d '\r' <"$T/prep5.txt")
wine "$AUTO" /prepare 'C:\games\M\MTA\in.exe' >"$T/prep6.txt" 2>&1
check "a program beside netc.dll is left alone (0)" grep -qx "0" <(tr -d '\r' <"$T/prep6.txt")
mkdir -p "$WINEPREFIX/drive_c/games/H"; cp "$G/game.exe" "$WINEPREFIX/drive_c/games/H/next.exe"
wine "$AUTO" /prepare 'C:\games\H\next.exe' >"$T/prep4.txt" 2>&1
check "the folder beside a game's is not one: set up (1)" grep -qx "1" <(tr -d '\r' <"$T/prep4.txt")
mkdir -p "$WINEPREFIX/drive_c/Program Files (x86)/EasyAntiCheat" "$WINEPREFIX/drive_c/Program Files (x86)/App/bin"
cp "$G/game.exe" "$WINEPREFIX/drive_c/Program Files (x86)/App/bin/app.exe"
wine "$AUTO" /prepare 'C:\Program Files (x86)\App\bin\app.exe' >"$T/prep6.txt" 2>&1
check "Easy Anti-Cheat's own folder in Program Files does not stop other programs (1)" grep -qx "1" <(tr -d '\r' <"$T/prep6.txt")

# packages (.msix) are unpacked into "VistaExt Apps\\<name>.new" and renamed when whole: each is a program of its own, the unfinished one no program yet
# (2026-12-25, Windows 7: the service had a file in it open, and the rename failed)
P="$WINEPREFIX/drive_c/Program Files/VistaExt Apps"; mkdir -p "$P/Whole/app" "$P/Half.new/app" "$P/Was.old/app" "$WINEPREFIX/drive_c/Program Files/Other.new"
for f in Whole/app/whole Half.new/app/half Was.old/app/was ../Other.new/elsewhere; do cp "$G/game.exe" "$P/$f.exe"; done
wine "$AUTO" /scan >"$T/scan.txt" 2>&1
wine reg query 'HKLM\SOFTWARE\VistaExt\Memory' /reg:64 2>/dev/null | tr -d '\r' >"$T/scan-mem.txt"
check "a package's program is set up" grep -qi 'whole.exe' "$T/scan-mem.txt"
check "one that is just being unpacked is not looked at" bash -c "! grep -qi 'half.exe\|was.exe' '$T/scan-mem.txt'"
check "a folder elsewhere may end in .new" grep -qi 'elsewhere.exe' "$T/scan-mem.txt"

# Microsoft's updates to Windows are never run with VistaExt (SVC-2). (The signer's name is all that is looked at.)
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj "/O=Microsoft Corporation/CN=test of the signer's name" -keyout "$T/k.pem" -out "$T/c.pem" 2>/dev/null
for n in Windows6.0-KB999999-x64 mpam-fe someprogram; do
    osslsigncode sign -certs "$T/c.pem" -key "$T/k.pem" -in "$G/game.exe" -out "$WINEPREFIX/drive_c/plain/$n.exe" >/dev/null 2>&1 ||
        { rm -f "$WINEPREFIX/drive_c/plain/$n.exe"; osslsigncode sign -certs "$T/c.pem" -key "$T/k.pem" -in "$G/game.exe" -out "$WINEPREFIX/drive_c/plain/$n.exe" | tail -1; }
    wine "$AUTO" /prepare "C:\\plain\\$n.exe" >"$T/ms-$n.txt" 2>&1
done
check "an update to Windows by Microsoft is left alone (0)" grep -qx "0" <(tr -d '\r' <"$T/ms-Windows6.0-KB999999-x64.txt")
check "Windows Defender's update, too (0)" grep -qx "0" <(tr -d '\r' <"$T/ms-mpam-fe.txt")
check "another program by Microsoft is set up (1)" grep -qx "1" <(tr -d '\r' <"$T/ms-someprogram.txt")

# the user registers the folder (as VistaExt's window and vxctl add write it)
wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v 'C:\games\G\' /t REG_SZ /d WIN10 /f /reg:64 >/dev/null 2>&1
wine reg add 'HKLM\SOFTWARE\VistaExt\Meta' /v 'C:\games\G\' /t REG_SZ /d 'G|2026-12-21 00:00:00|manual|folder' /f /reg:64 >/dev/null 2>&1
wine "$AUTO" /prepare 'C:\games\G\other.exe' >"$T/prep1.txt" 2>&1
cat "$T/prep1.txt" | tr -d '\r' | tail -2
check "registered by the user: a program in it is set up (1)" grep -qx "1" <(tr -d '\r' <"$T/prep1.txt")
check "registered by the user: it is in VistaExt's list" bash -c \
    "'$WINEBIN' reg query 'HKLM\\SOFTWARE\\VistaExt\\Memory' /reg:64 2>/dev/null | grep -qi 'other.exe'"
mkdir -p "$G/Binaries/Win32"; cp "$G/game.exe" "$G/Binaries/Win32/deep2.exe"
wine "$AUTO" /prepare 'C:\games\G\Binaries\Win32\deep2.exe' >"$T/prep5.txt" 2>&1
check "registered by the user: a program below it is set up, too (1)" grep -qx "1" <(tr -d '\r' <"$T/prep5.txt")
wineserver -k 2>/dev/null

echo
[ $fail = 0 ] && echo "all user-folder checks passed" || echo "$fail user-folder check(s) failed"
exit $fail
