#!/bin/sh
# both-ways.sh LOPAN: one project opened in six ways has one map. Here, the code part is in the window's own program;
# asked, it still is, but the window asks it the questions of docs/remote.md, by a call (LOPAN_ASKS); page is that as a
# browser does it, the index held once; begun, a `lopan serve` started for it answers; served, any source would (--with);
# far, as on another machine (remote.NAME). Each check runs one script in all six, on a fresh copy of the project at the
# same path, with a state folder of its own, and compares what the script printed, the page it wrote (nodes, places,
# texts, colours) and the files as it left them.
#
# What is not the same yet is written `known N WAYS NAME`: N the commit of the split (lopan-code, docs/split.md) that is
# to end it. It passes as long as they differ, and fails once they don't: then it is to be made a `same`.
set -eu
lopan=$(realpath "$1")
app=$(dirname "$lopan")/lopan-app
[ -x "$app" ] || { echo "SKIP  the same project here and served: there is no lopan-app"; exit 0; }
t=$(cd "$(mktemp -d)" && pwd -P)
trap 'rm -rf "$t"' EXIT
unset CLAUDE_CODE_SESSION_ID CLAUDE_PID COPILOT_AGENT_SESSION_ID
export SDL_VIDEODRIVER=dummy XDG_CONFIG_HOME="$t/config" ASAN_OPTIONS=detect_leaks=0
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 GIT_AUTHOR_DATE='2026-01-02 03:04:05 +0000' GIT_COMMITTER_DATE='2026-01-02 03:04:05 +0000'
fails=0
ok()   { printf 'ok    %s\n' "$1"; }
fail() { printf 'FAIL  %s\n' "$1"; fails=$((fails + 1)); }

# ---- the project, and the six ways to open it ----

p=$t/p
was=$t/was
mkdir -p "$was/web/lib" "$was/c" "$t/config/lopan"
cat > "$was/web/lib/util.js" <<'X'
export const LIMIT = 10;

export function clamp(x) {
    return x > LIMIT ? LIMIT : x;
}
X
cat > "$was/web/main.js" <<'X'
import { clamp } from './lib/util.js';

function shout(s) {
    return s + '!';
}

function main() {
    if (clamp(12) > 3) {
        shout('很长 <b>');
    }
}
X
printf 'int area(int w, int h);\n' > "$was/c/shape.h"
printf '#include "shape.h"\n\nint area(int w, int h) {\n    return w * h;\n}\n' > "$was/c/shape.c"
printf '#include "shape.h"\n\nint main(void) {\n    return area(2, 3);\n}\n' > "$was/c/main.c"
printf '# Notes\n\nwhat it is\n' > "$was/README.md"
(cd "$was" && git init -q . && git add . && git -c user.name=t -c user.email=t@example.com -c commit.gpgsign=false commit -q -m one)
(cd "$was" && printf '\nmore\n' >> README.md && git -c user.name=t2 -c user.email=t2@example.com -c commit.gpgsign=false commit -q -a -m two)
# one line that is not in the last commit, one file that git doesn't know
printf '\nint twice(int x) {\n    return area(x, 2);\n}\n' >> "$was/c/shape.c"
echo 'new here' > "$was/fresh.txt"

# the program that serves leaves its number, so that a script can end it: what it is asked goes to it unchanged
cat > "$t/served" <<X
#!/bin/sh
echo \$\$ > "$t/server"
exec "$lopan" "\$@"
X
# ended as a crash would, by the number it left (here there is none, and nothing to end)
cat > "$t/end-server" <<X
#!/bin/sh
if [ "\${LOPAN_ASKS:-}" = serve ]; then # the one the window started itself: a child of the program this script is a child of
    app=\$\$
    while [ "\$app" -gt 1 ] && ! ps -o args= -p "\$app" | grep -q "^$app "; do app=\$(ps -o ppid= -p "\$app" | tr -d ' '); done
    ps -A -o pid= -o ppid= -o args= | awk -v app="\$app" '\$2 == app && / serve\$/ {print \$1}' | while read -r pid; do kill -9 "\$pid"; done
    exit 0
fi
[ -s "$t/server" ] || exit 0
kill -9 "\$(cat "$t/server")"
rm -f "$t/server"
X
chmod +x "$t/served" "$t/end-server"
printf 'remote.own env\nremote.own.lopan %s\n' "$t/served" > "$t/config/lopan/settings"

# WAY SCRIPT ...: what it prints, with the project as it is
open_as() {
    way=$1 script=$2; shift 2
    export XDG_STATE_HOME="$t/state.$way" XDG_CACHE_HOME="$t/cache.$way"
    case $way in
    asked)  LOPAN_ASKS=call "$app" "$p" --size 1300x860 --script "$script" "$@" ;;
    page)   LOPAN_ASKS=page "$app" "$p" --size 1300x860 --script "$script" "$@" ;;
    begun)  LOPAN_ASKS=serve "$app" "$p" --size 1300x860 --script "$script" "$@" ;;
    here)   LOPAN_ASKS=no "$app" "$p" --size 1300x860 --script "$script" "$@" ;;
    served) "$app" "$p" --with "$t/served" --size 1300x860 --script "$script" "$@" ;;
    far)    "$app" "own:$p" --size 1300x860 --script "$script" "$@" ;;
    esac 2>&1 || echo "it failed"
}

fresh() { rm -rf "$p" "$t/state.$1" "$t/cache.$1" "$t/server"; cp -a "$was" "$p"; }

# WAY: what is left of a run, for comparing: what it said, the page, the files
#   the page is the project's own here, and the window's state elsewhere; a page says when it was made, and of what
left_by() {
    page=$(ls "$p/map.html" "$t/state.$1"/lopan/remote/*/map.html 2>/dev/null | head -1)
    [ -z "$page" ] || { echo "== the page"; cat "$page"; }
    rm -f "$p/map.html"
    echo "== the files"
    (cd "$p" && find . -name .git -prune -o -type f -print | LC_ALL=C sort | while read -r f; do echo "= $f"; cat "$f"; done)
}

# what is another in each run, or says which way it is: how long a look took, the folder a page is written to, how
# many texts the window has kept (here it reads them anew, with a file's hash the same)
even() {
    sed -e "s#$t/state\.[a-z]*/lopan/remote/[^/ ]*/#$p/#g" -e "s#own:$p#$p#g" \
        -e 's/in [0-9.]* m*s /in N ms /' -e '/^texts_carried /d' -e '/^shown_toast /d'
}

# SCRIPT: it is run in each way; what they gave is in $t/said.WAY
run() {
    for way in here asked page begun served far; do
        fresh $way
        open_as $way "$1" > "$t/raw"
        left_by $way >> "$t/raw"
        even < "$t/raw" > "$t/said.$way"
    done
}

first_difference() { diff "$t/said.here" "$t/said.$1" | grep '^[<>]' | cut -c1-140 | head -4 | tr '\n' '|'; }

# NAME [WHAT]: as they are in $t/said.*, each way is as it is here; WHAT is a pattern that has to be there, so that no
# two that did nothing are taken for the same
same() {
    for way in asked page begun served far; do is_same "$way" "$1" "${2-}"; done
}
is_same() {
    if [ -n "$3" ] && ! grep -qE "$3" "$t/said.here"; then
        fail "both ways: $2: here it is not what it should be ($(grep -v '^=' "$t/said.here" | head -3 | cut -c1-120 | tr '\n' '|'))"
    elif cmp -s "$t/said.here" "$t/said.$1"; then
        ok "both ways: $2, $1"
    else
        fail "both ways: $2, $1 (differs: $(first_difference "$1"))"
    fi
}
# N WAYS NAME
known() {
    for way in $2; do
        if cmp -s "$t/said.here" "$t/said.$way"; then
            fail "both ways: $3, $way, is the same now: make it a \`same\` (it was for commit $1 of the split)"
        else
            ok "both ways: $3, $way: not the same yet, for commit $1 (differs: $(first_difference "$way"))"
        fi
    done
}

# ---- what is the same ----

run "fit; type x; goto c/shape.c#area; wait 1; state; print"
same "a map, its places, texts, colours and what changed since the last commit" '^    return w \* h;'

run "search clamp; wait 1; state; key enter; print; related; way; goto web/lib/util.js#clamp; type j; print; state"
same "the search, the uses of a name and the way to them" '^web/lib/util.js#clamp$'

run "goto web/main.js#main; type g; type b; wait 1; goto web/main.js#main.@if_statement; print; state; type g; type d; wait 1; goto web/main.js#main; print; state; grains"
same "another grain and back" '^web/main.js#main.@if_statement$'

run "sh cp $was/README.md $p/more.md; refresh; goto more.md; print; sh rm $p/c/main.c; refresh; goto c/main.c; print; type x; state"
same "files that come and go on the disk" '^more.md$'

run "goto web/lib/util.js#clamp; type s; pins; print; close; open $p; goto web/main.js; state"
same "a pin, and the project closed and opened again" '^1$'

run "wait 1; layer churn; wait 1; refresh; wait 1; goto README.md; state; value churn; layer churn; layer steps; wait 1; refresh; wait 1; state"
same "a layer that reads git, one that reads the lines" '^layer_range '

run "wait 1; type G; wait 1; type l; wait 2; refresh; goto c/shape.c; state; type x"
same "groups and labels" '^selected c/shape.c$'

# ---- changing it ----

run "goto web/lib/util.js#clamp; key f2; type X; key enter; wait 1; print; state"
same "a rename in every file that has the name" '^import \{ clampX \}'

run "goto web/lib/util.js#clamp; key f2; type X; key enter; wait 1; goto c/main.c; key delete; wait 1; state; type u; wait 1; type u; wait 1; state"
same "a rename and a removal, both undone" '^toast undone'
run "goto README.md; key f2; type X; key enter; wait 1; sh chmod 600 $p/README.mdX; type u; wait 1; sh sh -c 'ls -l $p/README.md | cut -c1-10'; state"
same "a file renamed, closed to others, and the rename undone" '^-rw-------'
for way in here asked page begun served far; do
    fresh $way
    open_as $way "goto web/lib/util.js#clamp; key f2; type X; key enter; wait 1; goto c/main.c; key delete; wait 1; type u; wait 1; type u; wait 1" > /dev/null
    diff -r -x .git "$was" "$p" > "$t/not-back" && ok "both ways: undone, every byte is back, $way" ||
        fail "both ways: undone, every byte is back, $way (not: $(head -c 300 "$t/not-back" | tr '\n' '|'))"
done

at() { sed -n 's/^sel_at //p' "$t/raw" | tail -1; }
fresh here
open_as here "goto .; fit; wait 1; pick c/shape.c#twice; state" > "$t/raw"; from=$(at)
open_as here "goto .; fit; wait 1; pick c/main.c; state" > "$t/raw"; into=$(at)
run "goto .; fit; wait 1; click $from; type m; drag $from $into; wait 1; state"
same "a function moved to another file by hand" '^selected c/main.c#twice$'

run "goto c/shape.c#area; sh cp $was/c/main.c $p/c/shape.c; key delete; wait 1; state"
same "an edit of what another program has changed meanwhile" '^toast '

run "goto web; type n; type fresh.js; key enter; wait 1; print; type x"
same "a new file" '^web/fresh.js$'

# ---- the program that serves ends ----

for way in begun served far; do
    # nothing can be done until it is started again: said, and the file stays
    fresh $way
    open_as $way "sh $t/end-server; goto c/main.c; key delete; wait 1; state" > "$t/raw"
    if grep -q '^toast the connection' "$t/raw" && grep -q '^trouble .*F5' "$t/raw" && diff -r -x .git "$was" "$p" > /dev/null; then
        ok "both ways: an edit when the program that serves has ended is refused in words, $way"
    else
        fail "both ways: an edit when the program that serves has ended is refused in words, $way (got: $(grep '^toast\|^trouble' "$t/raw" | tr '\n' '|'))"
    fi
    # and F5 starts it again, the map that was there and all that can be done with it
    fresh $way
    open_as $way "sh $t/end-server; refresh; key f5; wait 1; goto c/main.c; key delete; wait 1; state; type u; wait 1; state" > "$t/raw"
    if grep -q '^toast remove done' "$t/raw" && grep -q '^toast undone' "$t/raw" && ! grep -q '^trouble' "$t/raw" && diff -r -x .git "$was" "$p" > /dev/null; then
        ok "both ways: ... and is done and undone once F5 has started it again, $way"
    else
        fail "both ways: ... and is done and undone once F5 has started it again, $way (got: $(grep '^toast\|^trouble' "$t/raw" | tr '\n' '|'))"
    fi
done

# what was done before it ended is undone and done again after; what another program wrote meanwhile is not written over;
# and an edit that got no answer is none that u would undo
ended="refresh; wait 1; key f5; wait 1"
run "goto web/lib/util.js#LIMIT; key delete; wait 1; sh $t/end-server; $ended; type u; wait 1; print"
same "an edit undone after what served it has ended" '^export const LIMIT'
run "goto web/lib/util.js#LIMIT; key delete; wait 1; type u; wait 1; sh $t/end-server; $ended; key ctrl+y; wait 1; goto c/main.c; print"
same "... and one undone before is done again" '^c/main.c$'
for way in begun served far; do
    fresh $way
    open_as $way "goto web/lib/util.js#LIMIT; key delete; wait 1; sh $t/end-server; sh cp $was/README.md $p/web/lib/util.js; $ended; type u; wait 1; state" > "$t/raw"
    if grep -q '^toast web/lib/util.js was changed by something else since' "$t/raw" && cmp -s "$was/README.md" "$p/web/lib/util.js"; then
        ok "both ways: ... and refused where the file was written since, $way"
    else
        fail "both ways: ... and refused where the file was written since, $way (got: $(grep '^toast' "$t/raw" | tr '\n' '|'))"
    fi
    fresh $way
    open_as $way "sh $t/end-server; goto c/main.c; key delete; wait 1; $ended; type u; wait 1; state" > "$t/raw"
    if grep -q '^toast nothing to undo' "$t/raw" && diff -r -x .git "$was" "$p" > /dev/null; then
        ok "both ways: an edit that got no answer is none to undo, $way"
    else
        fail "both ways: an edit that got no answer is none to undo, $way (got: $(grep '^toast' "$t/raw" | tr '\n' '|'))"
    fi
    fresh $way # the one before it still is
    open_as $way "goto web/lib/util.js#clamp; key f2; type X; key enter; wait 1; sh $t/end-server; goto c/main.c; key delete; wait 1; $ended; type u; wait 1; state" > "$t/raw"
    if grep -q '^toast undone' "$t/raw" && diff -r -x .git "$was" "$p" > /dev/null; then
        ok "both ways: ... but the one before it is, $way"
    else
        fail "both ways: ... but the one before it is, $way (got: $(grep '^toast' "$t/raw" | tr '\n' '|'))"
    fi
done

# ---- what is not the same yet ----

# (F5 starts what serves again, so here, where nothing has ended, it only looks anew)
run "goto web/lib/util.js#LIMIT; sh $t/end-server; refresh; wait 1; key f5; wait 1; print"
same "what was selected, after what served it has ended"
run "goto web; type n; type fresh.js; key enter; wait 1; state"
# (nothing draws the text of an empty file, so where it has to be asked for `state` is the first to want it, and is too early)
for way in here asked page begun served far; do sed -i.bak '/^hunks [01]$/d' "$t/said.$way"; done
same "a new file is marked as changed before the next look" "^sel_change plain$"
run "goto web/main.js#main; type g; type b; wait 1; goto web/main.js#main.@if_statement; type g; type f; wait 1; state"
# (deliberate: on its connection a project keeps the view it had, opened again it is fitted; the way `here` is what goes)
known 10 "asked page begun served far" "the view stays at a grain that hasn't got what was selected"

mkdir "$was/.lopan"
printf 'size tint "Lines." low="short" high="long" .lopan/size.sh\n' > "$was/.lopan/layers"
printf '#!/bin/sh\nprintf "a\\tc/main.c\\tsize\\t5\\na\\tREADME.md\\tsize\\t9\\n"\n' > "$was/.lopan/size.sh"
chmod +x "$was/.lopan/size.sh"
run "wait 1; layer size; wait 1; refresh; wait 1; goto README.md; value size; state"
# (here the window sees its own .lopan/layout come and says so; on another machine it writes none there)
for way in here asked page begun served; do sed -i.bak '/^refusal 0$/d; /^toast updated in /d' "$t/said.$way"; done
for way in asked page begun served; do is_same $way "a layer of the project's own" "^layer_range "; done
rm -r "$was/.lopan"

# The rest is only of a project on this machine that is served: one on another keeps its own places and messages, and
# says itself with what its files are opened.
run "sh \"$lopan\" tell $p --from tester --focus web/lib/util.js#clamp look; wait 1; refresh; state"
for way in asked page begun served; do is_same $way "what an agent says arrives" "^toast tester: "; done
printf 'editor true\n' >> "$t/config/lopan/settings"
run "goto c/main.c#main; type e; wait 1; state"
for way in asked page begun served; do is_same $way "e opens the file in the reader's editor" "^selected c/main.c#main$"; done

# the places that were kept for a project when it was opened here: thirty files more, and it still looks as it did
mkdir "$was/.lopan"
fresh here
open_as here "fit; wait 1" > /dev/null
cp "$p/.lopan/layout" "$was/.lopan/layout"
mkdir "$was/aa"
for k in $(seq 30); do cp "$was/c/shape.c" "$was/aa/f$k.c"; done
run "goto c/main.c; wait 1; state"
for way in asked page begun served; do is_same $way "the places kept for a project" "^sel_box "; done
kept=$(sed -n 's/^sel_box //p' "$t/said.here")
rm "$was/.lopan/layout"
fresh here
open_as here "goto c/main.c; wait 1; state" > "$t/raw"
[ "$kept" != "$(sed -n 's/^sel_box //p' "$t/raw")" ] || fail "both ways: the places kept are no others than new ones ($kept): this shows nothing"

[ "$fails" = 0 ]
