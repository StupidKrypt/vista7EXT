#!/usr/bin/env bash
# Deliberate faults in vxstore.exe: tests/store/run.sh must notice each. In copies of the source.
#   MUT_DIR=<empty folder> [MUT="hash maker"] gamescope --backend headless -- bash tests/store/mutate.sh
cd "$(dirname "$0")/../.."
M=${MUT_DIR:-$PWD/out/test/store-mutate}; mkdir -p "$M"
# (Two that no test can see: a download that ends early has a wrong hash anyway; a name that is taken is never chosen.)
# name, file, what is there, what is put in its place
mutate() { python3 - "$1" "$2" <<'P'
import sys
L = {
'hash': ('net.c', 'if (!sha_end(&s, want) && r == ST_OK) r = ST_NOT_IT;', 'sha_end(&s, want);'),
'mark': ('net.c', 'if (r == ST_OK) mark(file); else', 'if (r != ST_OK)'),
'listhash': ('sources.c', '!sha_is(z.d, z.n, p->hash) || ', ''),
'manifesthash': ('sources.c', 'r = sha_is(y.d, y.n, want) ? read_manifest(&y, o) : ST_NOT_IT;', 'r = read_manifest(&y, o);'),
'maker': ('vxstore.c', ' || !same_maker(m->a->maker, f[0].i)', ''),
'edition': ('vxstore.c', 'if (editions(store) != editions(lname)) return FALSE;', ''),
'device': ('vxstore.c', ' && !device_name(out) &&', ' &&'),
'otherpc': ('vxstore.c', 'if (r != ST_NONE_FOR_PC || ', 'if (r || '),
}
f, a, b = L[sys.argv[1]]
f = sys.argv[2] + '/src/vxstore/' + f
s = open(f).read()
if a not in s: sys.exit(1)
open(f, 'w').write(s.replace(a, b, 1))
P
}
one() {
    local n=$1 d=$M/$1; rm -rf "$d"; mkdir -p "$d/out"
    cp -r src tests build.sh third_party tools installer "$d/"
    mutate "$n" "$d" || { echo "?? $n: not in the source"; return; }
    ( cd "$d" && ./build.sh > build.log 2>&1 ) || { echo "?? $n: does not build"; return; }
    if ( cd "$d" && STORE_PART=tool STORE_ARCH=x64 TESTDIR=$d/t bash tests/store/run.sh > run.log 2>&1 ); then echo "MISSED $n"
    else echo "noticed $n: $(grep -a '^FAIL' "$d/run.log" | head -2 | tr '\n' ' ')"; fi
    rm -rf "$d/t" "$d/out"
}
for n in ${MUT:-hash mark listhash manifesthash maker edition device otherpc}; do one $n; done
