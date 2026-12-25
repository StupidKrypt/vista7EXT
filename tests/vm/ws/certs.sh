#!/usr/bin/env bash
# certs.sh <folder>: a test CA and the certificates of tests/vm/ws/server.py
set -euo pipefail
C=$1; mkdir -p "$C"; cd "$C"
[ -f alone.pem ] && exit 0
openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 3650 -subj "/CN=VistaExt WebSocket test CA" -addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign,cRLSign" -keyout ca.key -out ca.pem 2>/dev/null
openssl x509 -in ca.pem -outform der -out ca.cer
one() {   # <file> <name> <more options...>: a certificate for server.key
    local f=$1 n=$2; shift 2
    openssl req -new -key server.key -subj "/CN=$n" -out $f.csr
    openssl x509 -req -in $f.csr -CA ca.pem -CAkey ca.key -sha256 -extfile <(echo "subjectAltName=DNS:$n$([ $n = vx.test ] && echo ,DNS:localhost,DNS:vx.localhost)"; echo "extendedKeyUsage=serverAuth") -out $f.pem "$@" 2>/dev/null
}
openssl genrsa -out server.key 2048 2>/dev/null
one server vx.test -not_before 20250101000000Z -not_after 20361231000000Z
one other other.test -not_before 20250101000000Z -not_after 20361231000000Z
one expired vx.test -not_before 20200101000000Z -not_after 20210101000000Z
openssl req -x509 -new -key server.key -sha256 -days 3650 -subj "/CN=vx.test" -addext "subjectAltName=DNS:vx.test,DNS:localhost,DNS:vx.localhost" -out alone.pem
