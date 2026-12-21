#!/usr/bin/env bash
# Downloads Microsoft's four files that `vxctl runtimes get` uses
# (src/common/runtimes.h) into out/test/runtimes/cache, once, and checks their
# SHA-256. They are Microsoft's: they stay in out/test, never in a release.
# Exit 0: all four there and right; 77: offline (the runtime tests are skipped).
set -uo pipefail
cd "$(dirname "$0")/../.."
C=${TESTDIR:-$PWD/out/test}/runtimes/cache
mkdir -p "$C"
while read -r sum url; do
    f=${url##*/}
    if [ ! -f "$C/$f" ] || ! echo "$sum  $C/$f" | sha256sum -c --status; then
        curl -sSfL -o "$C/$f.part" "$url" || { rm -f "$C/$f.part"; echo "SKIP: cannot download $f (offline?)"; exit 77; }
        mv "$C/$f.part" "$C/$f"
    fi
    echo "$sum  $C/$f" | sha256sum -c --status || { echo "FAIL: $f has another SHA-256"; exit 1; }
done <<'LIST'
cc0ff0eb1dc3f5188ae6300faef32bf5beeba4bdd6e8e445a9184072096b713b http://download.visualstudio.microsoft.com/download/pr/ced55bd0-7b56-4221-832d-ba87f2f40e8c/CC0FF0EB1DC3F5188AE6300FAEF32BF5BEEBA4BDD6E8E445A9184072096B713B/VC_redist.x64.exe
0c09f2611660441084ce0df425c51c11e147e6447963c3690f97e0b25c55ed64 http://download.visualstudio.microsoft.com/download/pr/ced55bd0-7b56-4221-832d-ba87f2f40e8c/0C09F2611660441084CE0DF425C51C11E147E6447963C3690F97E0B25C55ED64/VC_redist.x86.exe
4ee562192cf21716f3c38cac3c2b17ef73b76708001d8a075d31df0996f0c6b3 http://catalog.s.download.windowsupdate.com/c/msdownload/update/software/updt/2017/05/windows6.1-kb4019990-x64_35cc310e81ef23439ba0ec1f11d7b71dd34adfe5.msu
62101125e4619575a55a4ff63d049debd33e04b485b6616058862c525050e210 http://catalog.s.download.windowsupdate.com/c/msdownload/update/software/updt/2017/05/windows6.1-kb4019990-x86_1365fb557d5e5917cbf59b507eac066ad89ea3f7.msu
LIST
echo "the four Microsoft files are in $C"
