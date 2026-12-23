#!/bin/sh
# fake-source.sh serve: a source on the other end of the remote protocol
# (docs/remote.md) that is not lopan: it places every box itself
# (layout-given), as a plugin like heappopotamus does. tests/run.sh opens
# it through `remote.fake` and checks the window keeps those boxes.
#
# Each refresh moves box b.txt one unit right: the window must follow the
# source, not keep a layout of its own.
LC_ALL=C
export LC_ALL
tab=$(printf '\t')
moved=0

answer() {
    n=$(printf '%s' "$2" | wc -c)
    printf '%s\t%d\n%s' "$1" $((n)) "$2"
}

index() {
    x=$((40 + moved))
    printf 'lopan\t1\n'
    printf 'n\t.\t\tdir\th0\t0\t0\tfake\n'
    printf 'n\td\t.\tdir\th1\t0\t0\td\n'
    printf 'n\td/a.txt\td\tfile\th2\t1\t2\ta.txt\n'
    printf 'n\td/b.txt\td\tfile\th3\t1\t1\tb.txt\n'
    printf 'b\t.\t0.00\t0.00\t100.00\t60.00\t8.00\t0\t0\n'
    printf 'b\td\t4.00\t10.00\t90.00\t46.00\t6.00\t0\t0\n'
    printf 'b\td/a.txt\t8.00\t20.00\t24.00\t6.00\t0.00\t1\t20\n'
    printf 'b\td/b.txt\t%d.00\t20.00\t24.00\t4.00\t0.00\t1\t20\n' "$x"
}

while IFS= read -r head; do
    word=${head%%"$tab"*}
    size=${head#*"$tab"}
    [ "$size" -gt 0 ] 2>/dev/null && dd bs=1 count="$size" 2>/dev/null >/dev/null
    case "$word" in
        open) answer ok "/fake${tab}fake${tab}1${tab}0${tab}${tab}layout-given no-frontends" ;;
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
