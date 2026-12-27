#!/usr/bin/env bash
# "Does it run on this Windows by itself?" (vxpatch /native, src/vxpatch/native.c) for programs whose import table says
# little: Go (asks for bcryptprimitives!ProcessPrng at start and stops without it), and .NET and Java programs that bring
# their runtime (the .exe loads hostfxr.dll / jli.dll, that one coreclr.dll / server\jvm.dll), and Python programs with Qt 6 (Anki). Part of tests/run_wine.sh.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$ROOT/out/test}/needs; fail=0
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1; wineserver -w
cat > "$T/p.c" <<'C'
#include <windows.h>
#ifdef GO
__attribute__((section(".data"), aligned(16), used)) char info[32] = "\xff Go buildinf:\x08\x02";
#endif
#ifdef SAYS
__attribute__((used)) char says[] = SAYS;
#endif
#ifdef LACKS
__declspec(dllimport) void __stdcall VxNoSuchFunction(void);
#endif
#ifdef JLI
__declspec(dllimport) void __stdcall JLI_Launch(void);
#endif
int __stdcall start(void *a, unsigned b, void *c)
{
#ifdef LACKS
    if (b == 77) VxNoSuchFunction();
#endif
#ifdef JLI
    if (b == 77) JLI_Launch();
#endif
#ifdef EXE
    ExitProcess(0);
#endif
    return 1;
}
__declspec(dllexport) void __stdcall Something(void) { }
C
for a in x64 x86; do
    [ $a = x64 ] && t=x86_64 m=i386:x86-64 w=x86_64 u= e= || { t=i686; m=i386; w=i386; u=_; e=@12; }
    O=$T/$a; F=$O/sys; mkdir -p "$O" "$F"
    cp /usr/lib/wine/$w-windows/{kernel32,kernelbase,ntdll}.dll "$F/"
    cc=(clang --target=$t-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -I/usr/include/wine/windows
        -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows)
    lib() { printf 'LIBRARY %s\nEXPORTS\n  %s\n' "$1" "$2$([ $a = x86 ] && echo @0)" > "$O/l.def"; llvm-dlltool -m $m $([ $a = x86 ] && echo -k) -d "$O/l.def" -l "$O/lib$3.a"; }
    lib kernel32.dll VxNoSuchFunction lacks; lib jli.dll JLI_Launch jli
    exe() { local o=$1; shift; mkdir -p "$(dirname "$O/$o")"; "${cc[@]}" -DEXE "$T/p.c" -o "$O/$o" "$@" -lkernel32 -Wl,--entry=start -Wl,--subsystem,console:6.0; }
    dll() { local o=$1; shift; mkdir -p "$(dirname "$O/$o")"; "${cc[@]}" -shared "$T/p.c" -o "$O/$o" "$@" -lkernel32 -Wl,--entry=start$e; }
    {
    exe go/new.exe -DGO '-DSAYS="bcryptprimitives.dll\0ProcessPrng"'
    exe go/old.exe -DGO '-DSAYS="bcryptprimitives.dll"'
    exe go/other.exe '-DSAYS="bcryptprimitives.dll\0ProcessPrng"'
    for d in net netok; do
        exe $d/app.exe '-DSAYS="hostfxr.dll"'; exe $d/uninst.exe; dll $d/hostfxr.dll; dll $d/hostpolicy.dll; done
    dll net/coreclr.dll -DLACKS "$O/liblacks.a"; dll netok/coreclr.dll
    for d in java javaok; do exe $d/java.exe -DJLI "$O/libjli.a"; exe $d/keytool.exe; dll $d/jli.dll; done
    printf 'LIBRARY jli.dll\nEXPORTS\n  JLI_Launch=Something%s\n' "$([ $a = x86 ] && echo @0)" > "$O/jli.def"
    for d in java javaok; do dll $d/jli.dll "$O/jli.def"; done
    dll java/server/jvm.dll -DLACKS "$O/liblacks.a"; dll javaok/server/jvm.dll
    for d in py pyok pyin; do i=; [ $d = pyin ] && i=_internal/
        exe $d/app.exe '-DSAYS="python313.dll"'; exe $d/uninst.exe; dll $d/${i}python313.dll; dll $d/${i}python3.dll; done
    dll py/app_packages/PyQt6/Qt6/bin/Qt6Core.dll -DLACKS "$O/liblacks.a"; dll pyok/app_packages/PyQt6/Qt6/bin/Qt6Core.dll
    dll pyin/_internal/PySide6/Qt6Core.dll -DLACKS "$O/liblacks.a"
    exe nopy/app.exe '-DSAYS="python313.dll"'; dll nopy/app_packages/PyQt6/Qt6/bin/Qt6Core.dll -DLACKS "$O/liblacks.a"
    mkdir -p "$O/upx"; up() { python3 tests/needs/upx.py "$O/upx/$1.exe" $a "${@:2}"; }
    up has ok kernel32.dll:CreateFileW,CloseHandle nowhere.dll:Whatever
    up lacks ok kernel32.dll:CreateFileW,VxNoSuchFunction nowhere.dll:Whatever
    up later ok nowhere.dll:#17,Whatever kernel32.dll:CloseHandle ntdll.dll:VxNoSuchFunction
    up helped ok kernel32.dll:VxNoSuchFunction,VxEffectiveLayer
    up torn torn kernel32.dll:VxNoSuchFunction
    up wild wild kernel32.dll:VxNoSuchFunction
    } || { echo "FAIL: the test programs were not built ($a)"; exit 1; }
    prng() { printf 'LIBRARY bcryptprimitives.dll\nEXPORTS\n  %s=Something%s\n' $1 "$([ $a = x86 ] && echo @0)" > "$O/b.def"
             "${cc[@]}" -shared "$T/p.c" "$O/b.def" -o "$F/bcryptprimitives.dll" -lkernel32 -Wl,--entry=start$e; }
    export VX_SYSDIR=$(winepath -w "$F" 2>/dev/null)
    # is <0 runs by itself, 1 does not> <program> <what>
    is() { local got out; out=$(timeout 60 wine out/$b/vxpatch.exe /native "$(winepath -w "$O/$2" 2>/dev/null)" 2>/dev/null); got=$?
           if [ $got = $1 ]; then echo "PASS: $b: $3"; else echo "FAIL: $b: $3 (exit $got: $out)"; fail=$((fail+1)); fi; }
    for b in vista-$a win7-$a win8-$a; do
        prng GetHashInterface                      # Windows 7's: without ProcessPrng
        is 1 go/new.exe "a Go program that asks for ProcessPrng, which is not there"
        is 0 go/old.exe "one of an older Go"
        is 0 go/other.exe "another program that asks for it and may do without"
        prng ProcessPrng                           # Windows 8's
        is 0 go/new.exe "the Go program where it is there"
        rm "$F/bcryptprimitives.dll"               # Vista's: none
        is 1 go/new.exe "the Go program where the DLL is missing"
        is 1 net/app.exe ".NET brought along whose coreclr.dll needs more"
        is 0 net/uninst.exe "another program in that folder"
        is 0 netok/app.exe ".NET brought along that has all it needs"
        is 1 java/java.exe "Java whose jvm.dll needs more"
        is 0 java/keytool.exe "a program there that does not start Java"
        is 1 py/app.exe "a Python program whose Qt 6 needs more"
        is 1 pyin/app.exe "one packed by PyInstaller, with PySide6"
        is 0 py/uninst.exe "a program there that does not start Python"
        is 0 pyok/app.exe "a Python program whose Qt 6 has all it needs"
        is 0 nopy/app.exe "a program without Python beside it"
        is 0 upx/has.exe "a program packed with UPX that has all it needs"
        is 1 upx/lacks.exe "one that needs more, inside"
        is 1 upx/later.exe "one that needs more from its last DLL"
        cp out/$b/kernelvx.dll "$F/"
        plan() { timeout 60 wine out/$b/vxpatch.exe /check "$(winepath -w "$O/upx/$1.exe" 2>/dev/null)" 2>/dev/null | grep -c "packed; what it unpacks needs VistaExt (.*VxEffectiveLayer"; }
        [ "$(plan helped)" = 1 ] && echo "PASS: $b: VistaExt has what it needs" || { echo "FAIL: $b: VistaExt has what it needs"; fail=$((fail+1)); }
        [ "$(plan lacks)" = 0 ] && echo "PASS: $b: VistaExt does not have it" || { echo "FAIL: $b: VistaExt does not have it"; fail=$((fail+1)); }
        rm "$F/kernelvx.dll"
        is 0 upx/torn.exe "one that is damaged"
        is 0 upx/wild.exe "one whose list points nowhere"
        is 0 javaok/java.exe "Java that has all it needs"
    done
done
wineserver -k 2>/dev/null
echo; [ $fail = 0 ] && echo "all checks of what programs need passed" || echo "$fail check(s) of what programs need failed"
exit $fail
