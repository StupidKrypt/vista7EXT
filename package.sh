#!/usr/bin/env bash
# Assemble the release folder out/dist/VistaExt and VistaExt.zip (run build.sh first).
set -euo pipefail
cd "$(dirname "$0")"
D=out/dist/VistaExt
rm -rf out/dist; mkdir -p "$D/webview2"
# one build per Windows and architecture; install.cmd picks the right one
for os in vista win7 win8; do
    if [ ! -d out/$os-x86 ] || [ ! -d out/$os-x64 ]; then
        [ $os = win8 ] && echo "note: no Windows 8 build (build.sh skipped it): not packaged" && continue
        echo "error: missing build out/$os-x86 or out/$os-x64 (run ./build.sh first)" >&2
        exit 1
    fi
    for a in x86 x64; do
        mkdir -p "$D/$os/$a"
        cp out/$os-$a/*.dll out/$os-$a/*.exe "$D/$os/$a/"
    done
done
cp installer/install.cmd installer/uninstall.cmd installer/vx-diagnostics.cmd "$D/"
cp webview2/vx-webview2-setup.cmd "$D/webview2/"
for doc in README.txt LICENSE.txt KNOWN_RISKS.md; do
    [ -f "$doc" ] && cp "$doc" "$D/"
done
cp third_party/winapi/winapi.txt "$D/"                                 # (its first lines name the source and licence)
cp third_party/bearssl/LICENSE.txt "$D/LICENSE-BearSSL.txt"          # (its licence: the notice goes with every copy)
cp third_party/faudio/LICENSE "$D/LICENSE-FAudio.txt"
# the version, from the one place that has it
v=$(sed -n 's/^#define VX_VERSION  *"\(.*\)"/\1/p' src/common/thisversion.h)
n=$(sed -n 's/^#define VX_VERSION_NAME  *"\(.*\)"/\1/p' src/common/thisversion.h)
[ -n "$v" ] && [ -n "$n" ] && grep -q '@VERSION@' "$D/install.cmd" || { echo "no version for install.cmd (src/common/thisversion.h)" >&2; exit 1; }
sed -i "s|@VERSION@|$v ($n)|" "$D/install.cmd"
# Windows batch files and text files need CRLF line endings
for f in "$D"/*.cmd "$D"/webview2/*.cmd "$D"/[A-Z]*.txt "$D"/*.md; do [ -f "$f" ] && sed -i 's/\r*$/\r/' "$f"; done
# what must be in the folder: install.cmd looks before it changes anything
(cd "$D" && find . -type f ! -name files.txt -printf '%P\n' | LC_ALL=C sort | sed 's|/|\\|g; s/$/\r/' > "$OLDPWD/out/dist/files.txt" && mv "$OLDPWD/out/dist/files.txt" files.txt)
(cd out/dist && rm -f VistaExt.zip && python3 -I -m zipfile -c VistaExt.zip VistaExt)
# the one-file installer: the release folder packed onto the setup program
[ -f out/obj/VistaExtSetup-stub.exe ] || { echo "error: out/obj/VistaExtSetup-stub.exe is missing (run full ./build.sh)" >&2; exit 1; }
python3 -I tools/mkpayload.py out/obj/VistaExtSetup-stub.exe "$D" out/dist/VistaExtSetup.exe
echo "out/dist/VistaExt.zip: $(du -h out/dist/VistaExt.zip | cut -f1), $(find "$D" -type f | wc -l) files"
