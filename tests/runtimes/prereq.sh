#!/usr/bin/env bash
# "Missing updates" on Vista: Microsoft's newest runtimes are one click away there, once VistaExt is installed,
# and are gone from the list when they are in place. And Setup fetches them itself. Part of tests/run_wine.sh.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/rtprereq
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d;msvcp140=n,b"
fail=0
check() { local n=$1; shift; if "$@"; then echo "PASS: $n"; else echo "FAIL: $n"; fail=$((fail+1)); fi; }
no() { ! "$@"; }
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1
find "$WINEPREFIX/drive_c/users" -maxdepth 3 -type l | while IFS= read -r l; do rm "$l" && mkdir "$l"; done
wine winecfg -v vista >/dev/null 2>&1; wineserver -w
clang --target=i686-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -D_ACRTIMP= -D_ACRTIMP_ALT= \
    -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/i386-windows tests/runtimes/prereq.c \
    src/common/{console,common,trace,pin,format}.c -o "$T/prereq.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=_mainCRTStartup \
    -Wl,--subsystem,console -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32 -lversion || { echo "FAIL: prereq.c does not build"; exit 1; }
# (32-bit, as Setup is: it has to look into the 64-bit folders)
say() { timeout 60 wine "$T/prereq.exe" "$@" 2>/dev/null | tr -d '\r' > "$T/said.txt"; }
S=$WINEPREFIX/drive_c/windows/system32; V="$WINEPREFIX/drive_c/Program Files/VistaExt"
rm -f "$S"/d3dcompiler_4[37].dll
say links
check "Vista is seen: the list has something" [ -s "$T/said.txt" ]
check "before VistaExt is installed there is nothing to click on" no grep -q 'vistaext:' "$T/said.txt"
mkdir -p "$V"; : > "$V/vxctl.exe"
say links
check "installed: the runtimes are offered, with VistaExt's own link" grep -q '<a href="vistaext:runtimes">' "$T/said.txt"
say
check "in a report, as the command to run" grep -q 'vxctl runtimes get' "$T/said.txt"
check "and no address that is none" no grep -q 'vistaext:' "$T/said.txt"
: > "$S/mscpvx.dll"; : > "$S/d3dcvx.dll"
say links
check "there already: not offered" no grep -q 'vistaext:' "$T/said.txt"
check "nor another shader compiler" no grep -qi 'shader compiler' "$T/said.txt"
rm "$S/d3dcvx.dll"
say links
check "only half there: offered again" grep -q 'vistaext:' "$T/said.txt"
wine winecfg -v win7 >/dev/null 2>&1; wineserver -w
say links
check "Windows 7: never" no grep -q 'vistaext:' "$T/said.txt"
check "Windows 7: the DLL search update is one download, for this Windows" grep -q 'details.aspx?id=47442' "$T/said.txt"
# the Visual C++ runtime: 32- and 64-bit are two installs, and an old one is not enough for current programs
W=$WINEPREFIX/drive_c/windows/syswow64; VC='Visual C++ 2015-2022'
rt() { # <folder> <version, "" for none>: vcruntime140 and msvcp140 there
    local d f=$1; for d in vcruntime140 vcruntime140_1 msvcp140; do rm -f "$f/$d.dll"; [ -n "$2" ] && cp "$T/v$2.dll" "$f/$d.dll"; done; }
for v in 44 29; do
    printf '1 VERSIONINFO FILEVERSION 14,%s,35211,0 PRODUCTVERSION 14,%s,35211,0\nBEGIN\nEND\n' $v $v > "$T/v$v.rc"
    llvm-windres --target=x86_64-w64-mingw32 "$T/v$v.rc" "$T/v$v.res.o" && echo "int __stdcall e(void *h, unsigned long r, void *p) { return 1; }" > "$T/e.c" &&
    clang --target=x86_64-w64-windows-gnu -shared -nostdlib -fuse-ld=lld -Wl,--entry=e "$T/e.c" "$T/v$v.res.o" -o "$T/v$v.dll" || { echo "FAIL: no test DLL"; exit 1; }
done
para() { awk -v RS= -v w="$VC" 'index($0, w)' "$T/said.txt"; }
vc() { rt "$S" "$1"; rt "$W" "$2"; say links; }
has() { para | grep -q "$1"; }
vc 44 44; check "both newest runtimes there: not listed" [ -z "$(para)" ]
vc 44 ""; check "the 32-bit one missing: offered" has 'vc_redist.x86.exe'
          check "... and only that one" no has 'vc_redist.x64.exe'
vc "" 44; check "the 64-bit one missing: offered" has 'vc_redist.x64.exe'
          check "... and only that one" no has 'vc_redist.x86.exe'
vc "" ""; check "both missing: two links" eval "has 'vc_redist.x86.exe' && has 'vc_redist.x64.exe'"
vc 29 44; check "an old 64-bit one: offered, and said to be old" eval "has 'vc_redist.x64.exe' && has 'older'"
          check "... and not the 32-bit one" no has 'vc_redist.x86.exe'
vc 44 29; check "an old 32-bit one: offered" has 'vc_redist.x86.exe'
# DirectX' own additions, which no Windows has: old and current games
dx() { rm -f "$1"/d3dx9_43.dll "$1"/xinput1_3.dll "$1"/xaudio2_7.dll; [ -n "$2" ] && { : > "$1/d3dx9_43.dll"; : > "$1/xinput1_3.dll"; : > "$1/xaudio2_7.dll"; }; }
dx "$S" 1; dx "$W" 1; say links; check "DirectX (June 2010) there: not listed" no grep -q 'directx_Jun2010' "$T/said.txt"
dx "$W" "";           say links; check "its 32-bit part missing: listed" grep -q 'directx_Jun2010' "$T/said.txt"
dx "$W" 1; rm "$W/xinput1_3.dll"; say links; check "only a part of it there: listed" grep -q 'directx_Jun2010' "$T/said.txt"
wine winecfg -v vista >/dev/null 2>&1; wineserver -w
dx "$W" ""; rm -f "$S"/{mscpvx,d3dcvx}.dll; say links
check "Vista: DirectX is listed once" [ "$(grep -c 'directx_Jun2010' "$T/said.txt")" = 1 ]
rt "$S" 29; rt "$W" ""; say links
check "Vista: the 32-bit runtime is missed too" grep -q '15/release/vc_redist.x86.exe' "$T/said.txt"
check "Vista: an older one is all there is: not called old" no grep -q '15/release/vc_redist.x64.exe' "$T/said.txt"
check "the whole list fits" [ "$(wc -c < "$T/said.txt")" -lt 7900 ]
wineserver -k 2>/dev/null
echo; [ $fail = 0 ] && echo "all checks of the runtimes entry passed" || echo "$fail check(s) of the runtimes entry failed"
exit $fail
