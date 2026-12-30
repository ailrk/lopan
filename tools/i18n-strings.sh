#!/bin/sh
# Every text of lopan's window that a translation can give (lang/i18n/*.txt):
# what is in TR("..."), TRF("...") and menu_add(..., "..."), the keys and
# the menu of grains, settings, the stages of slow work, and what the layers
# that come with lopan and lopan-code say (lang/layers). One a line, as the file wants it.
#   tools/i18n-strings.sh               all of them
#   tools/i18n-strings.sh lang/i18n/zh.txt   those the file has no translation for
set -eu
cd "$(dirname "$0")/.."
theirs=${LOPAN_CODE:-dist/lopan-code-src} # lopan-code's sources
sh tools/lopan-code.sh "$theirs" >&2
all() {
    src="src/view*.c src/app*.c"
    # C strings, in the calls that say they are words of the window
    grep -ohE '(TRF?|menu_add\(v, Act_[A-Za-z]+,( [^"]*\?)?) *\(? *"([^"\\]|\\.)*"( *: *"([^"\\]|\\.)*")?' $src \
        | grep -oE '"([^"\\]|\\.)*"' | sed 's/^"//; s/"$//'
    # the help: every second string of help_lines; the grains: every 2nd and 3rd of rows[]
    sed -n '/help_lines\[\] = {/,/^};/p' src/view_panels.c | grep -oE '"([^"\\]|\\.)*", "([^"\\]|\\.)*"' | sed -E 's/^"([^"\\]|\\.)*", "//; s/"$//'
    sed -n '/char const \*rows\[\] = {/,/};/p' src/view_menu.c | grep -oE '"([^"\\]|\\.)*"' | sed 's/"//g' | awk 'NR % 3 != 1'
    # settings: their names and the words they take; the stages of slow work
    printf '%s\n' 'drag  ·  wheel' click 'click a line' double-click 'right click' 'Shift+click'
    printf '%s\n' language theme grain follow agents lines left minimap scale editor cache state \
        system light dark file interface def block line on off move show full cut wrap select pan big small
    # what can be done to a place, as it is said when it is done (op_done)
    printf '%s\n' move remove rename
    # what a place is: what lopan makes itself, and what the languages report (lopan-code's lang/*.scm)
    printf '%s\n' dir file group text
    grep -ohE '@def\.[a-z]+' "$theirs"/lang/*.scm | sed 's/^@def\.//' | sort -u
    grep -ohE 'busy_stage\((a|tab), "[^"]*"\)' src/*.c | sed -E 's/.*"(.*)".*/\1/'
    # the layers: names, what each is, the words at its two ends
    grep -hvE '^(#|$)' "$theirs/lang/layers" lang/layers | awk '{print $1}'
    grep -hvE '^(#|$)' "$theirs/lang/layers" lang/layers | grep -oE '"[^"]*"' | sed 's/"//g'
    # the kinds of lines
    printf '%s\n' calls uses declares imports "changed together"
}
# C escapes made the text they stand for (\xc2\xb7 is ·), duplicates once.
# printf %b is only sure to know octal (\0302), so \xHH is made that first:
# the sh of some systems (dash) leaves \x as it is.
octal() {
    awk '{
        out = ""; s = $0
        while (match(s, /\\x[0-9a-fA-F][0-9a-fA-F]/)) {
            h = tolower(substr(s, RSTART + 2, 2))
            n = (index("0123456789abcdef", substr(h, 1, 1)) - 1) * 16 + index("0123456789abcdef", substr(h, 2, 1)) - 1
            out = out substr(s, 1, RSTART - 1) sprintf("\\0%03o", n)
            s = substr(s, RSTART + RLENGTH)
        }
        print out s
    }'
}
all | octal | while IFS= read -r s; do printf '%b\n' "$s"; done | awk '{ t = $0; gsub(/%(\.\*s|llu|\.0f|[sudg])/, "", t) } t ~ /[[:alpha:]]/ && !seen[$0]++' > "${TMPDIR:-/tmp}/lopan-i18n.$$"
if [ $# -ge 1 ]; then
    cut -f1 "$1" | grep -v '^#' | sort -u > "${TMPDIR:-/tmp}/lopan-i18n-have.$$"
    grep -vxF -f "${TMPDIR:-/tmp}/lopan-i18n-have.$$" "${TMPDIR:-/tmp}/lopan-i18n.$$" || true
    rm -f "${TMPDIR:-/tmp}/lopan-i18n-have.$$"
else
    cat "${TMPDIR:-/tmp}/lopan-i18n.$$"
fi
rm -f "${TMPDIR:-/tmp}/lopan-i18n.$$"
