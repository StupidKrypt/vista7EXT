#!/usr/bin/env bash
# Brings the testing branch up to date: the main working branch's commits,
# plus the tests and analysis tools from this working folder (where they are
# kept, untracked: .git/info/exclude). The testing branch is checked out in
# its own worktree (../.vistaext-testing), so this folder never switches.
#   tests/sync-testing-branch.sh          merge, copy, commit, push
#   PUSH=0 tests/sync-testing-branch.sh   the same without pushing
set -euo pipefail
cd "$(dirname "$0")/.."
DEV=${DEV:-comprehensive-audit-hardening}
TB=${TB:-testing}
WT=${WT:-$(cd .. && pwd)/.vistaext-testing}
# the tools that only test or analyse (the build needs none of them)
TOOLS="apicheck.py apisetseen.py bcj2dec.c gaprank.py gapscan.py getdeps.py mscatalog.py overlaps.py
       perfcompare.py rescan.sh startcheck.py traceparse.py unpack-omaha-msi.sh"

[ "$(git branch --show-current)" = "$DEV" ] || { echo "run this on $DEV"; exit 1; }
git show-ref --verify --quiet "refs/heads/$TB" || git branch "$TB" "$DEV"
[ -e "$WT/.git" ] || git worktree add "$WT" "$TB"
git -C "$WT" merge --no-edit "$DEV"
rsync -a --delete --exclude '__pycache__' tests/ "$WT/tests/"
for t in $TOOLS; do [ -f "tools/$t" ] && cp -p "tools/$t" "$WT/tools/$t"; done
git -C "$WT" add -A -f tests $(for t in $TOOLS; do echo tools/$t; done)
if git -C "$WT" diff --cached --quiet; then
    echo "testing branch: tests unchanged"
else
    git -C "$WT" commit -q -m "Tests: as in the working folder ($(git rev-parse --short HEAD))"
    echo "testing branch: tests updated"
fi
[ "${PUSH:-1}" = 1 ] && git -C "$WT" push -q origin "$TB" && echo "pushed $TB"
exit 0
