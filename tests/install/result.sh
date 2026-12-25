#!/usr/bin/env bash
# A 32-bit command prompt on 64-bit Windows starts these scripts again in the 64-bit one: how that one ended must come back
# (Setup is a 32-bit program and asks). And Setup unpacks into a folder whose parent only administrators can change.
set -uo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/result; fail=0
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
expect() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1 (got $3, wanted $2)"; fail=$((fail+1)); fi; }
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w
S=$WINEPREFIX/drive_c/windows/Sysnative; mkdir -p "$S" "$T/a ! b"
printf 'int __stdcall main(void); __declspec(dllimport) void __stdcall ExitProcess(unsigned); __declspec(dllimport) int __stdcall DeleteFileW(const unsigned short *);
void start(void) { DeleteFileW(L"gone.cmd"); ExitProcess(7); }\n' > "$T/seven.c"
clang --target=x86_64-w64-windows-gnu -w -O2 -ffreestanding -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows "$T/seven.c" -o "$S/cmd.exe" -Wl,--entry=start -Wl,--subsystem,console -lkernel32 || exit 1
for f in installer/{install,uninstall,vx-diagnostics}.cmd webview2/vx-webview2-setup.cmd; do
    n=$(basename $f); sed 's/\r*$/\r/' $f > "$T/a ! b/$n"
    printf '@set PROCESSOR_ARCHITEW6432=AMD64\r\n@call "%s" /quiet\r\n@echo result %%errorlevel%%\r\n' "$n" > "$T/a ! b/t.cmd"
    r=$(cd "$T/a ! b" && timeout 30 wine cmd /c t.cmd 2>/dev/null | tr -d '\r' | grep '^result')
    w=7; [ $n = uninstall.cmd ] && w=1        # (0 or not is all it can tell)
    expect "$n: the 64-bit one's result comes back" "result $w" "$r"
done
# uninstall.cmd deletes itself while the 32-bit one waits
sed 's/\r*$/\r/' installer/uninstall.cmd > "$T/a ! b/gone.cmd"
(cd "$T/a ! b" && timeout 30 wine cmd /c "set PROCESSOR_ARCHITEW6432=AMD64&gone.cmd" >/dev/null 2>&1); r=$?
[ -e "$T/a ! b/gone.cmd" ] && r="not deleted"
expect "uninstall.cmd, gone by then: the result comes back" 1 "$r"
# Setup with a Temp that is not there: it does not unpack there
if [ -f out/dist/VistaExtSetup.exe ]; then
    wine winecfg -v vista >/dev/null 2>&1; wineserver -w
    (TEMP='C:\nowhere' TMP='C:\nowhere' timeout 60 wine out/dist/VistaExtSetup.exe /quiet /norestorepoint >/dev/null 2>&1) &
    for i in $(seq 24); do ls -d "$WINEPREFIX"/drive_c/windows/[Tt]emp/VistaExtSetup.* >/dev/null 2>&1 && break; sleep 0.5; done
    ls -d "$WINEPREFIX"/drive_c/windows/[Tt]emp/VistaExtSetup.* >/dev/null 2>&1; expect "Setup unpacks into Windows' own Temp" 0 $?
fi
wineserver -k 2>/dev/null; wait
echo; [ $fail = 0 ] && echo "all checks of the scripts' results passed" || echo "$fail check(s) of the scripts' results failed"
exit $fail
