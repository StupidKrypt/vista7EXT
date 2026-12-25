#!/usr/bin/env bash
# The backport checks (bpmain.c, t_*.c) for x64 and x86 under Wine:
#   Wine's own functions first (what Wine says is no proof, but a difference
#   is worth a look), then the companions of each build.
# The Vista and 7 builds are linked once more with oldwin.c, which makes
# Windows' functions know only what they know there: Wine's own know more, and
# VistaExt's part would never run.
#   tests/backport/run.sh [build-only|section...]
# The programs lie in out/backport/cd/ afterwards, for tests/vm/cases/backport.cmd.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=$ROOT/out/backport
export WINEPREFIX=${WINEPREFIX:-$ROOT/out/test/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rc=0; { 
mkdir -p "$T/cd"
# packed data (t_cab.c): Windows 8.1's, and what VistaExt's cabvx.dll packs in this run, for the VMs
cp tests/backport/cabdata/cab-win81.bin "$T/"; cp tests/backport/cabdata/cab-win81.bin "$T/cd/"
rm -f "$T"/cab-vx*.bin "$T"/cd/cab-vx*.bin
half() {     # one of x64 and x86: they share nothing and run side by side
    local rc=0 a=$1; shift
    IFS=: read arch winarch name <<<"$a"
    mkdir -p "$T/$name/obj"
    CF=(--target=$arch-w64-windows-gnu -O2 -Wall -Wno-unused-parameter -Wno-unused-variable -Wno-missing-braces -fno-builtin -ffreestanding
        -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT=)
    LF=(--target=$arch-w64-windows-gnu -fuse-ld=lld -nostdlib -L/usr/lib/wine/$winarch-windows)
    objs=()
    for f in tests/backport/bpmain.c tests/backport/t_*.c src/common/{console,common,trace,pin,format}.c; do
        o=$T/$name/obj/$(basename ${f%.c}).o; clang "${CF[@]}" -c "$f" -o "$o" || return 1; objs+=("$o")
    done
    clang --target=$arch-w64-windows-gnu -c src/common/chkstk.S -o "$T/$name/obj/chkstk.o"
    # two delay-loaded DLLs, one of which does not exist (t_kern.c)
    for l in vxnone:vxnone_function:4 version:GetFileVersionInfoSizeW:8; do
        IFS=: read dll fn args <<<"$l"
        printf 'LIBRARY %s.dll\nEXPORTS\n%s%s\n' $dll $fn "$([ $arch = i686 ] && echo @$args)" > "$T/$name/obj/$dll.def"
        llvm-dlltool -k -m $([ $arch = i686 ] && echo i386 || echo i386:x86-64) -d "$T/$name/obj/$dll.def" -l "$T/$name/obj/lib$dll.a" || return 1
    done
    clang "${LF[@]}" -o "$T/$name/bptest.exe" "${objs[@]}" "$T/$name/obj/chkstk.o" -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 \
        -ladvapi32 -lkernel32 -lshell32 -luser32 -lntdll -lgdi32 -lws2_32 -ldnsapi -lole32 -loleaut32 -luuid "$T/$name/obj/libversion.a" "$T/$name/obj/libvxnone.a" -Wl,--delayload=version.dll -Wl,--delayload=vxnone.dll || return 1
    # a small DLL with a PDB, to look types up in (t_vista_dbg.c)
    clang --target=x86_64-pc-windows-msvc -g -gcodeview -O0 -ffreestanding -x c -c tests/backport/dbgmod.txt -o "$T/$name/obj/dbgmod.obj" &&
    lld-link /dll /nodefaultlib /entry:start /noimplib /debug /pdb:"$T/$name/dbgmod.pdb" /pdbaltpath:dbgmod.pdb /out:"$T/$name/dbgmod.dll" "$T/$name/obj/dbgmod.obj" || return 1
    mkdir -p "$T/cd/$name"; cp "$T/$name"/dbgmod.{dll,pdb} "$T/cd/$name/"
    entry=DllMainCRTStartup; [ $arch = i686 ] && entry=DllMainCRTStartup@12
    for os in vista win7 win8; do
        d=$T/$name/$os; rm -rf "$d"; mkdir -p "$d"
        cp out/$os-$name/*.dll "$d/"
        mkdir -p "$T/cd/$name/$os"; cp "$T/$name/bptest.exe" "$T/cd/$name/"; cp out/$os-$name/*.dll "$T/cd/$name/$os/"
        [ $os = win8 ] && continue
        O=out/obj/$os-$name
        mkdir -p "$d-old"; cp "$d"/*.dll "$d-old/"
        clang "${CF[@]}" -DVX_OS=$([ $os = vista ] && echo 600 || echo 601) -c tests/backport/oldwin.c -o "$T/$name/obj/oldwin-$os.o" || return 1
        clang "${LF[@]}" -shared -o "$d-old/kernelvx.dll" "$T/$name/obj/oldwin-$os.o" $(for f in src/kernelvx/*.c; do f=${f##*/}; echo $O/kernelvx_${f%.c}.o; done) $O/libvxcommon.a $O/kernelvx.def \
            -Wl,--entry=$entry -lkernel32 -ladvapi32 -lntdll || return 1
    done
    [ "${1:-}" = build-only ] && return 0
    [ -f out/vista-$name/svx.dll ] || { echo '  FAIL    the Vista build has no svx.dll'; rc=1; }
    for d in own vista-old win7-old win8; do
        echo "== $name $d"
        if [ $d = own ]; then timeout 120 wine "$T/$name/bptest.exe" own "$@"
        elif [ $d = win8 ]; then
            # the build for 8 leaves these functions to Windows, here Wine's, which refuse less than Windows' (VMs: 0 failures).
            # Only these checks may fail, and the run must reach its last line.
            timeout 120 wine "$T/$name/bptest.exe" vx "$T/$name/$d" "$@" > "$T/$name/win8.txt"; r=$?
            sed -E '/FAIL.*(pPrefetchVirtualMemory\(|pDiscardVirtualMemory\(a|: v == 2 \(0x1|pD3DKMTOpenAdapterFromLuid\()/s/FAIL   /wine   /' "$T/$name/win8.txt" > "$T/$name/win8.out"
            cat "$T/$name/win8.out"
            grep -q FAIL "$T/$name/win8.out" && rc=1
            grep -q "^VistaExt's, .* ok, " "$T/$name/win8.out" || { echo "  FAIL    it did not reach its end"; rc=1; }
            (exit $r)
        else timeout 120 wine "$T/$name/bptest.exe" vx "$T/$name/$d" "$@"; fi
        r=$?; [ $r = 0 ] || { echo "exit $r"; [ $d = own ] || [ $d = win8 ] || rc=1; }
    done
    return $rc
}
half x86_64:x86_64:x64 "$@" > "$T/x64.log" 2>&1 & one=$!
half i686:i386:x86 "$@" > "$T/x86.log" 2>&1 & two=$!
wait $one || rc=1; wait $two || rc=1
cat "$T/x64.log" "$T/x86.log"
cp "$T"/cab-vx*.bin "$T/cd/" 2>/dev/null
exit $rc; } 2>&1 | tr -d "\r"
exit ${PIPESTATUS[0]}
