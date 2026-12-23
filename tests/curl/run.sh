#!/usr/bin/env bash
# libcurl with Windows' TLS (Schannel) on secvx.dll, Vista's TLS (src/secvx): see curltest.c. The
# server is a local one (openssl), so the test needs no network.
# VX_CURL_DLL: a program's own libcurl.dll built with Schannel, 64-bit (default: OBS Studio's in
# out/apps); without one the test is skipped. In a VM: tests/vm/cases/curl.cmd.
# Called by tests/run_wine.sh; also runs alone.
set -uo pipefail
cd "$(dirname "$0")/../.."
DLL=${VX_CURL_DLL:-out/apps/x/obs33/bin/64bit/libcurl.dll}
[ -f "$DLL" ] && command -v openssl >/dev/null || { echo "curl: skipped (no libcurl.dll or openssl)"; exit 0; }
T=${TESTDIR:-$PWD/out/test}/curl/wine; mkdir -p "$T"
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
clang --target=x86_64-w64-windows-gnu -O1 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe \
    -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/x86_64-windows tests/curl/curltest.c \
    -o "$T/curltest.exe" -Wl,--entry=mainCRTStartup -Wl,--subsystem,console:6.0 -lkernel32 -luser32 -lshell32 || exit 1
cp "$DLL" "$T/libcurl.dll"; cp out/vista-x64/secvx.dll "$T/"
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=localhost -keyout "$T/key.pem" -out "$T/cert.pem" 2>/dev/null
port=$((20000 + RANDOM % 20000))
openssl s_server -quiet -www -tls1_2 -cipher ECDHE-RSA-AES128-GCM-SHA256 -accept 127.0.0.1:$port -key "$T/key.pem" -cert "$T/cert.pem" >/dev/null 2>&1 & S=$!
trap 'kill $S 2>/dev/null' EXIT
sleep 1
# /insecure: the certificate is this script's own; /secure must refuse it
timeout 60 wine "$T/curltest.exe" /insecure https://127.0.0.1:$port/ 2>/dev/null | tr -d '\r' > "$T/out.txt"; cat "$T/out.txt"
rc=0
grep -q '^TLS by secvx.dll' "$T/out.txt" && grep -q '^PASS: .*HTTP 200' "$T/out.txt" || { echo "FAIL: the connection"; rc=1; }
timeout 60 wine "$T/curltest.exe" https://127.0.0.1:$port/ 2>/dev/null | tr -d '\r' > "$T/bad.txt"
grep -q '^FAIL: ' "$T/bad.txt" || { echo "FAIL: an untrusted certificate was accepted"; rc=1; }
grep '^FAIL: https' "$T/bad.txt" | sed 's/^FAIL/refused, as it must be/'
exit $rc
