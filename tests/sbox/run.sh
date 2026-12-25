#!/usr/bin/env bash
# Chromium's sandbox, played by tests/sbox/sbox.c, on VistaExt's DLLs under Wine
# (after ./build.sh). Wine locks nothing, so this is about the mechanics:
#  - "plain": VistaExt's DLLs as built;
#  - "boxed": kernelvx linked with an IsTokenRestricted that says yes, which
#    is what a sandboxed child gets on real Windows (Wine always says no).
# What a locked child may do is shown by the same program in a VM
# (tests/vm/cases/sandbox.cmd).
#   tests/sbox/run.sh          under Wine
#   tests/sbox/run.sh build    only builds what the VM runs: out/test/sbox/sbox/{x64,x86}/sbox.exe
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/sbox; INC=/usr/include/wine
if [ "${1:-}" = build ]; then
    for a in x86_64:x86_64:x64 i686:i386:x86; do
        IFS=: read -r arch winarch an <<<"$a"; mkdir -p "$T/sbox/$an"
        clang --target=$arch-w64-windows-gnu -O2 -ffreestanding -fno-builtin -mno-stack-arg-probe -I$INC/windows -I$INC/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT= \
            -fuse-ld=lld -nostdlib -L/usr/lib/wine/$winarch-windows tests/sbox/sbox.c src/common/{console,common,trace,pin,format}.c -o "$T/sbox/$an/sbox.exe" \
            -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 -lkernel32 -ladvapi32 -lntdll -luser32 -lshell32 || exit 1
    done
    exit 0
fi
export WINEPREFIX=${VX_TEST_PREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
mkdir -p "$T"; [ -d "$WINEPREFIX/drive_c" ] || wineboot -i >/dev/null 2>&1
fail=0
expect() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1 (got $3, wanted $2)"; fail=$((fail+1)); fi; }
for B in ${1:-vista:x86_64:x86_64:x64 vista:i686:i386:x86 win7:x86_64:x86_64:x64 win7:i686:i386:x86 win8:x86_64:x86_64:x64}; do
    IFS=: read -r os arch winarch an <<<"$B"
    O=$ROOT/out/$os-$an; OBJ=$ROOT/out/obj/$os-$an; W=$T/$os-$an; LIB=/usr/lib/wine/$winarch-windows
    case $os in vista) most=3 ;; win7) most=8 ;; win8) most=12 ;; esac      # (8.0: 11; Wine says it is no 8.0)
    rm -rf "$W"; mkdir -p "$W/plain" "$W/boxed" "$W/obj"
    CF=(--target=$arch-w64-windows-gnu -O2 -ffreestanding -fno-builtin -mno-stack-arg-probe -I$INC/windows -I$INC/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT=)
    LF=(--target=$arch-w64-windows-gnu -fuse-ld=lld -nostdlib -L"$LIB")
    for c in tests/sbox/sbox.c tests/sbox/cap.c src/common/console.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c; do
        clang "${CF[@]}" -c "$c" -o "$W/obj/$(basename "${c%.c}").o" || exit 1
    done
    common=("$W/obj/console.o" "$W/obj/common.o" "$W/obj/trace.o" "$W/obj/pin.o" "$W/obj/format.o")
    # linked with VistaExt's names, as vxload writes them into a program's imports
    python3 -I - "$W/obj" "$O" $arch <<'PY'
import subprocess, sys, re
sys.path.insert(0, 'tools')
from peexp import PE
obj, out, arch = sys.argv[1:]
und = set()
for o in ('sbox', 'cap', 'console', 'common', 'trace', 'pin', 'format'):
    und |= set(subprocess.run(['llvm-nm', '-u', f'{obj}/{o}.o'], capture_output=True, text=True).stdout.split())
seen = set()                                          # (advapi32's first, as Chromium has them)
for comp in ('advapivx', 'kernelvx'):
    ex = set(PE(f'{out}/{comp}.dll').exports()) - seen
    seen |= ex
    names = []
    for u in sorted(und):
        m = re.fullmatch(r'__imp__(\w+)@\d+' if arch == 'i686' else r'__imp_(\w+)', u)
        if m and m.group(1) in ex: names.append(u[len('__imp__' if arch == 'i686' else '__imp_'):])
    open(f'{obj}/{comp}.def', 'w').write(f'LIBRARY {comp}.dll\nEXPORTS\n' + '\n'.join('  ' + n for n in names) + '\n')
PY
    m=i386:x86-64; [ $arch = i686 ] && m=i386
    for d in kernelvx advapivx; do llvm-dlltool -m $m -k -d "$W/obj/$d.def" -l "$W/obj/lib$d.a"; done
    for p in sbox cap; do
        clang "${LF[@]}" -o "$W/plain/$p.exe" "$W/obj/$p.o" "${common[@]}" -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 \
            "$W/obj/libadvapivx.a" "$W/obj/libkernelvx.a" -lkernel32 -ladvapi32 -lntdll -luser32 -lshell32 || exit 1
    done
    for d in "$O"/*.dll; do [ "${d##*/}" = vxload.dll ] || cp "$d" "$W/plain/"; done
    cp "$W/plain/"* "$W/boxed/"
    # (kernelvx loads its API sets from there)
    sysdir=system32; [ $arch = i686 ] && sysdir=syswow64
    cp "$O/vxapi.dll" "$WINEPREFIX/drive_c/windows/$sysdir/"
    # kernelvx again, from the build's own objects: the process is a sandboxed one
    printf '#include <windows.h>\nstatic BOOL WINAPI yes(HANDLE t) { return TRUE; }\nvoid *yes_ptr __asm__("%s") = (void *)yes;\n' \
        "$([ $arch = i686 ] && echo '__imp__IsTokenRestricted@4' || echo '__imp_IsTokenRestricted')" > "$W/obj/yes.c"
    clang "${CF[@]}" -c "$W/obj/yes.c" -o "$W/obj/yes.o" || exit 1
    entry=DllMainCRTStartup; [ $arch = i686 ] && entry=DllMainCRTStartup@12
    clang "${LF[@]}" -shared -o "$W/boxed/kernelvx.dll" "$OBJ"/kernelvx_*.o "$W/obj/yes.o" "$OBJ/libvxcommon.a" "$OBJ/dll.res.o" "$OBJ/kernelvx.def" \
        -Wl,--entry=$entry $([ $arch = i686 ] && echo -Wl,--no-seh) -lkernel32 -ladvapi32 -lntdll || exit 1

    echo; echo "### $os-$an"
    timeout 120 wine "$W/plain/cap.exe" $most | tr -d '\r'; expect "$os-$an: what VistaExt asks Windows for (attribute lists, shared memory)" 0 ${PIPESTATUS[0]}
    for v in plain boxed; do
        [ $v = boxed ] && export SBOX_LOCKED=1 || unset SBOX_LOCKED
        timeout 120 wine "$W/$v/sbox.exe" > "$W/$v.txt" 2>&1; rc=$?
        tr -d '\r' < "$W/$v.txt" | grep -v '^  PASS\|pci id\|MESA\|Gamescope' | sed "s/^/  [$v] /"
        expect "$os-$an: Chromium's sandbox, $v" 0 $rc
        # (Vista: a program that is not locked in keeps the first window, for its visual style)
        [ $os$v = vistaplain ] && { grep -q 'info.*no window was made for it (not so here' "$W/$v.txt"; expect "$os-$an: any other program gets its first window" 0 $?; }
    done
done
wineserver -k 2>/dev/null
echo; [ $fail = 0 ] && echo "all sandbox checks passed" || echo "$fail sandbox check(s) failed"; exit $fail
