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
# svx stands in for several DLLs: a program that needs one of them does not load the others
SVX_DELAYED="secur32 credui propsys wtsapi32 wsdapi setupapi oleaut32"
delay() { local d; echo "-L$DELAY_DIR"; for d; do echo "-Wl,--delayload=$d.dll"; done; }

build_bearssl() {
    local arch=$1
    local BDIR=$ROOT/out/obj/bearssl-$arch
    mkdir -p "$BDIR"
    if [ ! -f "$BDIR/libbearssl.a" ] || [ third_party/bearssl/README.vistaext -nt "$BDIR/libbearssl.a" ] || \
       [ -n "$(find third_party/bearssl/src third_party/bearssl/inc -newer "$BDIR/libbearssl.a" -print -quit)" ]; then
        rm -f "$BDIR/libbearssl.a"
        local CFLAGS=(--target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector
            -ffunction-sections -fdata-sections -I"$WINEINC/windows" -I"$WINEINC/msvcrt"
            -D_ACRTIMP= -D_ACRTIMP_ALT= -DBR_USE_WIN32_RAND=0 -DBR_USE_WIN32_TIME=0 -DBR_USE_UNIX_TIME=0
            -Ithird_party/bearssl/inc -Ithird_party/bearssl/src)
        [ "$arch" = x86_64 ] && CFLAGS+=(-fasynchronous-unwind-tables)
        find third_party/bearssl/src -name '*.c' ! -name settings.c | xargs -P "$(nproc)" -I{} sh -c 'o=$1/$(basename "$2" .c).o; shift 2; clang "$@" -c "{}" -o "$o"' _ \
            "$BDIR" {} "${CFLAGS[@]}"
        llvm-ar rcs "$BDIR/libbearssl.a" "$BDIR"/*.o
    fi
}

priv_name() {
    case "$1:$2" in
        vista:combase|win7:combase) echo combvx ;;
        *:dcomp)                    echo dcvx ;;
        *:shcore)                   echo shcrvx ;;
        *:d3d12)                    echo d3dvx ;;
        *:dxcore)                   echo dxcrvx ;;
        vista:xinput1_4|win7:xinput1_4) echo xinpvx ;;
        vista:dpapi|win7:dpapi)     echo dpvx ;;
        vista:websocket|win7:websocket) echo websockvx ;;
        *:icuuc)                    echo icuvx ;;
        *:dbgcore)                  echo dbgcvx ;;
        *:xaudio2_9)                echo xa2vx ;;
        vista:kernelbase)           echo kernelvx ;;
        *:atlthunk)                 echo atlvx ;;
        *:rtworkq)                  echo rtwqvx ;;
        *:mdmregistration)          echo mdmvx ;;
        *:wldp)                     echo wlvx ;;
        *:rometadata)               echo romvx ;;
        *:ninput)                   echo ninvx ;;
        vista:bcryptprimitives)     echo bcryptprimvx ;;
        *)                          echo "$2" ;;
    esac
}

build_arch() {
    local os=$1 arch=$2 winarch=$3 archname=$4
    local OUT=$ROOT/out/$os-$archname OBJ=$ROOT/out/obj/$os-$archname
    local DELAY_DIR=$ROOT/out/obj/delay-$arch
    local vxos; case $os in vista) vxos=600 ;; win7) vxos=601 ;; win8) vxos=602 ;; esac
    local LIB=/usr/lib/wine/$winarch-windows
    local entry=DllMainCRTStartup
    [ "$arch" = i686 ] && entry=DllMainCRTStartup@12
    mkdir -p "$OUT" "$OBJ"
    rm -f "$OUT"/*.dll "$OBJ"/*.def        # no stale DLL or .def from an earlier build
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
        -Wl,--gc-sections -Wl,-s -Wl,--icf=safe)    # strip debug/symtab + ICF + gc-sections
    [ "$arch" = x86_64 ] && LDFLAGS+=(-Wl,--high-entropy-va)
    [ "$arch" = i686 ] && LDFLAGS+=(-Wl,--no-seh)

    # only programs get the stack probe: a DLL runs on its host program's
    # threads, whose stack may be small, so a function of a DLL with 4 KB or
    # more of local variables does not link ("undefined symbol ___chkstk_ms" or
    # "__alloca": use the heap there)
    clang --target=$arch-w64-windows-gnu -c src/common/chkstk.S -o "$OBJ/chkstk.o"
    local EXEFLAGS=("$OBJ/chkstk.o")
    [ "$arch" = i686 ] && EXEFLAGS+=(-Wl,--large-address-aware)
    # the shared code as a library: each program or DLL takes only the parts it uses
    local common=() f
    for f in common trace realpath pin dllmain notifywnd diag private pipeclient change delayload format apiquery audioconv huffman xpress inflate lzma; do
        clang "${CFLAGS[@]}" -c src/common/$f.c -o "$OBJ/$f.o"
        common+=("$OBJ/$f.o")
    done
    rm -f "$OBJ/libvxcommon.a"
    llvm-ar rcs "$OBJ/libvxcommon.a" "${common[@]}"
    # version info + ownership marker for every DLL (see src/common/dll.rc)
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/common/dll.rc -o "$OBJ/dll.res.o"

    # name : sources : extra cflags : libs
    local comps=(
        "kernelvx:$(echo src/kernelvx/*.c)::-lkernel32 -ladvapi32 -lntdll"
        "uservx:$(echo src/uservx/*.c)::-luser32 -lgdi32 -lkernel32 -ladvapi32"
        "advapivx:src/advapivx/advapivx.c::-ladvapi32 -lkernel32"
        "shellvx:$(echo src/shellvx/*.c)::-lshell32 -luuid -lole32 -luser32 -lkernel32 -ladvapi32"
        "shcore:src/shcore/shcore.c::-luser32 -lgdi32 -lkernel32 -ladvapi32"
        "ntvx:$(echo src/ntvx/*.c)::-lntdll -lkernel32 -ladvapi32"
        "ws2vx:src/ws2vx/ws2vx.c::-lws2_32 -lkernel32 -ladvapi32"
        "cfgmgrvx:src/cfgmgrvx/cfgmgrvx.c::-lkernel32 -ladvapi32"
        "olevx:src/olevx/olevx.c src/olevx/wmi.c src/olevx/shelllink.c src/olevx/globalopt.c src/olevx/newclass.c src/olevx/taskbar.c src/olevx/dmanip.c src/olevx/factory.c src/olevx/activate.c src/combase/com8.c$([ "$os" = win8 ] && echo " src/combase/apiinfo.c src/combase/uisettings.c src/combase/analytics.c src/combase/packages.c")::-lole32 -luser32 -lshell32 -lkernel32 -ladvapi32 -luuid -lwbemuuid"
        "versvx:src/versvx/versvx.c::-lversion -lkernel32 -ladvapi32"
        "mvx:$(echo src/mvx/*.c)::-lmsi -luser32 -ladvapi32 -lkernel32"
        "dxvx:$(echo src/dxvx/*.c)::-luser32 -lgdi32 -lkernel32 -ladvapi32"
        "d11vx:$(echo src/d11vx/*.c)::-ld3d11 -lkernel32 -ladvapi32"
        "dwrvx:$(echo src/dwrvx/*.c)::-ldwrite -ladvapi32 -lkernel32"
        "bcryvx:src/bcryvx/bcryvx.c::-lbcrypt -lkernel32 -ladvapi32"
        "dnsvx:$(echo src/dnsvx/*.c)::-ldnsapi -lws2_32 -lkernel32 -ladvapi32"
        "winhtvx:$(echo src/winhtvx/*.c)::-lwinhttp -lws2_32 -lsecur32 -lcrypt32 -lkernel32 -ladvapi32"
        "uenvvx:src/uenvvx/uenvvx.c::-lkernel32 -ladvapi32"
        "wintrvx:src/wintrvx/wintrvx.c src/wintrvx/appx.c src/msifix/zip.c::-lwintrust -lcrypt32 -lkernel32 -ladvapi32"
        "cryvx:$(echo src/cryvx/*.c) src/msifix/zip.c::-lcrypt32 -lkernel32 -ladvapi32"
        "ncryvx:src/ncryvx/ncryvx.c::-lkernel32 -ladvapi32"
        # no Windows before 10 has Direct3D 12: a d3d12.dll that says so
        "d3d12:src/d3d12/d3d12.c::-lkernel32 -ladvapi32"
        # Windows 10's Azure AD join query (no Windows before 10 has it)
        "netvx:$(echo src/netvx/*.c)::-liphlpapi -lsecur32 -lole32 -lkernel32 -ladvapi32"
        # Windows 10's ICU, for Qt 6.11+ (no converters: Qt's own encodings only)
        "dbgcore:src/dbgcvx/dbgcvx.c::-lkernel32 -ladvapi32" \
        "icuuc:src/icuuc/icuuc.c::-lkernel32 -ladvapi32"
        # DirectWrite + GDI font aliasing & D3DKMT + DWM attributes + DirectComposition across all OSes
        "gdivx:$(echo src/gdivx/*.c)::-lgdi32 -luser32 -lkernel32 -ladvapi32"
        "dcomp:src/dcomp/dcomp.c$([ "$os" != win8 ] && echo " src/dcomp/tree.c")::-lgdi32 -luser32 -lkernel32 -ladvapi32"
        "dwmvx:src/dwmvx/dwmvx.c::-luser32 -lkernel32 -ladvapi32"
        # UI Automation calls of Windows 8 (Vista, 7) and 10 (all)
        "uiavx:src/uiavx/uiavx.c::-lkernel32 -ladvapi32"
        "powrvx:src/powrvx/powrvx.c::-lkernel32 -ladvapi32"
        # Media Foundation, UxTheme (OpenThemeDataForDpi), DXCore (DXGI-backed)
        "mfpvx:$(echo src/mfpvx/*.c)::-lkernel32 -ladvapi32 -lole32"
        "mx:src/mx/mx.c::-lkernel32 -ladvapi32 -lole32"
        "uxtvx:src/uxtvx/uxtvx.c::-lkernel32 -ladvapi32"
        "dxcore:src/dxcrvx/dxcrvx.c::-lkernel32 -ladvapi32"
        # DLLs of Windows 8.1: ATL's thunks, work queues, device management, lockdown policy
        "atlthunk:src/atlvx/atlvx.c::-lkernel32 -ladvapi32"
        "rtworkq:src/rtwqvx/rtwqvx.c::-lkernel32 -ladvapi32"
        "mdmregistration:src/mdmvx/mdmvx.c::-lkernel32 -ladvapi32"
        "wldp:src/wlvx/wlvx.c::-lkernel32 -ladvapi32"
        # XAudio2 2.8 (Windows 8) and 2.9 (10): games' sound, mixed by FAudio
        "xaudio2_9:$(echo src/xa2vx/*.c third_party/faudio/src/*.c):-DFAUDIO_VISTAEXT -DFAUDIO_DISABLE_DEBUGCONFIGURATION -Ithird_party/faudio/include -Wno-unused-value -Wno-implicit-const-int-float-conversion:-lole32 -lmsvcrt -lkernel32 -ladvapi32"
        "tbx:src/tbsvx/tbsvx.c::-lkernel32 -ladvapi32"
    )
    # Windows 8 has its own combase, tbs, xinput1_4, shlwapi exports, dpapi and ActivateAudioInterfaceAsync,
    # and always a Direct3D adapter (d2vx)
    [ "$os" != win8 ] && comps+=("combase:src/combase/combase.c src/combase/com8.c src/combase/json.c src/combase/apiinfo.c src/combase/uisettings.c src/combase/analytics.c src/combase/nopackage.c src/combase/packages.c src/combase/uri.c::-lole32 -luser32 -lkernel32 -ladvapi32 -luuid" \
        "xinput1_4:src/xinpvx/xinpvx.c::-lkernel32 -ladvapi32" \
        "shlwvx:src/shlwvx/shlwvx.c::-lole32 -ladvapi32 -lkernel32" \
        "mmdvx:src/mmdvx/mmdvx.c::-lole32 -lkernel32 -ladvapi32" \
        "cabvx:$(echo src/cabvx/*.c)::-lkernel32 -ladvapi32" \
        "d2vx:src/d2vx/d2vx.c::-ld2d1 -lkernel32 -ladvapi32" \
        "dpapi:src/dpvx/dpvx.c::-lcrypt32 -lkernel32 -ladvapi32" \
        "websocket:src/websockvx/websockvx.c::-ladvapi32 -lkernel32" \
        "rometadata:src/romvx/romvx.c::-lkernel32 -ladvapi32" \
        "ninput:src/ninvx/ninvx.c::-luser32 -lgdi32 -lkernel32 -ladvapi32" \
        "dbghvx:src/dbghvx/dbghvx.c::-ldbghelp -lkernel32 -ladvapi32" \
        "httpvx:src/httpvx/httpvx.c::-lkernel32 -ladvapi32")
    if [ "$os" = vista ]; then
        # Vista has no bcryptprimitives at all: VistaExt's own (as
        # bcryptprimvx, see priv). No kernelbase either: kernelvx stands in
        # for it (companions.h), so none is built.
        comps+=("bcryptprimitives:src/bcryptprimitives/bcryptprimitives.c::-ladvapi32 -lkernel32")
        # Windows 7's functions of secur32, credui, propsys, wtsapi32, wsdapi, newdev, tdh and sechost
        comps+=("svx:$(echo src/svx/*.c) src/netvx/secctx.c::-lsecur32 -lcredui -lpropsys -lwtsapi32 -lwsdapi -lsetupapi -loleaut32 -lole32 -luuid -lntdll -lkernel32 -ladvapi32")
    elif [ "$os" = win7 ]; then
        # Windows 7's bcryptprimitives lacks ProcessPrng (8's has it): a companion adds it
        comps+=("bcryptprimvx:src/bcryptprimitives/bcryptprimitives.c::-ladvapi32 -lkernel32")
    fi
    for c in "${comps[@]}"; do
        IFS=: read -r name srcs extra libs <<<"$c"
        local file=$(priv_name "$os" "$name")
        local objs=()
        for s in $srcs; do
            local o="$OBJ/${name}_$(basename "${s%.c}").o"
            clang "${CFLAGS[@]}" $extra -c "$s" -o "$o"
            objs+=("$o")
        done
        python3 -I tools/gen.py component --os $os --arch $arch --comp $name --out "$OBJ/$name.def" --outdir "$OUT" "${objs[@]}"
        local late=()
        [ "$name" = svx ] && late=($(delay $SVX_DELAYED ole32))
        [ "$name" = dnsvx ] && late=($(delay ws2_32))
        [ "$name" = xaudio2_9 ] && late=("$OBJ/chkstk.o")      # FAudio's mixer has large local tables, and runs on a thread of our own
        [ "$name" = netvx ] && late=($(delay iphlpapi secur32 ole32))
        [ "$name" = winhtvx ] && late=($(delay ws2_32 secur32 crypt32))
        clang "${late[@]}" "${LDFLAGS[@]}" -shared -o "$OUT/$file.dll" "${objs[@]}" "$OBJ/libvxcommon.a" "$OBJ/dll.res.o" "$OBJ/$name.def" \
            -Wl,--entry=$entry $libs
    done

    # every API set in one DLL of VistaExt's own name (tools/gen.py apisets):
    # programs VistaExt runs get it for "api-ms-..." and "ext-ms-...", others
    # never see it
    python3 -I tools/gen.py apisets --os $os --arch $arch --out "$OBJ/vxapi.def" --bindir "$OUT"
    clang "${CFLAGS[@]}" -c src/vxapi/vxapi.c -o "$OBJ/vxapi.o"
    clang "${LDFLAGS[@]}" -shared -o "$OUT/vxapi.dll" "$OBJ/vxapi.o" "$OBJ/libvxcommon.a" "$OBJ/dll.res.o" "$OBJ/vxapi.def" \
        -Wl,--entry=$entry -lkernel32

    # vxno.dll: "not supported" for what is still missing then (tools/gen.py lacking)
    python3 -I tools/gen.py lacking --os $os --arch $arch --out "$OBJ/vxno_entries" --bindir "$OUT"
    clang "${CFLAGS[@]}" -c "$OBJ/vxno_entries.s" -o "$OBJ/vxno_entries.o"
    clang "${CFLAGS[@]}" -c src/vxno/vxno.c -o "$OBJ/vxno.o"
    clang "${LDFLAGS[@]}" -shared -o "$OUT/vxno.dll" "$OBJ/vxno.o" "$OBJ/vxno_entries.o" "$OBJ/libvxcommon.a" "$OBJ/dll.res.o" "$OBJ/vxno_entries.def" \
        -Wl,--entry=$entry -lkernel32

    # secvx.dll: TLS 1.2 with modern suites for the programs VistaExt runs (src/secvx, with
    # BearSSL); from 7 on newcred.c stands in front of Windows' own for the rest
    local BDIR=$ROOT/out/obj/bearssl-$arch
    printf 'LIBRARY secvx.dll\nEXPORTS\n  VxSecInit\n' > "$OBJ/secvx.def"
    local secobjs=() secsrc=(secvx tls certs)
    [ "$os" = vista ] || secsrc+=(newcred)
    for f in "${secsrc[@]}"; do
        clang "${CFLAGS[@]}" -Ithird_party/bearssl/inc -c src/secvx/$f.c -o "$OBJ/secvx_$f.o"
        secobjs+=("$OBJ/secvx_$f.o")
    done
    clang "${LDFLAGS[@]}" -shared -o "$OUT/secvx.dll" "${secobjs[@]}" "$OBJ/chkstk.o" "$BDIR/libbearssl.a" "$OBJ/libvxcommon.a" \
        "$OBJ/dll.res.o" "$OBJ/secvx.def" -Wl,--entry=$entry -lcrypt32 -lkernel32 -ladvapi32

    # what Windows loads into a program first (ntdll only): src/vxload/vxload_int.h lists the files
    vxl=()
    for f in vxload util registered imports lacking apisets verifier redirect version ieversion com tls start \
             $([ $os = vista ] && echo os_vista_actctx os_vista_loadlib os_vista_openkeyex) $([ $os != win8 ] && echo os_vista_win7_token) \
             $([ $os != vista ] && echo os_win7_win8_apisetmap) $([ $os = win8 ] && echo os_win8_maphook); do
        clang "${CFLAGS[@]}" -c src/vxload/$f.c -o "$OBJ/vxload_$f.o"
        vxl+=("$OBJ/vxload_$f.o")
    done
    clang "${LDFLAGS[@]}" -shared -o "$OUT/vxload.dll" "${vxl[@]}" "$OBJ/dll.res.o" -Wl,--entry=$entry -lntdll

    [ "$ONLY" = dlls ] && return

    # tools
    local main=mainCRTStartup wmainw=WinMainCRTStartup
    local pl=()
    for f in pefile exports imports native register putback folders recommend explorer usage; do
        clang "${CFLAGS[@]}" -c src/vxpatch/$f.c -o "$OBJ/patch_$f.o"
        pl+=("$OBJ/patch_$f.o")
    done
    rm -f "$OBJ/libvxpatch.a"
    llvm-ar rcs "$OBJ/libvxpatch.a" "${pl[@]}"
    clang "${CFLAGS[@]}" -c src/common/console.c -o "$OBJ/console.o"
    for t in vxpatch msifix vxauto vxctl; do
        llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/$t/$t.rc -o "$OBJ/$t.res.o"
        clang "${CFLAGS[@]}" -c src/$t/$t.c -o "$OBJ/$t.o"
    done
    clang "${CFLAGS[@]}" -c src/common/userrun.c -o "$OBJ/userrun.o"
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/vxcenter/vxcenter.rc -o "$OBJ/vxcenter.res.o"
    local ctr=()
    for f in vxcenter window store jobs; do
        clang "${CFLAGS[@]}" -c src/vxcenter/$f.c -o "$OBJ/vxcenter_$f.o"
        ctr+=("$OBJ/vxcenter_$f.o")
    done

    clang "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxpatch.exe" "$OBJ/vxpatch.o" "$OBJ/vxpatch.res.o" "$OBJ/libvxpatch.a" "$OBJ/console.o" \
        "$OBJ/libvxcommon.a" -Wl,--entry=$main -Wl,--subsystem,console:6.0 -ladvapi32 -lkernel32 -lshell32 -luser32 -lwtsapi32 -luserenv -lversion
    local rto=()                           # vxctl runtimes (src/common/runtimes.h)
    for f in runtimes rtfetch rtunpack; do
        clang "${CFLAGS[@]}" -c src/vxctl/$f.c -o "$OBJ/vxctl_$f.o"
        rto+=("$OBJ/vxctl_$f.o")
    done
    clang "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxctl.exe" "$OBJ/vxctl.o" "${rto[@]}" "$OBJ/vxctl.res.o" "$OBJ/libvxpatch.a" "$OBJ/console.o" \
        "$OBJ/libvxcommon.a" -Wl,--entry=$main -Wl,--subsystem,console:6.0 -ladvapi32 -lkernel32 -lshell32 -luser32 -lole32 -lwtsapi32 -luserenv -lversion \
        -lwinhttp -lcabinet
    # vxupd: "Check for updates" (src/vxupd/vxupd.c)
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/vxupd/vxupd.rc -o "$OBJ/vxupd.res.o"
    clang "${CFLAGS[@]}" -c src/vxupd/vxupd.c -o "$OBJ/vxupd.o"
    clang "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxupd.exe" "$OBJ/vxupd.o" "$OBJ/vxupd.res.o" "$OBJ/console.o" \
        "$OBJ/libvxcommon.a" -Wl,--entry=$main -Wl,--subsystem,console:6.0 -ladvapi32 -lkernel32 -lshell32 -luser32 -lwinhttp
    local mso=()                           # Windows 10's packages (src/msifix/msix.h)
    for f in msix msixsign zip; do
        clang "${CFLAGS[@]}" -c src/msifix/$f.c -o "$OBJ/msifix_$f.o"
        mso+=("$OBJ/msifix_$f.o")
    done
    local sto=()                           # "Get a Store app" (src/vxstore/store.h)
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/vxstore/vxstore.rc -o "$OBJ/vxstore.res.o"
    for f in vxstore sources index text net; do
        clang "${CFLAGS[@]}" -c src/vxstore/$f.c -o "$OBJ/vxstore_$f.o"
        sto+=("$OBJ/vxstore_$f.o")
    done
    clang "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxstore.exe" "${sto[@]}" "$OBJ/msifix_zip.o" "$OBJ/vxstore.res.o" "$OBJ/console.o" \
        "$OBJ/libvxcommon.a" -Wl,--entry=$main -Wl,--subsystem,console:6.0 -ladvapi32 -lkernel32 -lshell32 -luser32 -lole32 -lwinhttp
    clang "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/msifix.exe" "$OBJ/msifix.o" "${mso[@]}" "$OBJ/msifix.res.o" "$OBJ/libvxpatch.a" "$OBJ/console.o" \
        "$OBJ/libvxcommon.a" -Wl,--entry=$main -Wl,--subsystem,windows:6.0 -lmsi -ladvapi32 -lkernel32 -lshell32 -luser32 \
        -lcrypt32 -lole32 -lxmllite -lversion -luuid
    local svc=()
    for f in log state places signer programs watch switch msiservice earlier pipe remove events reports reportfile; do
        clang "${CFLAGS[@]}" -c src/vxauto/$f.c -o "$OBJ/vxauto_$f.o"
        svc+=("$OBJ/vxauto_$f.o")
    done
    # (the certificate and version DLLs only when a program is looked at)
    clang $(delay crypt32 wintrust version) "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxauto.exe" "$OBJ/vxauto.o" "${svc[@]}" "$OBJ/vxauto.res.o" "$OBJ/libvxpatch.a" "$OBJ/console.o" \
        "$OBJ/libvxcommon.a" -Wl,--entry=$main -Wl,--subsystem,console:6.0 -ladvapi32 -lkernel32 -lshell32 -luser32 -lwtsapi32 -luserenv \
        -lcrypt32 -lwintrust -lversion -lole32 -luuid -lntdll
    # the setup program: one for all six builds (32-bit, so it runs on every
    # Vista/7/8); it picks the build to install (src/setup/vxsetup.c)
    if [ "$arch" = i686 ] && [ "$os" = vista ]; then
        llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/setup/vxsetup.rc -o "$OBJ/vxsetup.res.o"
        clang "${CFLAGS[@]}" -c src/setup/vxsetup.c -o "$OBJ/vxsetup.o"
        clang "${CFLAGS[@]}" -c src/setup/wizard.c -o "$OBJ/vxsetup_wizard.o"
        clang "${CFLAGS[@]}" -c src/setup/payload.c -o "$OBJ/vxsetup_payload.o"
        clang "${CFLAGS[@]}" -c src/setup/defender.c -o "$OBJ/vxsetup_defender.o"
        # (uxtheme is no "known DLL": loaded by path once it runs, never from its folder, Downloads)
        clang $(delay uxtheme) "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$ROOT/out/obj/VistaExtSetup-stub.exe" "$OBJ/vxsetup.o" "$OBJ/vxsetup_wizard.o" "$OBJ/vxsetup_payload.o" "$OBJ/vxsetup_defender.o" "$OBJ/vxsetup.res.o" "$OBJ/libvxcommon.a" "$OBJ/userrun.o" \
            -Wl,--entry=$wmainw -Wl,--subsystem,windows:6.0 -lcomctl32 -luxtheme -lshell32 -lole32 -loleaut32 -luuid -luser32 -lgdi32 \
            -ladvapi32 -lkernel32
    fi
    # the crash window (installed next to the DLLs; kernelvx starts it)
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/vxwatch/vxwatch.rc -o "$OBJ/vxwatch.res.o"
    clang "${CFLAGS[@]}" -c src/vxwatch/vxwatch.c -o "$OBJ/vxwatch.o"
    clang "${CFLAGS[@]}" -c src/vxwatch/dump.c -o "$OBJ/vxwatch_dump.o"
    clang $(delay advapi32 user32 gdi32 shell32) "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxwatch.exe" "$OBJ/vxwatch.o" "$OBJ/vxwatch_dump.o" "$OBJ/libvxcommon.a" "$OBJ/vxwatch.res.o" \
        -Wl,--entry=$wmainw -Wl,--subsystem,windows:6.0 -ladvapi32 -luser32 -lgdi32 -lshell32 -lkernel32
    # started by Windows in place of a program made for a newer one: for windows, for the console
    clang "${CFLAGS[@]}" -c src/vxrun/vxrun.c -o "$OBJ/vxrun.o"
    for f in "vxrun windows WinMainCRTStartup" "vxrunc console mainCRTStartup"; do
        set -- $f
        llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos $([ $1 = vxrunc ] && echo -DVX_CONSOLE) -I"$WINEINC/windows" src/vxrun/vxrun.rc -o "$OBJ/$1.res.o"
        clang "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/$1.exe" "$OBJ/vxrun.o" "$OBJ/$1.res.o" "$OBJ/libvxcommon.a" \
            -Wl,--entry=$3 -Wl,--subsystem,$2:6.0 -lshell32 -lole32 -luser32 -ladvapi32 -lkernel32 -lntdll
    done
    # the tray icon (the only visible part while VistaExt works)
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/vxtray/vxtray.rc -o "$OBJ/vxtray.res.o"
    local tray=()
    for f in vxtray flyout version run messages copydiag games marked; do
        clang "${CFLAGS[@]}" -c src/vxtray/$f.c -o "$OBJ/vxtray_$f.o"
        tray+=("$OBJ/vxtray_$f.o")
    done
    clang $(delay comctl32 uxtheme ole32 wintrust crypt32) "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxtray.exe" "${tray[@]}" "$OBJ/vxtray.res.o" "$OBJ/libvxcommon.a" \
        -Wl,--entry=$wmainw -Wl,--subsystem,windows:6.0 -lcomctl32 -luxtheme -lshell32 -lole32 -lwintrust -lcrypt32 -luser32 -lgdi32 -ladvapi32 -lkernel32
    # its page in a program's Properties (in Explorer; with the stack probe, as
    # secvx: a few of its functions keep more than 4 KB on the stack)
    llvm-windres --target=$arch-w64-mingw32 -DVX_OS=$vxos -I"$WINEINC/windows" src/vxprop/vxprop.rc -o "$OBJ/vxprop.res.o"
    clang "${CFLAGS[@]}" -c src/vxprop/vxprop.c -o "$OBJ/vxprop.o"
    printf 'LIBRARY vxprop.dll\nEXPORTS\n  DllGetClassObject PRIVATE\n  DllCanUnloadNow PRIVATE\n' > "$OBJ/vxprop.def"
    clang "${LDFLAGS[@]}" -shared -o "$OUT/vxprop.dll" "$OBJ/vxprop.o" "$OBJ/vxprop.res.o" "$OBJ/chkstk.o" "$OBJ/libvxcommon.a" "$OBJ/vxprop.def" \
        -Wl,--entry=$entry -lcomctl32 -lshell32 -lole32 -luser32 -ladvapi32 -lkernel32 -luuid
    clang "${LDFLAGS[@]}" "${EXEFLAGS[@]}" -o "$OUT/vxcenter.exe" "${ctr[@]}" "$OBJ/vxcenter.res.o" "$OBJ/libvxpatch.a" \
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
build_bearssl i686
build_bearssl x86_64
DELAYED="iphlpapi advapi32 user32 gdi32 shell32 comctl32 uxtheme ole32 crypt32 wintrust version ws2_32 $SVX_DELAYED"
delay_libs "$ROOT/out/obj/delay-i686" /usr/lib/wine/i386-windows i386 $DELAYED
delay_libs "$ROOT/out/obj/delay-x86_64" /usr/lib/wine/x86_64-windows i386:x86-64 $DELAYED
pids=()
for os in $OSES; do
    build_arch $os i686 i386 x86 & pids+=($!)
    build_arch $os x86_64 x86_64 x64 & pids+=($!)
done
fail=0
for pid in "${pids[@]}"; do
    wait "$pid" || fail=1
done
[ $fail = 0 ] || exit 1

big=0
for f in $(for os in $OSES; do echo out/$os-x64/*.dll; [ "$ONLY" != dlls ] && echo out/$os-x64/*.exe; done); do      # (see CFLAGS)
    [ -f "$f" ] || continue
    llvm-readobj --sections "$f" | grep -c 'Name: .pdata' >/dev/null && continue
    llvm-objdump -d --no-show-raw-insn "$f" | grep -cE 'subq[[:space:]]+\$0x[0-9a-f]+, %rsp' >/dev/null || continue     # nothing to unwind (not grep -q: with pipefail, its early end reads as "none")
    echo "error: $f has no unwind data"; big=1
done
[ $big = 0 ] || exit 1

# Wine's import libraries put some functions in the DLL newer Windows has
# them in (OpenThreadToken: kernel32 on 8+, advapi32 on Vista/7). Check every
# program against the real Vista and 7 export lists.
if [ "$ONLY" != dlls ]; then
    python3 -I tools/vistacheck.py $(for os in $OSES; do echo out/$os-{x86,x64}/*.exe out/$os-{x86,x64}/vxload.dll; done) \
        out/obj/VistaExtSetup-stub.exe || {
        echo "error: a program imports something Windows Vista or 7 lacks (link order?)"; exit 1; }
else
    python3 -I tools/vistacheck.py $(for os in $OSES; do echo out/$os-{x86,x64}/vxload.dll; done) || {
        echo "error: vxload imports something Windows Vista or 7 lacks"; exit 1; }
fi
for os in $OSES; do
    python3 -I tools/vistacheck.py --os $os out/$os-{x86,x64}/*.dll || {
        echo "error: a $os DLL imports something $os lacks"; exit 1; }
done
# a name a VX_FEW companion has must be in VX_FEW_ADDED, or no program reaches it
python3 -I tools/fewcheck.py $OSES || { echo "error: add those names to VX_FEW_ADDED (src/common/companions.h)"; exit 1; }
echo "done: $(for os in $OSES; do echo -n "out/$os-x86 out/$os-x64 "; done)"
