#!/usr/bin/env bash
# Image File Execution Options when VistaExt was stopped in the middle of writing or removing them (the service killed, a
# write blocked by a scanner): whatever the state, "undo" and "undoall" must leave nothing that names VistaExt - a program
# whose entry names a deleted vxload.dll does not start any more - and never touch what other tools wrote.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/ifeo; B=${1:-win7-x64}; fail=0
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w
C=$WINEPREFIX/drive_c; mkdir -p "$C/app"; cp "out/$B/vxpatch.exe" "$T/vxpatch.exe"; cp "out/$B/vxload.dll" "$C/windows/system32/"
cp "out/$B/vxupd.exe" "$C/app/half.exe"; cp "$C/app/half.exe" "$C/app/other.exe"
I='HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options'; M='HKLM\SOFTWARE\VistaExt\Memory'
w() { timeout 60 wine "$@" >/dev/null 2>&1; }
val() { timeout 60 wine reg query "$I\\$1" /v "$2" /reg:64 2>/dev/null | tr -d '\r' | awk -v n="$2" '$1==n{print $3}'; }
has() { timeout 60 wine reg query "$I\\$1" /reg:64 >/dev/null 2>&1; }
ok() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: [$3], not [$2]"; fail=$((fail+1)); fi; }
gone() { if has "$2"; then echo "FAIL: $1: the entry is still there:"; timeout 60 wine reg query "$I\\$2" /reg:64 | tr -d '\r'; fail=$((fail+1)); else echo "PASS: $1"; fi; }
listed() { w reg add "$M" /v 'C:\app\half.exe' /t REG_SZ /d "" /f /reg:64; }
clean() { w reg delete "$I\\half.exe" /f /reg:64; w reg delete "$I\\half.exe" /f /reg:32; w reg delete "$M" /f /reg:64; w reg delete "$M" /f /reg:32; }
half() { w reg add "$I\\half.exe" /v GlobalFlag /t REG_DWORD /d 256 /f /reg:64; w reg add "$I\\half.exe" /v VerifierDlls /t REG_SZ /d vxload.dll /f /reg:64; }
P=$(winepath -w "$T/vxpatch.exe")

w "$P" /force 'C:\app\half.exe'; ok "a registration: the verifier" 0x100 "$(val half.exe GlobalFlag)"; ok "... vxload.dll" vxload.dll "$(val half.exe VerifierDlls)"
w "$P" /undo 'C:\app\half.exe'; gone "undone" half.exe

clean; listed; half; w "$P" /undo 'C:\app\half.exe'; gone "stopped before the mark was written, then undone" half.exe
clean; listed; half; w "$P" /force 'C:\app\half.exe'; ok "stopped before the mark, registered again" 1 "$(val half.exe VistaExt | sed 's/0x//')"
w "$P" /undo 'C:\app\half.exe'; gone "... then undone: Windows' verifier is not left on" half.exe
clean; w reg add "$I\\half.exe" /v VistaExt /t REG_DWORD /d 1 /f /reg:64; listed; w "$P" /undo 'C:\app\half.exe'; gone "stopped right after the mark, then undone" half.exe
clean; half; w "$P" /undoall; gone "an entry nothing lists any more: undoall" half.exe
clean; half; w reg add "$I\\half.exe" /v VistaExt /t REG_DWORD /d 1 /f /reg:64; w "$P" /undoall; gone "... with the mark: undoall" half.exe
clean; w reg add "$I\\half.exe" /v VistaExtSetDebugger /t REG_DWORD /d 1 /f /reg:64; w reg add "$I\\half.exe" /v Debugger /t REG_SZ /d 'C:\Program Files\VistaExt\vxrun.exe' /f /reg:64
w "$P" /undoall; gone "an arrival stopped half-way: undoall" half.exe
clean; w reg add "$I\\half.exe" /v VistaExtArriving /t REG_DWORD /d 2 /f /reg:64; w reg add "$I\\half.exe" /v VistaExtSetDebugger /t REG_DWORD /d 1 /f /reg:64
w reg add "$I\\half.exe" /v Debugger /t REG_SZ /d 'C:\Program Files\VistaExt\vxrun.exe' /f /reg:64; w "$P" /undoall; gone "an arrival nothing lists: undoall" half.exe

# another tool's entries
clean; w reg add "$I\\half.exe" /v GlobalFlag /t REG_DWORD /d 2 /f /reg:64; w reg add "$I\\half.exe" /v VerifierDlls /t REG_SZ /d other.dll /f /reg:64
w reg add "$I\\half.exe" /v Debugger /t REG_SZ /d 'C:\dbg.exe' /f /reg:64
w "$P" /force 'C:\app\half.exe'; ok "with another tool's: both flags" 0x102 "$(val half.exe GlobalFlag)"
w "$P" /undo 'C:\app\half.exe'; ok "... its flags are back" 0x2 "$(val half.exe GlobalFlag)"; ok "... its DLL is back" other.dll "$(val half.exe VerifierDlls)"; ok "... its debugger" 'C:\dbg.exe' "$(val half.exe Debugger)"
w "$P" /undoall; ok "... undoall leaves it alone" other.dll "$(val half.exe VerifierDlls)"
w reg add "$I\\other.exe" /v GlobalFlag /t REG_DWORD /d 256 /f /reg:64; w reg add "$I\\other.exe" /v VerifierDlls /t REG_SZ /d vrfcore.dll /f /reg:64; w "$P" /undoall
ok "a program under Application Verifier" 0x100 "$(val other.exe GlobalFlag)"

# repair: what a tool took away comes back
clean; w "$P" /force 'C:\app\half.exe'; w reg delete "$I\\half.exe" /v VerifierFlags /f /reg:64; w reg delete "$I\\half.exe" /v VerifierDlls /f /reg:64
w "$P" /force 'C:\app\half.exe'; ok "repair: vxload.dll" vxload.dll "$(val half.exe VerifierDlls)"; ok "repair: the verifier's own checks stay off" 0x80000000 "$(val half.exe VerifierFlags)"
w "$P" /undo 'C:\app\half.exe'; gone "... and undone" half.exe
wineserver -k 2>/dev/null
echo; [ $fail = 0 ] && echo "all checks of interrupted registrations passed" || echo "$fail checks of interrupted registrations failed"; [ $fail = 0 ]
