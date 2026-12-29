#!/bin/bash
# tests/unity/run_vm.sh <vm,vm...>: unity.exe in the test VMs with this folder's d11vx.dll and dxvx.dll. VX_VMRUN: the runner.
cd "$(dirname "$0")/../.." || exit 1
T=$PWD/out/test/unityvm.$$; mkdir -p "$T/x" "$T/unity"
trap 'rm -rf "$T"' EXIT
tests/unity/build.sh "$T/x" || exit 1
for b in vista win7 win8; do for a in x64 x86; do
    mkdir -p "$T/unity/$b-$a"; cp out/$b-$a/{dxvx,d11vx}.dll "$T/x/$a"/* "$T/unity/$b-$a/" || exit 1
done; done
"${VX_VMRUN:?}" unity tests/unity/unity.cmd "$1" "$T/unity"
