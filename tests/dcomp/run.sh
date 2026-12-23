#!/usr/bin/env bash
# DirectComposition on Vista and 7 (src/dcomp/tree.c, src/dxvx/compchain.c) under Wine: see
# dcomptest.c. Called by tests/run_wine.sh; also runs alone. The pixels are read
# from the screen, which Wine can only do on a desktop of its own; run it under
# "gamescope --backend headless --" so that nothing appears.
#
#   MSDLLS=<folder> tests/dcomp/run.sh   with Microsoft's own d3d11.dll, dxgi.dll
#                                        and d3d10warp.dll from that folder (64-bit)
set -uo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/dcomp
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
mkdir -p "$T"
tests/dcomp/build.sh "$T/exe" || exit 1
rc=0
for b in ${BUILDS:-vista-x64 vista-x86 win7-x64 win7-x86}; do
    D=$T/$b; rm -rf "$D"; mkdir -p "$D"
    cp out/$b/*.dll "$T/exe/${b#*-}/dcomptest.exe" "$D/"; rm -f "$D/vxload.dll"
    if [ -n "${MSDLLS:-}" ]; then
        cp "$MSDLLS"/{d3d11,dxgi,d3d10warp}.dll "$D/" || exit 1
        export WINEDLLOVERRIDES="$WINEDLLOVERRIDES;d3d11,dxgi,d3d10warp=n"
    fi
    echo "DirectComposition, $b:"
    (cd "$D" && timeout 180 wine explorer /desktop=vxdc,1280x1024 cmd.exe /c "dcomptest.exe /private > out.txt 2>&1") >/dev/null 2>&1
    tr -d '\r' < "$D/out.txt" | grep -E "${SHOW:-FAIL|info|RESULT}"
    grep -q '^RESULT: passed' "$D/out.txt" || rc=1
done
exit $rc
