#!/bin/bash
# gfxtest.exe in the test VMs, with Windows' own Direct3D: with the companions of this folder's out/, without any, and with
# those of an earlier build.   tests/gfx/run_vm.sh <vm,vm...> [folder with the earlier builds]
# VX_VMRUN: the runner (<label> <script> <vms> <files...>).
cd "$(dirname "$0")/../.." || exit 1
T=$PWD/out/test/gfxvm.$$; mkdir -p "$T/x" "$T/gfx" "$T/old"
trap 'rm -rf "$T"' EXIT
tests/gfx/build.sh "$T/x" || exit 1
for b in vista win7 win8; do for a in x64 x86; do
    mkdir -p "$T/gfx/$b-$a"; cp out/$b-$a/{dxvx,d11vx}.dll "$T/x/$a/gfxtest.exe" "$T/gfx/$b-$a/" || exit 1
    [ -n "$2" ] && { mkdir -p "$T/old/$b-$a"; cp "$2/$b-$a"/{dxvx,d11vx}.dll "$T/x/$a/gfxtest.exe" "$T/old/$b-$a/" || exit 1; }
done; done
"${VX_VMRUN:?}" gfx tests/gfx/gfx.cmd "$1" "$T/gfx" "$T/old"
