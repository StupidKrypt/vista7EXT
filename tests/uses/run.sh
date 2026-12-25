#!/usr/bin/env bash
# "What does this program use?" (src/vxpatch/usage.c): vxctl uses <program|folder> <file>, and the list of what
# VistaExt lacks: vxctl lacks <file>. With the system folder that tests/run_wine.sh made (Vista's functions, no more).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
W=${TESTDIR:-$ROOT/out/test}
T=$W/uses
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
fail=0
check() { local n=$1; shift; if "$@"; then echo "PASS: $n"; else echo "FAIL: $n"; fail=$((fail+1)); fi; }
has() { grep -qiE -- "$2" "$1"; }
hasnt() { ! grep -qiE -- "$2" "$1"; }
mkdir -p "$T"; rm -rf "$WINEPREFIX" "$T"/*.txt "$T"/*.csv; wineboot -i >/dev/null 2>&1; wine winecfg -v vista >/dev/null 2>&1; wineserver -w
FAKE=${VX_FAKESYS:-$W/vista-x64/fakesys}            # (run_wine_parts.sh: made by another part)
[ -d "$FAKE" ] || { echo "FAIL: no system folder of the main suite ($W/vista-x64/fakesys)"; exit 1; }
C=$WINEPREFIX/drive_c; mkdir -p "$C/prog/sub" "$C/vx"
cp out/vista-x64/vxctl.exe third_party/winapi/winapi.txt "$C/vx/"
printf 'LIBRARY kernel32.dll\nEXPORTS\n  VxTestNoSuchFunction\n  CallEnclave\n  SetThreadErrorMode\n  ExitProcess\n  GetTickCount\n' > "$T/k.def"
llvm-dlltool -m i386:x86-64 -d "$T/k.def" -l "$T/k.a"
clang --target=x86_64-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows \
    -I/usr/include/wine/msvcrt -D_ACRTIMP= -fuse-ld=lld -nostdlib tests/uses/prog.c -o "$C/prog/sub/prog.exe" -Wl,--entry=start -Wl,--subsystem,windows:6.0 "$T/k.a" \
    || { echo "FAIL: the test program was not built"; exit 1; }
echo "not a program" > "$C/prog/readme.txt"
export VX_SYSDIR=$(winepath -w "$FAKE" 2>/dev/null)
timeout 120 wine "$C/vx/vxctl.exe" uses 'C:\prog' 'C:\out.txt' > "$T/con.txt" 2>&1; rc=$?
tr -d '\r' < "$C/out.txt" > "$T/out.txt" 2>/dev/null; tr -d '\r' < "$C/out.csv" > "$T/out.csv" 2>/dev/null
check "a folder is looked at, with a list as text and as a table" [ $rc = 1 -a -s "$T/out.txt" -a -s "$T/out.csv" ]
check "one program is counted, the text file next to it is not" has "$T/out.txt" "^Files looked at: +1\b"
check "a function no one has is missing, needed at start" has "$T/out.csv" '"MISSING","VxTestNoSuchFunction","kernel32.dll","at start"'
check "one that says \"not supported\" is said to do that" has "$T/out.csv" '"NOT SUPPORTED","CallEnclave","kernel32.dll","at start"'
check "... and the text has it apart from the missing ones" has "$T/out.txt" "NOT SUPPORTED, BUT IT STARTS"
check "a function VistaExt adds is said to be VistaExt's" has "$T/out.csv" '"VistaExt","SetThreadErrorMode","kernel32.dll","at start"'
check "a function Windows has is Windows'" has "$T/out.csv" '"Windows","GetTickCount","kernel32.dll","at start"'
check "what it is for is said (Microsoft's documentation)" has "$T/out.csv" '"GetTickCount".*milliseconds'
check "the first Windows that has it is said" has "$T/out.csv" '"GetDpiForWindow".*"Windows 10 \(14393\)"'
check "a function asked for by its name is found" has "$T/out.csv" '"VistaExt","GetDpiForWindow","user32.dll","by name"'
check "one without documentation, too, if VistaExt knows it" has "$T/out.csv" '"VistaExt","ClosePseudoConsole","kernel32.dll","by name"'
check "a text that is no Windows function is left out" hasnt "$T/out.csv" 'NotAWindowsFunction'
check "an ordinary word that is one, is left out (Sleep)" hasnt "$T/out.csv" '"Sleep"'
check "a Windows Runtime class is found and is missing" has "$T/out.csv" '"MISSING","Windows.UI.Notifications.ToastNotificationManager"'
check "a class VistaExt has is VistaExt's" has "$T/out.csv" '"VistaExt","Windows.UI.ViewManagement.UISettings"'
check "a DLL of newer Windows, named in the program, is missing" has "$T/out.csv" '"MISSING","","cldapi.dll","by name"'
check "the text starts with what is missing" has "$T/out.txt" "VxTestNoSuchFunction"
check "it says which features are used" has "$T/out.txt" "Notifications"
check "it names the source of the descriptions" has "$T/out.txt" "Creative Commons"
timeout 120 wine "$C/vx/vxctl.exe" uses 'C:\prog\readme.txt' 'C:\no.txt' > "$T/con2.txt" 2>&1; rc=$?
check "something that is no program: said, no list" [ $rc = 2 -a ! -e "$C/no.txt" ]
timeout 120 wine "$C/vx/vxctl.exe" lacks 'C:\lacks.txt' > "$T/con3.txt" 2>&1; rc=$?
tr -d '\r' < "$C/lacks.txt" > "$T/lacks.txt" 2>/dev/null; tr -d '\r' < "$C/lacks.csv" > "$T/lacks.csv" 2>/dev/null
check "the list of what VistaExt lacks is written" [ $rc = 0 -a -s "$T/lacks.csv" ]
check "a function of Windows 10 nobody added is on it" has "$T/lacks.csv" '"CfRegisterSyncRoot","cldapi.dll"'
check "one that only says \"not supported\" is still on it" has "$T/lacks.csv" '^"CallEnclave"'
check "a function VistaExt adds is not" hasnt "$T/lacks.csv" '"SetThreadErrorMode"'
check "one VistaExt gives only by name (GetProcAddress) is not" hasnt "$T/lacks.csv" '"GetNetworkConnectivityHint'
check "a function Windows has is not" hasnt "$T/lacks.csv" '"CreateFileW"'
check "one that VistaExt only passes on, and this Windows lacks, is on it" has "$T/lacks.csv" '^"AccessCheckByTypeResultList"'
check "one the documentation puts only into a wrong DLL is not (CoGetInstanceFromFile)" hasnt "$T/lacks.csv" '^"CoGetInstanceFromFile"'
check "a macro of the headers is not (CreateFile)" hasnt "$T/lacks.csv" '^"CreateFile"'
check "C++ code of the headers is not (Ellipse)" hasnt "$T/lacks.csv" '^"Ellipse"'
check "one the documentation puts into another DLL is not (GetModuleInformation)" hasnt "$T/lacks.csv" '^"GetModuleInformation"'
rm "$C/vx/winapi.txt"
timeout 120 wine "$C/vx/vxctl.exe" uses 'C:\prog' 'C:\out2.txt' >/dev/null 2>&1
check "without the list of functions it still says what is missing" has <(tr -d '\r' < "$C/out2.csv") '"MISSING","VxTestNoSuchFunction"'
wineserver -k 2>/dev/null
echo "RESULT: $fail failed"
exit $fail
