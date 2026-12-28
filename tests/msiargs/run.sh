#!/usr/bin/env bash
# Opening an .msi with parameters (start /wait x.msi /qn PROP=1): Windows Installer gets them, and a silent installation
# shows no message. Called by tests/run_msi.sh, which makes the package (or MSI=<a package that needs a fix>).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/msiargs; fail=0
MSI=${MSI:-${TESTDIR:-$ROOT/out/test}/msi/modern.msi}; [ -f "$MSI" ] || { echo "FAIL: no $MSI (tests/run_msi.sh makes it)"; exit 1; }
MSI=$(realpath "$MSI")
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d;msiexec.exe=n"
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w
C=$WINEPREFIX/drive_c; mkdir -p "$C/p q"; cp "$MSI" "$C/p q/my app.msi"
clang --target=x86_64-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows \
    -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows tests/msiargs/msiexec.c -o "$T/msiexec.exe" \
    -Wl,--entry=start -Wl,--subsystem,windows:6.0 -lkernel32 || { echo "FAIL: does not build"; exit 1; }
rm -f "$C/windows/system32/msiexec.exe"; cp "$T/msiexec.exe" "$C/windows/system32/"
wine reg add 'HKLM\SOFTWARE\VistaExt' /v Enabled /t REG_DWORD /d 1 /f /reg:64 >/dev/null 2>&1
ok() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: got [$2], wanted [$3]"; fail=$((fail+1)); fi; }
got() { tr -d '\r' < "$C/msiexec.txt" 2>/dev/null | sed -E 's/^"?[^"]*msiexec\.exe"? +//; s/"[^"]*my app\.msi"/PKG/; s/ +$//'; rm -f "$C/msiexec.txt"; }
nolog() { sed -E 's/ \/l\*v "[^"]*VistaExt-msi-[0-9]+\.log"//'; }
for b in vista-x64 win7-x64 win8-x64; do
    D="$C/vx-$b"; mkdir -p "$D"; cp out/$b/*.exe out/$b/*.dll "$D/" 2>/dev/null
    timeout 60 wine "C:\\vx-$b\\vxcenter.exe" /register >/dev/null 2>&1
    cmd=$(wine reg query 'HKLM\SOFTWARE\Classes\Msi.Package\shell\Open\command' /ve 2>/dev/null | tr -d '\r' | sed -n 's/.*REG_SZ *//p')
    ok "$b: the command of .msi files takes parameters" "$(grep -c "msifix.exe.*%\*" <<<"$cmd")" 1
    # as Explorer and "start" run it: %1 the file, %* what follows
    open() { local c=${cmd//%1/C:\\p q\\my app.msi}; c=${c//%\*/$1}; printf '@echo off\r\n%s\r\nexit /b %%errorlevel%%\r\n' "$c" > "$C/o.cmd"
             timeout 40 wine cmd /c 'C:\o.cmd' < /dev/null >/dev/null 2>&1; code=$?; }
    open '/qn PROP="a b" INSTALLDIR="C:\Program Files\X\"'; g=$(got)
    ok "$b: they reach Windows Installer as they are" "$(nolog <<<"$g")" '/i PKG /qn PROP="a b" INSTALLDIR="C:\Program Files\X\"'
    ok "$b: with VistaExt's log" "$(grep -c 'VistaExt-msi-' <<<"$g")" 1
    open '/passive /l*vx "C:\my.log"'; g=$(got)
    ok "$b: a log the user asks for is the only one" "$g" '/i PKG /passive /l*vx "C:\my.log"'
    open ''; g=$(got)
    ok "$b: none: as before" "$(nolog <<<"$g")" '/i PKG'
    long=$(printf 'P%.0s' $(seq 1 1500)); open "/qn LONG=$long"; g=$(got)
    ok "$b: long ones, too" "$(nolog <<<"$g" | wc -c)" $((${#long} + 17))
    # an error in a silent installation, from a program without a console: no message, its code comes back
    s=$(date +%s); VX_MSI_CODE=1603 timeout 25 wine start /wait 'C:\p q\my app.msi' /qn A=1 </dev/null >/dev/null 2>&1; code=$?; wineserver -k; got >/dev/null
    ok "$b: silent means silent ($(( $(date +%s) - s )) s)" $code $((1603 % 256))
done
echo; [ $fail = 0 ] && echo "all checks of .msi parameters passed" || echo "$fail check(s) of .msi parameters failed"
exit $fail
