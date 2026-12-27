#!/usr/bin/env bash
# A program with an icuuc.dll of its own keeps it - unless that file is Windows 10's, which has no code: each of its
# names only points to Windows 10's icu.dll (Audacity 4 ships it; "icu.ucnv_open could not be located in icuuc.dll").
# Then VistaExt's icuvx.dll is used, as if the file were not there. Both places that decide: vxload, vxpatch.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/ownicu; fail=0
export WINEPREFIX=$T/${1:-}/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
if [ $# = 0 ]; then
    "$0" x64 & p=$!; "$0" x86; r=$?; wait $p || r=1
    echo; [ $r = 0 ] && echo "all checks of programs' own ICU passed" || echo "checks of programs' own ICU failed"; exit $r
fi
a=$1; T=$T/$a; rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w
is() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: got [$2], wanted [$3]"; fail=$((fail+1)); fi; }
[ $a = x64 ] && t=x86_64 w=x86_64 u= sys=system32 || { t=i686; w=i386; u=_; sys=syswow64; }
S=$WINEPREFIX/drive_c/windows/$sys; O=$T/o; F=$O/sys; mkdir -p "$F"
rm -f "$S"/icu*.dll "$S"/../system32/icu*.dll                   # (Wine has them, as Windows 10)
cc=(clang --target=$t-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows
    -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows)
printf 'int __stdcall DllMain(void *a, unsigned b, void *c) { return 1; }\nvoid *__cdecl own(void *a, void *b) { return a; }\n' > "$O/d.c"
dll() {  # dll <out> <name> <exports, one a line>
    printf 'LIBRARY %s\nEXPORTS\n%s\n' "$2" "$3" > "$O/d.def"
    "${cc[@]}" -shared "$O/d.c" "$O/d.def" -o "$1" -Wl,--entry=${u}DllMain$([ $a = x86 ] && echo @12) || { echo "FAIL: $1 does not build"; exit 1; }
}
dll "$O/real.dll"  icuuc.dll $'  ucnv_open=own\n  ucnv_close=own'
dll "$O/shell.dll" icuuc.dll $'  ucnv_open=icu.ucnv_open\n  ucnv_close=icu.ucnv_close'
dll "$O/mixed.dll" icuuc.dll $'  ucnv_close=icu.ucnv_close\n  ucnv_open=own'
dll "$O/icu.dll"   icu.dll   $'  ucnv_open=own\n  ucnv_close=own'
head -c 700 "$O/shell.dll" > "$O/damaged.dll"
printf 'LIBRARY icuuc.dll\nEXPORTS\n  ucnv_open\n' > "$O/imp.def"
llvm-dlltool -m $([ $a = x64 ] && echo i386:x86-64 || echo i386) -d "$O/imp.def" -l "$O/libicuuc.a"
"${cc[@]}" tests/ownicu/game.c -o "$O/game.exe" -Wl,--entry=${u}start$([ $a = x86 ] && echo @0) -Wl,--subsystem,console:6.0 -L"$O" -licuuc -lkernel32 || { echo "FAIL: game.c"; exit 1; }
cp /usr/lib/wine/$w-windows/{kernel32,ntdll}.dll "$F/"
norm() { tr -d '\r' | tr A-Z a-z | tr ' ' '\n' | grep -E '^icu' | tr '\n' ' ' | sed 's/ $//'; }
for os in vista:600 win7:601 win8:602; do
    b=${os%:*}-$a
    "${cc[@]}" -DVX_OS=${os#*:} tests/owndx/names.c src/vxload/{imports,apisets,util,lacking}.c $([ ${os#*:} = 600 ] && echo src/vxload/os_vista_actctx.c) -o "$O/names.exe" -Wl,--entry=${u}main -Wl,--subsystem,console -lntdll -lkernel32 -lmsvcrt || { echo "FAIL: does not build"; exit 1; }
    cp out/$b/*.dll "$S/" 2>/dev/null; cp out/$b/*.dll "$F/"
    for own in none real mixed damaged shell shell+icu shell+winicu; do
        D=$O/$b-$own; mkdir -p "$D"; cp "$O"/{game,names}.exe "$D/"; rm -f "$S/icu.dll" "$F/icu.dll"
        case $own in none) ;; shell*) cp "$O/shell.dll" "$D/icuuc.dll";; *) cp "$O/$own.dll" "$D/icuuc.dll";; esac
        [ $own != shell+icu ] || cp "$O/icu.dll" "$D/"
        [ $own != shell+winicu ] || { cp "$O/icu.dll" "$S/"; cp "$O/icu.dll" "$F/"; }
        case $own in none|shell) want=icuvx.dll;; *) want=icuuc.dll;; esac
        is "$b, own ICU $own: vxload" "$(cd "$D" && timeout 60 wine names.exe 2>/dev/null | norm)" $want
        VX_SYSDIR=$(winepath -w "$F" 2>/dev/null) timeout 60 wine out/$b/vxpatch.exe /rewrite "$(winepath -w "$D/game.exe" 2>/dev/null)" >"$D/log.txt" 2>&1
        is "$b, own ICU $own: vxpatch" "$(python3 -I tools/peexp.py "$D/game.exe" imports | grep -v '^    ' | norm)" $want
    done
done
wineserver -k 2>/dev/null
exit $fail
