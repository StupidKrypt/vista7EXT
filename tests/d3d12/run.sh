#!/usr/bin/env bash
# Direct3D 12 from others (VX_D3D12_BACKEND): dxcore says it is there only if that DLL can really make a device on this PC.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/d3d12; fail=0
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w
for a in x64 x86; do
    [ $a = x64 ] && t=x86_64 w=x86_64 u= e= || { t=i686; w=i386; u=_; e=@12; }
    O=$T/$a; mkdir -p "$O"
    cc=(clang --target=$t-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -mno-stack-arg-probe -I/usr/include/wine/windows -I/usr/include/wine/msvcrt
        -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows)
    printf 'EXPORTS\n  D3D12CreateDevice%s\n' "$([ $a = x86 ] && echo =D3D12CreateDevice@16)" > "$O/b.def"
    "${cc[@]}" tests/d3d12/ask.c -o "$O/ask.exe" -Wl,--entry=${u}main -Wl,--subsystem,console -lkernel32 -lmsvcrt &&
    "${cc[@]}" -shared -DANSWER=1 tests/d3d12/back.c "$O/b.def" -o "$O/good.dll" -Wl,--entry=start$e -lkernel32 &&
    "${cc[@]}" -shared -DANSWER=0x887A0004 tests/d3d12/back.c "$O/b.def" -o "$O/nocard.dll" -Wl,--entry=start$e -lkernel32 &&
    "${cc[@]}" -shared -DNONE tests/d3d12/back.c -o "$O/other.dll" -Wl,--entry=start$e -lkernel32 || { echo "FAIL: does not build"; exit 1; }
    for b in vista-$a win7-$a win8-$a; do
        D=$O/$b; mkdir -p "$D"; cp "$O"/*.{exe,dll} out/$b/dxcrvx.dll "$D/"
        is() { local got; got=$(cd "$D" && VX_D3D12_BACKEND=$1 timeout 60 wine ask.exe 2>/dev/null | tr -d '\r')
               if [ "$got" = "adapters, $2" ]; then echo "PASS: $b: $3"; else echo "FAIL: $b: $3: got [$got]"; fail=$((fail+1)); fi; }
        is "" "no Direct3D 12" "nothing set"
        is 'C:\not\there.dll' "no Direct3D 12" "a file that is not there"
        is other.dll "no Direct3D 12" "a DLL without Direct3D 12"
        is nocard.dll "no Direct3D 12" "one that cannot use this card"
        is good.dll "Direct3D 12" "one that can"
    done
done
wineserver -k 2>/dev/null
echo; [ $fail = 0 ] && echo "all checks of Direct3D 12 from others passed" || echo "$fail check(s) of Direct3D 12 from others failed"
exit $fail
