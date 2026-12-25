#!/usr/bin/env bash
# .msix, .appx and bundles (src/msifix/msix*.c): installed, updated and removed; damaged and hostile ones refused.
# VX_MSIX=<file>: also a real package (signed by its maker), as VX_MSIX=~/Downloads/Claude.msix
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$PWD/out/test}/msix; fail=0
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
expect() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1 (got $3, wanted $2)"; fail=$((fail+1)); fi; }
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wine winecfg -v vista >/dev/null 2>&1
OS=${OS:-vista}; FIX=${FIX:-$ROOT/out/$OS-x64/msifix.exe}
python3 tests/msix/make.py "$T/p" "$ROOT/out/$OS-x64/vxupd.exe" || exit 1
C=$WINEPREFIX/drive_c; A="$C/Program Files/VistaExt Apps"; U='HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall'
fix() { timeout 60 wine "$FIX" "$@" >"$T/out.txt" 2>&1; }
inst() { local f=$1; shift; fix /package "Z:$T/p/$f" /quiet "$@"; }
q() { wine reg query "$@" 2>/dev/null | tr -d '\r'; }
has() { grep -qF -- "$2" <(q "$1" "${@:3}"); }
said() { grep -qi -- "$1" <(tr -d '\r' < "$T/out.txt"); }
# the test maker's certificate becomes a trusted root; the stranger's does not
python3 - "$T/p" > "$T/root.reg" <<'P'
import hashlib, struct, sys
print('REGEDIT4\n')
for n in ('maker', 'other'):
    c = open(f'{sys.argv[1]}/{n}.cer', 'rb').read(); b = struct.pack('<III', 32, 1, len(c)) + c
    for r in ('HKEY_LOCAL_MACHINE', 'HKEY_CURRENT_USER'):
        print(r'[%s\Software\Microsoft\SystemCertificates\Root\Certificates\%s]' % (r, hashlib.sha1(c).hexdigest().upper())); print('"Blob"=hex:' + ','.join('%02x' % x for x in b) + '\n')
P
wine regedit /S "Z:$T/root.reg"; wine reg add 'HKLM\Software\Classes\.txt' /ve /d txtfile /f >/dev/null 2>&1; wine reg add 'HKLM\Software\Classes\taken\shell\open\command' /ve /d 'someone else' /f >/dev/null 2>&1

echo "--- a package is installed"
inst good.msix; expect "a signed package is installed" 0 $?
D="$A/Test.Maker"
cmp -s "$D/bin/my prog.exe" "$ROOT/out/$OS-x64/vxupd.exe"; expect "... its program, with a name in %20 form" 0 $?
python3 - "$T/p/good.msix" "$D" <<'P'
import sys, zipfile, urllib.parse, os
z = zipfile.ZipFile(sys.argv[1]); skip = {'AppxBlockMap.xml', '[Content_Types].xml', 'AppxSignature.p7x'}; want = {urllib.parse.unquote(i.filename): z.read(i) for i in z.infolist() if i.filename not in skip}
have = {os.path.relpath(os.path.join(d, f), sys.argv[2]): open(os.path.join(d, f), 'rb').read() for d, _, fs in os.walk(sys.argv[2]) for f in fs}
sys.exit(want != have)
P
expect "... every file, byte for byte, and no others" 0 $?
[ -e "$C/ProgramData/Microsoft/Windows/Start Menu/Programs/Test & Program.lnk" ]; expect "... in the Start menu" 0 $?
[ -z "$(find "$C/ProgramData" "$C/users" -name 'Hidden one*')" ]; expect "... but not its hidden helper" 0 $?
has 'HKLM\Software\Classes\vxtestlink\shell\open\command' 'VistaExt Apps\Test.Maker\bin\my prog.exe" -- "%1"' /ve; expect "... its links" 0 $?
has 'HKLM\Software\Classes\taken\shell\open\command' 'someone else' /ve; expect "... a link that is somebody else's stays theirs" 0 $?
has 'HKLM\Software\Classes\.vxtest' 'VistaExt.Test.Maker.doc' /ve; expect "... its file type" 0 $?
has 'HKLM\Software\Classes\VistaExt.Test.Maker.doc\shell\open\command' 'my prog.exe" /open "%1"' /ve; expect "... and how it opens it" 0 $?
has 'HKLM\Software\Classes\.txt' 'txtfile' /ve; expect "... .txt stays as it was" 0 $?
has 'HKLM\Software\Classes\.txt\OpenWithProgids' 'VistaExt.Test.Maker.doc'; expect "... and is offered in Open with" 0 $?
has 'HKLM\Software\Microsoft\Windows\CurrentVersion\App Paths\vxalias.exe' 'my prog.exe' /ve; expect "... its short name" 0 $?
q 'HKLM\Software\Microsoft\Windows\CurrentVersion\App Paths\notepad.exe' | grep -q 'my prog'; expect "... never one that Windows has" 1 $?
has 'HKLM\Software\Microsoft\Windows\CurrentVersion\Run' 'my prog.exe" --startup'; expect "... its start with Windows, where it is on" 0 $?
expect "... and only there" 1 "$(q 'HKLM\Software\Microsoft\Windows\CurrentVersion\Run' | grep -c 'my prog')"
said 'service'; expect "... says that its service is left out" 0 $?
has "$U\\VistaExt.Test.Maker" 'Test & Program' /v DisplayName; expect "... and is in Programs and Features" 0 $?
has "$U\\VistaExt.Test.Maker" '1.0.0.0' /v DisplayVersion; expect "... with its version" 0 $?

echo "--- updated, others beside it"
inst newer.msix; expect "a newer one goes over it" 0 $?
[ -e "$D/new.txt" ] && [ ! -e "$D/empty.txt" ]; expect "... only the new one's files are there" 0 $?
has "$U\\VistaExt.Test.Maker" '1.1.0.0' /v DisplayVersion; expect "... the new version" 0 $?
q 'HKLM\Software\Classes\vxtestlink' | grep -q .; expect "... links that the new one lacks are gone" 1 $?
expect "... no half folders" "Test.Maker msifix.exe" "$(ls "$A" 2>/dev/null | LC_ALL=C sort | tr '\n' ' ' | sed 's/ $//')"
inst stored.msix; expect "a package for any processor, not packed, named by a resource" 0 $?
N=$(q "$U\\VistaExt.Test.Stored" /v DisplayName); [ -n "$N" ] && ! grep -q 'ms-resource' <<<"$N"; expect "... has a readable name" 0 $?
inst all.msixbundle; expect "a bundle" 0 $?
has "$U\\VistaExt.Test.Bundle" 'For x64' /v DisplayName; expect "... the package for this PC" 0 $?
inst unlisted.msix; expect "a file that the signature does not cover" 0 $?
[ -d "$A/Test.Unlisted" ] && [ ! -e "$A/Test.Unlisted/bin/evil.dll" ]; expect "... is left out" 0 $?

echo "--- refused"
no() { local f=$1 what=$2 word=$3; shift 3; inst "$f" "$@"; r=$?; [ $r != 0 ] && [ $r != 124 ] && said "$word"; expect "$what" 0 $?; }
has "$U\\VistaExt.Test.Maker" '1.1.0.0' /v DisplayVersion || echo "(the update is not there)"
no oldsign.msix "a changed program and list of files, with the maker's old signature" 'damaged\|changed'
no forged.msix "... with the new hashes written into it" 'damaged\|changed'
no forged2.msix "... with everything right but the signature itself" 'damaged\|changed'
no taken.msix "another publisher's package of an installed one's name" 'another publisher'
no absent.msix "a file that is not there" 'damaged'
no unsigned.msix "without a signature" 'not signed'
no wrongpub.msix "signed by another than the publisher it names" 'publisher'
no changed.msix "a changed file" 'damaged\|changed'
no mapchanged.msix "a changed list of files" 'damaged\|changed'
no broken.msix "a broken file" 'damaged'
no short.msix "half a download" 'damaged'
no missing.msix "a file cut to nothing" 'damaged'
no nomanifest.msix "a description that the signature does not cover" 'damaged'
no stranger.msix "a signer this PC does not know, without a question" 'does not know'
for i in 0 1 2 3 4 5 6; do no up$i.msix "a file name that leaves the folder or is Windows' own ($i)" 'damaged\|not allowed'; done
no exeout.msix "a program outside the package" 'damaged\|not allowed'
no badname.msix "a package name that is a path" 'damaged\|not allowed'
no store.msix "a Store app (not a desktop program)" 'Store app'
no arm.msix "made for ARM" 'ARM'
no arm.msixbundle "a bundle with only ARM" 'ARM'
no framework.msix "a library package" 'not a program'
no nothere.msix "no such file" 'could not be opened'
expect "nothing of them stays" "Test.Bundle Test.Maker Test.Stored Test.Unlisted msifix.exe" "$(ls "$A" | LC_ALL=C sort | tr '\n' ' ' | sed 's/ $//')"
[ -e "$D/new.txt" ] && cmp -s "$D/bin/my prog.exe" "$ROOT/out/$OS-x64/vxupd.exe"; expect "the installed one is untouched" 0 $?
[ -z "$(find "$C" -name 'up.txt')" ]; expect "no file outside its folder" 0 $?
inst stranger.msix /unknownsigner; expect "an unknown signer, when the user says so" 0 $?
inst wrongpub.msix /unknownsigner; [ $? != 0 ]; expect "... which does not excuse a wrong publisher" 0 $?

echo "--- removed"
S="$A/msifix.exe"; rem() { timeout 60 wine "$S" /removepackage "$1" /quiet >/dev/null 2>&1; }
inst good.msix; rem Test.Maker; expect "removed" 0 $?
[ ! -e "$D" ] && [ ! -e "$C/ProgramData/Microsoft/Windows/Start Menu/Programs/Test & Program.lnk" ]; expect "... folder and Start menu entry" 0 $?
r=$( { q 'HKLM\Software\Classes\vxtestlink'; q 'HKLM\Software\Classes\VistaExt.Test.Maker.doc'; q 'HKLM\Software\Classes\.vxtest' /ve; q 'HKLM\Software\Classes\.txt\OpenWithProgids'; q 'HKLM\Software\Microsoft\Windows\CurrentVersion\App Paths\vxalias.exe'; q 'HKLM\Software\Microsoft\Windows\CurrentVersion\Run'; q "$U\\VistaExt.Test.Maker"; } | grep -c 'my prog\|Test\.Maker')
expect "... and everything in the registry" 0 "$r"
has 'HKLM\Software\Classes\taken\shell\open\command' 'someone else' /ve; expect "... not the other program's link" 0 $?
[ -d "$A/Test.Stored" ]; expect "... the other packages stay" 0 $?
rem '..\..\windows'; [ $? != 0 ] && [ -d "$C/windows/system32" ]; expect "a name that is a path removes nothing" 0 $?

echo "--- double-click"
Z="$ROOT/out/$OS-x64/vxcenter.exe"; K='HKLM\Software\Classes'
wine reg add "$K\\.appx" /ve /d 'Somebody.Else' /f >/dev/null 2>&1
timeout 60 wine "$Z" /register >/dev/null 2>&1
for e in msix msixbundle appxbundle; do has "$K\\.$e" 'VistaExt.Package' /ve; expect ".$e files are opened by VistaExt" 0 $?; done
has "$K\\.appx" 'Somebody.Else' /ve; expect "... not one that has a program already" 0 $?
has "$K\\VistaExt.Package\\shell\\open\\command" 'msifix.exe" /package "%1"' /ve; expect "... with msifix" 0 $?
timeout 60 wine "$Z" /unregister >/dev/null 2>&1
r=$( { q "$K\\.msix" /ve; q "$K\\.msixbundle" /ve; q "$K\\VistaExt.Package"; } | grep -c 'VistaExt'); expect "... until it is switched off" 0 "$r"
has "$K\\.appx" 'Somebody.Else' /ve; expect "... the other program's stays" 0 $?
wineserver -k 2>/dev/null

if [ -n "${VX_MSIX:-}" ]; then
    echo "--- $(basename "$VX_MSIX")"
    s=$(date +%s); timeout 170 wine "$FIX" /package "Z:$(realpath "$VX_MSIX")" /quiet ${VX_MSIX_ARGS:-} > "$T/out.txt" 2>&1; r=$?; expect "a real package is installed ($(( $(date +%s) - s )) s)" 0 $r
    grep -v 'WSI\|MESA\|pci id' "$T/out.txt"; python3 -I - "$VX_MSIX" "$A" <<'P'
import sys, zipfile, urllib.parse, os, hashlib
z = zipfile.ZipFile(sys.argv[1]); d = max((os.path.join(sys.argv[2], x) for x in os.listdir(sys.argv[2])), key=os.path.getmtime); n = bad = 0
for i in z.infolist():
    if i.filename in ('AppxBlockMap.xml', '[Content_Types].xml', 'AppxSignature.p7x', '[Content_Types].old'): continue
    p = os.path.join(d, urllib.parse.unquote(i.filename)); n += 1
    if not os.path.exists(p) or hashlib.sha256(open(p, 'rb').read()).digest() != hashlib.sha256(z.read(i)).digest(): bad += 1; print('differs:', i.filename)
print(n, 'files compared,', bad, 'differ'); sys.exit(bad != 0)
P
    expect "... every file as in the package" 0 $?
    find "$C/ProgramData" -name '*.lnk'; q "$U" /s | grep -A14 "VistaExt.$(ls -t "$A" | grep -v msifix.exe | head -1)"; q 'HKLM\Software\Classes\claude' /s; wineserver -k 2>/dev/null
fi
echo; [ $fail = 0 ] && echo "all package checks passed" || echo "$fail package check(s) failed"
exit $fail
