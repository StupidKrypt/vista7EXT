#!/bin/bash
# d11vx.dll and dxvx.dll against the real Direct3D of old Windows, under Wine.
#   tests/gfx/run_gfx.sh [folder with builds]      (default: out)
# The real d3d11.dll, dxgi.dll and d3d10warp.dll of an installed Windows (out/apps/sys/<windows>, never in
# the repo) run under Wine with a software or null device: Microsoft's own code decides what is refused and which
# object GetDevice gives. What it cannot show: graphics drivers, a PC without one, the window manager, timing (run_vm.sh does).
# Needs wine, clang, lld, gamescope (no window on the screen).
cd "$(dirname "$0")/../.." || exit 1
ROOT=$PWD; B=${1:-out}; B=$(cd "$B" && pwd); T=${VX_GFX_DIR:-$ROOT/out/test/gfx}; SYS=${VX_SYS:-$ROOT/out/apps/sys}
mkdir -p "$T"; export WINEPREFIX=${VX_TEST_PREFIX:-$T/prefix} WINEDEBUG=-all
[ -d "$WINEPREFIX/drive_c" ] || wineboot -i >/dev/null 2>&1
tests/gfx/build.sh "$T/bin" || exit 1
fail=0; sum=()
one() {   # one <name> <build> <arch> <Wine's version> <folder with real DLLs or ""> [argument]
    local d=$T/$1
    rm -rf "$d"; mkdir -p "$d"
    cp "$T/bin/$3/gfxtest.exe" "$d/" || exit 1
    cp "$B/$2-$3/dxvx.dll" "$B/$2-$3/d11vx.dll" "$d/" || exit 1
    local ov="winedbg.exe=d;mscoree,mshtml="
    if [ -n "$5" ]; then cp "$5"/{d3d11,dxgi,d3d10warp}.dll "$d/" || exit 1; ov="$ov;d3d11,dxgi,d3d10warp=n"; fi
    wine reg add 'HKCU\Software\Wine' /v Version /d "$4" /f >/dev/null 2>&1
    echo; echo "### $1"
    (cd "$d" && WINEDLLOVERRIDES="$ov" timeout 100 gamescope --backend headless -- wine gfxtest.exe $6 2>"$d/err.txt" | tr -d '\r' > "$d/out.txt")
    cat "$d/out.txt"; grep -h "unimplemented function\|Unhandled" "$d/err.txt"
    local r; r=$(grep -E '^[0-9]+ passed' "$d/out.txt") || r="FAIL: did not finish"
    case $r in *" 0 failed"*) ;; *) fail=1 ;; esac
    sum+=("$1: $r")
}
# (x64 only: Wine has a part of the graphics card's kernel calls as stubs, whose x86 forms leave Microsoft's x86 DLLs with a
# wrong stack. x86 is run_vm.sh's.)
for w in vista64-deps:vista:vista win7x64:win7:win7 win7x64-deps:win7:win7 win8x64:win8:win8 win81x64:win8:win81; do
    IFS=: read -r o b v <<<"$w"
    [ -f "$SYS/$o/Windows/System32/d3d11.dll" ] && one real-$o-x64 $b x64 $v "$SYS/$o/Windows/System32"
done
[ ${#sum[@]} = 0 ] && echo "skip: no DLLs of an old Windows in $SYS"
echo; echo "=== summary"; printf '%s\n' "${sum[@]}"
exit $fail
