#!/usr/bin/env bash
# Deliberate faults in src/msifix/msix*.c, zip.c: run.sh must notice every one. (out/mfb.sh builds msifix alone.)
cd "$(dirname "$0")/../.."; M=$PWD/out/test/msixmut-$$; rm -rf "$M"; mkdir -p "$M"
one() { # number, file, from, to
    local d=$M/$1; mkdir -p $d; cp src/msifix/* $d/
    python3 - "$d/$2" "$3" "$4" <<'P' || { echo "$1: NOT FOUND in $2: $3"; return; }
import sys
f, a, b = sys.argv[1:]; s = open(f).read(); sys.exit(1) if s.count(a) != 1 else open(f, 'w').write(s.replace(a, b).replace('"../', '"../../../../src/'))
P
    sed -i 's#"\.\./\([a-z]*\)/#"../../../../src/\1/#' $d/*.[ch]
    SRC=$d bash out/mfb.sh $d/msifix.exe >$d/log 2>&1 || { echo "$1: does not build"; tail -3 $d/log; return; }
    TESTDIR=$d FIX=$d/msifix.exe tests/msix/run.sh > $d/out 2>&1; n=$(grep -c ^FAIL $d/out)
    [ $n -gt 0 ] && echo "$1: noticed ($n) $(grep -m1 ^FAIL $d/out | cut -c1-90)" || echo "$1: MISSED: $3 -> $4"
    rm -rf $d/msix/prefix
}
T=(
 'msixsign.c| \&\& about_this(m, content, nc)) {|) {'
 'msixsign.c|(h = hash_of(content, nc, "AXBM")) \&\& same(h, map_hash, SHA256_SIZE)|1'
 'msixsign.c|CryptMsgControl(m, 0, CMSG_CTRL_VERIFY_SIGNATURE, cert->pCertInfo)|1'
 'msix.c|if (!msix_same_name(p->man.publisher, p->subject)) {|if (0) {'
 'msix.c|if (h[i] != want[i]) {|if (0) {'
 'msix.c|if (!f) {                                       /* not signed|if (0) { /*'
 'msix.c|\|\| !good_path(f->name)) m->bad = TRUE;|) m->bad = TRUE;'
 'msix.c|quiet \&\& !unknown \&\& p->signature != SIGNED_WELL|0'
 'msix.c|if (!p->map.f[k].seen) {|if (0) {'
 'msix.c|if (key_there(key)) { say|if (0) { say'
 'msix.c|\|\| windows_has(e->name)) break;|) break;'
 'msix.c|    undo_saved(entry);
    delete_folder(old);|    delete_folder(old);'
 'zip.c|back = sym < 4 ? sym + 1|back = sym < 4 ? sym + 2'
 'msix.c|a->hidden) continue;|0) continue;'
 'msix.c|get_text(key, NULL, old, 300) \&\& old[0]|0'
 'msixsign.c|return e == CERT_TRUST_IS_NOT_TIME_VALID ? SIGNED_EXPIRED : SIGNED_UNKNOWN;|return SIGNED_WELL;'
 'msix.c|L"CON", L"PRN"|L"XON", L"PRN"'
)
# mutate.sh 1 4 9: only these
i=0; for t in "${T[@]}"; do i=$((i+1)); [ $# = 0 ] || [[ " $* " = *" $i "* ]] || continue; t=${t//\\/}; f=${t%%|*}; r=${t#*|}
  # the separator is the last "|" that has no other beside it
  a=$(python3 -c "import re,sys; r=sys.argv[1]; m=[x.start() for x in re.finditer(r'(?<!\|)\|(?!\|)',r)]; print(r[:m[-1]],end='\1'); print(r[m[-1]+1:],end='')" "$r"); one $i $f "${a%%$'\1'*}" "${a#*$'\1'}" &
  while [ $(jobs -rp | wc -l) -ge 6 ]; do wait -n; done
done; wait
rm -rf "$M"
