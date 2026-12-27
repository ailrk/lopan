#!/bin/sh
# editor-opens.sh APP SOURCE: the editor opened on any system lopan is built on, without a screen: a page is read,
# turned, searched, looked through as a whole, and a value on it changed and taken back. SOURCE is tests/tiny-source.c,
# built. What the editor does is tested in run.sh, which doesn't run on Windows; this says that it works there at all.
# WINE=wine tries the Windows programs without a Windows.
set -eu
app=$1 source=$2
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config" LOPAN_SETTINGS="$t/settings"
bad=0
export LC_ALL=C
opens() { # WHAT, SCRIPT, WANT: the tab, the page, the cursor, its note, what was found, and the note at the foot, in the last state
    ${WINE:-} "$app" tiny --with "$source" --size 1300x860 --script "goto list; type o; wait 1; $2; wait 1; state" > "$t/said" 2> "$t/err" || true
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
