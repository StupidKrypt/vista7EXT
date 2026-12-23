#!/usr/bin/env bash
# Microsoft's newest runtimes for Vista (docs/superpowers/specs/
# 2026-12-20-microsoft-runtimes-design.md): `vxctl runtimes` unpacks
# Microsoft's files and puts copies under VistaExt's names into the system
# folders. Called by tests/run_wine.sh; also runs alone (after ./build.sh).
# Under Wine this checks the mechanics only; real Vista is the VM run.
#
# The x64 Vista build of vxctl runs in a 64-bit prefix of its own and fills
# both System32 (64-bit copies) and SysWOW64 (32-bit ones), as on 64-bit Vista.
# 32-bit Vista (x86 build, System32 only) is checked in the vista32 VM.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}/runtimes
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
WINEBIN=$(command -v wine)
wine() { timeout 300 "$WINEBIN" "$@"; }
fail=0
check() {   # check <name> <command...>: PASS when the command succeeds
    local name=$1; shift
    if "$@"; then echo "PASS: $name"; else echo "FAIL: $name"; fail=$((fail+1)); fi
}

tests/runtimes/fetch.sh; rc=$?
[ $rc = 77 ] && { echo "SKIP: runtime tests (offline)"; exit 0; }
[ $rc = 0 ] || exit 1
C=$T/cache
mkdir -p "$T"
rm -rf "$WINEPREFIX"
wineboot -i >/dev/null 2>&1
SYS=$WINEPREFIX/drive_c/windows/system32
WOW=$WINEPREFIX/drive_c/windows/syswow64
VX=$WINEPREFIX/drive_c/Program\ Files/VistaExt
mkdir -p "$VX"
CTL=$ROOT/out/vista-x64/vxctl.exe
CWIN=$(winepath -w "$C" 2>/dev/null)

# The shader compiler part (KB4019990, d3dcvx.dll) needs msdelta.dll's
# ApplyDeltaB, which Wine does not implement ("unimplemented function
# msdelta.dll.ApplyDeltaB", Wine 11.23): here only the Visual C++ part runs
# (--only vcredist); the vista32/vista64 VMs run both parts.
COPIES64="vcrtvx vcrt1vx vcrtthvx mscpvx mscp1vx mscp2vx mscpawvx mscpcvvx concrtvx vccorvx vcompvx"
COPIES32="vcrtvx vcrtthvx mscpvx mscp1vx mscp2vx mscpawvx mscpcvvx concrtvx vccorvx vcompvx"
echo "SKIP: the shader compiler part under Wine (no ApplyDeltaB): checked in the Vista VMs"
copies_right() {   # every copy there, of the right machine and version
    local c v ok=0
    for c in $COPIES64; do
        v=14.44.35211.0; [ $c = d3dcvx ] && v=6.3.9600.18611
        python3 -I tests/runtimes/pecheck.py "$SYS/$c.dll" x64 $v || ok=1
    done
    for c in $COPIES32; do
        v=14.44.35211.0; [ $c = d3dcvx ] && v=6.3.9600.18611
        python3 -I tests/runtimes/pecheck.py "$WOW/$c.dll" x86 $v || ok=1
    done
    [ ! -e "$WOW/vcrt1vx.dll" ] || { echo "SysWOW64 has vcrt1vx.dll (Microsoft has no 32-bit vcruntime140_1)"; ok=1; }
    return $ok
}
no_copies() {
    local c
    for c in $COPIES64; do [ ! -e "$SYS/$c.dll" ] || { echo "left: System32\\$c.dll"; return 1; }; done
    for c in $COPIES32; do [ ! -e "$WOW/$c.dll" ] || { echo "left: SysWOW64\\$c.dll"; return 1; }; done
}
list_right() {     # runtimes.txt names exactly the copies
    local want got
    want=$( { for c in $COPIES64; do echo "c:\\windows\\system32\\$c.dll"; done
              for c in $COPIES32; do echo "c:\\windows\\syswow64\\$c.dll"; done; } | sort)
    got=$(tr -d '\r' < "$VX/runtimes.txt" 2>/dev/null | tr 'A-Z' 'a-z' | sort)
    [ "$want" = "$got" ] || { echo "runtimes.txt:"; echo "$got"; return 1; }
}

echo "### vxctl runtimes (x64 Vista build, 64-bit prefix)"
before=$(sha256sum "$SYS/msvcp140.dll" "$WOW/msvcp140.dll" "$SYS/vcruntime140.dll" 2>&1)
wine "$CTL" runtimes get --from "$CWIN" --only vcredist >"$T/get1.txt" 2>&1; rc=$?
tail -5 "$T/get1.txt"
check "get --from exits 0" [ $rc = 0 ]
check "files: every copy, right machine and version" copies_right
check "list: runtimes.txt names the copies" list_right
check "System32's and SysWOW64's own msvcp140/vcruntime140 unchanged" [ "$before" = "$(sha256sum "$SYS/msvcp140.dll" "$WOW/msvcp140.dll" "$SYS/vcruntime140.dll" 2>&1)" ]

mkdir -p "$T/empty"
wine "$CTL" runtimes get --from "$(winepath -w "$T/empty" 2>/dev/null)" --only vcredist >"$T/get2.txt" 2>&1; rc=$?
check "second run: copies already right, nothing to fetch, exit 0" [ $rc = 0 ]

imports_of() { python3 -I tools/peexp.py "$1" imports | grep -v '^    ' | awk '{print tolower($1)}'; }
export -f imports_of
echo "### programs get the copies (vxpatch /rewrite stands in for vxload, which Wine cannot load)"
for a in x86_64:x86_64:x64:"$SYS" i686:i386:x86:"$WOW"; do
    IFS=: read arch winarch an sysd <<<"$a"
    A=$T/app-$an; rm -rf "$A" "$A-own"; mkdir -p "$A" "$A-own"
    m=i386:x86-64; [ $arch = i686 ] && m=i386
    hw=__std_parallel_algorithms_hw_threads; [ $arch = i686 ] && hw=__std_parallel_algorithms_hw_threads@0
    printf 'LIBRARY msvcp140_atomic_wait.dll\nEXPORTS\n  %s\n' "$hw" > "$T/aw-$an.def"
    llvm-dlltool -m $m -k -d "$T/aw-$an.def" -l "$T/libaw-$an.a"
    libs=("$T/libaw-$an.a")
    if [ $an = x64 ]; then
        printf 'LIBRARY vcruntime140_1.dll\nEXPORTS\n  __CxxFrameHandler4\n' > "$T/vc1.def"
        llvm-dlltool -m $m -k -d "$T/vc1.def" -l "$T/libvc1.a"; libs+=("$T/libvc1.a")
    fi
    entry=start; [ $arch = i686 ] && entry=_start
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe \
        -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/runtimes/rttest.c -o "$A/rttest.exe" -Wl,--entry=$entry -Wl,--subsystem,console:6.0 \
        "${libs[@]}" -lkernel32 -luser32
    for d in "$ROOT/out/vista-$an"/*.dll; do [ "${d##*/}" = vxload.dll ] || cp "$d" "$A/"; done
    cp "$A/rttest.exe" "$A/rttest-own.exe"; cp "$A/rttest.exe" "$A-own/rttest.exe"
    PATCH=$ROOT/out/vista-$an/vxpatch.exe
    # vxpatch judges against Vista's files (VX_SYSDIR), not Wine's newer
    # runtime: Vista's System32 (or SysWOW64), Vista's VS 2017 runtime 14.16,
    # and the copies just installed
    sub=System32; [ $an = x86 ] && sub=SysWOW64
    FS=$T/fakesys-$an; rm -rf "$FS"; mkdir -p "$FS"
    for f in "$ROOT/out/apps/sys/vista64/Windows/$sub"/* "$ROOT/out/apps/sys/vista64-deps/Windows/$sub"/*; do
        ln -sf "$f" "$FS/${f##*/}"
    done
    for c in $COPIES64; do [ -f "$sysd/$c.dll" ] && ln -sf "$sysd/$c.dll" "$FS/$c.dll"; done
    export VX_SYSDIR=$(winepath -w "$FS" 2>/dev/null)
    wine "$PATCH" /rewrite "$(winepath -w "$A/rttest.exe" 2>/dev/null)" >"$T/rewrite-$an.txt" 2>&1
    imps=$(imports_of "$A/rttest.exe")
    want=mscpawvx.dll
    check "$an rewrite: msvcp140_atomic_wait.dll -> mscpawvx.dll" grep -qx "$want" <<<"$imps"
    [ $an = x64 ] && check "$an rewrite: vcruntime140_1.dll -> vcrt1vx.dll" grep -qx vcrt1vx.dll <<<"$imps"
    wine "$A/rttest.exe" >"$T/rttest-$an.txt" 2>&1; rc=$?
    cat "$T/rttest-$an.txt"
    check "$an the program runs on the copies" [ $rc = 0 ]
    wine "$A/rttest.exe" /load >"$T/load-$an.txt" 2>&1; rc=$?
    cat "$T/load-$an.txt"
    check "$an LoadLibrary(\"msvcp140_codecvt_ids.dll\") through kernelvx gets mscpcvvx.dll" [ $rc = 0 ]
    # OBS Studio's first act: "msvcp140.dll" must be 14.40 or newer. The program
    # runs on the copy, so that is the version it is told (versvx.dll).
    wine "$A/rttest.exe" /version >"$T/version-$an.txt" 2>&1; rc=$?
    cat "$T/version-$an.txt"
    check "$an GetFileVersionInfo(\"msvcp140.dll\") tells the version of the copy" [ $rc = 0 ]
    cp "$sysd/msvcp140.dll" "$A/msvcp140.dll"     # (Wine's own: another version)
    wine "$A/rttest.exe" /version >"$T/version-own-$an.txt" 2>&1
    check "$an ... but of the program's own msvcp140.dll where it has one" bash -c \
        "grep -q '^msvcp140.dll, way 0: 14' '$T/version-own-$an.txt' && ! grep -q '14.44.35211' '$T/version-own-$an.txt'"
    rm -f "$A/msvcp140.dll"
    # the program's own copy wins (its folder has msvcp140_atomic_wait.dll)
    cp "$sysd/mscpawvx.dll" "$A-own/msvcp140_atomic_wait.dll"
    wine "$PATCH" /rewrite "$(winepath -w "$A-own/rttest.exe" 2>/dev/null)" >/dev/null 2>&1
    check "$an own copy wins: the import stays msvcp140_atomic_wait.dll" bash -c \
        "imports_of '$A-own/rttest.exe' | grep -qx msvcp140_atomic_wait.dll"
    # a program Vista's own runtime serves (only vcruntime140.dll!memset) is
    # left as it is: the copies do not make it need VistaExt
    printf 'LIBRARY vcruntime140.dll\nEXPORTS\n  memset\n' > "$T/vc-$an.def"
    llvm-dlltool -m $m -k -d "$T/vc-$an.def" -l "$T/libvc-$an.a"
    printf '#include <windows.h>\nvoid *__cdecl memset(void *, int, size_t);\nchar b[8];\nvoid start(void) { ExitProcess(memset(b, 1, 8) == b ? 0 : 1); }\n' > "$T/rtold.c"
    clang --target=$arch-w64-windows-gnu -O0 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe \
        -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/$winarch-windows \
        "$T/rtold.c" -o "$A/rtold.exe" -Wl,--entry=$entry -Wl,--subsystem,console:6.0 "$T/libvc-$an.a" -lkernel32
    wine "$PATCH" /rewrite "$(winepath -w "$A/rtold.exe" 2>/dev/null)" >"$T/rewrite-old-$an.txt" 2>&1
    check "$an a program Vista's runtime serves keeps vcruntime140.dll" bash -c "imports_of '$A/rtold.exe' | grep -qx vcruntime140.dll"
    # does it start on Vista by itself? (vxpatch /native, what vxauto asks)
    cp "$A/rttest-own.exe" "$A/rtnat.exe" 2>/dev/null
    FS0=$T/fakesys0-$an; rm -rf "$FS0"; mkdir -p "$FS0"
    for f in "$FS"/*; do case "${f##*/}" in vcrtvx.dll|vcrt1vx.dll|vcrtthvx.dll|mscp*vx.dll|concrtvx.dll|vccorvx.dll|vcompvx.dll|d3dcvx.dll) ;; *) ln -s "$(readlink "$f")" "$FS0/${f##*/}";; esac; done
    native() {   # native <sysdir> <exe>: vxpatch /native's exit code; its words in $T/native.txt
        VX_SYSDIR=$(winepath -w "$1" 2>/dev/null) "$WINEBIN" "$PATCH" /native "$(winepath -w "$2" 2>/dev/null)" >"$T/native.txt" 2>&1
    }
    native "$FS" "$A/rtnat.exe"; rc=$?; cat "$T/native.txt"
    check "$an satellite missing, copies there: /native says no (exit 1)" [ $rc = 1 ]
    check "$an satellite missing: the reason names msvcp140_atomic_wait.dll" grep -qi "msvcp140_atomic_wait.dll" "$T/native.txt"
    native "$FS0" "$A/rtnat.exe"; rc=$?
    check "$an satellite missing, no copies: answer as before (exit 0, cannot tell)" [ $rc = 0 ]
    # built with Visual C++ 14.40+ (the std::mutex change): Vista's 14.16 msvcp140 is too old
    printf 'LIBRARY msvcp140.dll\nEXPORTS\n  _Query_perf_frequency\n' > "$T/mp-$an.def"
    llvm-dlltool -m $m -k -d "$T/mp-$an.def" -l "$T/libmp-$an.a"
    printf '#include <windows.h>\nlong long __cdecl _Query_perf_frequency(void);\nvoid start(void) { ExitProcess(_Query_perf_frequency() > 0 ? 0 : 1); }\n' > "$T/rtmp.c"
    clang --target=$arch-w64-windows-gnu -O0 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe \
        -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/$winarch-windows \
        "$T/rtmp.c" -o "$A/rtnew.exe" -Wl,--entry=$entry -Wl,--subsystem,console:6.0 "$T/libmp-$an.a" -lkernel32
    cp "$A/rtnew.exe" "$A/rtold16.exe"
    python3 -I - "$A/rtnew.exe" 44 "$A/rtold16.exe" 16 <<'PY'
import struct, sys
for path, minor in zip(sys.argv[1::2], sys.argv[2::2]):
    d = bytearray(open(path, 'rb').read())
    opt = struct.unpack_from('<I', d, 0x3c)[0] + 24
    d[opt + 2], d[opt + 3] = 14, int(minor)
    open(path, 'wb').write(d)
PY
    native "$FS" "$A/rtnew.exe"; rc=$?; cat "$T/native.txt"
    check "$an linker 14.44, Vista's msvcp140 14.16, copies there: /native says no" [ $rc = 1 ]
    check "$an linker 14.44: the reason names 14.40" grep -q "14.40" "$T/native.txt"
    native "$FS" "$A/rtold16.exe"; rc=$?
    check "$an linker 14.16: starts by itself (exit 0)" [ $rc = 0 ]
    native "$FS0" "$A/rtnew.exe"; rc=$?
    check "$an linker 14.44, no copies: answer as before (exit 0)" [ $rc = 0 ]
    if [ $an = x64 ]; then   # one copy missing: that import stays as it is
        rm -f "$FS/vcrt1vx.dll"
        wine "$PATCH" /rewrite "$(winepath -w "$A/rttest-own.exe" 2>/dev/null)" >/dev/null 2>&1
        check "one copy missing: vcruntime140_1.dll stays, mscpawvx.dll still taken" bash -c \
            "imports_of '$A/rttest-own.exe' | grep -qx vcruntime140_1.dll &&
             imports_of '$A/rttest-own.exe' | grep -qx mscpawvx.dll"
    fi
    unset VX_SYSDIR
done
wineserver -k 2>/dev/null; sleep 1

echo "### vxauto reads the loader's box: a runtime DLL VistaExt has a copy of counts"
for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read arch winarch an <<<"$a"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 \
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib \
        -L/usr/lib/wine/$winarch-windows tests/runtimes/loadermsg.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c \
        -o "$T/loadermsg-$an.exe" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry -Wl,--subsystem,console \
        -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32
done
# (Wine's own System32 has vcruntime140_1.dll and d3dcompiler_47.dll: the
# function is asked about folders that look like Vista's, with and without
# the copies)
rm -rf "$T/ldr0" "$T/ldr1"; mkdir -p "$T/ldr0" "$T/ldr1"
for c in $COPIES64 d3dcvx; do : > "$T/ldr1/$c.dll"; done
for an in x64 x86; do
    wine "$T/loadermsg-$an.exe" "$(winepath -w "$T/ldr1" 2>/dev/null)" 1 >"$T/loadermsg-$an.txt" 2>&1; rc=$?; cat "$T/loadermsg-$an.txt"
    check "$an loader box, copies there: the runtime DLLs count" [ $rc = 0 ]
    wine "$T/loadermsg-$an.exe" "$(winepath -w "$T/ldr0" 2>/dev/null)" 0 >"$T/loadermsg0-$an.txt" 2>&1; rc=$?
    check "$an loader box, no copies: runtime DLLs do not count" [ $rc = 0 ] || cat "$T/loadermsg0-$an.txt"
done

# a copy in use: a 64-bit program has System32\mscpvx.dll loaded
HOLD=$T/hold.exe
clang --target=x86_64-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe \
    -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= -fuse-ld=lld -nostdlib \
    -L/usr/lib/wine/x86_64-windows tests/runtimes/hold.c -o "$HOLD" -Wl,--entry=start -Wl,--subsystem,console -lkernel32
wine "$HOLD" 'C:\windows\system32\mscpvx.dll' >"$T/hold.txt" 2>&1 &
hold=$!
for i in $(seq 50); do grep -q "^loaded" "$T/hold.txt" 2>/dev/null && break; sleep 0.2; done
check "busy copy: the test program has it loaded" grep -q "^loaded" "$T/hold.txt"
wine "$CTL" runtimes remove >"$T/remove.txt" 2>&1; rc=$?
tail -3 "$T/remove.txt"
check "busy copy: remove exits 0" [ $rc = 0 ]
check "remove: no copy left under its name" no_copies
check "remove: runtimes.txt gone" bash -c "[ ! -e '$VX/runtimes.txt' ]"
kill $hold 2>/dev/null; wait $hold 2>/dev/null
wineserver -k 2>/dev/null; sleep 1

# a damaged download: nothing installed at all
rm -rf "$T/bad"; cp -r "$C" "$T/bad"
truncate -s -1 "$T/bad/VC_redist.x64.exe"
wine "$CTL" runtimes get --from "$(winepath -w "$T/bad" 2>/dev/null)" --only vcredist >"$T/get3.txt" 2>&1; rc=$?
tail -3 "$T/get3.txt"
check "bad file: exit 3" [ $rc = 3 ]
check "bad file: no copy installed" no_copies

check "the Windows 7 build: not needed there, exit 1" bash -c "'$WINEBIN' '$ROOT/out/win7-x64/vxctl.exe' runtimes get --from '$CWIN' >/dev/null 2>&1; [ \$? = 1 ]"
wineserver -k 2>/dev/null

echo
[ $fail = 0 ] && echo "all runtime checks passed" || echo "$fail runtime check(s) failed"
exit $fail
