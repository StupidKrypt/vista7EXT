#!/usr/bin/env python3
"""vistaimports.py WINEXPORTS_DIR FILE.exe...: imports that Vista SP2 lacks.

The kit's helpers (vxhwcheck.exe, nofault.exe) run without VistaExt, on a
plain Vista: each name they import from a Windows DLL must be in that DLL on
Vista (third_party/winexports lists where each export exists). A name that
is not (K32GetProcessMemoryInfo is Windows 7's) stops the program before it
starts: "Entry Point Not Found". Prints each, exits 1 if there are any.
"""
import os
import re
import subprocess
import sys


def exports(d, dll):
    p = os.path.join(d, dll.lower().replace(".dll", "") + ".txt")
    if not os.path.exists(p):
        return None
    m = {}
    with open(p) as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            parts = line.split()
            m[parts[0]] = parts[1] if len(parts) > 1 else ""
    return m


def imports(exe):
    out = subprocess.run(["llvm-objdump", "-p", exe], capture_output=True, text=True).stdout
    bits = "64" if "pe32+" in out.lower() or "x86-64" in out.lower() else "32"
    dll, res = None, []
    for line in out.splitlines():
        m = re.match(r"\s*DLL Name:\s*(\S+)", line)
        if m:
            dll = m.group(1)
            continue
        m = re.match(r"\s+\d+\s+(\S+)\s*$", line)
        if dll and m:
            res.append((dll, m.group(1)))
    return bits, res


def main(d, exes):
    bad = 0
    for exe in exes:
        bits, imps = imports(exe)
        if not imps:
            print(f"{exe}: no imports read")
            bad += 1
            continue
        for dll, name in imps:
            ex = exports(d, dll)
            if ex is None:
                continue
            where = ex.get(name)
            # a list gives "vista-64", or "vista" when both builds have it
            if where is None or not {f"vista-{bits}", "vista"} & set(where.split(",")):
                print(f"{exe}: {dll}!{name} is not on Vista ({where or 'not listed'})")
                bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2:]))
