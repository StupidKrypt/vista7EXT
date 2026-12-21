#!/usr/bin/env python3
"""cmdblocks.py FILE.cmd...: %VAR% inside a ( ... ) block of a batch file.

cmd puts in %VAR% when it reads a whole ( ... ) block, before it runs any of
it; a value with ")" in it, not between quotes (a folder "VistaExtTestKit (1)", made when the zip
is downloaded twice, or "Program Files (x86)") then ends the block early, and
cmd stops the batch file with a syntax error: the window closes at once.
Inside blocks, !VAR! (delayed expansion) is safe. Prints each place, exits 1
if there are any (arguments too: %1, %~dp0). %%a and the names in ALLOWED
are fine.
"""
import re
import sys

# values that never hold a path or other text from outside
ALLOWED = {"ERRORLEVEL", "OSA", "CV"}
VAR = re.compile(r"(?<!%)%(?:([A-Za-z_][A-Za-z0-9_]*)(:[^%]*)?%|(~[a-z]*[0-9]|[0-9]))")


def blocks(lines):
    """Yield (line number, text) of the lines inside a ( ... ) block."""
    depth = 0
    for n, raw in enumerate(lines, 1):
        line = raw.rstrip("\r\n")
        s = line.lstrip()
        if s[:4].lower() == "rem " or s.startswith("::"):
            if depth:
                yield n, ""
            continue
        start = depth
        quoted = False
        i = 0
        while i < len(line):
            c = line[i]
            if c == '"':
                quoted = not quoted
            elif c == "^" and not quoted:
                i += 1
            elif not quoted and c == "(":
                depth += 1
            elif not quoted and c == ")" and depth:
                depth -= 1
            i += 1
        if start or depth:
            yield n, line


def main(paths):
    bad = 0
    for p in paths:
        with open(p, encoding="latin-1") as f:
            lines = f.readlines()
        for n, line in blocks(lines):
            for m in VAR.finditer(line):
                # between quotes a ")" in the value is only text
                if line[:m.start()].count('"') % 2:
                    continue
                name = m.group(1) or m.group(3)
                if name.upper() not in ALLOWED:
                    print(f"{p}:{n}: {m.group(0)} in a block: {line.strip()}")
                    bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
