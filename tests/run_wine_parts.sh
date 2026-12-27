#!/usr/bin/env bash
# tests/run_wine.sh in parts that run side by side (the same checks, all of them): the four builds and the rest.
#   gamescope --backend headless -- bash tests/run_wine_parts.sh [part...]
cd "$(dirname "$0")/.."
D=${TESTDIR:-$PWD/out/test}
[ $# -gt 0 ] || set -- vista-x64 vista-x86 win7-x64 win7-x86 rest-a rest-b
mkdir -p out/logs
pids=(); for p in "$@"; do
    TESTDIR=$D-$p VX_TEST_PREFIX=$D-$p/prefix VX_PART=$p VX_FAKESYS=$D-vista-x64/vista-x64/fakesys bash tests/run_wine.sh > out/logs/wine-$p.log 2>&1 & pids+=($!)
done
rc=0; for p in "${pids[@]}"; do wait $p || rc=1; done
# the test program of each build, where tests/vm/vm.sh takes it from
for p in "$@"; do [ -f "$D-$p/$p/app/vxtest.exe" ] && mkdir -p "$D/$p/app" && cp -p "$D-$p/$p/app/vxtest.exe" "$D/$p/app/"; done
for p in "$@"; do grep -aE '^FAIL|^PART|WINE TEST' out/logs/wine-$p.log | sed "s/^/[$p] /"; done
exit $rc
