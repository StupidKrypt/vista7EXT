#!/usr/bin/env bash
# A child whose ntdll the sandbox of Chromium or Firefox has patched, before its
# first thread runs: vxload must get its place there too (Windows 8 and 8.1; see
# sandboxtest.c). With the Windows 8 builds' own vxload.dll; Wine's loader, as
# Windows 8's, reports a DLL after its imports are resolved.
#   tests/sandbox/run.sh           under Wine
#   tests/sandbox/run.sh build     only builds what tests/vm/cases/sandbox.cmd runs:
#                                  out/test/sandbox/vm/{x64,x86}/
# Run ./build.sh first; with no display, under gamescope --backend headless.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}/sandbox
export WINEPREFIX=${VX_TEST_PREFIX:-$ROOT/out/test/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rm -rf "$T"; mkdir -p "$T"
bad() { echo "FAIL: tests/sandbox: $1 does not build"; exit 1; }
for a in x86_64:x86_64:x64 i686:i386:x86; do
    IFS=: read arch winarch name <<<"$a"
    entry=mainCRTStartup dllentry=DllMainCRTStartup
    [ $arch = i686 ] && entry=_mainCRTStartup dllentry=_DllMainCRTStartup@12
    D=$T/$name; mkdir -p "$D" "$T/vm/$name"
    # (the functions of the "sandbox" run before the .exe's imports are there: no stack protector;
    # the .exe stays at its address: the parent writes it into the child, as Chromium does)
    CF=(--target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=602
        -D_ACRTIMP= -D_ACRTIMP_ALT= -I/usr/include/wine/windows -I/usr/include/wine/msvcrt)
    LF=(-fuse-ld=lld -nostdlib -L/usr/lib/wine/$winarch-windows)
    clang "${CF[@]}" "${LF[@]}" tests/sandbox/sandboxtest.c src/common/{console,common,trace,pin,format}.c -ffunction-sections -Wl,--gc-sections -o "$D/sandboxtest.exe" -Wl,--entry=$entry \
        -Wl,--subsystem,console:6.0 -Wl,--disable-dynamicbase -lkernel32 -luser32 -ladvapi32 -lshell32 -lntdll || bad sandboxtest
    for d in sandboxprobe sandboxprob2; do
        clang "${CF[@]}" "${LF[@]}" -shared tests/sandbox/sandboxprobe.c -o "$D/$d.dll" -Wl,--entry=$dllentry -lkernel32 || bad $d
    done
    cp "$D"/sandbox*.{exe,dll} "$T/vm/$name/"
    # what the probe's import must reach (VistaExt's own needs a real Windows 8)
    printf '#include <windows.h>\nBOOL WINAPI DllMainCRTStartup(HINSTANCE i, DWORD r, LPVOID p) { return TRUE; }\nHRESULT WINAPI SetThreadDescription(HANDLE t, PCWSTR d) { return S_OK; }\n' > "$T/k.c"
    [ $arch = i686 ] && ex='SetThreadDescription=SetThreadDescription@8' || ex=SetThreadDescription
    printf 'LIBRARY kernelvx.dll\nEXPORTS\n  %s\n' "$ex" > "$T/k.def"
    clang "${CF[@]}" "${LF[@]}" -shared "$T/k.c" "$T/k.def" -o "$T/kernelvx-$name.dll" -Wl,--entry=$dllentry || bad kernelvx
done
[ "${1:-}" = build ] && exit 0
[ -d "$WINEPREFIX/drive_c" ] || wineboot -i >/dev/null 2>&1
command wine reg add 'HKCU\Software\Wine\WineDbg' /v ShowCrashDialog /t REG_DWORD /d 0 /f >/dev/null 2>&1
export VX_ANY_WINDOWS=1 VX_NO_CHILDHOOK=1 VX_NO_REGHOOK=1          # (these patch Wine's ntdll; its stubs are not Windows')
FAILS=0
# in System32, where VistaExt's DLLs are: one beside the program is not used (tests/vm/cases/plant.cmd)
SYS=$WINEPREFIX/drive_c/windows
for f in system32 syswow64; do [ -e "$SYS/$f/kernelvx.dll" ] && { echo "FAIL: $SYS/$f/kernelvx.dll is there already"; exit 1; }; done
trap 'rm -f "$SYS/system32/kernelvx.dll" "$SYS/syswow64/kernelvx.dll"' EXIT
cp "$T/kernelvx-x64.dll" "$SYS/system32/kernelvx.dll"; cp "$T/kernelvx-x86.dll" "$SYS/syswow64/kernelvx.dll"
for name in x64 x86; do
    # (a test that tested nothing must not pass)
    [ -f out/win8-$name/vxload.dll ] || { echo "FAIL win8-$name: not built, run ./build.sh"; FAILS=$((FAILS + 1)); continue; }
    D=$WINEPREFIX/drive_c/sandboxtest/$name
    rm -rf "$D"; mkdir -p "$D"; cp "$T/$name"/* "out/win8-$name/vxload.dll" "$D/"
    command wine reg add 'HKLM\SOFTWARE\VistaExt\Memory' /v "C:\\sandboxtest\\$name\\sandboxtest.exe" /t REG_SZ /d run /f /reg:64 >/dev/null 2>&1
    # x64: Wine's own stub has Windows 10's shape, which vxload leaves alone, as on Windows 10
    if [ $name = x64 ]; then kinds="chromium chromium-old firefox-over-chromium firefox firefox-short near"
    else kinds="none chromium firefox-over-chromium firefox"; fi
    for k in $kinds $(printf '%s:twice ' $kinds); do
        # (":twice": vxload started twice, its second start must change nothing)
        out=$(cd "$D" && { [ $k = "${k%:twice}" ] || export SANDBOXTEST_TWICE=1; timeout 120 wine sandboxtest.exe ${k%:twice} 2>/dev/null | tr -d '\r'; exit ${PIPESTATUS[0]}; }); rc=$?
        if [ $rc = 0 ]; then echo "ok   win8-$name: $k"; else echo "FAIL win8-$name: $k (exit $rc)"; echo "$out"; FAILS=$((FAILS + 1)); fi
        [ -n "${VX_VERBOSE:-}" ] && [ $rc = 0 ] && echo "$out"
    done
    command wine reg delete 'HKLM\SOFTWARE\VistaExt\Memory' /v "C:\\sandboxtest\\$name\\sandboxtest.exe" /f /reg:64 >/dev/null 2>&1
done
if [ $FAILS = 0 ]; then echo "ALL SANDBOX TESTS PASSED"; else echo "$FAILS SANDBOX TEST(S) FAILED"; exit 1; fi
