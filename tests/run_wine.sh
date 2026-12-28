#!/usr/bin/env bash
# Exercise VistaExt under Wine. Wine is not Vista, so this checks the
# mechanics (patching, forwarding, the added functions, version setting),
# not real-Vista behaviour.
#
# Each of the four builds (vista-x86, vista-x64, win7-x86, win7-x64) is
# tested against a fake system folder for its Windows: kernel32/user32 lack
# every function that build's kernelvx/uservx implements. For the Vista
# build that is all of VistaExt's additions; for the Windows 7 build only the
# Windows 8+ ones, so the functions Windows 7 has come from "Windows" (Wine)
# through the build's forwarders. vxpatch analyses programs against it
# (VX_SYSDIR).
set -uo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
T=${TESTDIR:-$ROOT/out/test}
# Always the test's own prefix (never the user's ~/.wine). winedbg.exe=d stops
# Wine from starting its debugger / crash dialog when a test program crashes:
# the crash still shows up as a non-zero exit code.
export WINEPREFIX=${VX_TEST_PREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
WINEINC=/usr/include/wine
mkdir -p "$T"
[ -d "$WINEPREFIX/drive_c" ] || wineboot -i >/dev/null 2>&1
# Wine links the prefix's Desktop, Downloads... to the real ones: cut, so that
# no test (VistaExt's service looks at every user's Downloads) reaches them
find "$WINEPREFIX/drive_c/users" -maxdepth 3 -type l | while IFS= read -r l; do rm "$l" && mkdir "$l"; done
# no crash dialog (it would wait forever with nobody to close it)
command wine reg add 'HKCU\Software\Wine\WineDbg' /v ShowCrashDialog /t REG_DWORD /d 0 /f >/dev/null 2>&1
WINEBIN=$(command -v wine)
wine() { timeout 120 "$WINEBIN" "$@"; }

total_fail=0
note() { printf '\n### %s\n' "$*"; }
expect() {   # expect <name> <expected rc> <actual rc>
    if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1 (exit $3, wanted $2)"; total_fail=$((total_fail+1)); fi
}

for B in vista:x86_64:x86_64:x64 vista:i686:i386:x86 win7:x86_64:x86_64:x64 win7:i686:i386:x86; do
    IFS=: read os arch winarch archname <<<"$B"
    out=$os-$archname
    # VX_PART=vista-x64 (one build), rest-a or rest-b (what comes after the four): parts share nothing and can
    # run side by side, each with its own TESTDIR; tests/run_wine_parts.sh does
    [ -z "${VX_PART:-}" ] || [ "$VX_PART" = "$out" ] || continue
    O=$ROOT/out/$out; W=$T/$out; LIB=/usr/lib/wine/$winarch-windows
    rm -rf "$W"; mkdir -p "$W/app" "$W/fakesys" "$W/obj"
    CF=(--target=$arch-w64-windows-gnu -O2 -ffreestanding -fno-builtin -mno-stack-arg-probe
        -I"$WINEINC/windows" -I"$WINEINC/msvcrt" -D_ACRTIMP= -D_ACRTIMP_ALT=)
    LF=(--target=$arch-w64-windows-gnu -fuse-ld=lld -nostdlib -L"$LIB")
    entry=DllMainCRTStartup; [ $arch = i686 ] && entry=DllMainCRTStartup@12

    # --- test program, importing the newer functions from kernel32/user32
    clang "${CF[@]}" -c tests/vxtest.c -o "$W/obj/vxtest.o" || { echo "FAIL: tests/vxtest.c does not compile"; exit 1; }
    clang "${CF[@]}" -c src/common/console.c -o "$W/obj/console.o"
    clang "${CF[@]}" -c src/common/common.c -o "$W/obj/common.o"
    clang "${CF[@]}" -c src/common/trace.c -o "$W/obj/trace.o"
    clang "${CF[@]}" -c src/common/pin.c -o "$W/obj/pin.o"
    clang "${CF[@]}" -c src/common/format.c -o "$W/obj/format.o"
    python3 -I - "$W" "$arch" <<'PY'
import subprocess, sys, re
W, arch = sys.argv[1], sys.argv[2]
want = {'kernel32': ['GetSystemTimePreciseAsFileTime','WaitOnAddress','WakeByAddressAll','WakeByAddressSingle','GetActiveProcessorCount',
        'GetLogicalProcessorInformationEx','TryAcquireSRWLockExclusive','GetCurrentPackageFullName','FindStringOrdinal',
        'GetCurrentThreadStackLimits','InitializeSynchronizationBarrier','EnterSynchronizationBarrier',
        'DeleteSynchronizationBarrier'], 'user32': ['GetDpiForSystem','GetSystemMetricsForDpi']}
und = subprocess.run(['llvm-nm','-u',W+'/obj/vxtest.o'],capture_output=True,text=True).stdout.split()
for dll, names in want.items():
    lines = []
    for n in names:
        if arch == 'i686':
            m = [u for u in und if re.fullmatch(r'__imp__%s@\d+' % n, u)]
            lines.append(m[0][len('__imp__'):] if m else n)
        else:
            lines.append(n)
    open('%s/obj/test_%s.def' % (W, dll), 'w').write('LIBRARY %s.dll\nEXPORTS\n%s\n' % (dll, '\n'.join('  '+l for l in lines)))
PY
    m=i386:x86-64; [ $arch = i686 ] && m=i386
    for d in kernel32 user32; do llvm-dlltool -m $m -k -d "$W/obj/test_$d.def" -l "$W/obj/libtest_$d.a"; done
    clang "${LF[@]}" -o "$W/app/vxtest.exe" "$W/obj/vxtest.o" "$W/obj/console.o" "$W/obj/common.o" "$W/obj/trace.o" "$W/obj/pin.o" "$W/obj/format.o" \
        -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 "$W/obj/libtest_kernel32.a" "$W/obj/libtest_user32.a" \
        -lkernel32 -luser32 -lshell32 -ladvapi32 -lversion -lntdll -lshlwapi -lole32 -loleaut32 -luuid -lwbemuuid -ldbghelp

    # --- fake system folder for this build's Windows: Wine's DLLs (for their
    #     export lists), with kernel32/user32 stubs that lack what this
    #     build's companions implement
    for d in shell32 advapi32 gdi32 ole32 oleaut32 shlwapi version ntdll psapi msi msvcrt dbghelp; do cp "$LIB/$d.dll" "$W/fakesys/"; done
    cp "$O"/*.dll "$W/fakesys/"
    python3 -I - "$W" "$O" "$LIB" <<'PY'
import sys
sys.path.insert(0, 'tools')
from peexp import PE
W, O, LIB = sys.argv[1:]
for dll, comp in (('kernel32', 'kernelvx'), ('user32', 'uservx')):
    added = {n for n, f in PE('%s/%s.dll' % (O, comp)).exports().items() if f is None}
    names = sorted(set(PE('%s/%s.dll' % (LIB, dll)).exports()) - added)
    open('%s/obj/fake_%s.def' % (W, dll), 'w').write('LIBRARY %s.dll\nEXPORTS\n%s\n' % (dll, '\n'.join('  %s = wine.%s' % (n, n) for n in names)))
    print('fake %s: %d exports (%d this build implements removed)' % (dll, len(names), len(added)))
PY
    clang "${CF[@]}" -c src/common/dllmain.c -o "$W/obj/stub.o"
    for d in kernel32 user32; do
        clang "${LF[@]}" -shared -o "$W/fakesys/$d.dll" "$W/obj/stub.o" "$W/obj/common.o" "$W/obj/trace.o" "$W/obj/pin.o" "$W/obj/format.o" "$W/obj/fake_$d.def" \
            -Wl,--entry=$entry -lkernel32 -ladvapi32
    done

    APP=$(winepath -w "$W/app/vxtest.exe" 2>/dev/null)
    export VX_SYSDIR=$(winepath -w "$W/fakesys" 2>/dev/null)

    note "$out: unpatched program must fail (Vista refuses to load it; Wine crashes on the first missing call, headless)"
    wine "$W/app/vxtest.exe" >"$W/unpatched.txt" 2>&1; rc=$?
    head -3 "$W/unpatched.txt"
    [ -f "$W/app/vxtest.exe" ] && [ $rc -ne 0 ] && expect "$out unpatched program fails to load" x x || expect "$out unpatched program fails to load" fail ok

    note "$out: vxpatch /check"
    wine "$O/vxpatch.exe" /check "$APP"; echo "(exit $?)"

    # Wine has no verifier DLLs, so the program cannot be given VistaExt while it
    # loads: its imports are rewritten instead, as VistaExt 1.4's "file mode" did
    note "$out: vxpatch /rewrite"
    cp "$W/app/vxtest.exe" "$W/app/vxtest.exe.vxorig"
    wine "$O/vxpatch.exe" /rewrite "$APP"; rc=$?
    expect "$out vxpatch rewrites the program's imports" 0 $rc
    python3 -I tools/peexp.py "$W/app/vxtest.exe" imports | grep -v '^    '
    # Wine searches the program folder first, so VistaExt's DLLs go there: all of
    # them, as in an installation (but vxload, which the tests do without)
    for d in "$O"/*.dll; do [ "${d##*/}" = vxload.dll ] || cp "$d" "$W/app/"; done

    note "$out: patched program, VistaExt's own versions also of functions an update can add (VX_NO_NATIVE=1)"
    VX_NO_NATIVE=1 wine "$W/app/vxtest.exe"; expect "$out patched program, VistaExt code" 0 $?

    note "$out: patched program, Windows' own versions where an update added them"
    wine "$W/app/vxtest.exe"; expect "$out patched program, native-first" 0 $?

    note "$out: Windows version setting = Windows 11, chosen with vxpatch /winver"
    wine "$O/vxpatch.exe" /rewrite /q /winver:WIN11 "$APP" >/dev/null 2>&1
    wine "$W/app/vxtest.exe" /expect:10.0.22631 | grep -E 'info  (Get|kernel32)|chosen|FAIL'; expect "$out reports Windows 11" 0 ${PIPESTATUS[0]}
    note "$out: Windows version setting = Windows 10, plus extra arguments"
    wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "$APP" /d 'WIN10 ARGS:--hello-from-vistaext' /f /reg:64 >/dev/null 2>&1
    wine "$W/app/vxtest.exe" /expect:10.0.19045 | grep -E 'info|chosen|passed|FAIL'; expect "$out reports Windows 10" 0 ${PIPESTATUS[0]}
    wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "$APP" /d 'WIN7' /f /reg:64 >/dev/null 2>&1
    wine "$W/app/vxtest.exe" /expect:6.1.7601 | grep -E 'info|chosen|FAIL'; expect "$out reports Windows 7" 0 ${PIPESTATUS[0]}
    note "$out: Chromium's switches only for a program that is Chromium"
    wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "$APP" /d 'WIN10 ARGS:--disable-gpu' /f /reg:64 >/dev/null 2>&1
    rm -f "$W/app/libcef.dll"
    got=$(wine "$W/app/vxtest.exe" /cmdline | tr -d '\r'); grep -q 'disable-gpu' <<<"$got"; rc=$?
    # (failed once on 2026-12-24 and in no repeat: say what was there)
    [ $rc = 1 ] || { echo "  seen: $got"; ls -la "$W/app" | grep -i 'cef\|vxtest'; wine reg query 'HKLM\SOFTWARE\VistaExt\Layers' /reg:64; }
    expect "$out a helper in a Chromium folder gets no switches" 1 $rc
    : > "$W/app/libcef.dll"
    grep -q -- '--disable-gpu --disable-features' <(wine "$W/app/vxtest.exe" /cmdline | tr -d '\r'); expect "$out a program that names libcef.dll, beside it, gets them" 0 $?
    # Spotify's command line helpers lie beside it, too, and know nothing of it
    python3 -I -c 'import sys; d = open(sys.argv[1], "rb").read(); assert b"libcef.dll" in d; open(sys.argv[2], "wb").write(d.replace(b"libcef.dll", b"nothing.at"))' "$W/app/vxtest.exe" "$W/app/vxhelper.exe"
    wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "${APP%vxtest.exe}vxhelper.exe" /d 'WIN10 ARGS:--disable-gpu' /f /reg:64 >/dev/null 2>&1
    got=$(wine "$W/app/vxhelper.exe" /cmdline | tr -d '\r'); [ -n "$got" ] && ! grep -q 'disable-gpu' <<<"$got"; expect "$out a command line helper beside it that does not, gets none ($got)" 0 $?
    rm -f "$W/app/vxhelper.exe"
    # settings of 1.8.6 and older switched the sandbox off; read as today's, and a user's own switch is the user's
    seen() { wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "$APP" /d "$1" /f /reg:64 >/dev/null 2>&1
             got=$(wine "$W/app/vxtest.exe" /cmdline ${3:-} 2>/dev/null | tr -d '\r' | grep -o ' --.*' | tail -1); [ "$got" = "$2" ]; expect "$out setting \"$1\": the program sees \"$2\" ($got)" 0 $?; }
    seen 'WIN10 ARGS:--no-sandbox=1 --disable-gpu --disable-gpu-compositing' ' --disable-gpu --disable-features=RendererAppContainer'
    seen 'WIN10 ARGS:--no-sandbox --disable-gpu --disable-gpu-compositing --mine' ' --disable-gpu --mine --disable-features=RendererAppContainer'
    # up to 1.9.2 test 4 a second switch went with it, which Chromium knows from the first; Joplin ends at it ("Unknown flag")
    seen 'WIN10 ARGS:--disable-gpu --disable-gpu-compositing' ' --disable-gpu --disable-features=RendererAppContainer'
    seen 'WIN10 ARGS:--disable-gpu --disable-gpu-compositing --mine' ' --disable-gpu --mine --disable-features=RendererAppContainer'
    seen 'WIN10 ARGS:--no-sandbox=1' ' --disable-direct-composition --disable-features=RendererAppContainer'
    seen 'WIN10 ARGS:--no-sandbox=1 --mine' ' --mine --disable-direct-composition --disable-features=RendererAppContainer'
    # an Electron program (it exports Node's functions) never has Edge's feature, and may refuse a switch it does not know
    printf 'EXPORTS\n  napi_create_function = mainCRTStartup\n' > "$W/obj/el.def"
    clang "${LF[@]}" -o "$W/app/vxelectron.exe" "$W/obj/vxtest.o" "$W/obj/console.o" "$W/obj/common.o" "$W/obj/trace.o" "$W/obj/pin.o" "$W/obj/format.o" "$W/obj/el.def" \
        -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 "$W/obj/libtest_kernel32.a" "$W/obj/libtest_user32.a" \
        -lkernel32 -luser32 -lshell32 -ladvapi32 -lversion -lntdll -lshlwapi -lole32 -loleaut32 -luuid -lwbemuuid -ldbghelp
    python3 -I tools/peexp.py "$W/app/vxelectron.exe" exports | grep -q napi_create_function; expect "$out the test's Electron program exports Node's function" 0 $?
    ELAPP=${APP%vxtest.exe}vxelectron.exe
    wine "$O/vxpatch.exe" /rewrite /q "$ELAPP" >/dev/null 2>&1
    for set in '--disable-gpu| --disable-gpu' '--vistaext-gpu| --disable-direct-composition'; do
        wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "$ELAPP" /d "WIN10 ARGS:${set%%|*}" /f /reg:64 >/dev/null 2>&1
        got=$(wine "$W/app/vxelectron.exe" /cmdline 2>/dev/null | tr -d '\r' | grep -o ' --.*' | tail -1); [ "$got" = "${set##*|}" ]; expect "$out an Electron program sees only \"${set##*|}\" ($got)" 0 $?
    done
    wine reg delete 'HKLM\SOFTWARE\VistaExt\Layers' /v "$ELAPP" /f /reg:64 >/dev/null 2>&1; rm -f "$W/app/vxelectron.exe"
    # the program's own list of features stays (the last list counts), and an address that Windows hands over stays whole
    seen 'WIN10 ARGS:--vistaext-gpu' ' --disable-features=A,B --disable-direct-composition --disable-features=A,B,RendererAppContainer' --disable-features=A,B
    seen 'WIN10 ARGS:--vistaext-gpu --mine' ' --mine --disable-direct-composition --disable-features=RendererAppContainer --single-argument http://x/' '--single-argument http://x/'
    seen 'WIN10 ARGS:--no-sandbox --mine' ' --no-sandbox --mine'
    rm -f "$W/app/libcef.dll"
    wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "$APP" /d 'WIN10 ARGS:--my-own' /f /reg:64 >/dev/null 2>&1
    grep -q -- '--my-own' <(wine "$W/app/vxtest.exe" /cmdline | tr -d '\r'); expect "$out arguments a user wrote reach any program" 0 $?
    grep -q -- '--disable-direct-composition' <(wine "$W/app/vxtest.exe" /cmdline | tr -d '\r'); expect "$out and nothing is added to them" 1 $?
    note "$out: folder setting applies to programs inside it"
    FOLDER=$(winepath -w "$W/app" 2>/dev/null)
    wine reg delete 'HKLM\SOFTWARE\VistaExt\Layers' /v "$APP" /f /reg:64 >/dev/null 2>&1
    wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "$FOLDER\\" /d 'WIN81' /f /reg:64 >/dev/null 2>&1
    wine "$W/app/vxtest.exe" /expect:6.3.9600 | grep -E 'info  Get|chosen|FAIL'; expect "$out folder setting reports Windows 8.1" 0 ${PIPESTATUS[0]}
    note "$out: a program's own \"nothing\" (DEFAULT) wins over its folder's setting"
    wine reg add 'HKLM\SOFTWARE\VistaExt\Layers' /v "$APP" /d 'DEFAULT' /f /reg:64 >/dev/null 2>&1
    wine "$W/app/vxtest.exe" /expect:6.3.9600 | grep -q 'FAIL.*chosen version'; expect "$out DEFAULT ignores the folder's Windows 8.1" 0 ${PIPESTATUS[1]}
    wine reg delete 'HKLM\SOFTWARE\VistaExt\Layers' /v "$APP" /f /reg:64 >/dev/null 2>&1
    wine reg delete 'HKLM\SOFTWARE\VistaExt\Layers' /v "$FOLDER\\" /f /reg:64 >/dev/null 2>&1

    note "$out: WebView2 runtime registration reaches patched programs"
    mkdir -p "$W/wv2rt"; cp "$W/app/vxtest.exe" "$W/wv2rt/msedgewebview2.exe"; : > "$W/wv2rt/msedge_elf.dll"
    wine "$O/vxpatch.exe" /rewrite /q /wv2runtime:$archname "$(winepath -w "$W/wv2rt" 2>/dev/null)" | grep -E 'registered|rewritten|error'
    wine "$W/app/vxtest.exe" | grep WEBVIEW2 | tee "$W/wv2.txt"
    grep -qi 'wv2rt' "$W/wv2.txt"; expect "$out patched program gets the WebView2 runtime folder" 0 $?
    # the runtime gets its switches itself, as every Chromium does: it drops those of the environment
    # when an administrator runs the program (7, 2026-12-23: no --disable-gpu, "GPU process isn't usable")
    RT=$(winepath -w "$W/wv2rt" 2>/dev/null)
    grep -q 'ARGS:--disable-gpu$' <(wine reg query 'HKLM\SOFTWARE\VistaExt\Layers' /v "$RT\\" /reg:64 2>/dev/null | tr -d '\r')
    expect "$out the WebView2 runtime's folder has Chromium's setting" 0 $?
    grep -q 'no-sandbox' "$W/wv2.txt"; expect "$out nothing switches the WebView2 runtime's sandbox off" 1 $?
    wv2args() { wine reg add 'HKLM\SOFTWARE\VistaExt\WebView2' /v BrowserArguments /d "$1" /f /reg:64 >/dev/null 2>&1
                wine "$W/app/vxtest.exe" | tr -d '\r' | grep 'WEBVIEW2_ADDITIONAL' | grep -q -- "$2"; expect "$out WebView2 switches \"$1\" are read as \"$2\"" 0 $?; }
    wv2args '--no-sandbox --disable-gpu --disable-features=RendererCodeIntegrity' '=--disable-gpu --disable-features=RendererCodeIntegrity'
    wine "$W/app/vxtest.exe" | grep 'WEBVIEW2_ADDITIONAL' | grep -q 'no-sandbox'; expect "$out ... without 1.9's --no-sandbox" 1 $?
    wv2args '--no-sandbox --mine' '--no-sandbox --mine'
    wine reg delete 'HKLM\SOFTWARE\VistaExt\Layers' /v "$RT\\" /f /reg:64 >/dev/null 2>&1
    wine reg delete 'HKLM\SOFTWARE\VistaExt\WebView2' /f /reg:64 >/dev/null 2>&1

    note "$out: vxpatch /undo (a file that an earlier version changed)"
    wine "$O/vxpatch.exe" /undo "$APP"
    python3 -I tools/peexp.py "$W/app/vxtest.exe" imports | grep -q '^kernel32.dll' ; expect "$out undo restores kernel32 import" 0 $?
    unset VX_SYSDIR
    wineserver -k 2>/dev/null; sleep 1
done
part_done() {
    wineserver -k 2>/dev/null
    [ $total_fail = 0 ] && echo "PART $VX_PART PASSED" || echo "PART $VX_PART: $total_fail FAILED"
    exit $total_fail
}
case ${VX_PART:-} in ""|rest-a|rest-b) ;; *) part_done;; esac
if [ "${VX_PART:-}" != rest-b ]; then

note "GetAddrInfoExW without waiting"
tests/lookup/run.sh; expect "GetAddrInfoExW without waiting" 0 $?

note "Programs that bring their own fonts (DirectWrite)"
tests/dwfont/run.sh; expect "A program's own font collection loader" 0 $?
note "Functions of Windows 8 to 11 (backport)"
tests/backport/run.sh; expect "Functions of Windows 8 to 11 (backport)" 0 $?
note "DirectComposition: a picture in a window"
BUILDS="vista-x64 vista-x86 win7-x64 win7-x86" tests/dcomp/run.sh; expect "DirectComposition: a picture in a window" 0 $?
note "libcurl with Windows' TLS on Vista's secvx.dll"
tests/curl/run.sh; expect "libcurl with Windows' TLS on Vista's secvx.dll" 0 $?
note "Windows 7's taskbar interfaces on Vista"
tests/taskbar/run.sh; expect "Windows 7's taskbar interfaces on Vista" 0 $?
note "Sorting the list of registered programs and folders"
tests/listsort/run.sh; expect "Registered apps list sorts by the clicked column" 0 $?
note "Error reports: what the processor lacks, and what this Windows has off (AVX on Vista)"
tests/cpufeat/run.sh; expect "AVX on Vista is told as Windows' limit, not the processor's" 0 $?
note "vxpatch /check: DLLs of side-by-side assemblies (WinSxS, the program's own)"
tests/sxs/run.sh; expect "Side-by-side DLLs are not reported missing" 0 $?

note "Check for updates (vxupd.exe and the window's button)"
tests/update/run.sh; expect "Check for updates" 0 $?

note "Get a Store app (vxstore.exe and its window)"
tests/store/run.sh; expect "Get a Store app" 0 $?

note "Games with an anti-cheat: the warning"
tests/games/run.sh; expect "Games with an anti-cheat are told about" 0 $?

note "A folder the user registered gets VistaExt, also a game's"
tests/userfolder/run.sh; expect "User-registered folders override VistaExt's own exclusions" 0 $?
tests/refusal/run.sh; expect "Programs that say this Windows is too old are told a newer one" 0 $?
tests/refuses/run.sh; expect "Installers that would only refuse this Windows are seen before they start" 0 $?
tests/private/run.sh; expect "Reports and logs keep names and passwords out" 0 $?
tests/ifeo/run.sh; expect "Registrations that were stopped half-way are put right" 0 $?
note "vxrun: which program a name alone starts"
tests/vxrun/run.sh; expect "vxrun never starts another folder's program of the same name" 0 $?
note "Windows 8: a child whose ntdll a browser's sandbox has changed gets VistaExt too"
tests/sandbox/run.sh; expect "Sandboxed children get their imports" 0 $?
note "the clean-up after removed programs"
tests/forget/run.sh; expect "Only VistaExt's own backups are deleted" 0 $?
tests/hw/run.sh; expect "The hardware test kit's helper (vxhwcheck.exe) works" 0 $?

[ -z "${VX_PART:-}" ] || part_done
fi                                                 # (rest-a; from here rest-b)

note "Microsoft's newest runtimes for Vista (vxctl runtimes, and how programs get them)"
tests/runtimes/run.sh; expect "Microsoft's runtimes for Vista" 0 $?
tests/runtimes/prereq.sh; expect "The missing-updates list offers them" 0 $?
note "Visual C++ setups that refuse Vista"
tests/vxrun/redist.sh; expect "A setup that brings one along gets the runtime from VistaExt" 0 $?
note "Programs that work better told the real Windows (known.h)"
tests/known/run.sh; expect "Programs of the known list get their setting" 0 $?
note "What a program uses, and what VistaExt lacks (the lists to save)"
tests/uses/run.sh; expect "The lists of what a program uses and what VistaExt lacks" 0 $?

note "Windows 10's packages (.msix, .appx, bundles)"
tests/msix/run.sh; expect "Packages are installed, updated, removed; bad ones refused" 0 $?
tests/msix/unpack.sh; expect "Packages are unpacked as others unpack them" 0 $?
tests/deploy/run.sh; expect "Setups that install a package themselves (PackageManager)" 0 $?

note "Every file for the system folders carries VistaExt's marker"
tests/package/run.sh; expect "Files for System32/SysWOW64 carry the ownership marker" 0 $?

note "The scripts' results, and Setup's folder"
tests/install/result.sh; expect "The scripts' results, and Setup's folder" 0 $?
note "install.cmd over an install whose vxprop.dll had no marker; uninstall"
tests/install/run.sh; expect "Updating replaces (and uninstalling removes) an unmarked vxprop.dll" 0 $?
tests/install/verify.sh; expect "Setup notices files that were taken away while it installed" 0 $?

note "What programs need at start: Go, .NET and Java brought along"
tests/needs/run.sh; expect "Programs that say little about what they need" 0 $?
note "Functions VistaExt lacks answer 'not supported'"
tests/lacking/run.sh; expect "Not supported, and the program starts" 0 $?
note "Direct3D 12 of others is reported only if it works"
tests/d3d12/run.sh; expect "Direct3D 12 is not claimed without one that works" 0 $?
note "XAudio2 2.8 and 2.9 (on a sound device in memory: nothing is heard)"
tests/xaudio2/run.sh; expect "XAudio2 plays, mixes and survives a lost device" 0 $?
note "Games with graphics DLLs of their own (DXVK, ReShade)"
tests/owndx/run.sh; expect "A game's own dxgi.dll and d3d11.dll are used" 0 $?
tests/ownfwd/run.sh; expect "A program's own DLL that passes functions on gets VistaExt's" 0 $?
tests/gdifont/run.sh; expect "Fonts a program adds itself are used" 0 $?
tests/ownicu/run.sh; expect "A program's own icuuc.dll is used, unless it is an empty one from Windows 10" 0 $?
note "Direct2D without a 3D driver, its newer functions, WIC's class of Windows 8"
tests/d2d/run.sh; expect "Direct2D and WIC answer as on Windows 8 and later" 0 $?
tests/avx/run.sh; expect "AVX in software gives the processor's results" 0 $?
tests/clock/run.sh; expect "The performance counter from the processor: right, never back, fast" 0 $?
tests/tls/run.sh; expect "TLS: after the server has closed, answers that are not TLS, ciphers, how long a session is kept" 0 $?
tests/copy/run.sh; expect "copying, filling and comparing memory: right for every size and place" 0 $?
tests/stdhandles/run.sh; expect "Standard handles that are none are cleared" 0 $?

note "PathCch against Windows 8's answers"
tests/path/run.sh; expect "PathCch answers like Windows 8" 0 $?
note "DirectWrite against Windows 10's own (needs VX_DWRITE_DLLS)"
tests/dwrite/run.sh vista-x64 vista-x86 win7-x64 win7-x86 win7pu-x64 win7pu-x86; expect "Text, fonts and pixels are those of Windows 10's DirectWrite" 0 $?
wineserver -k 2>/dev/null

echo
[ -z "${VX_PART:-}" ] || part_done
[ $total_fail = 0 ] && echo "ALL WINE TESTS PASSED" || echo "$total_fail WINE TEST(S) FAILED"
exit $total_fail
