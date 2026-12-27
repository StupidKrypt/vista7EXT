#!/usr/bin/env bash
# A program's own DLL that passes functions on to a DLL only newer Windows has: Neovim's DbgHelp.dll passes
# MiniDumpWriteDump on to Windows 10's dbgcore.dll. vxload names VistaExt's dbgcvx.dll there, as it does for imports.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/ownfwd; fail=0
export WINEPREFIX=$T/${1:-}/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d;dbghelp=n,b"
if [ $# = 0 ]; then
    "$0" x64 & p=$!; "$0" x86; r=$?; wait $p || r=1
    echo; [ $r = 0 ] && echo "all checks of passed-on functions passed" || echo "checks of passed-on functions failed"; exit $r
fi
a=$1; T=$T/$a; rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w
is() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: got [$2], wanted [$3]"; fail=$((fail+1)); fi; }
[ $a = x64 ] && t=x86_64 w=x86_64 u= sys=system32 || { t=i686; w=i386; u=_; sys=syswow64; }
S=$WINEPREFIX/drive_c/windows/$sys; O=$T/o; mkdir -p "$O"
rm -f "$S"/dbgcore.dll "$S"/../system32/dbgcore.dll                    # (Wine has it, as Windows 10)
cc=(clang --target=$t-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows
    -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows)
printf 'int __stdcall DllMain(void *a, unsigned b, void *c) { return 1; }\nvoid *__cdecl own(void *a, void *b) { return a; }\n' > "$O/d.c"
dll() {  # dll <out> <name> <exports, one a line>
    printf 'LIBRARY %s\nEXPORTS\n%s\n' "$2" "$3" > "$O/d.def"
    "${cc[@]}" -shared "$O/d.c" "$O/d.def" -o "$1" -Wl,--entry=${u}DllMain$([ $a = x86 ] && echo @12) || { echo "FAIL: $1 does not build"; exit 1; }
}
dll "$O/own.dll"  dbghelp.dll $'  MiniDumpReadDumpStream=dbgcore.MiniDumpReadDumpStream\n  MiniDumpWriteDump=dbgcore.MiniDumpWriteDump\n  SymInitialize=own\n  Tick=kernel32.GetTickCount'
dll "$O/other.dll" dbghelp.dll $'  Gone=nodll.Gone\n  Num=dbgcore.#7\n  Tick=kernel32.GetTickCount'
dll "$O/core.dll" dbgcore.dll $'  MiniDumpWriteDump=own'
# as vxload leaves it in memory: the shorter name, the rest moved up (for dump.exe: no vxload here)
python3 -I - "$O/own.dll" "$O/changed.dll" <<'P'
import sys
d = open(sys.argv[1], 'rb').read()
for f in (b'MiniDumpReadDumpStream', b'MiniDumpWriteDump'):
    assert d.count(b'dbgcore.' + f + b'\0') == 1
    d = d.replace(b'dbgcore.' + f + b'\0', b'dbgcvx.' + f + b'\0\0')
open(sys.argv[2], 'wb').write(d)
P
"${cc[@]}" tests/ownfwd/dump.c -o "$O/dump.exe" -Wl,--entry=${u}main -Wl,--subsystem,console:6.0 -lkernel32 -lmsvcrt || { echo "FAIL: dump.c"; exit 1; }
for os in vista:600 win7:601 win8:602; do
    b=${os%:*}-$a
    "${cc[@]}" -DVX_OS=${os#*:} tests/ownfwd/fwds.c src/vxload/{imports,apisets,util,lacking}.c $([ ${os#*:} = 600 ] && echo src/vxload/os_vista_actctx.c) -o "$O/fwds.exe" -Wl,--entry=${u}main -Wl,--subsystem,console -lntdll -lkernel32 -lmsvcrt || { echo "FAIL: does not build"; exit 1; }
    rm -f "$S"/*vx.dll; cp out/$b/*.dll "$S/" 2>/dev/null
    for own in own other own+core own+wincore; do
        D=$O/$b-$own; mkdir -p "$D"; cp "$O/fwds.exe" "$D/"; cp "$O/${own%%+*}.dll" "$D/dbghelp.dll"; rm -f "$S/dbgcore.dll"
        [ $own != own+core ] || cp "$O/core.dll" "$D/dbgcore.dll"
        [ $own != own+wincore ] || cp "$O/core.dll" "$S/dbgcore.dll"
        case $own in
            own) want="dbgcvx.MiniDumpReadDumpStream dbgcvx.MiniDumpWriteDump code kernel32.GetTickCount";;
            other) want="nodll.Gone dbgcvx.#7 kernel32.GetTickCount";;
            *) want="dbgcore.MiniDumpReadDumpStream dbgcore.MiniDumpWriteDump code kernel32.GetTickCount";;
        esac
        is "$b, $own" "$(cd "$D" && timeout 60 wine fwds.exe 2>/dev/null | tr -d '\r' | sed 's/ $//')" "$want"
    done
    rm -f "$S/dbgcore.dll"
    D=$O/$b-run; mkdir -p "$D"; cp "$O/dump.exe" "$D/"; cp "$O/changed.dll" "$D/dbghelp.dll"
    is "$b, a dump through it" "$(cd "$D" && timeout 60 wine dump.exe 2>/dev/null | tr -d '\r')" "written read"
done
wineserver -k 2>/dev/null
exit $fail
