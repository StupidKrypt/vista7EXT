#!/usr/bin/env bash
# The programs for tests/vm/cases/werset.cmd, in $TESTDIR/werset/<arch>; and a check that every build's vxapi has the functions.
set -uo pipefail
cd "$(dirname "$0")/../.."; T=${TESTDIR:-$PWD/out/test}/werset; bad=0
for a in x64 x86; do
    [ $a = x64 ] && { t=x86_64; m=i386:x86-64; w=x86_64; k=; } || { t=i686; m=i386; w=i386; k=-k; }
    O=$T/$a; mkdir -p "$O"
    { echo "LIBRARY ext-ms-win-wer-reporting-l1-1-0.dll"; echo EXPORTS
      for f in WerReportAddDump@28 WerReportCloseHandle@4 WerReportCreate@16 WerReportSetParameter@16 WerReportSubmit@16; do
          [ $a = x64 ] && f=${f%@*}; echo "  $f"; done; } > "$O/s.def"
    llvm-dlltool -m $m $k -d "$O/s.def" -l "$O/libs.a" &&
    clang --target=$t-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows \
        -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows tests/werset/wer.c "$O/libs.a" -lkernel32 \
        -o "$O/wer-$a.exe" -Wl,--entry=start -Wl,--subsystem,console:6.0 || exit 1
    for os in vista win7 win8; do
        n=$(python3 -I tools/peexp.py out/$os-$a/vxapi.dll | grep -c '^WerReport\(AddDump\|CloseHandle\|Create\|SetParameter\|Submit\) ')
        [ "$n" = 5 ] && echo "ok   $os-$a: vxapi has the five" || { echo "FAIL $os-$a: vxapi has $n of 5"; bad=1; }
    done
done
exit $bad
