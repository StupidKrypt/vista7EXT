#!/usr/bin/env bash
# A game with a dxgi.dll of its own (DXVK, ReShade) gets that one, not VistaExt's dxvx.dll; with DXVK's pair,
# its d3d11.dll without VistaExt's d11vx.dll, too: they work only together. All three places that decide:
# vxload (imports), vxpatch (files), kernelvx (GetProcAddress). Part of tests/run_wine.sh.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/owndx; fail=0
export WINEPREFIX=$T/${1:-}/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d;dxgi,d3d11=n,b"
if [ $# = 0 ]; then                    # both kinds side by side, each in a prefix of its own
    "$0" x64 & p=$!; "$0" x86; r=$?; wait $p || r=1
    echo; [ $r = 0 ] && echo "all checks of games' own graphics DLLs passed" || echo "checks of games' own graphics DLLs failed"; exit $r
fi
T=$T/$1; rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w
is() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: got [$2], wanted [$3]"; fail=$((fail+1)); fi; }
for a in $1; do
    [ $a = x64 ] && t=x86_64 m=i386:x86-64 w=x86_64 u= sys=system32 || { t=i686; m=i386; w=i386; u=_; sys=syswow64; }
    S=$WINEPREFIX/drive_c/windows/$sys; O=$T/$a; mkdir -p "$O"
    cc=(clang --target=$t-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows
        -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows)
    "${cc[@]}" tests/owndx/game.c -o "$O/game.exe" -Wl,--entry=${u}start$([ $a = x86 ] && echo @0) -Wl,--subsystem,console:6.0 -ldxgi -ld3d11 -lkernel32 || { echo "FAIL: game.c"; exit 1; }
    # (for vxpatch: a Windows whose two DLLs lack what the game wants, or it would leave the game alone)
    F=$O/sys; mkdir -p "$F"; cp /usr/lib/wine/$w-windows/{kernel32,ntdll}.dll "$F/"
    printf 'int __stdcall DllMain(void *a, unsigned b, void *c) { return 1; }\n' > "$O/old.c"
    for d in dxgi d3d11; do printf 'LIBRARY %s.dll\nEXPORTS\n  Other=%s\n' $d "DllMain$([ $a = x86 ] && echo @12)" > "$O/old.def"
        "${cc[@]}" -shared "$O/old.c" "$O/old.def" -o "$F/$d.dll" -Wl,--entry=${u}DllMain$([ $a = x86 ] && echo @12) || { echo "FAIL: old $d"; exit 1; }; done
    for os in vista:600 win7:601 win8:602; do
        b=${os%:*}-$a
        "${cc[@]}" -DVX_OS=${os#*:} tests/owndx/names.c src/vxload/{imports,apisets,util,lacking}.c $([ ${os#*:} = 600 ] && echo src/vxload/os_vista_actctx.c) -o "$O/names.exe" -Wl,--entry=${u}main -Wl,--subsystem,console -lntdll -lkernel32 -lmsvcrt &&
        "${cc[@]}" tests/owndx/ask.c -o "$O/ask.exe" -Wl,--entry=${u}main -Wl,--subsystem,console -lkernel32 -lmsvcrt || { echo "FAIL: does not build"; exit 1; }
        cp out/$b/*.dll "$S/" 2>/dev/null; cp out/$b/*.dll "$F/"
        for own in none dxgi d3d11 both; do
            case $own in
            none)  imp="dxvx.dll d11vx.dll"; gp="dxvx.dll d11vx.dll";;
            dxgi)  imp="dxgi.dll d11vx.dll"; gp="dxgi.dll d11vx.dll";;
            d3d11) imp="dxvx.dll d11vx.dll"; gp="dxvx.dll d11vx.dll";;
            both)  imp="dxgi.dll d3d11.dll"; gp="dxgi.dll d3d11.dll";;
            esac
            D=$O/$b-$own; mkdir -p "$D"; cp "$O"/{game,names,ask}.exe "$D/"
            for d in dxgi d3d11; do [ $own = $d ] || [ $own = both ] || continue
                printf 'long __stdcall %s;\nlong __stdcall %s { return 1; }\nint __stdcall DllMain(void *a, unsigned b, void *c) { return 1; }\n' \
                    $([ $d = dxgi ] && echo 'CreateDXGIFactory1(void*a,void*b)' 'CreateDXGIFactory1(void*a,void*b)' || echo 'D3D11CreateDevice(void*a,int,void*,unsigned,void*,unsigned,unsigned,void*,void*,void*)' 'D3D11CreateDevice(void*a,int,void*,unsigned,void*,unsigned,unsigned,void*,void*,void*)') | sed 's/D3D11CreateDevice(void\*a,int,void\*,unsigned,void\*,unsigned,unsigned,void\*,void\*,void\*) {/D3D11CreateDevice(void*a,int b,void*c,unsigned d,void*e,unsigned f,unsigned g,void*h,void*i,void*j) {/' > "$O/$d.c"
                fn=$([ $d = dxgi ] && echo CreateDXGIFactory1$([ $a = x86 ] && echo @8) || echo D3D11CreateDevice$([ $a = x86 ] && echo @40))
                printf 'LIBRARY %s.dll\nEXPORTS\n  %s\n' $d "${fn%@*}$([ $a = x86 ] && echo "=$fn")" > "$O/$d.def"
                "${cc[@]}" -shared "$O/$d.c" "$O/$d.def" -o "$D/$d.dll" -Wl,--entry=${u}DllMain$([ $a = x86 ] && echo @12) || { echo "FAIL: $d stub"; exit 1; }
            done
            norm() { tr -d '\r' | tr A-Z a-z | tr ' ' '\n' | grep -E '^(dxgi|dxvx|d3d11|d11vx|none)' | sort | tr '\n' ' ' | sed 's/ $//'; }
            sorted() { tr ' ' '\n' <<<"$1" | sort | tr '\n' ' ' | sed 's/ $//'; }
            is "$b, own $own: vxload" "$(cd "$D" && timeout 60 wine names.exe 2>/dev/null | norm)" "$(sorted "$imp")"
            is "$b, own $own: kernelvx" "$(cd "$D" && timeout 60 wine ask.exe 2>/dev/null | norm)" "$(sorted "$gp")"
            VX_SYSDIR=$(winepath -w "$F" 2>/dev/null) timeout 60 wine out/$b/vxpatch.exe /rewrite "$(winepath -w "$D/game.exe" 2>/dev/null)" >/dev/null 2>&1
            is "$b, own $own: vxpatch" "$(python3 -I tools/peexp.py "$D/game.exe" imports | grep -v '^    ' | norm)" "$(sorted "$imp")"
        done
    done
done
wineserver -k 2>/dev/null
exit $fail
