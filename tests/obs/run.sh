#!/usr/bin/env bash
# OBS Studio in the VMs: tests/obs/run.sh [vm,vm...] (default vista64,win7x64,win8x64,win81x64)
# Needs out/apps/x/obs33 (the official release's zip, unpacked) and out/dist/VistaExtSetup.exe.
# After each run the recording is looked at: the colour source must have its colour.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; VMS=${1:-vista64,win7x64,win8x64,win81x64}; T=$ROOT/out/test/obs; mkdir -p "$T"
[ -f out/apps/x/obs33/bin/64bit/obs64.exe ] || { echo "no OBS in out/apps/x/obs33"; exit 2; }
clang --target=x86_64-w64-windows-gnu -O2 -w -ffreestanding -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
    -L/usr/lib/wine/x86_64-windows tests/obs/chromewin.c -o "$T/chromewin.exe" -Wl,--entry=start -Wl,--subsystem,windows:6.0 -lkernel32 -luser32 -lgdi32 || exit 2
rm -rf "$T/obs"; cp -r --reflink=auto out/apps/x/obs33 "$T/obs"
python3 -I tests/obs/mkcfg.py "$T/obs" 'C:\rec' color,text,monitor,window
redist=(); [ -f out/test/runtimes/cache/VC_redist.x64.exe ] && redist=(out/test/runtimes/cache/VC_redist.x64.exe)
VX_VM_NET=1 VX_VM_MEM=4096 VX_VM_TIMEOUT=1500 out/work/bin/vmq.sh obs tests/vm/cases/obs.cmd "$VMS" "$T/obs" "$T/chromewin.exe" out/dist/VistaExtSetup.exe "${redist[@]}" | tee "$T/last.txt"
rc=0
for E in $(sed -n 's/.* -> //p' "$T/last.txt"); do
    vm=${E##*_}; f=$E/test.mkv
    [ -s "$f" ] || { echo "$vm: no recording"; rc=1; continue; }
    ffmpeg -v error -y -sseof -3 -i "$f" -frames:v 1 "$E/frame.png" 2>/dev/null
    c=$(magick "$E/frame.png" -crop 200x100+40+30 +repage -scale 1x1! -format '%[fx:int(255*r)] %[fx:int(255*g)] %[fx:int(255*b)]' info: 2>/dev/null)
    read -r r g b <<<"$c"
    if [ "${r:-0}" -gt 200 ] && [ "${g:-255}" -lt 90 ] && [ "${b:-255}" -lt 60 ]; then echo "$vm: the recording shows the colour source ($c)"
    else echo "$vm: the colour source is wrong in the recording ($c, wanted 224 64 32)"; rc=1; fi
done
exit $rc
