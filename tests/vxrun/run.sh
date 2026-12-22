#!/usr/bin/env bash
# vxrunc.exe: which program does it start when the command line has only a name?
# (Windows hands a Debugger only the command line.) Never a program of the same
# name that some other folder's owner registered: it would run with the caller's
# rights. Called by tests/run_wine.sh; also runs alone (after ./build.sh).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/vxrun; B=${1:-$ROOT/out/win7-x64}
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
fail=0
check() { local n=$1; shift; if "$@"; then echo "PASS: $n"; else echo "FAIL: $n (ran: $(ran))"; fail=$((fail+1)); fi; }
ran() { iconv -f UTF-16LE -t UTF-8 "$C/ran.txt" 2>/dev/null || echo nothing; }
mkdir -p "$T"; rm -rf "$WINEPREFIX"; wineboot -i >/dev/null 2>&1; wineserver -w
C=$WINEPREFIX/drive_c; PF="C:\\Program Files"
clang --target=x86_64-w64-windows-gnu -O2 -ffreestanding -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
    -L/usr/lib/wine/x86_64-windows -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 tests/vxrun/whoami.c -o "$T/whoami.exe" -lkernel32 || exit 1
put() { mkdir -p "$C/$(dirname "$1")"; cp "$T/whoami.exe" "$C/$1"; }
reg_mem() { wine reg add 'HKLM\SOFTWARE\VistaExt\Memory' /v "$1" /t REG_SZ /d "" /f /reg:64 >/dev/null 2>&1; }
unreg_all() { wine reg delete 'HKLM\SOFTWARE\VistaExt\Memory' /f /reg:64 >/dev/null 2>&1; }
# go <folder with launch.exe> <folder to start in> <what stands after the name>: the
# launcher starts  vxrunc.exe "FooHelper.exe" <that>, as Windows does for a Debugger entry
go() { rm -f "$C/ran.txt"; put "$1/launch.exe"; printf '%s' "\"C:\\vx\\vxrunc.exe\" \"FooHelper.exe\" $3" > "$C/cmdline.txt"
       ( cd "$C/$2" && timeout 60 wine "C:\\${1//\//\\}\\launch.exe" >"$T/out.txt" 2>&1 ); }
mkdir -p "$C/vx"; cp "$B/vxrunc.exe" "$C/vx/"
is() { [ "$(ran)" = "$1" ]; }
none() { [ ! -f "$C/ran.txt" ]; }
mkdir -p "$C/work"

put users-evil/FooHelper.exe; put good/FooHelper.exe
reg_mem 'C:\users-evil\FooHelper.exe'
go caller work 'FooHelper.exe /svc'
check "a name alone never leads to another folder's program of that name" none
go caller work 'C:\good\FooHelper.exe /svc'
check "a full path in the command line is started" is 'C:\good\FooHelper.exe'
put "Program Files/App/FooHelper.exe"
go "Program Files/App" work 'FooHelper.exe /svc'
check "a name alone: the program beside the one that starts it" is "$PF\\App\\FooHelper.exe"
put "Program Files/Foo/FooHelper.exe"; reg_mem "$PF\\Foo\\FooHelper.exe"
go caller work 'FooHelper.exe /svc'
check "a name alone: the one registered program in Program Files" is "$PF\\Foo\\FooHelper.exe"
put "Program Files/Bar/FooHelper.exe"; reg_mem "$PF\\Bar\\FooHelper.exe"
go caller work 'FooHelper.exe /svc'
check "two of them in Program Files: none is guessed" none
unreg_all
put work/FooHelper.exe
go caller work 'FooHelper.exe /svc'
check "an administrator's program does not get a file of that name from the current folder" none
echo; [ $fail = 0 ] && echo "all vxrun checks passed" || echo "$fail vxrun check(s) failed"; exit $fail
