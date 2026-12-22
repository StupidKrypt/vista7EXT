#!/usr/bin/env bash
# Runs one of tests/vm/cases/*.cmd in a VM (from its clean snapshot layers; the
# run's own disk is thrown away) and keeps what it found:
#   tests/vm/case.sh <case> <vm>[,<vm>...] [files for \vxvm...]
# Results: out/evidence/<date>_<case>_<vm>/ (results.txt, run.log, shots, logs).
# Environment as for vm.sh run: VX_VM_NET=1, VX_VM_MEM, VX_VM_TIMEOUT.
set -uo pipefail
cd "$(dirname "$0")/../.."
case_=${1:?case}; vms=${2:?vm}; shift 2
[ -f "tests/vm/cases/$case_.cmd" ] || { echo "no tests/vm/cases/$case_.cmd" >&2; exit 2; }
D0=$(date +%Y-%m-%d_%H%M); rc=0; pids=()
for vm in ${vms//,/ }; do
    (
        E=out/evidence/${D0}_${case_}_$vm; mkdir -p "$E"
        # (never the results of an earlier run: vm.sh can fail before the VM starts)
        rm -rf "out/vm/$vm/results"; rm -f "out/vm/$vm/serial.log"
        SKIP_VM_TESTS=false tests/vm/vm.sh run "$vm" "tests/vm/cases/$case_.cmd" "$@" > "$E/run.log" 2>&1
        r=$?
        cp -r "out/vm/$vm/results/." "$E/" 2>/dev/null; rm -rf "$E/\$RECYCLE.BIN" "$E/vxresults.marker"
        cp "out/vm/$vm/serial.log" "$E/" 2>/dev/null
        [ -f "out/vm/$vm/timeout.png" ] && [ "out/vm/$vm/timeout.png" -nt "$E/run.log" ] && cp "out/vm/$vm/timeout.png" "$E/"
        { echo "case $case_, VM $vm, $(date '+%F %T')"; git rev-parse --short HEAD; sed -n 's/^#define VX_VERSION_NAME *"\(.*\)"/\1/p' src/common/thisversion.h; sha256sum out/dist/VistaExtSetup.exe; } > "$E/what.txt"
        echo "$vm: $(tr -d '\r' < "$E/results.txt" 2>/dev/null | grep '^RESULT' || echo "NO RESULT: $(tail -1 "$E/run.log")") -> $E"
        exit $r
    ) & pids+=($!)
    sleep 2
done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
exit $rc
