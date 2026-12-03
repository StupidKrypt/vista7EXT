#!/usr/bin/env bash
# A test PC over SSH (set up with the folder out/pc/usb, see README.txt).
#   pc.sh <pc> shot <out.png>                the screen
#   pc.sh <pc> keys|type|click|move|windows|front|run ...     see pcdesk.c
#   pc.sh <pc> cmd <command line>            a command, as administrator, without a desktop
#   pc.sh <pc> put <file>... <folder>        to the PC (C:/x)
#   pc.sh <pc> get <path on the PC> <to>
#   pc.sh <pc> restart                       and wait until it answers again
# <pc> is a host in out/pc/ssh_config (not in the repository), or in VX_PC_CONFIG.
set -uo pipefail
cd "$(dirname "$0")/../.."
CFG=${VX_PC_CONFIG:-out/pc/ssh_config}
[ $# -ge 2 ] && [ -f "$CFG" ] || { sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//'; exit 2; }
PC=$1 OP=$2; shift 2
D='cd /d "%ProgramFiles%\pcdesk" && pcdesk'     # (a command that starts with a quote loses it in cmd)
r() { ssh -n -o BatchMode=yes -F "$CFG" "$PC" "$@"; }
case $OP in
    shot)
        r "$D shot C:\\pcshot.bmp" >/dev/null && scp -q -o BatchMode=yes -F "$CFG" "$PC:C:/pcshot.bmp" "$1.bmp" &&
            magick "$1.bmp" "$1" && rm -f "$1.bmp" && r 'del C:\pcshot.bmp' && echo "$1" ;;
    keys|click|move|windows|front) r "$D $OP $*" ;;
    type)     # as UTF-16 in hex: no quoting, and letters of every language
        r "$D type /x $(printf %s "$*" | iconv -t utf-16be | xxd -p | tr -d '\n')" ;;
    run) r "$D run $*" ;;
    cmd) r "$*" ;;
    put) scp -q -r -o BatchMode=yes -F "$CFG" "${@:1:$#-1}" "$PC:${*: -1}" ;;
    get) scp -q -r -o BatchMode=yes -F "$CFG" "$PC:$1" "$2" ;;
    restart)
        b=$(r 'wmic os get LastBootUpTime /value' | tr -d '\r\n')
        r 'shutdown -r -t 2 -f' || exit 1
        for _ in $(seq 60); do
            sleep 5
            n=$(r -o ConnectTimeout=5 'wmic os get LastBootUpTime /value' 2>/dev/null | tr -d '\r\n')
            [ -n "$n" ] && [ "$n" != "$b" ] && { echo "$PC is back"; exit 0; }
        done
        echo "$PC does not answer after 5 minutes"; exit 1 ;;
    *) echo "unknown: $OP"; exit 2 ;;
esac
