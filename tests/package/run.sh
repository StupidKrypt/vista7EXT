#!/usr/bin/env bash
# Every file install.cmd puts into System32/SysWOW64 (each build's DLLs and
# vxwatch.exe) carries VistaExt's ownership marker (src/common/dll.rc,
# RCDATA 100). install.cmd treats a file there without it as Windows' own and
# leaves it alone: a later version would then never replace it (found on a
# real Vista PC: vxprop.dll stayed at the version first installed).
set -uo pipefail
cd "$(dirname "$0")/../.."
D=${VX_DIST:-out/dist}/VistaExt
[ -d "$D" ] || { echo "FAIL: no $D (run ./package.sh first)"; exit 1; }
fail=0; n=0
while IFS= read -r -d '' f; do
    n=$((n+1))
    grep -q -a "VistaExt-owned-file" "$f" || { echo "FAIL: no ownership marker: ${f#$D/}"; fail=$((fail+1)); }
done < <(find "$D" -mindepth 3 -maxdepth 3 \( -iname '*.dll' -o -iname 'vxwatch.exe' \) -print0)
[ "$n" -gt 0 ] || { echo "FAIL: no DLLs found in $D"; exit 1; }
echo "$n file(s) for the system folders looked at, $fail without the marker"
exit $fail
