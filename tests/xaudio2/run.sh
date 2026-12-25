#!/usr/bin/env bash
# XAudio2 2.8/2.9 (xa2vx.dll) on a fake sound device in the test program's own memory: nothing is heard.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/xaudio2; fail=0
# (winepulse, winealsa, wineoss off: even by mistake no sound)
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d;winepulse.drv,winealsa.drv,wineoss.drv="
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w
for a in x64 x86; do
    [ $a = x64 ] && t=x86_64 w=x86_64 u= || { t=i686; w=i386; u=_; }
    clang --target=$t-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -mno-stack-arg-probe -I/usr/include/wine/windows -I/usr/include/wine/msvcrt \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows tests/xaudio2/xa2test.c -o "$T/xa2test-$a.exe" \
        -Wl,--entry=${u}main -Wl,--subsystem,console -lole32 -luser32 -lkernel32 -lmsvcrt || { echo "FAIL: does not build"; exit 1; }
done
one() {     # one build; they run at the same time
    local D=$T/$1; mkdir -p "$D"; cp "$T/xa2test-${1#*-}.exe" "$D/xa2test.exe"; cp out/$1/xa2vx.dll "$D/" 2>/dev/null
    (cd "$D" && timeout 100 wine xa2test.exe 2>/dev/null | tr -d '\r') > "$T/$1.log"
}
B=(); for b in ${BUILDS:-vista win7 win8}; do B+=($b-x64 $b-x86); done
for b in "${B[@]}"; do one $b & done; wait
for b in "${B[@]}"; do
    n=$(grep -c '^ok' "$T/$b.log"); f=$(grep -c '^FAIL' "$T/$b.log")
    if [ "$f" = 0 ] && grep -q '^0 failed' "$T/$b.log"; then echo "PASS: $b: $n checks of XAudio2"
    else echo "FAIL: $b: XAudio2 ($n ok, $f failed)"; grep -A1 '^FAIL' "$T/$b.log"; tail -1 "$T/$b.log"; fail=$((fail+1)); fi
done
wineserver -k 2>/dev/null
echo; [ $fail = 0 ] && echo "all checks of XAudio2 passed" || echo "$fail build(s) fail the checks of XAudio2"
exit $fail
