#!/usr/bin/env bash
# "Check for updates" (src/vxupd/vxupd.c): vxupd.exe reads GitHub's list of
# VistaExt's releases and compares it with this build. Here the list comes
# from a local web server (VX_UPDATE_URL), in GitHub's format, newest first.
# Exit codes: 0 this build is the newest, 10 a newer one exists, 11 this
# build is not among the published ones, 2 the list could not be read.
# Called by tests/run_wine.sh; also runs alone (after ./build.sh).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}/update
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
WINEBIN=$(command -v wine)
fail=0
check() { local n=$1; shift; if "$@"; then echo "PASS: $n"; else echo "FAIL: $n"; fail=$((fail+1)); fi; }
mkdir -p "$T/www"
NAME=$(sed -n 's/^#define VX_VERSION_NAME "\(.*\)"/\1/p' src/common/thisversion.h)
rel() { printf '{"url":"x","html_url":"https://github.com/StupidKrypt/vista7EXT/releases/tag/%s","tag_name":"%s","name":"%s","draft":false,"prerelease":true,"published_at":"%s","body":"notes with \\"quotes\\" and a \\"name\\": inside"}' "$1" "$1" "$2" "$3"; }
printf '[%s,%s]' "$(rel Beta-9.9-test1 'Beta 9.9 test 1' 2027-01-02T00:00:00Z)" "$(rel x "$NAME" 2026-12-20T00:00:00Z)" > "$T/www/newer.json"
printf '[%s,%s]' "$(rel x "$NAME" 2026-12-20T00:00:00Z)" "$(rel Beta-1.0 'Beta 1.0' 2026-11-01T00:00:00Z)" > "$T/www/same.json"
printf '[%s]' "$(rel Beta-0.1 'Beta 0.1' 2026-11-01T00:00:00Z)" > "$T/www/absent.json"
PORT=$((20000 + RANDOM % 20000))
python3 -I -m http.server $PORT --bind 127.0.0.1 --directory "$T/www" >/dev/null 2>&1 &
srv=$!
sleep 1
for an in x64 x86; do
    U=$ROOT/out/vista-$an/vxupd.exe
    run() { VX_UPDATE_URL=$1 timeout 120 "$WINEBIN" "$U" >"$T/out.txt" 2>&1; echo $?; }
    rc=$(run http://127.0.0.1:$PORT/newer.json); tr -d '\r' <"$T/out.txt" | grep -v "^pci id\|MESA"
    check "$an a newer release: exit 10" [ "$rc" = 10 ]
    check "$an a newer release: names it and its page" bash -c "grep -q 'NAME Beta 9.9 test 1' '$T/out.txt' && grep -q 'URL https://github.com/StupidKrypt/vista7EXT/releases/tag/Beta-9.9-test1' '$T/out.txt'"
    rc=$(run http://127.0.0.1:$PORT/same.json)
    check "$an this build is the newest: exit 0" [ "$rc" = 0 ]
    rc=$(run http://127.0.0.1:$PORT/absent.json)
    check "$an this build not published: exit 11, the newest named" bash -c "[ $rc = 11 ] && grep -q 'NAME Beta 0.1' '$T/out.txt'"
    rc=$(run http://127.0.0.1:$PORT/missing.json)
    check "$an the list cannot be read (404): exit 2" [ "$rc" = 2 ]
done
# the button in VistaExt's window: the answer's box names the newer release
for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read arch winarch an <<<"$a"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/update/clicktest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$T/click-$an.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
    VX_UPDATE_URL=http://127.0.0.1:$PORT/newer.json timeout 150 "$WINEBIN" "$T/click-$an.exe" "$(winepath -w "out/vista-$an/vxcenter.exe" 2>/dev/null)" "Beta 9.9 test 1" >"$T/click-$an.txt" 2>&1; rc=$?
    tr -d '\r' <"$T/click-$an.txt" | grep -v "^pci id\|MESA"
    check "$an the button: its answer names the newer release" [ $rc = 0 ]
    VX_UPDATE_URL=http://127.0.0.1:$PORT/same.json timeout 150 "$WINEBIN" "$T/click-$an.exe" "$(winepath -w "out/vista-$an/vxcenter.exe" 2>/dev/null)" "up to date" >"$T/click0-$an.txt" 2>&1; rc=$?
    check "$an the button: up to date" [ $rc = 0 ] || tr -d '\r' <"$T/click0-$an.txt"
    wineserver -k 2>/dev/null
done
kill $srv 2>/dev/null
rc=$(VX_UPDATE_URL=http://127.0.0.1:$PORT/newer.json timeout 120 "$WINEBIN" "$ROOT/out/vista-x64/vxupd.exe" >/dev/null 2>&1; echo $?)
check "no server: exit 2" [ "$rc" = 2 ]
wineserver -k 2>/dev/null
echo
[ $fail = 0 ] && echo "all update-check checks passed" || echo "$fail update-check check(s) failed"
exit $fail
