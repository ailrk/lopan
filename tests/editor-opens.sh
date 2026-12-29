#!/bin/sh
# editor-opens.sh APP SOURCE: the editor opened on any system lopan is built on, without a screen: a page is read,
# turned, searched, looked through as a whole, and a value on it changed and taken back. SOURCE is tests/test-source.c,
# built. What the editor does is tested in run.sh, which doesn't run on Windows; this says that it works there at all.
# WINE=wine tries the Windows programs without a Windows.
set -eu
app=$1 source=$2
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config" LOPAN_SETTINGS="$t/settings"
bad=0
export LC_ALL=C
# two boxes. `list` has a tab `rows` of two pages, a name and a number a line; the number can be changed. It has a panel, and all of it
# can be looked through
rows() { # FILE NUMBER: with that one in the first row
    page=1 text="" spans="" line=1
    {
        printf 'n\t.\t\tdir\th0\t0\t0\trows\nn\tlist\t.\tbox\th1\t0\t0\tlist\nn\tother\t.\tbox\th2\t0\t0\tother\n'
        printf 'a\tlist\ttabs\trows\\t2\\t\\tpanel find\n'
        printf 'b\t.\t0\t0\t100\t60\t6\t0\t0\nb\tlist\t4\t10\t40\t20\t0\t0\t0\nb\tother\t50\t10\t40\t20\t0\t0\t0\n'
        for row in 1 2 3 4 5 6; do
            number=$((10 + row)); [ $row != 1 ] || number=$2
            text="${text}row$row  $number\\n"
            spans="$spans$line\\t1\\t4\\t\\tn$row\\tits name\\n$line\\t7\\t2\\t3\\tv$row\\tit is $number\\t\\tv$row\\n"
            printf 't\tlist\tabout %s\\n\t\t\t1\trows\tpanel\t%s\n' n$row n$row v$row v$row
            line=$((line + 1))
            [ $line = 4 ] || continue
            printf 't\tlist\t%s\t%s\t\t%s\trows\n' "$text" "$spans" $page
            page=2 text="" spans="" line=1
        done
        printf 't\tlist\tthe numbers that are 16\\nrow6  16\\n\t2\\t1\\t4\\t\\tn6\\tits name\\n2\\t7\\t2\\t3\\tv6\\tit is 16\\t\\tv6\\n\t\t1\trows\tfind\t16\n'
    } > "$1"
}
rows "$t/map" 11
printf 'edit\twrite\\tv1\\t\\t77\t1\\twrite\\\\tv1\\\\t\\\\t11\\t\\t\tchanged\n' >> "$t/map"
printf 'edit\twrite\\tv1\\t\\t7\t0\\t\\ta number from 10 to 99\\t\n' >> "$t/map"
rows "$t/map.changed" 77 # what it is after the first of them; its undo leads back
printf 'edit\twrite\\tv1\\t\\t11\t1\\twrite\\\\tv1\\\\t\\\\t77\\t\\t\n' >> "$t/map.changed"
opens() { # WHAT, SCRIPT, WANT: the tab, the page, the cursor, its note, what was found, and the note at the foot, in the last state
    ${WINE:-} "$app" "$t/map" --with "$source" --size 1300x860 --script "goto list; type o; wait 1; $2; wait 1; state" > "$t/said" 2> "$t/err" || true
    got=$(tr -d '\r' < "$t/said" | sed -n 's/^editor_tab 1 [0-9]* /tab /p; s/^pager \([0-9]\)/page \1/p; s/^pager_cursor /at /p; s/^pager_note /note /p; s/^find_all /all /p; s/^toast /toast /p' | tr '\n' '|')
    if [ "$got" = "$3" ]; then
        echo "ok    editor: $1"
    else
        echo "FAIL  editor: $1 (got: $got; want: $3; said: $(head -c 400 "$t/err"))"
        bad=1
    fi
}
opens "a page is read" "wait 1" "tab rows|page 2 1|at 1 1|note its name|"
opens "turned" "key pagedown; wait 1; key down; key right" "tab rows|page 2 2|at 2 7|note it is 15|"
opens "searched" "type /; type 13" "tab rows|page 2 1|at 3 7|note it is 13|"
opens "and looked through as a whole" "type /; type 16; key enter" "tab rows|page 1 1|at 2 1|note its name|all 1 1 16|"
opens "a value is changed" "key right; type e; type 77; key enter" "toast write done  ·  u to undo|tab rows|page 2 1|at 1 7|note it is 77|"
opens "refused" "key right; type e; type 7; key enter" "toast a number from 10 to 99|tab rows|page 2 1|at 1 7|note it is 11|"
opens "and taken back" "key right; type e; type 77; key enter; wait 1; type u" "toast undone|tab rows|page 2 1|at 1 7|note it is 11|"
exit $bad
