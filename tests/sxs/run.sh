#!/usr/bin/env bash
# vxpatch /check finds DLLs where Windows' loader does through side-by-side
# assemblies: Windows' store (WinSxS: gdiplus.dll on Vista and 7, which have
# none in System32) and a program's own assembly folder (Chrome and Brave:
# Application\<version>\chrome_elf.dll with <version>.manifest). A real Vista
# PC's report said "DLL not found on this system" for both, and counted them
# as missing. Called by tests/run_wine.sh; also runs alone (after ./build.sh).
set -euo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/sxs
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rm -rf "$T/app" "$T/sys"; mkdir -p "$T/app/1.2.3.4" "$T/sys"
[ -d "$WINEPREFIX/drive_c" ] || wineboot -i >/dev/null 2>&1
L=/usr/lib/wine/x86_64-windows
CF=(--target=x86_64-w64-windows-gnu -O2 -ffreestanding -fno-builtin -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L$L)
clang "${CF[@]}" -shared tests/sxs/privdll.c -o "$T/app/1.2.3.4/privdll.dll" -Wl,--entry=DllMainCRTStartup -Wl,--out-implib,"$T/libprivdll.a"
sed 's/priv_fn/gone_fn/' tests/sxs/privdll.c > "$T/gonedll.c"
clang "${CF[@]}" -shared "$T/gonedll.c" -o "$T/gonedll.dll" -Wl,--entry=DllMainCRTStartup -Wl,--out-implib,"$T/libgonedll.a"
clang "${CF[@]}" tests/sxs/sxsapp.c -o "$T/app/sxsapp.exe" -Wl,--entry=mainCRTStartup -lgdiplus "$T/libprivdll.a" "$T/libgonedll.a" -lkernel32
cat > "$T/app/1.2.3.4/1.2.3.4.manifest" <<'M'
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <assemblyIdentity name="1.2.3.4" version="1.2.3.4" type="win32"/>
  <file name="privdll.dll"/>
</assembly>
M
# this Windows' System32: no gdiplus.dll (Vista's and 7's have none)
for d in kernel32 ntdll kernelbase msvcrt; do cp "$L/$d.dll" "$T/sys/"; done
export VX_SYSDIR=$(winepath -w "$T/sys")
out=$( (timeout 60 wine out/vista-x64/vxpatch.exe /check "$(winepath -w "$T/app/sxsapp.exe")" 2>&1 || true) | tr -d "\r")
echo "$out"
rc=0
for d in gdiplus.dll privdll.dll; do
    if grep -q "$d: DLL not found" <<<"$out"; then echo "FAIL: $d is reported missing"; rc=1; else echo "PASS: $d is found"; fi
done
grep -q "gonedll.dll: DLL not found" <<<"$out" && echo "PASS: a DLL that is nowhere is still reported" || { echo "FAIL: gonedll.dll is not reported"; rc=1; }
grep -q " 1 function(s) still missing" <<<"$out" && echo "PASS: only that one is counted missing" || { echo "FAIL: the count of missing is wrong"; rc=1; }
wineserver -k 2>/dev/null || true
exit $rc
