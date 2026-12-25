#!/usr/bin/env bash
# The sandbox-web case with its page server:
#   tests/vm/web/run.sh <label> <vm,vm...> <list> [minutes]
# <list>: one program per line (# = comment), as in tests/vm/cases/sandbox-web.cmd, but
# its second field is the folder on this machine. VX_VM_RUN: what runs the VMs, called
# <label> <script> <vms> <files...>  (default: tests/vm/case.sh). VX_SETUP: another
# VistaExtSetup.exe. The pages' reports are printed and kept in out/test/web/<label>/.
set -uo pipefail
cd "$(dirname "$0")/../../.."
ROOT=$PWD; label=${1:?label}; vms=${2:?vms}; list=${3:?list}; min=${4:-0}
O=$ROOT/out/test/web/$label; rm -rf "$O"; mkdir -p "$O/cd"
for a in x86_64:x64 i686:x86; do
    c=${a%:*} s=${a#*:} w=$([ $c = x86_64 ] && echo x86_64 || echo i386)
    clang --target=$c-w64-windows-gnu -O2 -Wall -Wno-empty-body -ffreestanding -fno-builtin -mno-stack-arg-probe -D_WIN32_WINNT=0x0A00 \
        -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows \
        -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 -o "$O/cd/sbxlist-$s.exe" tests/vm/sbxlist.c -ladvapi32 -lkernel32 -lntdll -lpsapi -luser32 || exit 1
    # this tree's debugger tool (the VMs' own can be older)
    clang --target=$c-w64-windows-gnu -O2 -ffreestanding -fno-builtin -mno-stack-arg-probe -I/usr/include/wine/windows -I/usr/include/wine/msvcrt \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 \
        -Xlinker --stack -Xlinker 0x100000,0x40000 -o "$O/cd/vxdbg-$s.exe" tests/vm/vxdbg.c src/common/{console,common,trace,pin,format}.c \
        -ladvapi32 -lmsi -luser32 -lgdi32 -lshell32 -lkernel32 || exit 1
done
files=("${VX_SETUP:-$ROOT/out/dist/VistaExtSetup.exe}" "$O/cd/sbxlist-x64.exe" "$O/cd/sbxlist-x86.exe" "$O/cd/vxdbg-x64.exe" "$O/cd/vxdbg-x86.exe" "$O/cd/web.txt" "$O/cd/base.txt" "$O/cd/minutes.txt" "$ROOT/tests/vm/web/eapp")
declare -A have
while IFS=';' read -r n dir rest; do
    [ -z "$n" ] || [ "${n:0:1}" = '#' ] && continue
    dir=$(realpath "$dir") && [ -d "$dir" ] || { echo "no $dir" >&2; exit 2; }
    printf '%s;%s;%s\r\n' "$n" "${dir##*/}" "$rest" >> "$O/cd/web.txt"
    [ -n "${have[$dir]:-}" ] || files+=("$dir"); have[$dir]=1
done < "$list"
port=$(python3 -I -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
printf 'http://10.0.2.2:%s/r/%s\r\n' "$port" "$label" > "$O/cd/base.txt"; printf '%s\r\n' "$min" > "$O/cd/minutes.txt"
python3 -I tests/vm/web/serve.py "$port" "$O/reports" "$ROOT/out/test/web/made" & srv=$!
trap 'kill $srv 2>/dev/null' EXIT
if [ -n "${VX_VM_RUN:-}" ]; then VX_VM_NET=1 $VX_VM_RUN "$label" tests/vm/cases/sandbox-web.cmd "$vms" "${files[@]}"; else VX_VM_NET=1 tests/vm/case.sh sandbox-web "$vms" "${files[@]}"; fi
rc=$?
python3 -I - "$O/reports" <<'PY'
import glob, json, os, sys
for f in sorted(glob.glob(sys.argv[1] + '/*.jsonl')):
    lines = [json.loads(l) for l in open(f)]
    print(os.path.basename(f)[:-6], '|', lines[0].get('title'), '|', lines[0].get('agent', '')[-60:])
    for r in lines[0].get('results', []):
        if r['state'] != 'ok': print('    ', r['state'], r['name'] + ':', r['text'])
    if len(lines) > 1: l = lines[-1]; print('     last:', l['title'], l.get('wrong'), 'videos', l.get('videos'), 'heap', l.get('heap'), 'at', l['at'], '(from', lines[0]['at'] + ')')
PY
exit $rc
