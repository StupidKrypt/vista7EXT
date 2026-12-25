#!/usr/bin/env bash
# install.cmd over an earlier install whose vxprop.dll has no ownership
# marker (every version before Beta 1.8 test 6 shipped it so). Found on a
# real Vista PC: the update counted it as Windows' own, left the old file in
# System32/SysWOW64 and dropped it from installed.txt (so uninstalling left
# it too). Expected: the update replaces it and lists it; uninstalling a PC
# that still has the unmarked file removes it.
#
# Runs the real install.cmd and uninstall.cmd in a throwaway Wine prefix that
# reports Vista SP2, from a copy of the release folder (out/dist/VistaExt)
# with stand-ins for fc.exe and findstr.exe: Wine's fc cannot compare files
# (/b), and its findstr ignores /x and misses /c: paths (under Wine every
# update would remove all files as left over from an earlier version).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}/install
D=${VX_DIST:-$ROOT/out/dist}/VistaExt
[ -d "$D" ] || { echo "FAIL: no $D (run ./package.sh first)"; exit 1; }
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
fail=0
expect() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1 (got $3, wanted $2)"; fail=$((fail+1)); fi; }

wineserver -k 2>/dev/null; rm -rf "$T"; mkdir -p "$T"
wineboot -i >/dev/null 2>&1
find "$WINEPREFIX/drive_c/users" -maxdepth 3 -type l | while IFS= read -r l; do rm "$l" && mkdir "$l"; done
wine winecfg -v vista >/dev/null 2>&1; wineserver -w
for v in "" /reg:64; do
    wine reg delete 'HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion' /v CurrentMajorVersionNumber /f $v >/dev/null 2>&1
done

K=$T/kit; cp -r "$D" "$K"
for x in fc findstr; do
    clang --target=x86_64-w64-windows-gnu -O2 -ffreestanding -fno-builtin -mno-stack-arg-probe -I/usr/include/wine/windows \
        -I/usr/include/wine/msvcrt -c tests/install/$x.c -o "$T/$x.o" &&
    clang --target=x86_64-w64-windows-gnu -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows "$T/$x.o" -lkernel32 \
        -Wl,-subsystem,console -o "$K/$x.exe" || { echo "FAIL: $x.exe does not build"; exit 1; }
done

S64=$WINEPREFIX/drive_c/windows/system32; S32=$WINEPREFIX/drive_c/windows/syswow64
LIST="$WINEPREFIX/drive_c/Program Files/VistaExt/installed.txt"
install() { (cd "$K" && timeout 400 wine cmd /c install.cmd /quiet) 2>&1 | tr -d '\r' | grep -v 'pci id\|MESA' > "$T/$1.txt"; }
# an older vxprop.dll: the same size, no marker
old() {
    python3 -I - "$1" "$2" <<'PY'
import sys
d = bytearray(open(sys.argv[1], 'rb').read())
i = d.find(b'VistaExt-owned-file')
if i >= 0: d[i:i+19] = b'an-older-vxprop-dll'
d[-1] ^= 0xFF
open(sys.argv[2], 'wb').write(d)
PY
}

# a DLL of somebody else's with the name of one of VistaExt's: stays (VistaExt never put it there)
cp /usr/lib/wine/x86_64-windows/version.dll "$S64/mx.dll"; cp "$S64/mx.dll" "$T/foreign.dll"
# another find.exe first in the PATH (a Unix tool): the Windows version is found all the same
mkdir -p "$WINEPREFIX/drive_c/tools"; cp /usr/lib/wine/x86_64-windows/hostname.exe "$WINEPREFIX/drive_c/tools/find.exe"
export WINEPATH='C:\tools'
install first
unset WINEPATH
grep -q "for Windows 6.0 (build: vista" "$T/first.txt"; expect "another find.exe in the PATH: still the build for this Windows" 0 $?
cmp -s "$T/foreign.dll" "$S64/mx.dll"; expect "somebody else's mx.dll stays" 0 $?
rm "$S64/mx.dll"
grep -q 'Done\.' "$T/first.txt"; expect "first install: done" 0 $?
old "$K/vista/x64/vxprop.dll" "$S64/vxprop.dll"
old "$K/vista/x86/vxprop.dll" "$S32/vxprop.dll"

# after a power cut: one file of zeros, one cut off
z=$(stat -c %s "$S64/dnsvx.dll"); head -c $z /dev/zero > "$S64/dnsvx.dll"; head -c 700 "$K/vista/x86/uservx.dll" > "$S32/uservx.dll"
install update
cmp -s "$K/vista/x64/dnsvx.dll" "$S64/dnsvx.dll"; expect "update puts back a DLL that is all zeros" 0 $?
cmp -s "$K/vista/x86/uservx.dll" "$S32/uservx.dll"; expect "... and one that was cut off" 0 $?
grep -qix 'C:\\windows\\System32\\dnsvx.dll' <(tr -d '\r' < "$LIST"); expect "... and still lists them" 0 $?
cmp -s "$K/vista/x64/vxprop.dll" "$S64/vxprop.dll"; expect "update replaces an unmarked 64-bit vxprop.dll" 0 $?
cmp -s "$K/vista/x86/vxprop.dll" "$S32/vxprop.dll"; expect "update replaces an unmarked 32-bit vxprop.dll" 0 $?
grep -qix 'C:\\windows\\System32\\vxprop.dll' <(tr -d '\r' < "$LIST"); expect "... and installed.txt still lists it (64-bit)" 0 $?
grep -qix 'C:\\windows\\SysWOW64\\vxprop.dll' <(tr -d '\r' < "$LIST"); expect "... and installed.txt still lists it (32-bit)" 0 $?
grep -q ' 0 already present on this Windows' "$T/update.txt"; expect "update leaves no file of VistaExt's alone" 0 $?

# uninstalling a PC that never got the fix: the unmarked file goes too
old "$K/vista/x64/vxprop.dll" "$S64/vxprop.dll"
old "$K/vista/x86/vxprop.dll" "$S32/vxprop.dll"
head -c 9000 /dev/zero > "$S64/olevx.dll"
(cd "$WINEPREFIX/drive_c/Program Files/VistaExt" && timeout 300 wine cmd /c uninstall.cmd /quiet) 2>&1 | tr -d '\r' | grep -v 'pci id\|MESA' > "$T/uninstall.txt"
[ -e "$S64/vxprop.dll" ]; expect "uninstall removes an unmarked 64-bit vxprop.dll" 1 $?
[ -e "$S32/vxprop.dll" ]; expect "uninstall removes an unmarked 32-bit vxprop.dll" 1 $?
[ -e "$S64/kernelvx.dll" ]; expect "uninstall removes VistaExt's other files (kernelvx.dll)" 1 $?
[ -e "$S64/olevx.dll" ]; expect "... also one that is all zeros" 1 $?
left=$(ls -A "$WINEPREFIX/drive_c/Program Files/VistaExt" 2>/dev/null | tr '\n' ' ')
expect "uninstall leaves nothing in VistaExt's folder" "" "$left"

wineserver -k 2>/dev/null
echo "$fail failure(s)"
exit $fail
