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
# says so (it answers the view with 1).
LC_ALL=C
export LC_ALL
tab=$(printf '\t')
moved=0
viewed=0
flags="layout-given no-frontends"
[ "${FAKE_RELATIVE:-}" = 1 ] && flags="$flags boxes-relative"
[ "${FAKE_VIEW:-}" = 1 ] && flags="$flags wants-view"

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
    if [ "$viewed" = 1 ]; then
        printf 'n\td/v.txt\td\tfile\th4\t1\t1\tv.txt\n'
        printf 'b\td/v.txt\t%d.00\t%d.00\t24.00\t4.00\t0.00\t1\t20\n' $((8 - dx)) $((40 - dy))
    fi
}

while IFS= read -r head; do
    word=${head%%"$tab"*}
    size=${head#*"$tab"}
    [ "$size" -gt 0 ] 2>/dev/null && dd bs=1 count="$size" 2>/dev/null >/dev/null
    case "$word" in
        open) answer ok "/fake${tab}fake${tab}1${tab}0${tab}${tab}$flags" ;;
        view) if [ "$viewed" = 0 ]; then viewed=1; answer ok "1"; else answer ok "0"; fi ;;
        index) answer ok "$(index)
" ;;
        refresh) moved=$((moved + 1)); answer ok "1${tab}0${tab}0" ;;
        changed) answer ok "1" ;;
        text) answer ok "one line
another line
" ;;
        quit) exit 0 ;;
        *) answer ok "" ;;
    esac
done
