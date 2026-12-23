#!/bin/sh
# golden.sh LOPAN [update]: lopan's whole output on a fixed project, byte for
# byte, against what it was (tests/golden/expected/): the index at every
# grain, the layout, the stats, and the remote protocol (remote.txt, and
# remote-delta.txt for what changed since a version of the index; and
# remote-window.txt for the window's side, what it asks of a source). The other tests check
# that things are right; this one that nothing changed that was not meant to:
# a line found or lost, a box moved by a hundredth.
#
# The project (tests/golden/project/) has a few small files in every language
# lopan reads (it is the one tests/matching.sh builds). After a change that is
# meant to change the output, `just golden` writes the expected files again;
# look at what the diff says before committing them.
set -eu
lopan=$(realpath "$1")
mode=${2:-check}
here=$(cd "$(dirname "$0")" && pwd)
expected=$here/golden/expected
t=$(mktemp -d)
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config"
trap 'rm -rf "$t"' EXIT

# outside any git repository: no history (changed together), nothing uncommitted
cp -r "$here/golden/project" "$t/project"
cd "$t"
mkdir out
for grain in def block file interface; do
    "$lopan" scan --refs --grain "$grain" project > "out/scan-$grain.idx" 2>/dev/null
done
"$lopan" layout out/scan-def.idx > out/layout.idx 2>/dev/null
"$lopan" stats out/scan-def.idx 2> out/stats.txt > /dev/null
# the remote protocol, question by question (tests/remote-golden.sh), on a
# copy of its own: it edits a file
cp -r "$here/golden/project" "$t/remote-project"
sh "$here/remote-golden.sh" "$lopan" "$t/remote-project" > out/remote.txt
cp -r "$here/golden/project" "$t/remote-delta-project"
sh "$here/remote-golden.sh" "$lopan" "$t/remote-delta-project" delta > out/remote-delta.txt
# the window's side, where there is a window to run (lopan-app beside lopan);
# not on Windows, where the fake source's settings (env, sh) don't run as here
app=$(dirname "$lopan")/lopan-app
case "$(uname -s)" in
MINGW* | MSYS* | CYGWIN*) app="" ;;
esac
if [ -n "$app" ] && [ -x "$app" ]; then
    sh "$here/remote-window.sh" "$app" > out/remote-window.txt
else
    echo "golden: remote-window.txt not checked (no window to run here)"
fi

if [ "$mode" = update ]; then
    rm -rf "$expected" && mkdir -p "$expected" && cp out/* "$expected/"
    echo "golden: written to tests/golden/expected/ ($(ls out | wc -l) files)"
    exit 0
fi
fails=0
for f in out/*; do
    name=$(basename "$f")
    if cmp -s "$f" "$expected/$name"; then
        printf 'ok    golden %s\n' "$name"
    else
        printf 'FAIL  golden %s differs from what it was:\n' "$name"
        diff -u "$expected/$name" "$f" | head -20 | sed 's/^/        /'
        fails=$((fails + 1))
    fi
done
[ "$fails" = 0 ] && echo "golden: all the same" || { echo "golden: $fails differ (just golden, if that was meant)"; exit 1; }
