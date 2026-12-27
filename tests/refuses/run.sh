#!/usr/bin/env bash
# Installers that would only say "Windows 7 and above is required": seen before they start, in the packed script of NSIS
# installers (electron-builder's: opencode, Signal, Obsidian, Notion...). Made-up ones; real ones if REAL=<folder> has any.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/refuses; fail=0
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rm -rf "$T"; mkdir -p "$T/f"; wineboot -i >/dev/null 2>&1; wineserver -w
python3 -I -c 'import sys; exec(open(sys.argv[1]).read().replace("sys.argv[1]", "sys.argv[2]"))' tests/refuses/make.py "$T/f" || exit 1
for os in vista:600 win7:601 win8:602; do for a in x64:x86_64:x86_64 x86:i686:i386; do
    IFS=: read arch t w <<<"$a"; b=${os%:*}-$arch; OBJ=out/obj/$b
    clang --target=$t-w64-windows-gnu -O2 -Wall -Wno-unused-parameter -fno-builtin -ffreestanding -fno-stack-protector -I/usr/include/wine/windows -I/usr/include/wine/msvcrt \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -DVX_OS=${os#*:} -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows tests/refuses/refuses.c $OBJ/console.o "$OBJ/libvxpatch.a" "$OBJ/libvxcommon.a" $OBJ/chkstk.o \
        -o "$T/refuses-$b.exe" -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 -ladvapi32 -lkernel32 -lshell32 -luser32 -lole32 -lwtsapi32 -luserenv -lversion || { echo "FAIL: does not build ($b)"; exit 1; }
    (cd "$T/f" && timeout 100 wine "$T/refuses-$b.exe" *.exe 2>/dev/null | tr -d '\r') > "$T/$b.txt"
    want() { l=$(grep "^$1|" "$T/$b.txt"); case $l in "$1|$2|"*) echo "PASS: $b, $1: $2";; *) echo "FAIL: $b, $1: wanted $2, got [$l]"; fail=$((fail+1));; esac; }
    for n in electron10 plain10 other10 ansi10 far10 signal burn10 lzma10 whole10 filter10 after inno10 inno65 inno67 innosix; do want $n.exe yes; done
    for n in burnno burnlzx burnbad burnless signalno versions nothing solid damaged liar huge small cut cuthead program other7 whole7 torn remark inno5 innobad innocut innonone; do want $n.exe no; done
    want electron7.exe $([ ${os#*:} = 600 ] && echo yes || echo no)
    want inno8.exe $([ ${os#*:} -lt 602 ] && echo yes || echo no)
    want electron8.exe $([ ${os#*:} -lt 602 ] && echo yes || echo no)
    # (8.1 asked for: on 8.0 too, but not on 8.1, which the same build serves; Wine is neither)
    for n in burn8 burnfar; do want $n.exe $([ ${os#*:} -lt 602 ] && echo yes || echo no); done
    want burncut.exe no
    grep -q '^electron10.exe|yes|Windows 10 and above is required$' "$T/$b.txt" || { echo "FAIL: $b: the words"; fail=$((fail+1)); }
done; done
if [ -n "${REAL:-}" ]; then find "$REAL" -name '*.exe' -size +3M | while read -r f; do echo "$f"; done | xargs -d '\n' timeout 300 wine "$T/refuses-vista-x64.exe" 2>/dev/null | tr -d '\r'; fi
wineserver -k 2>/dev/null
echo; [ $fail = 0 ] && echo "all checks of refusing installers passed" || echo "$fail checks of refusing installers failed"; [ $fail = 0 ]
