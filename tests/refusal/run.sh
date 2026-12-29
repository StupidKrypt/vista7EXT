#!/usr/bin/env bash
# Programs that say this Windows is too old (src/common/refusal.h, used by
# the tray icon and the service): the words, and what the service does with
# a program that said them and closed (vxauto /refused: from then on it is
# told the Windows version VistaExt reports).
# Called by tests/run_wine.sh; also runs alone (after ./build.sh).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}/refusal
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
WINEBIN=$(command -v wine)
wine() { timeout 300 "$WINEBIN" "$@"; }
fail=0
check() { local n=$1; shift; if "$@"; then echo "PASS: $n"; else echo "FAIL: $n"; fail=$((fail+1)); fi; }
mkdir -p "$T"; rm -rf "$WINEPREFIX"; wineboot -i >/dev/null 2>&1
wine winecfg -v vista >/dev/null 2>&1; wineserver -w

for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read arch winarch an <<<"$a"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    rm -f "$T/refusal-$an.exe"
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/refusal/refusaltest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$T/refusal-$an.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
    [ -f "$T/refusal-$an.exe" ] || { check "$an tests/refusal/refusaltest.c builds" false; continue; }
    wine "$T/refusal-$an.exe" >"$T/refusal-$an.txt" 2>&1; rc=$?
    tr -d '\r' <"$T/refusal-$an.txt" | grep "^BAD"
    check "$an the words of a refusal" [ $rc = 0 ]
done

# the service: a program (it starts by itself, VistaExt does not run it) said
# "Windows Vista is not supported" and closed
AUTO=$ROOT/out/vista-x64/vxauto.exe
A=$WINEPREFIX/drive_c/apps/old
mkdir -p "$A"
printf '#include <windows.h>\nvoid start(void) { ExitProcess(0); }\n' > "$T/plain.c"
clang --target=x86_64-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows \
    -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows "$T/plain.c" -o "$A/app.exe" \
    -Wl,--entry=start -Wl,--subsystem,windows:6.0 -lkernel32
cp "$A/app.exe" "$A/app10.exe"; cp "$A/app.exe" "$A/fine.exe"
wine reg add 'HKLM\SOFTWARE\VistaExt' /v Enabled /t REG_DWORD /d 1 /f /reg:64 >/dev/null 2>&1
wine reg add 'HKLM\SOFTWARE\VistaExt' /v Version /t REG_SZ /d WIN11 /f /reg:64 >/dev/null 2>&1
layer() { "$WINEBIN" reg query 'HKLM\SOFTWARE\VistaExt\Layers' /v "$1" /reg:64 2>/dev/null | tr -d '\r' | awk '$2 == "REG_SZ" {print $NF}'; }
wine "$AUTO" /refused 'C:\apps\old\app.exe' 'Windows Vista is not supported.' >"$T/r1.txt" 2>&1
tr -d '\r' <"$T/r1.txt" | tail -1
check "refused, no Windows named: told the reported version (WIN11)" [ "$(layer 'C:\apps\old\app.exe')" = WIN11 ]
check "refused: it is in VistaExt's list" bash -c "'$WINEBIN' reg query 'HKLM\\SOFTWARE\\VistaExt\\Memory' /reg:64 2>/dev/null | grep -qi 'old\\\\app.exe'"
wine "$AUTO" /refused 'C:\apps\old\app10.exe' 'This app only runs on Windows 10' >/dev/null 2>&1
check "refused, Windows 10 named: told at least that (the reported WIN11 is newer)" [ "$(layer 'C:\apps\old\app10.exe')" = WIN11 ]
wine "$AUTO" /refused 'C:\apps\old\fine.exe' 'Do you want to save changes?' >/dev/null 2>&1
check "not a refusal: left alone" [ -z "$(layer 'C:\apps\old\fine.exe')" ]
wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v 'C:\apps\old\app.exe' /t REG_SZ /d REAL /f /reg:64 >/dev/null 2>&1
wine "$AUTO" /refused 'C:\apps\old\app.exe' 'Windows Vista is not supported.' >/dev/null 2>&1
check "the user chose the real version for it: kept" [ "$(layer 'C:\apps\old\app.exe')" = REAL ]
cp "$A/app.exe" "$A/maetro.exe"
wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v 'C:\apps\old\maetro.exe' /t REG_SZ /d 'WIN10 WEBVIEW2 NO_TLS' /f /reg:64 >/dev/null 2>&1
wine "$AUTO" /refused 'C:\apps\old\maetro.exe' 'This version is designed for old versions of Windows.' >/dev/null 2>&1
check "made for older Windows: told the real version from now on" bash -c "'$WINEBIN' reg query 'HKLM\SOFTWARE\VistaExt\Layers' /v 'C:\apps\old\maetro.exe' /reg:64 | grep -q 'REG_SZ *REAL'"
# too new and too old for it: Windows 10 and Vista both refused (Multi Theft Auto's setup for 7 to 8.1): one in between
whole() { "$WINEBIN" reg query 'HKLM\SOFTWARE\VistaExt\Layers' /v "$1" /reg:64 2>/dev/null | tr -d '\r' | sed -n 's/.*REG_SZ *//p'; }
says() { wine "$AUTO" /refused "$1" "$2" >/dev/null 2>&1; }
M='C:\apps\old\maetro.exe'; OLD='This version is designed for old versions of Windows.'; NEW='This program requires Windows 7 or later.'
says "$M" "$NEW"; check "then too old for it: the next newer one, its other settings stay" [ "$(whole "$M")" = 'WIN7 WEBVIEW2 NO_TLS' ]
says "$M" "$NEW"; check "still too old: one more" [ "$(whole "$M")" = 'WIN8 WEBVIEW2 NO_TLS' ]
says "$M" "$OLD"; says "$M" "$NEW"; check "that was too new: below it" [ "$(whole "$M")" = 'WIN7 WEBVIEW2 NO_TLS' ]
says "$M" "$NEW"; check "nothing left in between: it stays" [ "$(whole "$M")" = 'WIN7 WEBVIEW2 NO_TLS' ]
says "$M" 'You must be running Windows 11 to continue.'; check "never what it called too new" [ "$(whole "$M")" = 'WIN7 WEBVIEW2 NO_TLS' ]
wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "$M" /t REG_SZ /d REAL /f /reg:64 >/dev/null 2>&1
says "$M" "$NEW"; check "the user chose the real version since: kept" [ "$(whole "$M")" = REAL ]
cp "$A/app.exe" "$A/both.exe"; B='C:\apps\old\both.exe'
says "$B" "$NEW"; says "$B" "$OLD"; check "it refused this Windows before: not told that one again" [ "$(whole "$B")" = WIN7 ]
wine reg delete 'HKLM\SOFTWARE\VistaExt' /v Version /f /reg:64 >/dev/null 2>&1
wine "$AUTO" /refused 'C:\apps\old\app10.exe' 'x' >/dev/null 2>&1
mkdir -p "$WINEPREFIX/drive_c/apps/b"; cp "$A/app.exe" "$WINEPREFIX/drive_c/apps/b/b.exe"
wine "$AUTO" /refused 'C:\apps\b\b.exe' 'This program requires Windows 7 or later.' >/dev/null 2>&1
check "no reported version set: Windows 10" [ "$(layer 'C:\apps\b\b.exe')" = WIN10 ]
# what is private, out of files: vxctl private, and VistaExt's own log
P=$WINEPREFIX/drive_c/priv; rm -rf "$P"; mkdir -p "$P/in"
python3 -I - "$P" <<'PY'
import sys,os
p=sys.argv[1]; t='x C:\\Users\\Jane Doe\\a.log -token=abc \u00e9 jane@example.org\r\n'
def put(f,b): open(p+'/'+f,'wb').write(b)
put('u8.txt',t.encode()); put('in/u16.log',b'\xff\xfe'+t.encode('utf-16-le')); put('in/ansi.csv',t.encode('cp1252'))
put('bin.txt',t.encode()+b'\0'); put('nomark.log',t.encode('utf-16-le')); put('crash.dmp',t.encode()); put('clean.txt',b'nothing\r\n'); put('target.dat',t.encode())
os.link(p+'/target.dat',p+'/linked.txt')
os.utime(p+'/u8.txt',(1e9,1e9))
PY
wine "$ROOT/out/vista-x64/vxctl.exe" private 'C:\priv' >"$T/priv.txt" 2>&1
python3 -I - "$P" <<'PY' > "$T/privcheck.txt"
import sys,os
p=sys.argv[1]; r=lambda f:open(p+'/'+f,'rb').read()
w='x C:\\Users\\***\\a.log -token=*** \u00e9 ***\r\n'
for n,ok in (('UTF-8',r('u8.txt')==w.encode()),('UTF-16',r('in/u16.log')==b'\xff\xfe'+w.encode('utf-16-le')),('UTF-16 without its mark',r('nomark.log')==w.encode('utf-16-le')),('the code page',r('in/ansi.csv')==w.encode('cp1252')),
             ('a file that is not a text is left alone',b'Jane' in r('bin.txt') and b'Jane' in r('crash.dmp')),('a file with two names is left alone',b'Jane' in r('linked.txt')),
             ('times stay',int(os.path.getmtime(p+'/u8.txt'))==10**9)): print(('ok  ' if ok else 'BAD ')+n)
PY
cat "$T/privcheck.txt"; tr -d '\r' <"$T/priv.txt" | tail -1
check "vxctl private cleans files, and only texts" bash -c "! grep -q BAD '$T/privcheck.txt' && grep -q '4 file(s) changed' '$T/priv.txt'"
mkdir -p "$WINEPREFIX/drive_c/users/janedoe/Downloads"; cp "$A/app.exe" "$WINEPREFIX/drive_c/users/janedoe/Downloads/app.exe"
wine "$AUTO" /refused 'C:\users\janedoe\Downloads\app.exe' 'Windows Vista is not supported.' >/dev/null 2>&1
find "$WINEPREFIX/drive_c/ProgramData" -name '*.log' -exec cat {} + > "$T/ownlogs.txt" 2>/dev/null
check "VistaExt's own logs have no user names" bash -c "grep -q 'sers.[*][*][*].Downloads' '$T/ownlogs.txt' && ! grep -qi janedoe '$T/ownlogs.txt'"

wineserver -k 2>/dev/null
echo
[ $fail = 0 ] && echo "all refusal checks passed" || echo "$fail refusal check(s) failed"
exit $fail
