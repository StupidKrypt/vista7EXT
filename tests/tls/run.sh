#!/usr/bin/env bash
# VistaExt's TLS (src/secvx/tls.c) against a server in the same process; both sizes. Needs out/obj/bearssl-* (build.sh).
set -uo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/tls; mkdir -p "$T"; fail=0
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
for a in x86_64 i686; do
    w=x86_64; u=; [ $a = i686 ] && { w=i386; u=_; }
    clang --target=$a-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -DVX_OS=600 -D_ACRTIMP= -D_ACRTIMP_ALT= \
        -Ithird_party/bearssl/inc -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows tests/tls/tlstest.c \
        src/secvx/certs.c src/common/common.c src/common/trace.c src/common/pin.c src/common/format.c out/obj/bearssl-$a/libbearssl.a -o "$T/tls-$a.exe" \
        -ffunction-sections -Wl,--gc-sections -Wl,--entry=${u}main -Wl,--subsystem,console -Xlinker --stack -Xlinker 0x100000,0x100000 \
        -lcrypt32 -lmsvcrt -lkernel32 -ladvapi32 -lntdll -luser32 -lshell32 || exit 1
    timeout 100 wine "$T/tls-$a.exe" 2>/dev/null | tr -d '\r'; [ "${PIPESTATUS[0]}" = 0 ] || { echo "FAIL: $a"; fail=1; }
done
exit $fail
