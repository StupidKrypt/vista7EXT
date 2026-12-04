#!/usr/bin/env bash
# Builds pcdesk.exe (32-bit: it runs on every Windows here) into out/pc.
set -euo pipefail
cd "$(dirname "$0")/../.."
O=out/pc/obj; mkdir -p $O
T=i686-w64-windows-gnu
CF=(--target=$T -O2 -ffreestanding -fno-builtin -mno-stack-arg-probe -Wall -Wno-unused-parameter
    -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -D_ACRTIMP= -D_ACRTIMP_ALT=)
for c in src/common/console.c src/common/common.c src/common/pin.c src/common/format.c tests/pc/pcdesk.c; do
    clang "${CF[@]}" -c $c -o $O/$(basename "${c%.c}").o
done
clang --target=$T -fuse-ld=lld -nostdlib -L/usr/lib/wine/i386-windows -Wl,--entry=mainCRTStartup \
    -Wl,--subsystem,console:6.0 -Xlinker --stack -Xlinker 0x100000,0x40000 -o out/pc/pcdesk.exe \
    `# advapi32 first: the Windows 7 places of its functions in kernel32 are not on Vista` \
    $O/{pcdesk,console,common,pin,format}.o -ladvapi32 -lwtsapi32 -luserenv -lkernel32 -luser32 -lgdi32 -lshell32
echo "out/pc/pcdesk.exe"

# The folder for the USB stick: needs out/pc/dl/BvSshServer-Inst.exe (from
# bitvise.com) and out/pc/key.txt, the public key the way Bitvise's "BssCfg
# settings exportText" writes it after keys.ImportFromBase64String("ssh-ed25519 ...")
if [ -f out/pc/key.txt ] && [ -f out/pc/dl/BvSshServer-Inst.exe ]; then
    U=out/pc/usb; rm -rf $U; mkdir -p $U
    for f in setup.cmd README.txt; do sed 's/\r*$/\r/' tests/pc/$f > $U/$f; done
    cp out/pc/key.txt out/pc/dl/BvSshServer-Inst.exe out/pc/pcdesk.exe $U/
    echo "$U"
fi
