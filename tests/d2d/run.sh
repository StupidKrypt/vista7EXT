#!/usr/bin/env bash
# The Direct2D companion (src/d2vx/d2vx.c) and WIC's class of Windows 8 (src/olevx/newclass.c).
#   hw.sh    "hardware only" without a 3D driver, with a d2d1.dll and a d3d10_1.dll of our own (fake.c)
#   calc.sh  the functions of newer Windows, against the answers of Microsoft's d2d1.dll (expected.h)
#   wic.sh   CLSID_WICImagingFactory2 on a Windows without it
#   real.sh  the real d2d1.dll, WARP and Direct3D of Vista and 7, pictures compared (only where
#            Microsoft's files are: out/apps/sys, or $VX_SYS; they are never part of the repository)
# Called by tests/run_wine.sh; each also runs alone.
set -uo pipefail
cd "$(dirname "$0")"
rc=0
for t in hw calc wic real; do ./$t.sh || rc=1; done
exit $rc
