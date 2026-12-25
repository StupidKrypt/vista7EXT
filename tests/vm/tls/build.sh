#!/usr/bin/env bash
# builds out/tls/{x86,x64}/modtls.exe and out/tls/cert (a test CA, the server's certificate, a client's) for tests/vm/cases/modtls.cmd
set -euo pipefail
cd "$(dirname "$0")/../../.."
C=out/tls/cert; mkdir -p $C
if [ ! -f $C/client.pfx ]; then
    q="openssl req -newkey rsa:2048 -nodes -sha256"
    openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 3650 -subj "/CN=VistaExt test CA" -addext "basicConstraints=critical,CA:TRUE" -keyout $C/ca.key -out $C/ca.pem 2>/dev/null
    openssl req -newkey rsa:2048 -nodes -subj "/CN=vx.test" -keyout $C/server.key -out $C/server.csr 2>/dev/null
    openssl x509 -req -in $C/server.csr -CA $C/ca.pem -CAkey $C/ca.key -days 3650 -sha256 -extfile <(echo "subjectAltName=DNS:vx.test"; echo "extendedKeyUsage=serverAuth") -out $C/server.pem 2>/dev/null
    openssl req -newkey rsa:2048 -nodes -subj "/CN=vx client" -keyout $C/client.key -out $C/client.csr 2>/dev/null
    openssl x509 -req -in $C/client.csr -CA $C/ca.pem -CAkey $C/ca.key -days 3650 -sha256 -extfile <(echo "extendedKeyUsage=clientAuth") -out $C/client.pem 2>/dev/null
    openssl x509 -in $C/ca.pem -outform der -out $C/ca.cer
    # (as Vista can read it; the key's provider must know SHA-256 for TLS 1.2)
    openssl pkcs12 -export -legacy -inkey $C/client.key -in $C/client.pem -passout pass:vx -CSP "Microsoft Enhanced RSA and AES Cryptographic Provider" -out $C/client.pfx
fi
for a in x86 x64; do
    [ $a = x64 ] && t=x86_64 w=x86_64 || { t=i686; w=i386; }
    O=out/tls/$a; mkdir -p $O/obj
    CF=(--target=$t-w64-windows-gnu -O2 -w -ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe -DUNICODE -D_UNICODE -DVX_OS=600
        -D_WIN32_WINNT=0x0600 -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP=)
    for f in tests/vm/tls/modtls.c src/common/{console,common,trace,pin,format}.c; do clang "${CF[@]}" -c $f -o $O/obj/$(basename $f .c).o; done
    clang --target=$t-w64-windows-gnu -fuse-ld=lld -nostdlib -L/usr/lib/wine/$w-windows -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 \
        -o $O/modtls.exe $O/obj/*.o -lwinhttp -lwininet -lws2_32 -lsecur32 -lcrypt32 -lkernel32 -luser32 -lshell32 -ladvapi32
    cp $C/client.pfx $C/ca.cer $O/
done
