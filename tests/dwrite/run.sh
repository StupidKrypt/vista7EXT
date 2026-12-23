#!/bin/bash
# run.sh [os-arch...]: dwdump on old Windows' own DWrite.dll with VistaExt's dwrvx.dll
# on top, under Wine, against the reference (Windows 10's DWrite.dll, same way).
#
# Microsoft's files are not in the repo: VX_DWRITE_DLLS is a folder with
# <vista|win7|win7pu|win8|win81|win10>-<x64|x86>/dwrite.dll taken from one's own
# Windows (win10 also textshaping.dll). Without it the test is skipped. The fonts are
# this PC's (Liberation, DejaVu, WenQuanYi Zen Hei). KEEP=<folder> keeps the output.
cd "$(dirname "$0")/../.." || exit 2
DLLS=${VX_DWRITE_DLLS:-}
[ -n "$DLLS" ] && [ -f "$DLLS/win10-x64/dwrite.dll" ] || { echo "dwrite: skipped (VX_DWRITE_DLLS is not set)"; exit 0; }
W=${KEEP:-$(mktemp -d)}; mkdir -p "$W/fonts"
FONTS="LiberationSans-Regular.ttf LiberationSans-Bold.ttf LiberationSans-Italic.ttf LiberationMono-Regular.ttf wqy-zenhei.ttc DejaVuSansCondensed.ttf DejaVuSans.ttf"
for f in $FONTS; do
    p=$(find /usr/share/fonts -name "$f" | head -1); [ -n "$p" ] || { echo "dwrite: skipped (no $f)"; exit 0; }
    cp -u "$p" "$W/fonts/"
done
echo "this is no font" > "$W/fonts/notafont.ttf"
export WINEPREFIX=${WINEPREFIX:-$W/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d;dwrite,textshaping=n"
for a in x64 x86; do
    m=x86_64; wa=x86_64; [ $a = x86 ] && m=i686 && wa=i386
    clang --target=$m-w64-windows-gnu -O1 -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows -I/usr/include/wine/msvcrt \
        -fuse-ld=lld -nostdlib -Wno-everything -Werror=incompatible-function-pointer-types tests/dwrite/dwdump.c -o "$W/dwdump-$a.exe" -L/usr/lib/wine/$wa-windows \
        -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 -lmsvcrt -lkernel32 -luser32 -lgdi32 -lole32 -luuid || exit 2
done
run() { # <os-arch> native|vx
    local d=$W/$1 o=$1; mkdir -p "$d"; cp -u "$DLLS/$o/"*.dll "$d/"; cp "$W/dwdump-${o#*-}.exe" "$d/dwdump.exe"
    case $o in vista-*) v=vista;; win7*) v=win7;; *) v=win8;; esac
    [ $2 = vx ] && cp "${VX_OUT:-out}/$v-${o#*-}/dwrvx.dll" "$d/"
    (cd "$d" && rm -f $2.txt && timeout 170 wine ./dwdump.exe $2 ../fonts $2.txt $SECTIONS >/dev/null 2>&1)
}
rc=0
run win10-x64 native        # (the x86 one needs what Wine's msvcrt.dll lacks; the results are the same)
for o in ${@:-vista-x64 vista-x86 win7-x64 win7-x86 win7pu-x64 win7pu-x86 win8-x64 win8-x86 win81-x64 win81-x86}; do run $o vx & done; wait
for o in ${@:-vista-x64 vista-x86 win7-x64 win7-x86 win7pu-x64 win7pu-x86 win8-x64 win8-x86 win81-x64 win81-x86}; do
    python3 tests/dwrite/compare.py "$W/win10-x64/native.txt" "$W/$o/vx.txt" $o || rc=1
done
[ -n "${KEEP:-}" ] || rm -rf "$W"
exit $rc
