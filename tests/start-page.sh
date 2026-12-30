#!/bin/sh
# start-page.sh APP SOURCE: what the installed programs could open, on the page of a new tab (src/app_start.c), without a screen.
# SOURCE is tests/test-source.c, built; the programs are small scripts around it, each with an answer of its own. What an
# answer may say is tested in tests/places.c.
set -eu
app=$1
source=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
app=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
t=$(cd "$(mktemp -d)" && pwd -P)
trap 'rm -rf "$t"' EXIT
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config" LOPAN_SETTINGS="$t/settings"
export LC_ALL=C
unset LANG LC_MESSAGES 2> /dev/null || true
mkdir -p "$t/state/lopan" "$t/here"
bad=0
same() { # WHAT GOT WANT
    if [ -n "$2" ] && [ "$2" = "$3" ]; then
        echo "ok    start page: $1"
    else
        echo "FAIL  start page: $1 (got: $2; want: $3; said: $(head -c 300 "$t/err" 2> /dev/null))"
        bad=1
    fi
}
program() { # NAME [LATE]: a program that answers with NAME.list
    printf '#!/bin/sh\nexport TEST_SOURCE_PLACES=%s/%s.list TEST_SOURCE_LATE=%s\nexec %s "$@"\n' "$t" "$1" "${2:-0}" "$source" > "$t/$1"
    chmod +x "$t/$1"
    : > "$t/$1.list.asked"
}
page() { "$app" "$t/first" --with "$source" --size "${size:-1300x860}" --script "close; $1" > "$t/said" 2> "$t/err" || true; }
printf 'n\t.\t\tdir\th0\t0\t0\tshop\nn\ta\t.\tbox\th1\t0\t0\ta\n' > "$t/map"
cp "$t/map" "$t/first"
: > "$t/map.asked"
program slow 150
program quick
program quiet
: > "$t/quiet.list"
printf 'slow one\t\t\t%s/map\n' "$t" > "$t/slow.list"
printf 'shop\tup for 3 h\tattaches\t%s/map\tflags=\t--two words\nnew\t\tstarts\t/bin/new\n' "$t" > "$t/quick.list"
printf '%s/here\n--with=%s/slow\t/x\n--with=%s/quiet\t/x\n--with=%s/quick\t/x\n' "$t" "$t" "$t" "$t" > "$t/state/lopan/recent"

# the page doesn't wait; what stood there stays where it was, and who answers first stands first
page "start; turns 2; start"
sed "s#$t/##g; s#^[0-9]* [0-9]*  ##" "$t/said" | tr '\t' ' ' > "$t/plain"
same "the recent ones are there at once" "$(head -5 "$t/plain" | tr '\n' '|')" "recent|- here|- --with=slow /x|- --with=quiet /x|- --with=quick /x|"
same "and then a group for each that has something" "$(tail -n +11 "$t/plain" | tr '\n' '|')" \
    "from quick|shop: --with=quick map flags= --two words|new: --with=quick /bin/new|from slow|slow one: --with=slow map|"
same "nothing is moved by that but to the side, before anybody answers" "$(head -5 "$t/said" | cut -d' ' -f2 | tr '\n' ' ')" "$(sed -n 6,10p "$t/said" | cut -d' ' -f2 | tr '\n' ' ')"
same "it is asked once, as long as the page stands there" "$(grep -c places "$t/quick.list.asked")" 1

at() { sed -n "s#^\([0-9]*\) \([0-9]*\)  $1.*#\1 \2#p" "$t/said" | tail -1; } # where a row is
shop=$(at shop)
x=${shop% *} y=${shop#* }
page "turns 1; hand $x $y; turns 1; tabs"
same "a click opens, by the program that said it" "$(tr '\t' ' ' < "$t/said")" "* map flags= --two words"
same "with its arguments whole" "$(sed -n 's/^open\t//p' "$t/map.asked" | sed "s#$t/##" | tail -1)" "$(printf 'map\t\tflags=\t--two words')"
page "turns 1; hand $x $y down; hand $x $((y + 40)) move; hand $x $y move; hand $x $y up; turns 1; tabs; hand $x $y down; hand $x $y up; turns 1; tabs"
same "one that has moved the page doesn't, though it ends on the row" "$(tr '\n\t' '| ' < "$t/said")" "* -|* map flags= --two words|"
before=$(grep -c places "$t/quick.list.asked")
page "turns 1; hand $x $y; turns 1; close; turns 2; start"
same "the page comes up again, with its groups" "$(grep -c 'from ' "$t/said")" 2
same "and has asked again" "$(($(grep -c places "$t/quick.list.asked") - before))" 2

# a window that is low and narrow: the groups are under the rest, and all of it can be moved
size=600x300 page "turns 2; start"
same "narrow: they stand under each other" "$(cut -d' ' -f1 "$t/said" | sort -u | wc -l | tr -d ' ')" 1
last=$(at 'slow one')
size=600x300 page "turns 2; hand 20 290 down; hand 20 30 move; hand 20 30 up; start; hand 20 100 wheel; start"
moved=$(at 'slow one' | cut -d' ' -f2)
dragged=$(sed -n 's#^[0-9]* \([0-9]*\)  slow one.*#\1#p' "$t/said" | head -1)
same "low: the last row can be reached by moving the page, and the wheel moves it back" \
    "$((${last#* } > 300)) $((dragged < 300)) $((moved - dragged))" "1 1 60"

# a program given by a relative path is kept as one that is found from anywhere (a script's window writes no recent places)
(cd "$t" && "$app" "$t/map" --with ./quick --script "tabs whole" > "$t/said" 2> "$t/err") || true
same "a program given by a relative path is remembered by its whole one" "$(tr '\t' ' ' < "$t/said")" "* --with=$t/quick $t/map"

# A running program that was attached to is no place to come back to; what drew it is still asked. (This writes the recent ones.)
printf '%s/here\n' "$t" > "$t/state/lopan/recent"
printf -- '--with=%s/quick\n' "$t" >> "$t/state/lopan/recent"
page "turns 1; start"
same "a program alone in the list is no row, and is asked" "$(sed "s#$t/##g; s#^[0-9]* [0-9]*  ##" "$t/said" | grep -v '^new' | tr '\t\n' ' |')" \
    "recent|- here|from quick|shop: --with=quick map flags= --two words|"
printf '%s/here\n--with=%s/quick\t%s/first\n' "$t" "$t" "$t" > "$t/state/lopan/recent"
page "recent keep; turns 1; start"
shop=$(at shop)
page "recent keep; turns 1; hand ${shop% *} ${shop#* }; turns 1; tabs"
same "one attached to is opened" "$(tr '\t' ' ' < "$t/said")" "* map flags= --two words"
same "but not kept: only its program is, after the places" "$(sed "s#$t/##g" "$t/state/lopan/recent" | tr '\t\n' ' |')" \
    "here|--with=quick first|--with=quick|"
page "recent keep; open --with=$t/quick	$t/map; tabs"
same "opened by its place it is kept, and the program's line stays" "$(sed "s#$t/##g" "$t/state/lopan/recent" | tr '\t\n' ' |')" \
    "--with=quick map|here|--with=quick first|--with=quick|"
exit $bad
