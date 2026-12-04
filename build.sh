#!/usr/bin/env bash
# Build VistaExt: one build per Windows (Vista, 7, 8 - which 8.1 uses too),
# each for 32-bit (x86) and 64-bit (x64) Windows. The code is shared; what
# differs per Windows is chosen here, at build time (-DVX_OS=600 / 601 / 602,
# gen.py --os), never by a version check at run time. See docs/LAYOUT.md.
# The Windows 8 build needs Windows 8's export lists in third_party/winexports
# (read from an installation with tools/peexp.py); without them it is skipped.
# Needs: clang, lld, llvm-nm, llvm-windres, python3, and Wine's Windows
# headers + import libraries (/usr/include/wine, /usr/lib/wine/*-windows).
# Output: out/<vista|win7|win8>-<x86|x64>.
set -euo pipefail
cd "$(dirname "$0")"
ROOT=$PWD
WINEINC=${WINEINC:-/usr/include/wine}
ONLY=${1:-all}     # "dlls" builds just the DLLs

# Programs that mostly wait: DLLs loaded at their first use (src/common/delayload.c).
# lld does that only with "short" import libraries. Wine's are "long" ones, so
# such a library is made from the names in Wine's.
#   delay_libs <folder> <Wine's libraries> <machine> <dll>...
delay_libs() {
    local to=$1 from=$2 machine=$3 d under=; shift 3
    [ "$machine" = i386 ] && under=_
    mkdir -p "$to"
    for d; do
        { echo "LIBRARY $d.dll"; echo EXPORTS
          llvm-nm "$from/lib$d.a" 2>/dev/null | sed -n "s/.* __imp_$under//p" | sort -u; } > "$to/$d.def"
        llvm-dlltool -m "$machine" -k -d "$to/$d.def" -l "$to/lib$d.a"
    done
}
delay() { local d; echo "-L$OBJ/delay"; for d; do echo "-Wl,--delayload=$d.dll"; done; }

build_arch() {
    local os=$1 arch=$2 winarch=$3 archname=$4
    local OUT=$ROOT/out/$os-$archname OBJ=$ROOT/out/obj/$os-$archname
    local vxos; case $os in vista) vxos=600 ;; win7) vxos=601 ;; win8) vxos=602 ;; esac
    local LIB=/usr/lib/wine/$winarch-windows
    local entry=DllMainCRTStartup cmain=mainCRTStartup wmain=wWinMainCRTStartup
    [ "$arch" = i686 ] && entry=DllMainCRTStartup@12
    mkdir -p "$OUT" "$OBJ"
    rm -f "$OUT"/*.dll        # no DLL an earlier build made under another name
    local CFLAGS=(--target=$arch-w64-windows-gnu -O2 -Wall -Wno-unused-parameter -Wno-unused-variable
        -Wno-missing-braces -Wno-unused-function -fno-builtin -ffreestanding -fno-stack-protector
        -ffunction-sections -fdata-sections
        -I"$WINEINC/windows" -I"$WINEINC/msvcrt" -D_ACRTIMP= -D_ACRTIMP_ALT= -DVX_OS=$vxos)
    # x64 Windows finds exception handlers by unwinding, with each function's
    # unwind data (-ffreestanding leaves it out): without it, an exception that
    # passes through a function of VistaExt's (a callback of the program's that
    # throws) ends the program, and nothing sees a crash in one of its threads
    [ "$arch" = x86_64 ] && CFLAGS+=(-fasynchronous-unwind-tables)
    local LDFLAGS=(--target=$arch-w64-windows-gnu -fuse-ld=lld -nostdlib -L"$LIB"
        -Wl,--major-subsystem-version,6 -Wl,--minor-subsystem-version,0
        -Wl,--major-os-version,6 -Wl,--minor-os-version,0 -Wl,--dynamicbase,--nxcompat
        -Wl,--gc-sections)    # only the code a DLL uses (the API-set stubs: forwarders, and DllMain)
    [ "$arch" = x86_64 ] && LDFLAGS+=(-Wl,--high-entropy-va)

    # only programs get the stack probe: a DLL runs on its host program's
    # threads, whose stack may be small, so a function of a DLL with 4 KB or
    # more of local variables does not link ("undefined symbol ___chkstk_ms" or
    # "__alloca": use the heap there)
    clang --target=$arch-w64-windows-gnu -c src/common/chkstk.S -o "$OBJ/chkstk.o"
    local EXEFLAGS=("$OBJ/chkstk.o")
    clang "${CFLAGS[@]}" -c src/common/common.c -o "$OBJ/common.o"
    clang "${CFLAGS[@]}" -c src/common/pin.c -o "$OBJ/pin.o"
    clang "${CFLAGS[@]}" -c src/common/notifywnd.c -o "$OBJ/notifywnd.o"
    clang "${CFLAGS[@]}" -c src/common/diag.c -o "$OBJ/diag.o"
    clang "${CFLAGS[@]}" -c src/common/pipeclient.c -o "$OBJ/pipeclient.o"
    clang "${CFLAGS[@]}" -c src/common/change.c -o "$OBJ/change.o"
    clang "${CFLAGS[@]}" -c src/common/delayload.c -o "$OBJ/delayload.o"
    clang "${CFLAGS[@]}" -c src/common/format.c -o "$OBJ/format.o"
    # the shared code as a library: each program or DLL takes only the parts it uses
    rm -f "$OBJ/libvxcommon.a"
    llvm-ar rcs "$OBJ/libvxcommon.a" "$OBJ/common.o" "$OBJ/pin.o" "$OBJ/notifywnd.o" "$OBJ/diag.o" "$OBJ/pipeclient.o" "$OBJ/change.o" "$OBJ/delayload.o" "$OBJ/format.o"
    # version info + ownership marker for every DLL (see src/common/dll.rc)
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/common/dll.rc -o "$OBJ/dll.res.o"

    # name : sources : extra cflags : libs
    local comps=(
        "kernelvx:src/kernelvx/main.c src/kernelvx/watch.c src/kernelvx/synch.c src/kernelvx/sysinfo.c src/kernelvx/thread.c src/kernelvx/misc.c src/kernelvx/path.c src/kernelvx/power.c src/kernelvx/pool.c src/kernelvx/xstate.c::-lkernel32 -ladvapi32 -lntdll"
        "uservx:src/uservx/uservx.c::-luser32 -lgdi32 -lkernel32 -ladvapi32"
        "advapivx:src/advapivx/advapivx.c::-ladvapi32 -lkernel32"
        "shellvx:src/shellvx/shellvx.c::-lshell32 -lole32 -luser32 -lkernel32 -ladvapi32"
        "shcore:src/shcore/shcore.c::-luser32 -lgdi32 -lkernel32 -ladvapi32"
        "ntvx:src/ntvx/ntvx.c::-lntdll -lkernel32 -ladvapi32"
        "ws2vx:src/ws2vx/ws2vx.c::-lws2_32 -lkernel32 -ladvapi32"
        "cfgmgrvx:src/cfgmgrvx/cfgmgrvx.c::-lkernel32 -ladvapi32"
        "olevx:src/olevx/olevx.c src/olevx/wmi.c src/olevx/shelllink.c src/olevx/globalopt.c$([ "$os" = win8 ] && echo " src/combase/apiinfo.c")::-lole32 -lkernel32 -ladvapi32 -luuid -lwbemuuid"
        "versvx:src/versvx/versvx.c::-lversion -lkernel32 -ladvapi32"
        "dxvx:src/dxvx/dxvx.c::-lkernel32 -ladvapi32"
        "d11vx:src/d11vx/d11vx.c::-ld3d11 -lkernel32 -ladvapi32"
        "dwrvx:src/dwrvx/dwrvx.c::-ldwrite -lkernel32 -ladvapi32"
        "bcryvx:src/bcryvx/bcryvx.c::-lbcrypt -lkernel32 -ladvapi32"
        "dnsvx:src/dnsvx/dnsvx.c::-ldnsapi -lkernel32 -ladvapi32"
        "winhtvx:src/winhtvx/winhtvx.c::-lwinhttp -lkernel32 -ladvapi32"
        "uenvvx:src/uenvvx/uenvvx.c::-lkernel32 -ladvapi32"
        "wintrvx:src/wintrvx/wintrvx.c::-lwintrust -lcrypt32 -lkernel32 -ladvapi32"
        "ncryvx:src/ncryvx/ncryvx.c::-lkernel32 -ladvapi32"
        # no Windows before 10 has Direct3D 12: a d3d12.dll that says so
        "d3d12:src/d3d12/d3d12.c::-lkernel32 -ladvapi32"
    )
    # Windows 8 has its own combase, and a gdi32 that lacks nothing VistaExt has
    [ "$os" != win8 ] && comps+=("gdivx:src/gdivx/gdivx.c::-lgdi32 -luser32 -lkernel32 -ladvapi32" "combase:src/combase/combase.c src/combase/json.c src/combase/apiinfo.c::-lole32 -lkernel32 -ladvapi32 -luuid" \
        "tbx:src/tbsvx/tbsvx.c::-lkernel32 -ladvapi32" \
        "dcomp:src/dcomp/dcomp.c::-lkernel32 -ladvapi32")        # (DirectComposition: Windows 8 and later)
    if [ "$os" = vista ]; then
        # Vista has no bcryptprimitives at all: VistaExt's own (as
        # bcryptprimvx, see priv). No kernelbase either: kernelvx stands in
        # for it (companions.h), so none is built.
        comps+=("bcryptprimitives:src/bcryptprimitives/bcryptprimitives.c::-ladvapi32 -lkernel32")
    else
        # Windows 7's bcryptprimitives lacks ProcessPrng: a companion adds it
        comps+=("bcryptprimvx:src/bcryptprimitives/bcryptprimitives.c:-DVX_COMPANION:-ladvapi32 -lkernel32")
    fi
    # DLLs Windows lacks get a name of VistaExt's own (VX_NEWDLLS in
    # src/common/companions.h, PRIVATE in tools/gen.py): programs VistaExt
    # does not run never find a "shcore.dll" in System32 that Windows lacks
    priv() { python3 -I tools/gen.py private --os $os "$1"; }
    for c in "${comps[@]}"; do
        IFS=: read -r name srcs extra libs <<<"$c"
        local file=$(priv "$name")
        local objs=()
        for s in $srcs; do
            local o="$OBJ/${name}_$(basename "${s%.c}").o"
            clang "${CFLAGS[@]}" $extra -c "$s" -o "$o"
            objs+=("$o")
        done
        python3 -I tools/gen.py component --os $os --arch $arch --comp $name --out "$OBJ/$name.def" --outdir "$OUT" "${objs[@]}"
        clang "${LDFLAGS[@]}" -shared -o "$OUT/$file.dll" "${objs[@]}" "$OBJ/libvxcommon.a" "$OBJ/dll.res.o" "$OBJ/$name.def" \
            -Wl,--entry=$entry $libs
    done

    # api-set forwarder DLLs. Only under names of VistaExt's own are they
    # installed (vxs-ms-X for api-ms-X, vxe-ms-X for ext-ms-X): a file
    # called api-ms-win-... in System32 would be found by every program,
    # also those VistaExt does not run. Programs VistaExt runs get these
    # names instead (vxload, vxpatch, kernelvx's LoadLibrary). The
    # api-ms-named builds stay in out/obj (tests).
    rm -rf "$OUT/apisets" "$OBJ/apisets-dll"
    mkdir -p "$OUT/apisets" "$OBJ/apisets" "$OBJ/apisets-dll"
    python3 -I tools/gen.py apisets --os $os --arch $arch --outdir "$OBJ/apisets" --bindir "$OUT"
    clang "${CFLAGS[@]}" -c src/kernelbase/kernelbase.c -o "$OBJ/apistub.o"
    for def in "$OBJ"/apisets/*.def; do
        local n=$(basename "${def%.def}")
        clang "${LDFLAGS[@]}" -shared -o "$OBJ/apisets-dll/$n.dll" "$OBJ/apistub.o" "$OBJ/libvxcommon.a" "$OBJ/dll.res.o" "$def" \
            -Wl,--entry=$entry -lkernel32 -ladvapi32
    done
    for f in "$OBJ"/apisets-dll/api-*.dll; do cp "$f" "$OUT/apisets/vxs-$(basename "$f" | cut -c5-)"; done
    for f in "$OBJ"/apisets-dll/ext-*.dll; do cp "$f" "$OUT/apisets/vxe-$(basename "$f" | cut -c5-)"; done
    # their index, for vxload: one mapping instead of a folder listing and a
    # file per copy (tools/apisetindex.py)
    python3 -I tools/apisetindex.py "$OUT/apisets" "$OUT/apisets/vxapisets.idx" >/dev/null

    # Vista: TLS 1.2 for the programs VistaExt runs (src/secvx, with BearSSL).
    # It has the stack probe: big numbers are worked out on the stack.
    if [ "$os" = vista ]; then
        mkdir -p "$OBJ/bearssl"
        if [ ! -f "$OBJ/libbearssl.a" ] || [ third_party/bearssl/README.vistaext -nt "$OBJ/libbearssl.a" ]; then
            rm -f "$OBJ/libbearssl.a"
            find third_party/bearssl/src -name '*.c' ! -name settings.c | xargs -P "$(nproc)" -I{} sh -c 'o=$1/$(basename "$2" .c).o; shift 2; clang "$@" -w -O2 -c "{}" -o "$o"' _ \
                "$OBJ/bearssl" {} "${CFLAGS[@]}" -DBR_USE_WIN32_RAND=0 -DBR_USE_WIN32_TIME=0 -DBR_USE_UNIX_TIME=0 -Ithird_party/bearssl/inc -Ithird_party/bearssl/src
            llvm-ar rcs "$OBJ/libbearssl.a" "$OBJ"/bearssl/*.o
        fi
        for f in secvx tls certs; do clang "${CFLAGS[@]}" -Ithird_party/bearssl/inc -c src/secvx/$f.c -o "$OBJ/secvx_$f.o"; done
        printf 'LIBRARY secvx.dll\nEXPORTS\n  VxSecInit\n' > "$OBJ/secvx.def"
        clang "${LDFLAGS[@]}" -shared -o "$OUT/secvx.dll" "$OBJ"/secvx_{secvx,tls,certs}.o "$OBJ/chkstk.o" "$OBJ/libbearssl.a" "$OBJ/libvxcommon.a" \
            "$OBJ/dll.res.o" "$OBJ/secvx.def" -Wl,--entry=$entry -lcrypt32 -lkernel32 -ladvapi32
    else
        # Windows 7 and 8: their own TLS, asked for the Windows 10 way
        clang "${CFLAGS[@]}" -c src/secvx/newcred.c -o "$OBJ/secvx_newcred.o"
        printf 'LIBRARY secvx.dll\nEXPORTS\n  VxSecInit\n' > "$OBJ/secvx.def"
        clang "${LDFLAGS[@]}" -shared -o "$OUT/secvx.dll" "$OBJ/secvx_newcred.o" "$OBJ/libvxcommon.a" "$OBJ/dll.res.o" "$OBJ/secvx.def" \
            -Wl,--entry=$entry -lkernel32 -ladvapi32
    fi

    # the in-memory mode's loader hook: a verifier provider, ntdll only
    # the in-memory loader: shared part, and each Windows' own (src/vxload/vxload_int.h)
    vxl=("$OBJ/vxload.o")
    clang "${CFLAGS[@]}" -c src/vxload/vxload.c -o "$OBJ/vxload.o"
    if [ "$os" = vista ]; then
        clang "${CFLAGS[@]}" -c src/vxload/os_vista_actctx.c -o "$OBJ/vxload_actctx.o"; vxl+=("$OBJ/vxload_actctx.o")
    fi
    if [ $os = win7 ] || [ $os = win8 ]; then
        clang "${CFLAGS[@]}" -c src/vxload/os_win7_win8_apisetmap.c -o "$OBJ/vxload_apisetmap.o"; vxl+=("$OBJ/vxload_apisetmap.o")
    fi
    if [ $os = win8 ]; then
        clang "${CFLAGS[@]}" -c src/vxload/os_win8_maphook.c -o "$OBJ/vxload_maphook.o"; vxl+=("$OBJ/vxload_maphook.o")
    fi
    clang "${LDFLAGS[@]}" -shared -o "$OUT/vxload.dll" "${vxl[@]}" "$OBJ/dll.res.o" -Wl,--entry=$entry -lntdll

    [ "$ONLY" = dlls ] && return

    # tools
    local main=mainCRTStartup wmainw=WinMainCRTStartup
    delay_libs "$OBJ/delay" "$LIB" $([ $arch = i686 ] && echo i386 || echo i386:x86-64) advapi32 user32 gdi32 shell32 comctl32 uxtheme ole32 \
        crypt32 wintrust version
    clang "${CFLAGS[@]}" -c src/vxpatch/patchlib.c -o "$OBJ/patchlib.o"
    clang "${CFLAGS[@]}" -c src/common/console.c -o "$OBJ/console.o"
    for t in vxpatch msifix vxauto; do
        llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/$t/$t.rc -o "$OBJ/$t.res.o"
        clang "${CFLAGS[@]}" -c src/$t/$t.c -o "$OBJ/$t.o"
    done
    clang "${CFLAGS[@]}" -c src/common/userrun.c -o "$OBJ/userrun.o"
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/vxcenter/vxcenter.rc -o "$OBJ/vxcenter.res.o"
    local ctr=()
    for f in vxcenter window jobs; do
        clang "${CFLAGS[@]}" -c src/vxcenter/$f.c -o "$OBJ/vxcenter_$f.o"
        ctr+=("$OBJ/vxcenter_$f.o")
    done

    clang "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxpatch.exe" "$OBJ/vxpatch.o" "$OBJ/vxpatch.res.o" "$OBJ/patchlib.o" "$OBJ/console.o" \
        "$OBJ/libvxcommon.a" -Wl,--entry=$main -Wl,--subsystem,console:6.0 -ladvapi32 -lkernel32 -lshell32 -luser32 -lwtsapi32 -luserenv
    clang "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/msifix.exe" "$OBJ/msifix.o" "$OBJ/msifix.res.o" "$OBJ/patchlib.o" "$OBJ/console.o" \
        "$OBJ/libvxcommon.a" -Wl,--entry=$main -Wl,--subsystem,windows:6.0 -lmsi -ladvapi32 -lkernel32 -lshell32 -luser32
    local svc=()
    for f in events reports reportfile; do
        clang "${CFLAGS[@]}" -c src/vxauto/$f.c -o "$OBJ/vxauto_$f.o"
        svc+=("$OBJ/vxauto_$f.o")
    done
    # (the certificate and version DLLs only when a program is looked at)
    clang $(delay crypt32 wintrust version) "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxauto.exe" "$OBJ/vxauto.o" "${svc[@]}" "$OBJ/vxauto.res.o" "$OBJ/patchlib.o" "$OBJ/console.o" \
        "$OBJ/libvxcommon.a" -Wl,--entry=$main -Wl,--subsystem,console:6.0 -ladvapi32 -lkernel32 -lshell32 -luser32 -lwtsapi32 -luserenv \
        -lcrypt32 -lwintrust -lversion -lole32 -luuid -lntdll
    # the setup program: one for all four builds (32-bit, so it runs on every
    # Vista/7); it picks the build to install (src/setup/vxsetup.c)
    if [ "$arch" = i686 ] && [ "$os" = vista ]; then
        # the version setup compares with the installed one: the same everywhere
        v=$(sed -n 's/^#define VX_THIS_VERSION L"\(.*\)"/\1/p' src/setup/setup_int.h)
        grep -q "\"FileVersion\", \"$v\"" src/common/version.rci && grep -q "DisplayVersion /d \"$v " installer/install.cmd || {
            echo "version mismatch: setup_int.h says '$v'; check version.rci and install.cmd" >&2; exit 1; }
        llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/setup/vxsetup.rc -o "$OBJ/vxsetup.res.o"
        clang "${CFLAGS[@]}" -c src/setup/vxsetup.c -o "$OBJ/vxsetup.o"
        clang "${CFLAGS[@]}" -c src/setup/wizard.c -o "$OBJ/vxsetup_wizard.o"
        # (uxtheme is no "known DLL": loaded by path once it runs, never from its folder, Downloads)
        clang $(delay uxtheme) "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$ROOT/out/obj/VistaExtSetup-stub.exe" "$OBJ/vxsetup.o" "$OBJ/vxsetup_wizard.o" "$OBJ/vxsetup.res.o" "$OBJ/libvxcommon.a" "$OBJ/userrun.o" \
            -Wl,--entry=$wmainw -Wl,--subsystem,windows:6.0 -lcomctl32 -luxtheme -lshell32 -lole32 -loleaut32 -luuid -luser32 -lgdi32 \
            -ladvapi32 -lkernel32
    fi
    # the crash window (installed next to the DLLs; kernelvx starts it)
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/vxwatch/vxwatch.rc -o "$OBJ/vxwatch.res.o"
    clang "${CFLAGS[@]}" -c src/vxwatch/vxwatch.c -o "$OBJ/vxwatch.o"
    clang "${CFLAGS[@]}" -c src/vxwatch/dump.c -o "$OBJ/vxwatch_dump.o"
    clang $(delay advapi32 user32 gdi32 shell32) "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxwatch.exe" "$OBJ/vxwatch.o" "$OBJ/vxwatch_dump.o" "$OBJ/libvxcommon.a" "$OBJ/vxwatch.res.o" \
        -Wl,--entry=$wmainw -Wl,--subsystem,windows:6.0 -ladvapi32 -luser32 -lgdi32 -lshell32 -lkernel32
    # the tray icon (the only visible part while VistaExt works)
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/vxtray/vxtray.rc -o "$OBJ/vxtray.res.o"
    local tray=()
    for f in vxtray flyout version run messages; do
        clang "${CFLAGS[@]}" -c src/vxtray/$f.c -o "$OBJ/vxtray_$f.o"
        tray+=("$OBJ/vxtray_$f.o")
    done
    clang $(delay comctl32 uxtheme ole32) "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxtray.exe" "${tray[@]}" "$OBJ/vxtray.res.o" "$OBJ/libvxcommon.a" \
        -Wl,--entry=$wmainw -Wl,--subsystem,windows:6.0 -lcomctl32 -luxtheme -lshell32 -lole32 -luser32 -lgdi32 -ladvapi32 -lkernel32
    clang "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxcenter.exe" "${ctr[@]}" "$OBJ/vxcenter.res.o" "$OBJ/patchlib.o" \
        "$OBJ/libvxcommon.a" "$OBJ/userrun.o" -Wl,--entry=$wmainw -Wl,--subsystem,windows:6.0 -lcomctl32 -luxtheme -lshell32 -lole32 \
        -luser32 -lgdi32 -ladvapi32 -lkernel32 -loleaut32 -luuid -lversion
}

# one build per Windows and architecture; within each, the API sets come
# last (gen.py reads that build's kernelvx.dll)
OSES="vista win7"
if python3 -I -c 'import sys; sys.path.insert(0, "tools"); import gen; sys.exit(0 if gen.has_os_data("win8") else 1)'; then
    OSES="$OSES win8"
else
    echo "note: no Windows 8 export lists in third_party/winexports yet: the Windows 8 build is skipped"
fi
for os in $OSES; do
    build_arch $os i686 i386 x86
    build_arch $os x86_64 x86_64 x64
done

big=0
for f in $(for os in $OSES; do echo out/$os-x64/*.dll out/$os-x64/*.exe; done); do      # (see CFLAGS)
    llvm-readobj --sections "$f" | grep -q 'Name: .pdata' && continue
    llvm-objdump -d --no-show-raw-insn "$f" | grep -qE 'subq[[:space:]]+\$0x[0-9a-f]+, %rsp' || continue        # nothing to unwind
    echo "error: $f has no unwind data"; big=1
done
[ $big = 0 ] || exit 1

# Wine's import libraries put some functions in the DLL newer Windows has
# them in (OpenThreadToken: kernel32 on 8+, advapi32 on Vista/7). Check every
# program against the real Vista and 7 export lists.
python3 -I tools/vistacheck.py $(for os in $OSES; do echo out/$os-{x86,x64}/*.exe out/$os-{x86,x64}/vxload.dll; done) \
    out/obj/VistaExtSetup-stub.exe || {
    echo "error: a program imports something Windows Vista or 7 lacks (link order?)"; exit 1; }
echo "done: $(for os in $OSES; do echo -n "out/$os-x86 out/$os-x64 "; done)"
