#!/usr/bin/env bash
# The wv2 case with its page server: a WebView2 program in the VMs.
#   tests/vm/web/wv2/run.sh <label> <vm,vm...> <runtime folder> <WebView2Loader.dll>
# <runtime folder>: Microsoft's Fixed Version runtime, extracted (or Edge's version folder: the same
# files). The loader comes with any x64 WebView2 program. Neither is kept in the repository.
# VX_VM_RUN, VX_SETUP: as for ../run.sh.
set -uo pipefail
cd "$(dirname "$0")/../../../.."
ROOT=$PWD; label=${1:?label}; vms=${2:?vms}; rt=$(realpath "${3:?runtime}"); loader=$(realpath "${4:?loader}")
O=$ROOT/out/test/wv2/$label; rm -rf "$O"; mkdir -p "$O/cd"
W=(clang --target=x86_64-w64-windows-gnu -O2 -Wall -ffreestanding -fno-builtin -mno-stack-arg-probe -I/usr/include/wine/windows -I/usr/include/wine/msvcrt
   -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0)
"${W[@]}" -D_WIN32_WINNT=0x0600 -o "$O/cd/wv2host.exe" tests/vm/web/wv2/wv2host.c -ladvapi32 -lole32 -lshell32 -luser32 -lgdi32 -lkernel32 || exit 1
"${W[@]}" -Wno-empty-body -D_WIN32_WINNT=0x0A00 -o "$O/cd/sbxlist-x64.exe" tests/vm/sbxlist.c -ladvapi32 -lkernel32 -lntdll -lpsapi -luser32 || exit 1
cp "$loader" "$O/cd/WebView2Loader.dll"
port=$(python3 -I -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
printf 'http://10.0.2.2:%s/r/%s\r\n' "$port" "$label" > "$O/cd/base.txt"
python3 -I tests/vm/web/serve.py "$port" "$O/reports" "$ROOT/out/test/web/made" & srv=$!
trap 'kill $srv 2>/dev/null' EXIT
VX_VM_NET=1 "${VX_VM_RUN:?}" "$label" tests/vm/cases/wv2.cmd "$vms" "${VX_SETUP:-$ROOT/out/dist/VistaExtSetup.exe}" \
    "$O/cd/wv2host.exe" "$O/cd/sbxlist-x64.exe" "$rt" "$O/cd/WebView2Loader.dll" "$O/cd/base.txt"
rc=$?
cat "$O"/reports/*.jsonl 2>/dev/null | cut -c1-600
exit $rc
