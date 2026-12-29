#!/bin/sh
# remote-golden.sh LOPAN DIR [delta]: the remote protocol (docs/remote.md),
# as lopan serve speaks it about the project in DIR; with `delta`, the
# questions of index-delta (what changed since a version of the index). A fixed list of questions is
# sent; what comes back is decoded and printed, each question above its
# answer. tests/golden.sh keeps the result (remote.txt) and compares it.
#
# What differs from one run to the next is put a fixed way: the project's
# path is ROOT, what a refresh took is MS, lopan's version is VERSION. Each refresh says `all` in its
# flags (whether a system can watch files would otherwise show).
set -eu
LC_ALL=C # sizes are in bytes
export LC_ALL
lopan=$1
dir=$2
mode=${3:-}
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
tab=$(printf '\t')

# one question: WORD \t SIZE \n BODY
ask() {
    n=$(printf '%s' "$2" | wc -c)
    printf '%s\t%d\n%s' "$1" $((n)) "$2"
}

if [ "$mode" = delta ]; then
    {
        ask open ".${tab}"
        ask index-delta ""                           # nothing held: whole, version 1
        ask index-delta "1"                          # held, nothing changed: an empty delta
        ask edit "rename${tab}c/main.c#area${tab}${tab}surface"
        ask refresh "all
"                                                # every file looked at, the view as last said
        ask index-delta "1"                          # what the rename changed, version 2
        ask index-delta "9"                          # a version never sent: whole again
        ask files "c/main.c"                         # text, colours and changes at once
        ask index-delta "3${tab}900"                 # nothing changed: a delta, however little may come at once
        ask index-delta "${tab}900"                  # whole, in answers of some 900 bytes: the first part
        ask index-part "4"                           # and the second
        ask index-part "3"                           # not the index whose parts are asked for: refused
        ask grain "file"                             # another grain, on this connection
        ask index-part "4"                           # its parts went with the grain: refused
        ask index-delta "4"                          # another index: whole, version 1 of it
        ask quit ""
    } > "$t/asked"
else
{
    ask refresh ""                               # before open: refused
    ask hello "3"                                # which protocol it speaks, and who it is
    ask open ".${tab}"                           # the project here, grain as usual
    ask index-delta ""
    ask files "c/main.c
no/such/file.c
"                                                # a t record each; one not there, empty
    ask frobnicate ""                            # not a word it knows
    ask edit "rename${tab}c/main.c#area${tab}${tab}surface"
    ask refresh "all
0.00${tab}0.00${tab}100.00${tab}60.00${tab}8.0000${tab}${tab}150.0"   # flags, then a view: lopan has no use for the view
    ask files "c/main.c"                         # as the edit left it
    ask files "c/main.c${tab}2"                  # a page of it: lopan has none, an empty record with its K
    ask edit "remove${tab}no/such#thing"         # refused, and says why
    ask quit ""
} > "$t/asked"
fi

(cd "$dir" && "$lopan" serve < "$t/asked" > "$t/answered")

# each message of a stream into its own file: N.word and N.body
split_messages() {
    awk -v out="$2" '
    BEGIN { need = -1; n = 0 }
    {
        buf = buf $0 "\n"
        for (;;) {
            if (need < 0) {
                i = index(buf, "\n")
                if (!i) break
                if (i == 1) { buf = substr(buf, 2); continue } # the newline awk adds at the end: no header is empty
                split(substr(buf, 1, i - 1), h, "\t")
                buf = substr(buf, i + 1)
                word = h[1]; need = h[2] + 0
                continue
            }
            if (length(buf) < need) break
            n++
            printf "%s", word > (out "/" n ".word")
            printf "%s", substr(buf, 1, need) > (out "/" n ".body")
            close(out "/" n ".word"); close(out "/" n ".body")
            buf = substr(buf, need + 1)
            need = -1
        }
    }
    END {
        # the stream ends where a message does (awk added a newline after the last line)
        if (need >= 0 || (buf != "" && buf != "\n")) { print "remote-golden: a message is cut short" > "/dev/stderr"; exit 1 }
        print n
    }' "$1"
}
mkdir "$t/q" "$t/a"
questions=$(split_messages "$t/asked" "$t/q")
answers=$(split_messages "$t/answered" "$t/a")
echo "$questions questions, $answers answers"

# the project's path as lopan gives it (its answer to open, the first field):
# not the shell's, which differs where paths do (MSYS2: /tmp/x is D:/.../tmp/x)
root=""
i=1
while [ "$i" -le "$questions" ]; do
    if [ "$(cat "$t/q/$i.word")" = open ] && [ "$(cat "$t/a/$i.word" 2>/dev/null)" = ok ]; then
        root=$(cut -f1 "$t/a/$i.body" | head -1)
        break
    fi
    i=$((i + 1))
done

i=1
while [ "$i" -le "$questions" ]; do
    printf '>> %s' "$(cat "$t/q/$i.word")"
    [ -s "$t/q/$i.body" ] && printf ' %s' "$(cat "$t/q/$i.body")"
    printf '\n'
    if [ -f "$t/a/$i.word" ]; then
        printf '<< %s\n' "$(cat "$t/a/$i.word")"
        # the project's path; and what a refresh took (CHANGED MS PARSED)
        if [ "$(cat "$t/q/$i.word")" = hello ]; then # who answers: lopan and its version, which changes
            sed -e 's/lopan-code [0-9][^ ]*/lopan-code VERSION/' "$t/a/$i.body"
        elif [ "$(cat "$t/q/$i.word")" = refresh ]; then
            sed -e 's/^\([01]\)'"$tab"'[0-9][0-9]*'"$tab"'/\1'"$tab"'MS'"$tab"'/' "$t/a/$i.body"
        elif [ -n "$root" ]; then
            sed -e "s|$root|ROOT|g" "$t/a/$i.body"
        else
            cat "$t/a/$i.body"
        fi
        printf '\n'
    else
        printf '<< (no answer)\n'
    fi
    i=$((i + 1))
done
