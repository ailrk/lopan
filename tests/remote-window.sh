#!/bin/sh
# remote-window.sh APP: the other half of the remote protocol (docs/remote.md):
# what the window asks of a source, question by question. The source is
# tests/test-source.c with a map made up here, one way after another; the window
# runs a fixed script against it, and each question it asked is printed,
# with what came with it. tests/golden.sh keeps the result
# (remote-window.txt) and compares it: a round trip more shows as a change.
set -eu
LC_ALL=C
export LC_ALL
app=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config"
mkdir -p "$t/config/lopan"
made=$t/test-source
${CC:-cc} -std=c11 -O1 -o "$made" "$here/test-source.c"

# two boxes in one, the second as far to the right as there were changes; and what else there is, | for a tab
boxes() { # HOW MANY CHANGES, FROM WHERE THE INNER BOXES ARE PLACED (x y), MORE RECORDS
    printf 'n|.||dir|h0|0|0|made-up\nn|d|.|dir|h1|0|0|d\nn|d/a.txt|d|file|h2|1|2|a.txt\nn|d/b.txt|d|file|h3|1|1|b.txt\n'
    printf 'b|.|0|0|100|60|8|0|0\nb|d|4|10|90|46|6|0|0\nb|d/a.txt|%s|%s|24|6|0|1|20\nb|d/b.txt|%s|%s|24|4|0|1|20\n' $((8 - $2)) $((20 - $3)) $((40 + $1 - $2)) $((20 - $3))
    printf 't|d/a.txt|one line\\nanother line\\n||\nt|d/b.txt|one line\\nanother line\\n||\n'
    printf "$4"
}
seen='n|d/v.txt|d|file|h4|1|1|v.txt\nb|d/v.txt|8|40|24|4|0|1|20\nt|d/v.txt|one line\\nanother line\\n||\n'
at() { printf 'n|d/at-%s.txt|d|file|h5|1|1|at-%s.txt\nb|d/at-%s.txt|40|40|24|4|0|1|20\nt|d/at-%s.txt|one line\\n||\n' "$1" "$1" "$1" "$1"; }

# one way: its name, the words for the source, the window's script (in it `look`: a refresh, the map changed by then), and what
# the map has besides, at first and from the first look on
way() {
    name=$1 words=$2 script=$3 first=${4:-} then=${5:-}
    x=0 y=0
    case "$words" in *boxes-relative*) x=4 y=10 ;; esac
    for n in 0 1 2; do
        boxes $n $x $y "$first" | tr '|' '\t' > "$t/map.$n"
        first=$then
    done
    cp "$t/map.0" "$t/map"; : > "$t/map.asked"
    steps=$(echo "$script" | sed "s#look#sh cp $t/map.1 $t/map; refresh#; s#look#sh cp $t/map.2 $t/map; refresh#")
    # (its words have no spaces in them)
    "$app" "$t/map" --with "$made" --size 1200x800 --script "$steps" -- $words > /dev/null 2>&1 || true
    printf '== %s (%s): %s\n' "$name" "$words" "$script"
    if [ -s "$t/map.asked" ]; then sed "s#$t/map#MAP#" "$t/map.asked" | tr '\t|' '  '; else echo "(nothing asked)"; fi
    printf '\n'
}

view="fit; look; goto d/v.txt; look"
way plain "whole" "fit; look; goto d/b.txt; zoom 8; wait 1"
way relative "whole flags=boxes-relative" "fit; look"
way view "whole" "$view" "" "$seen"
way says "whole" "look; look" "" 'say|d/a.txt|hello\n'
way view-says "whole" "$view" "" "${seen}say|d/a.txt|hello\n"
way delta "" "$view" "" "$seen"
way shown "" "$view" "" "${seen}node|d/v.txt|shown\n"
way push "push" "fit; look; goto d/v.txt; wait 1; zoom 8; wait 1" "" "${seen}node|d/v.txt|shown\n"
way no-push "" "fit; look; goto d/v.txt; wait 1; zoom 8; wait 1" "" "${seen}node|d/v.txt|shown\n"
boxes 0 0 0 "$(at beta | sed 's/\\/\\\\/g')\n" | tr '|' '\t' > "$t/map.beta"
way grains "whole grains=alpha,beta" "goto d/at-alpha.txt; type g; type 2; goto d/at-beta.txt" "$(at alpha | sed 's/\\/\\\\/g')\n"
