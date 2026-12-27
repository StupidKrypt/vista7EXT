#!/usr/bin/env bash
# "Not supported" answers (src/vxno, src/vxload/lacking.c) under Wine, for every build. Run ./build.sh first;
# as gamescope --backend headless -- bash tests/lacking/run.sh. "only-build": just the programs for
# tests/vm/cases/lacking.cmd, in $TESTDIR/lacking.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/lacking; FAILS=0
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"          # (its own: it puts files into system32)
ONLY=${1:-}
[ "$ONLY" = only-build ] || [ -d "$WINEPREFIX/drive_c/windows/system32" ] || { mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w; }
half() { local a=$1 FAILS=0
    [ $a = x64 ] && t=x86_64 m=i386:x86-64 w=x86_64 u= || { t=i686; m=i386; w=i386; u=_; }
    O=$T/$a; mkdir -p "$O"
    cc=(clang --target=$t-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows
        -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows)
    lib() { local d=$1 f; shift; { echo "LIBRARY $d"; echo EXPORTS; for f in "$@"; do [ $a = x64 ] && f=${f%@*}; echo "  $f"; done; } > "$O/$d.def"
            llvm-dlltool -m $m $([ $a = x86 ] && echo -k) -d "$O/$d.def" -l "$O/lib$d.a"; }
    # (between real ones of the same DLL, in one table)
    lib kernel32.dll AllocateUserPhysicalPages2@20 CallEnclave@16 CloseHandle@4 CreateEventA@16 DeleteEnclave@4 ExitProcess@4 GetCurrentProcessId@0 GetLastError@0 GetModuleHandleA@4 \
        GetProcAddress@8 GetStdHandle@4 LoadEnclaveImageA@8 LoadLibraryA@4 QueryAuxiliaryCounterFrequency@4 SetLastError@4 TerminateEnclave@8 WriteFile@20 lstrcmpA@8 lstrlenA@4
    lib cldapi.dll CfCloseHandle@4 CfGetPlatformInfo@4
    lib clusapi.dll GetNodeClusterState@8 OpenClusterGroupSet@8
    lib fwpuclnt.dll FwpmNetEventSubscribe4@20
    L=("$O/libkernel32.dll.a" "$O/libcldapi.dll.a" "$O/libclusapi.dll.a" "$O/libfwpuclnt.dll.a")
    "${cc[@]}" -DAS_EXE tests/lacking/victim.c "${L[@]}" -o "$O/victim.exe" -Wl,--entry=start -Wl,--subsystem,console:6.0 &&
    "${cc[@]}" -shared tests/lacking/victim.c "${L[@]}" -o "$O/victim.dll" -Wl,--entry=start$([ $a = x86 ] && echo @12) &&
    "${cc[@]}" tests/lacking/user.c -lkernel32 -o "$O/user.exe" -Wl,--entry=start -Wl,--subsystem,console:6.0 || { echo "FAIL: does not build ($a)"; return 9; }
    [ "$ONLY" = only-build ] && return 0
    for os in ${VX_ONLY_OS:-vista:600 win7:601 win8:602}; do
        b=${os%:*}-$a; D=$O/$b; rm -rf "$D"; mkdir -p "$D"
        src=(src/vxload/imports.c src/vxload/apisets.c src/vxload/util.c $([ "${os%%:*}" = vista ] && echo src/vxload/os_vista_actctx.c)); [ -f src/vxload/lacking.c ] && src+=(src/vxload/lacking.c)
        "${cc[@]}" -DVX_OS=${os#*:} tests/lacking/walk.c "${src[@]}" -o "$D/walk.exe" -Wl,--entry=main -Wl,--subsystem,console -lntdll -lkernel32 -lmsvcrt ||
            { echo "FAIL $b: walk.c does not build"; FAILS=$((FAILS + 1)); continue; }
        cp "$O/victim.dll" "$D/"
        sys=$WINEPREFIX/drive_c/windows/$([ $a = x64 ] && echo system32 || echo syswow64)
        put=(); for d in out/$b/*.dll; do n=$(basename "$d"); [ -e "$sys/$n" ] || { cp "$d" "$sys/"; put+=("$sys/$n"); }; done
        [ -e "$sys/cldapi.dll" ] && mv "$sys/cldapi.dll" "$sys/cldapi.aside"           # (Wine has one, these Windows have not)
        got=$(cd "$D" && timeout 60 wine walk.exe 2>&1 | tr -d '\r' | tail -1)
        [ "$got" = ok ] && got=$(cd "$D" && timeout 60 wine walk.exe one-list 2>&1 | tr -d '\r' | tail -1)
        [ "$got" = ok ] && got=$(cd "$D" && timeout 60 wine walk.exe managed 2>&1 | tr -d '\r' | tail -1)
        rm -f "${put[@]}"; [ -e "$sys/cldapi.aside" ] && mv "$sys/cldapi.aside" "$sys/cldapi.dll"
        if [ "$got" = ok ]; then echo "ok   $b"; else echo "FAIL $b: $got"; FAILS=$((FAILS + 1)); fi
    done
    return $FAILS
}
half x86 & p=$!; half x64 & wait $! ; FAILS=$?; wait $p; FAILS=$((FAILS + $?))      # (system32 and syswow64: they do not meet)
if [ $FAILS = 0 ]; then echo "ALL LACKING TESTS PASSED"; else echo "$FAILS LACKING TEST(S) FAILED"; exit 1; fi
