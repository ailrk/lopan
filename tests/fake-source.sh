#!/bin/sh
# fake-source.sh serve: a source on the other end of the remote protocol
# (docs/remote.md) that is not lopan: it places every box itself
# (layout-given), as a plugin like heappopotamus does. tests/run.sh opens
# it through `remote.fake` and checks the window keeps those boxes.
#
# Each refresh moves box b.txt one unit right: the window must follow the
# source, not keep a layout of its own.
#
# FAKE_RELATIVE=1: its boxes are relative to their parent (boxes-relative),
# the same places as without it. FAKE_VIEW=1: it wants to be told what the
# window shows (wants-view); once it is, it has a node more, d/v.txt, and
# says so (it answers the view with 1). FAKE_GRAINS=1: it has grains of
# its own, alpha and beta, and changes grain on its connection (a node
# d/at-GRAIN.txt says which). FAKE_SAY=1: it has a thing to say, once.
# FAKE_LOG=FILE: each question is a line there, its word and what came with
# it (how many connections there were: the lines `open`).
# FAKE_PUSH=1: the delta that brings d/v.txt in sends its text too (a t record).
# FAKE_FILE=1: it answers file (text, colours and changes at once).
# FAKE_ONE=1: a look is one question (one-look): the view comes with refresh,
# and what it has to say after the refresh answer.
# FAKE_DELTA=1: it answers index-delta; what the view brings into sight comes
# in a delta, as `node`, or with FAKE_SHOWN=1 as `shown` (no change, only seen).
LC_ALL=C
export LC_ALL
tab=$(printf '\t')
moved=0
tmpbody=$(mktemp)
trap 'rm -f "$tmpbody"' EXIT
viewed=0
grain=alpha
said=0
version=0
sent_view=0
flags="layout-given no-frontends"
[ "${FAKE_RELATIVE:-}" = 1 ] && flags="$flags boxes-relative"
[ "${FAKE_VIEW:-}" = 1 ] && flags="$flags wants-view"
[ "${FAKE_SAY:-}" = 1 ] && flags="$flags says"
[ "${FAKE_ONE:-}" = 1 ] && flags="$flags one-look"
grains=""
[ "${FAKE_GRAINS:-}" = 1 ] && grains="alpha beta"

answer() {
    n=$(printf '%s' "$2" | wc -c)
    printf '%s\t%d\n%s' "$1" $((n)) "$2"
}

index() {
    x=$((40 + moved))
    # d is at 4 10: a child's corner, relative to d's, is 4 and 10 less
    dx=0 dy=0
    [ "${FAKE_RELATIVE:-}" = 1 ] && dx=4 dy=10
    printf 'lopan\t1\n'
    printf 'n\t.\t\tdir\th0\t0\t0\tfake\n'
    printf 'n\td\t.\tdir\th1\t0\t0\td\n'
    printf 'n\td/a.txt\td\tfile\th2\t1\t2\ta.txt\n'
    printf 'n\td/b.txt\td\tfile\th3\t1\t1\tb.txt\n'
    printf 'b\t.\t0.00\t0.00\t100.00\t60.00\t8.00\t0\t0\n'
    printf 'b\td\t4.00\t10.00\t90.00\t46.00\t6.00\t0\t0\n'
    printf 'b\td/a.txt\t%d.00\t%d.00\t24.00\t6.00\t0.00\t1\t20\n' $((8 - dx)) $((20 - dy))
    printf 'b\td/b.txt\t%d.00\t%d.00\t24.00\t4.00\t0.00\t1\t20\n' $((x - dx)) $((20 - dy))
    if [ -n "$grains" ]; then
        printf 'n\td/at-%s.txt\td\tfile\th5\t1\t1\tat-%s.txt\n' "$grain" "$grain"
        printf 'b\td/at-%s.txt\t%d.00\t%d.00\t24.00\t4.00\t0.00\t1\t20\n' "$grain" $((40 - dx)) $((40 - dy))
    fi
    if [ "$viewed" = 1 ]; then
        printf 'n\td/v.txt\td\tfile\th4\t1\t1\tv.txt\n'
        printf 'b\td/v.txt\t%d.00\t%d.00\t24.00\t4.00\t0.00\t1\t20\n' $((8 - dx)) $((40 - dy))
    fi
}

while IFS= read -r head; do
    word=${head%%"$tab"*}
    size=${head#*"$tab"}
    : > "$tmpbody"
    [ "$size" -gt 0 ] 2>/dev/null && dd bs=1 count="$size" 2>/dev/null > "$tmpbody"
    [ -n "${FAKE_LOG:-}" ] && printf '%s %s\n' "$word" "$(head -c 200 "$tmpbody" | tr '\t\n' '  ')" >> "$FAKE_LOG"
    case "$word" in
        open)
            answer ok "/fake${tab}fake${tab}1${tab}0${tab}${tab}$flags${tab}$grains" ;;
        grain)
            if [ -n "$grains" ]; then
                grain=$(cat "$tmpbody"); answer ok ""
            else
                answer no "no grains here"
            fi ;;
        news)
            if [ "$said" = 0 ]; then said=1; answer ok "say${tab}d/a.txt${tab}hello from the fake
"; else answer ok ""; fi ;;
        refresh) # one-look: the view with it, what it has to say after the answer
            moved=$((moved + 1))
            [ -s "$tmpbody" ] && viewed=1
            news=""
            if [ "${FAKE_SAY:-}" = 1 ] && [ "$said" = 0 ]; then said=1; news="
say${tab}d/a.txt${tab}hello from the fake"; fi
            if [ "${FAKE_ONE:-}" = 1 ]; then answer ok "1${tab}0${tab}0$news"; else answer ok "1${tab}0${tab}0"; fi ;;
        view) if [ "$viewed" = 0 ]; then viewed=1; answer ok "1"; else answer ok "0"; fi ;;
        index) answer ok "$(index)
" ;;
        changed) answer ok "1" ;;
        text) answer ok "one line
another line
" ;;
        file) # FAKE_FILE=1: the text, its colours and its changes in one answer (none of either)
            if [ "${FAKE_FILE:-}" = 1 ]; then answer ok "22 0 0
one line
another line
"; else answer ok ""; fi ;;
        index-delta)
            if [ "${FAKE_DELTA:-}" != 1 ]; then
                answer ok ""
            elif [ "$version" = 0 ] || [ "$(cat "$tmpbody")" != "$version" ]; then
                version=$((version + 1)); sent_view=$viewed
                answer ok "full $version
$(index)
"
            elif [ "$viewed" = 1 ] && [ "$sent_view" = 0 ]; then
                mark=node; [ "${FAKE_SHOWN:-}" = 1 ] && mark=shown
                from=$version; version=$((version + 1)); sent_view=1
                pushed=""
                [ "${FAKE_PUSH:-}" = 1 ] && pushed="t${tab}d/v.txt${tab}pushed text\\n${tab}1\\t1\\t6\\t4\\n${tab}
"
                answer ok "delta $from $version
$mark${tab}d/v.txt
n${tab}d/v.txt${tab}d${tab}file${tab}h4${tab}1${tab}1${tab}v.txt
b${tab}d/v.txt${tab}8.00${tab}40.00${tab}24.00${tab}4.00${tab}0.00${tab}1${tab}20
$pushed"
            else
                answer ok "delta $version $version
"
            fi ;;
        quit) exit 0 ;;
        *) answer ok "" ;;
    esac
done
