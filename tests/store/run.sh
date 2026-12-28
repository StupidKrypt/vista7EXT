#!/usr/bin/env bash
# "Get a Store app" (src/vxstore): vxstore.exe against a small Store catalog and winget list on this PC (server.py).
# Exit codes of vxstore: 0 done, 1 nothing found, 2 no answer from the internet, 3 not the published file, 4 no version for
# this PC, 5 the file could not be written, 6 only in the Store, 64 wrong use.
# STORE_PART=window or tool: only that; STORE_ARCH=x64 or x86.
# Called by tests/run_wine.sh; also runs alone (after ./build.sh).
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/store
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
WINEBIN=$(command -v wine); fail=0
check() { local n=$1; shift; if "$@"; then echo "PASS: $n"; else echo "FAIL: $n"; fail=$((fail+1)); fi; }
rm -rf "$T/dl" "$T/requests.log" "$T/ranges.log"; mkdir -p "$T/dl"; echo good > "$T/which"
PORT=$((20000 + RANDOM % 20000))
python3 -I tests/store/server.py "$T" $PORT > "$T/server.log" 2>&1 & srv=$!
trap 'kill $srv 2>/dev/null' EXIT
for i in $(seq 40); do curl -s -o /dev/null "http://127.0.0.1:$PORT/x" && break; sleep 0.25; done
export VX_STORE_URL=http://127.0.0.1:$PORT
W=$(winepath -w "$T/dl" 2>/dev/null); TAB=$'\t'
run() { timeout 120 "$WINEBIN" "$U" "$@" > "$T/raw.txt" 2> "$T/err.txt"; rc=$?; tr -d '\r' < "$T/raw.txt" > "$T/out.txt"; }
has() { grep -qF -- "$1" "$T/out.txt"; }
lacks() { ! grep -qF -- "$1" "$T/out.txt"; }
same() { [ "$(sha256sum "$1" 2>/dev/null | cut -d' ' -f1)" = "$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))[sys.argv[2]])' "$T/files.json" "/files/$2")" ]; }
lists() { grep -c 'GET /winget/source2.msix' "$T/requests.log" 2>/dev/null; }
names() { ls -A "$T/dl" | grep -v ':Zone.Identifier$'; }                     # (Wine keeps the mark in a file of its own)
fresh() { rm -rf "$T/dl"; mkdir -p "$T/dl"; }
forget() { find "$WINEPREFIX" -path '*VistaExt/store*' -name '*.db' -delete 2>/dev/null; }
[ "${STORE_PART:-}" = window ] || for an in ${STORE_ARCH:-x64 x86}; do
    U=$ROOT/out/vista-$an/vxstore.exe; forget; fresh; before=$(lists)
    run search vlc; cat "$T/out.txt"
    check "$an search: found" [ $rc = 0 ]
    check "$an search: the maker's installer in the Store" has "APP${TAB}store:XPDM1ZW6815MQM${TAB}store${TAB}VLC${TAB}VideoLAN"
    check "$an search: an app that only the Store has is said to be so" has "APP${TAB}store:9NBLGGH4VVNH${TAB}only${TAB}VLC UWP${TAB}VideoLAN"
    run search ShareX
    check "$an search: a packaged app leads to its maker's own download" has "APP${TAB}winget:ShareX.ShareX${TAB}maker${TAB}ShareX${TAB}ShareX Team${TAB}22.5.0"
    check "$an search: the same program is listed once" [ "$(grep -c 'winget:ShareX.ShareX' "$T/out.txt")" = 1 ]
    check "$an search: a namesake by someone else is not taken for it, but listed" has "winget:Other.ShareX${TAB}list"
    run search chatgpt
    check "$an search: a beta is not its stable version" has "store:9N8CJ4W95TBZ${TAB}only"
    check "$an search: another program that begins alike is not it" has "store:9NCHATGPTPRO${TAB}only"
    check "$an search: a name with a slogan is the program" has "winget:OpenAI.ChatGPT${TAB}maker${TAB}ChatGPT - Chat, Images & More"
    run search terminal
    check "$an search: found by its package's own name" has "winget:Microsoft.WindowsTerminal${TAB}maker"
    run search firefox
    check "$an search: the installer rather than the package" has "winget:Mozilla.Firefox${TAB}maker"
    check "$an search: the same program in other languages is left out" lacks "Mozilla.Firefox.pt-BR"
    check "$an search: its package is listed" has "winget:Mozilla.Firefox.MSIX${TAB}list"
    run search vlc uwp
    check "$an search: exactly this one, though it cannot be had, comes first" bash -c "head -1 '$T/out.txt' | grep -q 'store:9NBLGGH4VVNH	only'"
    run search prüfung
    check "$an search: other letters" has "Prüfung 测试"
    run search filler number 3999
    check "$an search: all words count; the end of the list is reached" [ "$rc:$(grep -c ^APP "$T/out.txt")" = 0:1 ]
    run search nosuchprogramanywhere
    check "$an search: nothing found: exit 1" [ $rc = 1 ]
    check "$an the list was fetched once" [ $(($(lists) - before)) = 1 ]
    run search "https://apps.microsoft.com/detail/9nblggh4z1sp?hl=en-US&gl=US"
    check "$an a link to the Store's page" has "winget:ShareX.ShareX${TAB}maker"
    run search "ms-windows-store://pdp/?productid=XPDM1ZW6815MQM"
    check "$an a link into the Store's app" has "store:XPDM1ZW6815MQM${TAB}store${TAB}VLC"
    run search 'a "quote" \ and'
    check "$an search: quotes reach the Store as they are" [ "$(tail -1 "$T/requests.log" | grep -c 'a \\"quote\\" \\\\ and')" = 1 ]

    run show store:XPDM1ZW6815MQM
    check "$an show: what, by whom, from where" bash -c "grep -qx 'NAME	VLC' '$T/out.txt' && grep -qx 'MAKER	VideoLAN' '$T/out.txt' && grep -qx 'HOST	127.0.0.1' '$T/out.txt' && grep -qx 'KIND	setup' '$T/out.txt' && grep -qx 'VERSION	3.0.23' '$T/out.txt'"
    check "$an show: downloads nothing" [ -z "$(ls -A "$T/dl")" ]
    run get store:XPDM1ZW6815MQM "$W"; cat "$T/out.txt" | tail -2
    check "$an get: the 64-bit installer of the Store" same "$T/dl/vlc-3.0.23-win64.exe" vlc-3.0.23-win64.exe
    check "$an get: marked as from the internet, so that Windows asks" grep -q "ZoneId=3" "$T/dl/vlc-3.0.23-win64.exe:Zone.Identifier"
    check "$an get: names the file" has "\\vlc-3.0.23-win64.exe"
    check "$an get: exit 0" [ $rc = 0 ]
    cp "$T/dl/vlc-3.0.23-win64.exe" "$T/keep"; echo mine > "$T/dl/vlc-3.0.23-win64.exe"
    run get store:XPDM1ZW6815MQM "$W"
    check "$an get: a file of the user's with that name stays" [ "$(cat "$T/dl/vlc-3.0.23-win64.exe")" = mine ]
    check "$an get: the download beside it" same "$T/dl/vlc-3.0.23-win64 (2).exe" vlc-3.0.23-win64.exe
    run get winget:ShareX.ShareX "$W"
    check "$an get: through the list, with many versions" same "$T/dl/ShareX-22.5.0-setup-x64.exe" ShareX-22.5.0-setup-x64.exe
    run get winget:Mozilla.Firefox "$W"
    check "$an get: %20 in a name; not the ARM one" same "$T/dl/Firefox Setup.exe" win64/Firefox%20Setup.exe
    run get winget:Test.Only32 "$W"
    check "$an get: 32-bit where there is no other; a name that ends as it should" bash -c "[ $rc = 0 ] && ls '$T/dl' | grep -q '^Only 32 bits.*\.msi$'"
    run get winget:Test.Lang "$W"
    check "$an get: this PC's language" same "$T/dl/en.exe" en.exe
    run get winget:Test.Kinds "$W"
    check "$an get: an installer before a package before an archive" bash -c "[ -f '$T/dl/kinds.msi' ] && grep -qx 'KIND	msi' '$T/out.txt'"
    run show winget:Test.Zip
    check "$an show: an archive, and what to start in it" bash -c "grep -qx 'KIND	zip' '$T/out.txt' && grep -qF 'INNER	app\\start.exe' '$T/out.txt'"

    fresh
    run get winget:Test.BadHash "$W"; check "$an wrong file: exit 3, nothing left" [ "$rc:$(ls -A "$T/dl")" = 3: ]
    run get store:XPBADBADBADBAD "$W"; check "$an wrong file from the Store: exit 3, nothing left" [ "$rc:$(ls -A "$T/dl")" = 3: ]
    run get winget:Test.Spoilt "$W"; check "$an changed manifest: exit 3" [ "$rc:$(ls -A "$T/dl")" = 3: ]
    run get winget:Test.SpoiltList "$W"; check "$an changed list of versions: exit 3" [ "$rc:$(ls -A "$T/dl")" = 3: ]
    run show store:XPOTHERCPUONLY; check "$an the Store has none for this PC, its maker has" [ $rc = 0 ]; check "$an ... that one is named" has "VERSION	2.0"
    run get store:XPOTHERCPUONLY "$W"; check "$an ... and fetched" same "$T/dl/other-x86.exe" other-x86.exe; fresh
    run show store:XPNOWHEREATALL; check "$an none anywhere: exit 4" [ $rc = 4 ]
    run get winget:Test.Arm "$W"; check "$an only for ARM: exit 4" [ $rc = 4 ]
    run get winget:Test.Gone "$W"; check "$an the maker's site has it no more: exit 2, nothing left" [ "$rc:$(ls -A "$T/dl")" = 2: ]
    run get store:9NBLGGH4VVNH "$W"; check "$an only in the Store: exit 6" [ $rc = 6 ]
    run get winget:No.Such "$W"; check "$an not in the list: exit 1" [ $rc = 1 ]
    run get "winget:..\\..\\x" "$W"; check "$an a made-up name: exit 1 or 64" [ $rc = 1 -o $rc = 64 ]
    run get winget:Test.Evil "$W"; check "$an a name cannot lead out of the folder" [ "$rc:$(names)" = "0:Evil address 1.0 setup.exe" ]
    fresh; run get winget:Test.Cut "$W"; check "$an a connection that breaks: the rest is fetched" bash -c "[ $rc = 0 ] && grep -q '/files/cut.exe bytes=' '$T/ranges.log'"
    check "$an ... and the file is the published one" same "$T/dl/cut.exe" cut.exe
    fresh; run get winget:Test.CutWhole "$W"; check "$an a server that cannot send the rest: all of it again" same "$T/dl/cutwhole.exe" cutwhole.exe
    fresh; run get winget:Test.Busy "$W"; check "$an a busy server is asked again" same "$T/dl/busy.exe" busy.exe
    fresh; run get winget:Test.Never "$W"; check "$an a connection that always breaks: exit 2 in the end, nothing left behind" bash -c "[ $rc = 2 ] && [ -z \"\$(ls -A '$T/dl')\" ]"
    fresh; run get winget:Test.Device "$W"; check "$an a device's name is not used" bash -c "[ $rc = 0 ] && ls -A '$T/dl' | grep -q '\.exe\$' && ! ls -A '$T/dl' | grep -qi '^nul'"
    run get winget:ShareX.ShareX "$W\\no\\such"; check "$an a folder that is not there: exit 5" [ $rc = 5 ]
    run; check "$an no command: exit 64" [ $rc = 64 ]
    for w in cut junk noise loop; do
        echo $w > "$T/which"; forget; run search vlc
        check "$an a damaged list ($w): the Store's answers still come, and it is said" bash -c "[ $rc = 0 ] && grep -q 'store:XPDM1ZW6815MQM' '$T/out.txt' && { [ $w != junk ] || grep -q '^NOTE' '$T/out.txt'; }"
    done
    echo good > "$T/which"; forget; run search vlc
done
# the window. Downloads: a folder of the test's own, never the user's
for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read arch winarch an <<<"$a"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/store/clicktest.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$T/click-$an.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
done
own="$T/downloads"; rm -rf "$own"; mkdir -p "$own"
"$WINEBIN" reg add "HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders" /v "{374DE290-123F-4565-9164-39C4925E467B}" /d "$(winepath -w "$own" 2>/dev/null)" /f >/dev/null 2>&1
for d in "$WINEPREFIX"/drive_c/users/*/Downloads; do [ -L "$d" ] && rm "$d"; done         # (Wine's link to the real one)
click() { timeout 150 "$WINEBIN" "$T/click-$an.exe" "$(winepath -w "out/vista-$an/vxcenter.exe" 2>/dev/null)" "$@" > "$T/click.txt" 2>&1; rc=$?; tr -d '\r' < "$T/click.txt" | grep -a "^list\|^state\|^about\|^question\|^end\|^no\|^the" ; wineserver -k; return $rc; }
in_text() { tr -d '\r' < "$T/click.txt" | grep -qF -- "$1"; }
for an in $([ "${STORE_PART:-}" = tool ] || echo ${STORE_ARCH:-x64 x86}); do
    check "$an window: an app that only the Store has: said, and no Install" click "vlc uwp" 0 "Cannot be installed" no "needs Windows 10 or newer"
    check "$an window: nothing found" click "nosuchprogramanywhere" 0 "Nothing found" no ""
    check "$an window: installs what the user confirms" click firefox 0 "Mozilla Firefox/Mozilla/162.0.2/Can be installed" yes "Firefox Setup.exe"
    check "$an window: the question names program, maker and place" bash -c "tr -d '\r' < '$T/click.txt' | grep -a '^question' | grep 'Mozilla Firefox' | grep 'Made by Mozilla' | grep -q 'from 127.0.0.1'"
    check "$an window: the file is there" same "$own/Firefox Setup.exe" win64/Firefox%20Setup.exe
    check "$an window: a wrong file is refused" click "bad hash" 0 "Bad hash" yes "checksum is different"
    check "$an window: Stop" click slowly 0 "Slowly" stop "Stopped"
    check "$an window: ... leaves nothing" [ -z "$(ls "$own" | grep -v Firefox)" ]
    rm -f "$own"/*
done
check "only the words and the ID were sent, with a plain User-Agent" bash -c "! grep -v '| VistaExt |\|curl' '$T/requests.log' | grep -q ."
check "no name of the user or PC was sent" bash -c "! grep -qi -e '$(whoami)' -e '$(hostname)' '$T/requests.log'"
kill $srv; wait $srv 2>/dev/null; U=$ROOT/out/vista-x64/vxstore.exe
forget; run search vlc; check "no internet: exit 2" [ $rc = 2 ]
wineserver -k 2>/dev/null
echo; [ $fail = 0 ] && echo "all Store checks passed" || echo "$fail Store check(s) failed"
exit $fail
