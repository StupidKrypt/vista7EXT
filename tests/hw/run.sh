#!/usr/bin/env bash
# vxhwcheck.exe, the helper of the hardware test kit (tests/hw/RUN-TESTS.cmd),
# under Wine: each of its commands does what the kit relies on.
# Called by tests/run_wine.sh; also runs alone (after ./build.sh).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}/hw
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
WINEBIN=$(command -v wine)
wine() { timeout 300 "$WINEBIN" "$@"; }
fail=0
check() { local n=$1; shift; if "$@"; then echo "PASS: $n"; else echo "FAIL: $n"; fail=$((fail+1)); fi; }
has() { grep -q -- "$2" <(tr -d '\r' <"$1"); }      # (not "tr | grep -q": grep stops at the first hit, and with pipefail tr's SIGPIPE is a failure now and then)
mkdir -p "$T"; rm -rf "$WINEPREFIX"; wineboot -i >/dev/null 2>&1
wine winecfg -v vista >/dev/null 2>&1; wineserver -w

tests/hw/build.sh "$T/bin" || { echo "FAIL: vxhwcheck builds"; exit 1; }
for an in x64 x86; do
    H="$T/bin/$an/vxhwcheck.exe"
    [ -f "$H" ] || { check "$an vxhwcheck.exe builds" false; continue; }
    # it runs without VistaExt: on a plain Vista, a Windows 7 import
    # (K32GetProcessMemoryInfo, Beta 1.8 test 6) stopped it before it started
    check "$an vxhwcheck.exe imports nothing Vista SP2 lacks" python3 tests/hw/vistaimports.py third_party/winexports "$H"
    wine "$H" stamp >"$T/stamp-$an.txt" 2>&1
    check "$an stamp: a date and time for file names" bash -c "tr -d '\r' <'$T/stamp-$an.txt' | grep -Eq '^20[0-9]{2}-[01][0-9]-[0-3][0-9]_[0-2][0-9][0-5][0-9]$'"
    m1=$(wine "$H" minutes 2>/dev/null | tr -d '\r'); sleep 61; m2=$(wine "$H" minutes 2>/dev/null | tr -d '\r')
    check "$an minutes: a clock in minutes for the batch file's arithmetic" bash -c "[[ '$m1' =~ ^[0-9]+$ ]] && [ \$(( $m2 - $m1 )) -ge 1 ] && [ \$(( $m2 - $m1 )) -le 2 ] && [ $m1 -gt 13000000 ]"
    wine "$H" updates >"$T/updates-$an.txt" 2>&1; rc=$?
    check "$an updates: lists what this Windows lacks (Wine as Vista lacks some)" bash -c "[ $rc -gt 0 ] && tr -d '\r' <'$T/updates-$an.txt' | grep -q '^MISSING '"
    wine "$H" dlls nosuchvx.dll >"$T/dlls-$an.txt" 2>&1
    check "$an dlls: kernel32 is there, with a version" has "$T/dlls-$an.txt" 'kernel32.dll *present *[0-9]'
    check "$an dlls: a DLL this Windows lacks is reported absent" has "$T/dlls-$an.txt" 'nosuchvx.dll *absent'
    # files: rules map the kit's folders to where Setup puts them; a file is
    # OK where any of its places has it unchanged; other Windows' builds are skipped
    D=$WINEPREFIX/drive_c/hwfiles; rm -rf "$D"; mkdir -p "$D/sys" "$D/wow" "$D/vx"
    echo one > "$D/sys/a.dll"; echo two > "$D/wow/a.dll"; echo top > "$D/vx/readme.txt"; echo three > "$D/vx/b.exe"
    sum() { printf '%s %s %s\n' "$(printf '%s\n' "$1" | sha256sum | cut -c1-64)" "$(( ${#1} + 1 ))" "$2"; }
    { sum one 'vista\x64\a.dll'; sum two 'vista\x86\a.dll'; sum top 'readme.txt'
      sum changed 'vista\x64\b.exe'; sum gone 'vista\x64\gone.dll'; sum other 'win7\x64\a.dll'; } > "$D/manifest.txt"
    wine "$H" files 'C:\hwfiles\manifest.txt' 'vista\x64\|C:\hwfiles\sys|C:\hwfiles\vx' 'vista\x86\|C:\hwfiles\wow' '.|C:\hwfiles\vx' \
        >"$T/files-$an.txt" 2>&1; rc=$?
    check "$an files: a file the same in one of its places is OK" has "$T/files-$an.txt" '^OK .*vista.x64.a.dll'
    check "$an files: the 32-bit build is compared with its own place" has "$T/files-$an.txt" '^OK .*vista.x86.a.dll'
    check "$an files: top-level files (.) too" has "$T/files-$an.txt" '^OK .*readme.txt'
    check "$an files: a changed file is DIFFERENT" has "$T/files-$an.txt" '^DIFFERENT .*b.exe'
    check "$an files: an absent one is NOTFOUND" has "$T/files-$an.txt" '^NOTFOUND .*gone.dll'
    check "$an files: another Windows' build is left out" bash -c "! tr -d '\r' <'$T/files-$an.txt' | grep -q 'win7'"
    check "$an files: a summary line the kit can find" has "$T/files-$an.txt" '^SUMMARY 3 OK, 1 different, 1 not found, 1 skipped'
    check "$an files: exit code counts the different ones" [ $rc = 1 ]
    # app: one that stays (closed by the kit), one that ends with code 3, one that crashes
    wine "$H" app 4 "$T/bin/$an/hwprobe.exe" stay >"$T/app1-$an.txt" 2>&1; rc=$?
    check "$an app: a program that keeps running is RUNNING, then closed" bash -c "[ $rc = 0 ] && tr -d '\r' <'$T/app1-$an.txt' | grep -q '^RESULT RUNNING' && tr -d '\r' <'$T/app1-$an.txt' | grep -q 'closed'"
    check "$an app: its memory and handles are listed" has "$T/app1-$an.txt" 'working set .*handles'
    wine "$H" app 4 "$T/bin/$an/hwprobe.exe" exit3 >"$T/app2-$an.txt" 2>&1; rc=$?
    check "$an app: one that ends with code 3 is EXITED 3" bash -c "[ $rc = 1 ] && tr -d '\r' <'$T/app2-$an.txt' | grep -q '^RESULT EXITED 3'"
    wine "$H" app 4 "$T/bin/$an/hwprobe.exe" crash >"$T/app3-$an.txt" 2>&1; rc=$?
    check "$an app: one that crashes is CRASHED" bash -c "[ $rc = 2 ] && tr -d '\r' <'$T/app3-$an.txt' | grep -q '^RESULT CRASHED C0000005'"
    wine "$H" app 4 'C:\nosuch\x.exe' >"$T/app4-$an.txt" 2>&1; rc=$?
    check "$an app: one that is not there is NOSTART" bash -c "[ $rc = 3 ] && tr -d '\r' <'$T/app4-$an.txt' | grep -q '^RESULT NOSTART'"
    # stats: VistaExt's programs (a running one named vxauto.exe here)
    cp "$T/bin/$an/hwprobe.exe" "$T/bin/$an/vxauto.exe"
    "$WINEBIN" "$T/bin/$an/vxauto.exe" stay 2>/dev/null & sleep 3
    wine "$H" stats >"$T/stats-$an.txt" 2>&1
    check "$an stats: VistaExt's running programs with memory and handles" has "$T/stats-$an.txt" 'vxauto.exe pid [0-9]* ws [0-9]* KB private [0-9]* KB handles [0-9]* threads [0-9]*'
    wineserver -k 2>/dev/null; sleep 1
done
# The kit unpacked to "VistaExtTestKit (1)" (a second download of the zip):
# a path put into a ( ... ) block with %VAR% ended the block at its ")", and
# cmd closed the window at once (Beta 1.8 test 6, on a real Vista PC).
check "kit's batch files: no path in a ( ) block as %VAR%" python3 tests/hw/cmdblocks.py tests/hw/RUN-TESTS.cmd tests/vm/run.cmd tests/vm/apps.cmd tests/vm/deps.cmd tests/vm/perf.cmd tests/vm/prepare.cmd
printf '@echo off\r\nif 1==1 (\r\n    echo %%KIT%%\r\n)\r\n' > "$T/bad.cmd"
check "the scan finds one (so it is not blind)" bash -c "! python3 tests/hw/cmdblocks.py '$T/bad.cmd' >/dev/null"
K="$WINEPREFIX/drive_c/dl/VistaExtTestKit (1)"; rm -rf "$WINEPREFIX/drive_c/dl"
mkdir -p "$K/vxvm/bin/x64" "$K/vxvm/bin/x86"; cp tests/hw/RUN-TESTS.cmd "$K/"
: > "$K/vxvm/bin/x64/vxhwcheck.exe"; : > "$K/vxvm/bin/x86/vxhwcheck.exe"
echo | wine cmd /c 'C:\dl\VistaExtTestKit (1)\RUN-TESTS.cmd' >"$T/parens.txt" 2>&1
check "RUN-TESTS.cmd in a folder \"VistaExtTestKit (1)\" runs (here: up to \"VistaExt is not installed\")" has "$T/parens.txt" 'VistaExt is not installed on this PC'
# VistaExt there, but the helper cannot start (here: an empty file; on the
# Vista PC: "Entry Point Not Found"): the kit says so and stops, instead of
# leaving an empty results folder
mkdir -p "$WINEPREFIX/drive_c/Program Files/VistaExt"; : > "$WINEPREFIX/drive_c/Program Files/VistaExt/vxauto.exe"
printf '2\r\n\r\n' | wine cmd /c 'C:\dl\VistaExtTestKit (1)\RUN-TESTS.cmd' /out 'C:\dl\results' >"$T/nohelper.txt" 2>&1
check "a helper that cannot run is reported, and the kit stops" bash -c "tr -d '\r' <'$T/nohelper.txt' | grep -q 'cannot run on this PC' && ! tr -d '\r' <'$T/nohelper.txt' | grep -q '1/6'"
rm -rf "$WINEPREFIX/drive_c/Program Files/VistaExt"
echo
[ $fail = 0 ] && echo "all hardware-kit helper checks passed" || echo "$fail hardware-kit helper check(s) failed"
exit $fail
