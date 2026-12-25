#!/usr/bin/env bash
# Setup looks at what it installed. A user's Windows Defender took one of VistaExt's files in the middle of an update, and Setup
# still said that VistaExt was updated. Here a loop plays the antivirus program: it removes one file
#   - from the unpacked files, before they are copied: Setup must stop, with the earlier version whole;
#   - from the system folder, after it was copied:      Setup must not say that it is done, and name the file.
# Result codes: 0 whole, 2 not complete, 6 stopped before anything was changed.
set -uo pipefail
cd "$(dirname "$0")/../.."
B=${TESTDIR:-$PWD/out/test}/verify
if [ $# = 0 ]; then                                       # the three parts side by side, each with its own Wine
    mkdir -p "$B"
    for p in ${PARTS:-before after others}; do "$0" $p > "$B/$p.txt" 2>&1 & done; wait
    cat "$B"/{before,after,others}.txt
    [ "$(cat "$B"/{before,after,others}.txt | grep -c '^0 failure(s)')" = 3 ]; exit
fi
P=$1; T=$B/$1; X=${VX_DIST:-$PWD/out/dist}/VistaExtSetup.exe; fail=0
[ -f "$X" ] || { echo "FAIL: no $X (run ./package.sh first)"; exit 1; }
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d;fc.exe,findstr.exe=n"
expect() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1 (got $3, wanted $2)"; fail=$((fail+1)); fi; }
wineserver -k 2>/dev/null; rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1
wine winecfg -v vista >/dev/null 2>&1; wineserver -w
for v in "" /reg:64; do
    wine reg delete 'HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion' /v CurrentMajorVersionNumber /f $v >/dev/null 2>&1
done
C=$WINEPREFIX/drive_c; S64=$C/windows/system32; S32=$C/windows/syswow64; VX="$C/Program Files/VistaExt"; LOG=$C/ProgramData/VistaExt/setup.log
for x in fc findstr; do                                  # (Wine's own cannot do what install.cmd needs: see run.sh)
    clang --target=x86_64-w64-windows-gnu -O2 -ffreestanding -fno-builtin -mno-stack-arg-probe -I/usr/include/wine/windows \
        -I/usr/include/wine/msvcrt -c tests/install/$x.c -o "$T/$x.o" &&
    clang --target=x86_64-w64-windows-gnu -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows "$T/$x.o" -lkernel32 \
        -Wl,-subsystem,console -o "$T/$x.exe" || { echo "FAIL: $x.exe does not build"; exit 1; }
    rm -f "$S64/$x.exe"; cp "$T/$x.exe" "$S64/$x.exe"
done
setup() { timeout 600 wine "$X" /quiet /norestorepoint /noruntimes "$@" >/dev/null 2>&1; r=$?; tr -d '\r' < "$LOG" > "$T/log.txt" 2>/dev/null; }
sums() { (cd "$C" && sha256sum windows/system32/*vx*.dll windows/syswow64/*vx*.dll "Program Files/VistaExt/"*.exe 2>/dev/null | sort -k2); }

setup; expect "a whole install: 0" 0 $r
grep -q '^Checked: all [0-9]* files are in place' "$T/log.txt"; expect "... and the log says that it was checked" 0 $?
n=$(sed -n 's/^Checked: all \([0-9]*\) files.*/\1/p' "$T/log.txt"); [ "${n:-0}" -gt 100 ]; expect "... all of them (${n:-0})" 0 $?

if [ $P = others ]; then
grep -q "antivirus program is on" "$T/log.txt"; expect "no Defender here: no word about it" 1 $?
# a service of that name (Defender's), and its switch in the registry
wine sc create WinDefend binPath= 'C:\windows\system32\spoolsv.exe' >/dev/null 2>&1; wine sc start WinDefend >/dev/null 2>&1
K='HKLM\SOFTWARE\Microsoft\Windows Defender\Real-Time Protection'
setup; grep -q "antivirus program is on" "$T/log.txt"; expect "Defender is on: noticed" 0 $?
expect "... and that alone stops nothing" 0 $r
wine reg add "$K" /v DisableRealtimeMonitoring /t REG_DWORD /d 1 /f /reg:64 >/dev/null 2>&1
setup; grep -q "antivirus program is on" "$T/log.txt"; expect "its real-time protection turned off: no word about it" 1 $?
wine sc stop WinDefend >/dev/null 2>&1; wine sc delete WinDefend >/dev/null 2>&1
fi

if [ $P = before ]; then
printf x >> "$S64/dnsvx.dll"; sums > "$T/before.txt"      # (so that a copy of this one would be noticed)
( for i in $(seq 6000); do rm "$C"/windows/[Tt]emp/VistaExtSetup.*/vista/x64/olevx.dll 2>/dev/null && break; sleep 0.02; done ) & p=$!
setup; kill $p 2>/dev/null; wait $p 2>/dev/null
expect "a file taken from the unpacked ones: Setup stops" 6 $r
grep -q '^Missing or blocked: .*olevx.dll' "$T/log.txt"; expect "... and the log names it" 0 $?
sums | cmp -s - "$T/before.txt"; expect "... the earlier version is as it was" 0 $?
ls -d "$C"/windows/[Tt]emp/VistaExtSetup.* >/dev/null 2>&1; expect "... and nothing is left in Temp" 2 $?

fi; if [ $P = after ]; then
gone() {      # <file> <text for the log>: taken once install.cmd is through with it
    rm -f "$LOG"
    ( for i in $(seq 6000); do grep -q 'file(s) added' "$LOG" 2>/dev/null && { rm -f "$1"; break; }; sleep 0.02; done ) & p=$!
    setup; kill $p 2>/dev/null; wait $p 2>/dev/null
    expect "$2 taken after it was copied: not done" 2 $r
    grep -q "^Missing or blocked: .*$2" "$T/log.txt"; expect "... and the log names it" 0 $?
}
gone "$S64/dnsvx.dll" 'System32\\dnsvx.dll'
gone "$S32/uservx.dll" 'SysWOW64\\uservx.dll'
gone "$VX/vxpatch.exe" 'VistaExt\\vxpatch.exe'
gone "$VX/VistaExtSetup.exe" 'VistaExt\\VistaExtSetup.exe'
O=$X; X=$T/VistaExtSetup.exe; cp "$O" "$X"          # the setup file itself, while it runs (Security Essentials on Windows 7)
gone "$X" 'VistaExtSetup.exe'; X=$O
setup; expect "once the antivirus program leaves them alone, running it again repairs it" 0 $r

fi; if [ $P = others ]; then
# somebody else's DLL of that name stays, and that is no fault of the installation
wine cmd /c "$(winepath -w "$VX/uninstall.cmd" 2>/dev/null)" /quiet >/dev/null 2>&1; wineserver -w
cp /usr/lib/wine/x86_64-windows/version.dll "$S64/mx.dll"; cp "$S64/mx.dll" "$T/foreign.dll"
setup; expect "a DLL of Windows' own is left alone, and Setup is content" 0 $r
cmp -s "$S64/mx.dll" "$T/foreign.dll"; expect "... it is still there" 0 $?

# the release folder without Setup: a file missing from it stops install.cmd before it changes anything
K=$T/kit; cp -r "${VX_DIST:-$PWD/out/dist}/VistaExt" "$K"; rm "$K/vista/x86/shcore.dll" 2>/dev/null || rm "$K/vista/x86/olevx.dll"
sums > "$T/before.txt"
(cd "$K" && timeout 300 wine cmd /c install.cmd /quiet) > "$T/folder.txt" 2>&1; r=$?
expect "install.cmd with a file missing from its folder: nothing changed" 1 $r
sums | cmp -s - "$T/before.txt"; expect "... really nothing" 0 $?
fi
wineserver -k 2>/dev/null
echo; echo "$fail failure(s)"; exit $((fail > 0))
