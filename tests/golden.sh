#!/bin/sh
# golden.sh LOPAN [update]: what lopan makes of a fixed index, byte for byte, against what it was (tests/golden/expected/):
# the layout, the stats, and the window's side of the remote protocol (remote-window.txt: what it asks of a source). The other
# tests check that things are right; this one that nothing changed that was not meant to: a box moved by a hundredth.
#
# The index (scan-def.idx) is what the code part says of its own fixed project (code/tests/golden.sh): the same bytes there and
# here, and read and written again it is the same. After a change that is meant to change the output, `just golden` writes
# the expected files again; look at what the diff says before committing them.
set -eu
lopan=$(realpath "$1")
mode=${2:-check}
here=$(cd "$(dirname "$0")" && pwd)
expected=$here/golden/expected
t=$(mktemp -d)
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config"
trap 'rm -rf "$t"' EXIT

cd "$t"
mkdir out
"$lopan" cat "$expected/scan-def.idx" > out/scan-def.idx
"$lopan" layout out/scan-def.idx > out/layout.idx 2>/dev/null
"$lopan" stats out/scan-def.idx 2> out/stats.txt > /dev/null
# the window's side, where there is a window to run (lopan-app beside lopan);
# not on Windows, where a source's settings (env, sh) don't run as here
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
