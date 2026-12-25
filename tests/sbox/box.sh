#!/usr/bin/env bash
# vxrun.exe, Vista's build: a program that Explorer starts inside a job which it
# may not leave (the Run key's) must not stay in there (after ./build.sh; Wine).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/box
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d;explorer.exe=n,b"
fail=0
mkdir -p "$T"; rm -rf "$WINEPREFIX"; WINEDLLOVERRIDES="mscoree,mshtml=" wineboot -i >/dev/null 2>&1; wineserver -w
C=$WINEPREFIX/drive_c
clang --target=x86_64-w64-windows-gnu -O2 -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows -I/usr/include/wine/msvcrt \
    -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows -Wl,--entry=mainCRTStartup -Wl,--subsystem,windows:6.0 tests/sbox/box.c \
    -o "$T/box.exe" -lkernel32 -luser32 -lntdll || exit 1
wine reg add 'HKLM\SOFTWARE\VistaExt\Memory' /v 'C:\app\Foo.exe' /t REG_SZ /d "" /f /reg:64 >/dev/null 2>&1
wineserver -w                                     # (Wine's own Explorer is gone before it is replaced)
mkdir -p "$C/vx" "$C/app" "$C/work"; cp "$T/box.exe" "$C/app/Foo.exe"; cp "$T/box.exe" "$C/app/other.exe"; cp "$T/box.exe" "$C/windows/explorer.exe"
printf '%s' '"C:\vx\vxrun.exe" "Foo.exe" "C:\app\Foo.exe" /at sign-in' > "$C/cmdline.txt"
run() {   # run <build> <starter> <expected> <what>
    cp "$ROOT/out/$1/vxrun.exe" "$C/vx/"; rm -f "$C/ran.txt"
    timeout 60 wine "$2" >/dev/null 2>&1; local rc=$? got; got=$(cat "$C/ran.txt" 2>/dev/null || echo nothing)
    # (the priority class of a program left in there is not checked: Wine starts it with the normal one)
    if [[ "$got" = "$3"*" C:\\work kept \"C:\\app\\Foo.exe\" /at sign-in" ]] && [ $rc = 42 ]; then echo "PASS: $4"
    else echo "FAIL: $4 (exit $rc: $got)"; fail=$((fail+1)); fi
}
run vista-x64 'C:\windows\explorer.exe' "nojob explorer.exe normal" "Vista: a program of the Run key starts outside Explorer's box"
# (a job whose programs may leave it is left as it is: not to be seen here, Wine does not say so)
run vista-x64 'C:\app\other.exe' "job vxrun.exe" "Vista: any other program's job holds what is in it"
run win7-x64 'C:\windows\explorer.exe' "job vxrun.exe" "7: nothing is changed (its Explorer has no box)"
wine reg delete 'HKLM\SOFTWARE\VistaExt\Memory' /f /reg:64 >/dev/null 2>&1; wineserver -w
run vista-x64 'C:\windows\explorer.exe' "job vxrun.exe" "Vista: a program that VistaExt does not run stays as it would be"
wineserver -k 2>/dev/null
echo; [ $fail = 0 ] && echo "all box checks passed" || echo "$fail box check(s) failed"; exit $fail
