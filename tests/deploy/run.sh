#!/usr/bin/env bash
# PackageManager, Uri, CryptQueryObject and the rest that setups with a .msix package use (deploy.c), with VistaExt's DLLs
# of each build and its msifix. Checks mechanics; the real Windows: tests/vm/cases/deploy.cmd.
set -uo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD; T=${TESTDIR:-$PWD/out/test}/deploy; fail=0
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rm -rf "$T"; mkdir -p "$T"; wineboot -i >/dev/null 2>&1
python3 tests/msix/make.py "$T/p" "$ROOT/out/vista-x64/vxupd.exe" || exit 1
python3 - "$T/p" > "$T/root.reg" <<'P'
import hashlib, struct, sys
print('REGEDIT4\n')
c = open(f'{sys.argv[1]}/maker.cer', 'rb').read(); b = struct.pack('<III', 32, 1, len(c)) + c
for r in ('HKEY_LOCAL_MACHINE', 'HKEY_CURRENT_USER'):
    print(r'[%s\Software\Microsoft\SystemCertificates\Root\Certificates\%s]' % (r, hashlib.sha1(c).hexdigest().upper())); print('"Blob"=hex:' + ','.join('%02x' % x for x in b) + '\n')
P
wine regedit /S "Z:$T/root.reg"
V="$WINEPREFIX/drive_c/Program Files/VistaExt"; mkdir -p "$V"
build() {
    local arch=$1 winarch=$2 entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O1 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 -D_ACRTIMP= -D_ACRTIMP_ALT= \
        -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/$winarch-windows tests/deploy/deploy.c src/common/console.c \
        src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c -o "$3" -ffunction-sections -Wl,--gc-sections -Wl,--entry=$entry \
        -Wl,--subsystem,console -lkernel32 -lntdll -luser32 -ladvapi32 -lshell32 -lole32 -lcrypt32
}
build x86_64 x86_64 "$T/deploy64.exe" && build i686 i386 "$T/deploy32.exe" || exit 1
[ -n "${BUILD_ONLY:-}" ] && exit 0
for o in ${ONLY:-vista-x64:64:7 vista-x86:32:7 win7-x64:64:7 win7-x86:32:7 win8-x64:64:8 win8-x86:32:8}; do
    set -- ${o//:/ }; echo "--- $1"
    wine winecfg -v $([ $3 = 8 ] && echo win81 || echo ${1%-*}) >/dev/null 2>&1
    cp "out/${1%-*}-x64/msifix.exe" "$V/"
    timeout 120 wine "$T/deploy$2.exe" "Z:$ROOT/out/$1" "Z:$T/p/good.msix" "Z:$T/p/${BAD:-stranger.msix}" $3 2>/dev/null | tr -d '\r' > "$T/$1.txt"
    cat "$T/$1.txt"
    grep -q '^0 failed' "$T/$1.txt" || { echo "FAIL: $1"; fail=1; }
done
exit $fail
