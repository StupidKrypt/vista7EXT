#!/usr/bin/env bash
# Vista: Microsoft's Visual C++ setups from 14.30 on refuse it, and with them every setup that brings one along.
# The service has vxrun started for their names (register.c, vxp_redists); vxrun then has VistaExt put the runtime
# in place for the programs it runs, and says "done" only if it is there. Everything else of those names starts as
# always. Stand-ins for Microsoft's setup and for vxctl.exe here. Called by tests/run_wine.sh.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/redist; B=$ROOT/out/vista-x64
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
fail=0
check() { local n=$1; shift; if "$@"; then echo "PASS: $n"; else echo "FAIL: $n (exit $rc; $(tr -d '\r' < "$C/ran.txt" 2>/dev/null | tr '\n' ';'))"; fail=$((fail+1)); fi; }
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wine winecfg -v vista >/dev/null 2>&1; wineserver -w
C=$WINEPREFIX/drive_c; V="$C/Program Files/VistaExt"; mkdir -p "$V" "$C/new" "$C/old" "$C/other"
# writes its command line to C:\ran.txt, ends with the number in C:\<its name>.code (0 without)
cat > "$T/stub.c" <<'X'
#include <windows.h>
void start(void)
{
    char p[MAX_PATH], n[MAX_PATH + 8], b[8] = "0", *f = p, *c, *l = GetCommandLineA();
    DWORD got, code = 0;
    HANDLE h;
    GetModuleFileNameA(NULL, p, MAX_PATH);
    for (c = p; *c; c++) if (*c == '\\') f = c + 1;
    h = CreateFileA("C:\\ran.txt", FILE_APPEND_DATA, 3, NULL, OPEN_ALWAYS, 0, NULL);
    WriteFile(h, l, lstrlenA(l), &got, NULL); WriteFile(h, "\r\n", 2, &got, NULL); CloseHandle(h);
    lstrcpyA(n, "C:\\"); lstrcatA(n, f); lstrcatA(n, ".code");
    h = CreateFileA(n, GENERIC_READ, 3, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) ReadFile(h, b, 7, &got, NULL);
    for (c = b; *c >= '0' && *c <= '9'; c++) code = code * 10 + *c - '0';
    ExitProcess(code);
}
X
stub() { # <out> <product name> <version with commas>
    printf '1 VERSIONINFO\nFILEVERSION %s\nPRODUCTVERSION %s\nBEGIN\nBLOCK "StringFileInfo"\nBEGIN\nBLOCK "040904B0"\nBEGIN\nVALUE "ProductName", "%s"\nEND\nEND\nBLOCK "VarFileInfo"\nBEGIN\nVALUE "Translation", 0x409, 1200\nEND\nEND\n' "$3" "$3" "$2" > "$T/v.rc"
    llvm-windres --target=x86_64-w64-mingw32 "$T/v.rc" -o "$T/v.o" &&
    clang --target=x86_64-w64-windows-gnu -O2 -w -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows -I/usr/include/wine/msvcrt \
        -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows -Wl,--entry=start -Wl,--subsystem,windows:6.0 "$T/stub.c" "$T/v.o" -o "$1" -lkernel32 || exit 1; }
stub "$C/new/VC_redist.x64.exe" "Microsoft Visual C++ 2015-2022 Redistributable (x64) - 14.44.35211" 14,44,35211,0
stub "$C/old/VC_redist.x64.exe" "Microsoft Visual C++ 2015-2019 Redistributable (x64) - 14.29.30139" 14,29,30139,0
stub "$C/other/VC_redist.x64.exe" "Somebody's program" 15,0,0,0
stub "$V/vxctl.exe" "VistaExt" 1,9,0,0
cp "$B/vxrun.exe" "$V/"
clang --target=x86_64-w64-windows-gnu -O2 -ffreestanding -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
    -L/usr/lib/wine/x86_64-windows -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 tests/vxrun/whoami.c -o "$C/launch.exe" -lkernel32 || exit 1
# (its command line exactly as Windows makes it for a Debugger entry: vxrun.exe "<name>" <the program's command line>)
go() { rm -f "$C/ran.txt"; printf '%s' "\"C:\\Program Files\\VistaExt\\vxrun.exe\" \"VC_redist.x64.exe\" $*" > "$C/cmdline.txt"
       timeout 60 wine 'C:\launch.exe' >/dev/null 2>&1; rc=$?; }
ran() { grep -qi "$1" "$C/ran.txt" 2>/dev/null; }
not() { ! "$@"; }
ends() { [ $rc = "$1" ]; }
printf 1 > "$C/VC_redist.x64.exe.code"          # Microsoft's on Vista: 1

go 'C:\new\VC_redist.x64.exe' /install /quiet /norestart
check "the newest: VistaExt gets the runtime" ran 'vxctl.exe.* runtimes get --only vcredist'
check "it is there: done, for the setup that asked" ends 0
check "Microsoft's own does not run" not ran 'new.VC_redist'
printf 2 > "$C/vxctl.exe.code"                  # no internet
go 'C:\new\VC_redist.x64.exe' /install /quiet /norestart
check "it could not be fetched: Microsoft's runs, as without VistaExt" ran 'new.VC_redist.x64.exe.* /install /quiet /norestart'
check "and its answer is the answer" ends 1
rm "$C/vxctl.exe.code"
for how in /uninstall /layout; do
    go 'C:\new\VC_redist.x64.exe' $how /quiet
    check "$how is not ours to answer" ran "new.VC_redist.x64.exe.* $how"
done
go 'C:\old\VC_redist.x64.exe' /quiet
check "one that installs on Vista does so" ran 'old.VC_redist'
check "and VistaExt gets nothing" not ran 'vxctl'
go 'C:\other\VC_redist.x64.exe'
check "another program of that name is left alone" ran 'other.VC_redist'

# the names, while the service runs
I='HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\VC_redist.x64.exe'
dbg() { grep -qi 'vxrun.exe' <(wine reg query "$I" /v Debugger /reg:64 2>/dev/null); }
wine reg add 'HKLM\SOFTWARE\VistaExt' /v Enabled /t REG_DWORD /d 1 /f /reg:64 >/dev/null 2>&1
cp "$B/vxauto.exe" "$V/"
wine 'C:\Program Files\VistaExt\vxauto.exe' /redists 1 >/dev/null 2>&1; rc=$?
check "switched on: Windows starts vxrun for the name" dbg
wine 'C:\Program Files\VistaExt\vxauto.exe' /redists 0 >/dev/null 2>&1; rc=$?
check "switched off: no more" not dbg
wineserver -k 2>/dev/null
echo; [ $fail = 0 ] && echo "all checks of Visual C++ setups passed" || echo "$fail check(s) of Visual C++ setups failed"
exit $fail
