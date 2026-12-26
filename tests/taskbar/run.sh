#!/usr/bin/env bash
# The taskbar interfaces of Windows 7 on Vista: see taskbartest.c. Called by tests/run_wine.sh; also
# runs alone. Wine has them itself, so whether Vista lacks them is seen in the VM:
#   tests/vm/case.sh one vista64 out/test/taskbar/x64/{test.exe,olevx.dll}
set -uo pipefail
cd "$(dirname "$0")/../.."
T=${TESTDIR:-$PWD/out/test}/taskbar
export WINEPREFIX=${WINEPREFIX:-$T/prefix} WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rc=0
for a in x64:x86_64:x86_64 x86:i686:i386; do
    IFS=: read n arch wa <<<"$a"; mkdir -p "$T/$n"
    entry=mainCRTStartup; [ $arch = i686 ] && entry=_mainCRTStartup
    clang --target=$arch-w64-windows-gnu -O2 -w -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe \
        -I/usr/include/wine/windows -I/usr/include/wine/msvcrt -fuse-ld=lld -nostdlib -L/usr/lib/wine/$wa-windows \
        tests/taskbar/taskbartest.c -o "$T/$n/test.exe" -Wl,--entry=$entry -Wl,--subsystem,console:6.0 -lkernel32 -luser32 -lole32 -luuid || exit 1
    cp out/vista-$n/olevx.dll "$T/$n/"
    echo "ITaskbarList4, $n:"; timeout 100 wine "$T/$n/test.exe" || rc=1
done
exit $rc
