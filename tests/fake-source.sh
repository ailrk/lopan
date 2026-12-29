#!/bin/sh
# fake-source.sh serve: a source on the other end of the remote protocol
# (docs/remote.md) that is not lopan: it places every box itself
# (layout-given), as a plugin that maps something else does. tests/run.sh opens
# it through `remote.fake` and checks the window keeps those boxes.
#
# Each refresh moves box b.txt one unit right: the window must follow the
# source, not keep a layout of its own.
#
# FAKE_RELATIVE=1: its boxes are relative to their parent (boxes-relative),
# the same places as without it. FAKE_VIEW=1: it builds what is in sight:
# once told a view (it comes with refresh), it has a node more, d/v.txt.
# FAKE_GRAINS=1: it has grains of its own, alpha and beta, and changes grain
# on its connection (a node d/at-GRAIN.txt says which). FAKE_SAY=1: it has
# a thing to say, once, after a refresh answer.
# FAKE_MISSING=FILE (with FAKE_GRAINS): while the word in FILE is beta, it has only
# alpha, and says of beta and gamma that they are missing, and what beta needs.
# FAKE_LIT=1 (with FAKE_GRAINS): it says so (lit): what was d/at-alpha.txt is, at
# beta, all of d/a.txt and a quarter of d.
# FAKE_LONG=1: three more nodes in d whose ids are 1024, 1025 and 1025 bytes,
# alike but for the last byte of the longer two; each changes at every
# refresh (its hash), so that only its id says which it is.
# FAKE_COPY=1: d/b.txt says what it can be copied as: its path (another at
# each refresh), its address and its name; two values that are no plain line
# (a line's end, an escape); z1 to z4, the last a seventh; the root its path.
# FAKE_PROTOCOL=N: it says it speaks protocol N (hello), not 3.
# FAKE_HELLO=no|empty|greeting: to hello it says no (it is from before there
# was one), ok and nothing, or a line that is no answer at all.
# FAKE_WARN=1: a warning, once, after its first refresh answer (a phrase of
# the window's, and what goes in it).
# FAKE_LOG=FILE: each question is a line there, its word and what came with
# it (how many connections there were: the lines `open`).
# FAKE_DELTA=1: index-delta answers what changed; what the view brings into
# sight comes as `node`, or with FAKE_SHOWN=1 as `node ID shown` (no change,
# only seen). Without it, the index is whole each time (full).
# FAKE_STAT=1: each refresh answer brings its stats panel: memory (heap, a
# FILL that grows, its row leading to d/a.txt; a name too long to fit,
# with a tip) and a thread.
# FAKE_INSIGHT=1: it says so (in-sight), and can be paused: while a refresh
# says `paused` nothing moves, but what the view opens (FAKE_VIEW) still comes.
# FAKE_KINDS=1 (with FAKE_DELTA): each delta says what kind of change it
# was: d/a.txt grew, and d is busy (its records the same); and the first
# refresh answer says what grew means here (a kind line).
# FAKE_HANG=1: a refresh is never answered, as when the network goes quiet
# (the sleep's output is not the connection: ending this script ends it).
# FAKE_PAGES=1: d/a.txt has 3 pages beyond its text (a d/a.txt pages 3),
# d/b.txt 2; `files` asked `ID K` gives page K, its first word coloured, and
# a link: "second", on its second line, leads to d/b.txt. Its cells: "page"
# and "the" are one thing (key w1), "second" another (w2); "the" has no
# note of its own, and so says what "page" does.
# With FAKE_PAGES, the first word of a page can be changed (its cell has an
# edit id, e:w1): `edit` with `write e:w1 HASH TEXT` takes four letters,
# refuses anything else, and answers with the undo.
# FAKE_HALF=1: the first such edit is made, and all the same answered with 0,
# with the undo of it: an edit that failed half way and could not be put back.
# FAKE_MANYSTATS=1 (with FAKE_STAT): thirty rows more, more than fit.
# FAKE_TEXTLESS=1: d/lib.so, a box with a name and no text (lines 0 0).
# FAKE_PUSH=1: the delta that brings d/v.txt in sends its text too (a t record).
# FAKE_NOBOX=1: d/nobox.txt is a node it gives no box.
# FAKE_COLOURS=1: a kind layer `plan` whose words it gives places and
# colours (layer-colour:plan:WORD), six of them: d/a.txt is to destroy,
# d/b.txt has a word no line names, and d/v.txt (FAKE_VIEW) is the first to
# create. =2: d/a.txt is to change and d/b.txt to create (their places run
# against the alphabet), d/v.txt to destroy; and lines that are wrong: destroy named a second
# time with a higher place, and a colour that is none.
# FAKE_NCOL=1: d/a.txt's box claims four billion columns of text.
# FAKE_CHATTY=1: it prints a line of its own before its answer to `open`
# (the likeliest mistake of a new source: stdout is the connection).
# FAKE_ALL=1: d/a.txt calls d/b.txt and d/b.txt uses d/a.txt, and it asks
# for every `call` to be drawn at once (all-links:call on the root). =star:
# for every type (all-links:*). =beta (with FAKE_GRAINS): only at its grain beta.
# =now-and-then: it asks at every second refresh, and not at the others.
# =use-comes-and-goes: its `use` line is there at every second refresh only.
# FAKE_TABS=1: d/a.txt and d/b.txt can be read by topics (attribute tabs): log,
#   events, yaml; many: d/b.txt by twelve. The log's pages are what the
#   file FAKE_LOG_PAGES says (gone: no events; mute: a page of events comes without the tab's
#   name; read: a refresh says that only what is read changed; away: d/a.txt
#   is not there; wide: the log is a table of 300 columns;
#   onelink: the log's only cell is on its second line; bytes: rows of bytes; titles: chunks
#   of them, each under its title). FAKE_FLAGS=WORDS: more flags for that tab (find: what is
#   looked for in all of it is found on two pages of two lines); the file FAKE_GREW, a piece
#   of shell, says what stands before its lines and after (grown_before=,
#   grown_after=). The log has a panel; the file FAKE_PANEL: lines that stand first in it.
# FAKE_PARTS=1: d/a.txt and d/b.txt have two tabs: `rows` (first panel parts), a line for
#   each KEY k1 to k8, and `bytes` (tint), rows of bytes, four to a KEY. The panel of `rows`:
#   a line, then the parts `fields` (a table of five columns; k3 has two rows in it, k3.zip one
#   more in that; the value of k2 can be changed, e:k2), `read as` (a table of three) and `source`
#   (lines, a link to `bytes` of d/b.txt). Of k5 there is no `fields`, of k6 no part, of k7
#   nothing to say, and k8 has sixty rows more in its `fields`. d/b.txt has no `source`.
#   =old: the same without the words tint and parts, as a source from before them.
#   =bare: nothing stands before the first part.
# FAKE_PAGE_NOW=FILE (with FAKE_PAGES): the word in FILE says how a page is
# at the moment it is asked for, so a test can change it while a value is
# typed. `before`: a row has come before the first, with a cell of its own
# that can be changed (e:w0); the first word and its cell are a line down.
# `gone`: the first word can't be changed any more. `other`: it is another
# value now, and so has another edit id (e:w1x).
# FAKE_DEEP=N: d has a box N boxes down, with pages
# FAKE_WHAT=1: what d and d/a.txt are, in a word; and of d/b.txt in two lines
# FAKE_COUNTS=1 (with FAKE_KINDS): d/a.txt's name says a number that is another in each delta.
# FAKE_DROP=1: it keeps only what is looked at: while the view's selection is
# d/b.txt, d/a.txt is not in its index; selected anything else, it is back.
# FAKE_UNPLACED=1: it does not say layout-given: lopan lays its map out, and keeps that.
# FAKE_INDEX_NOW=FILE: the word in FILE says what becomes of an index-delta.
# `cut`: the connection ends there, with no answer. `empty`: a whole index, with
# nothing in it but the root. `stray`: what changed since a version the window
# never had. `quiet`: a refresh says that nothing changed.
# FAKE_TWICE=FILE: the next question whose word is in FILE is answered twice, once.
# FAKE_GROWS=1: from its second refresh on it has d/amany.txt, a name that the word `many` finds.
# FAKE_NEAREST=1 (with FAKE_PAGES): it has only page 1 left, and gives that whichever is asked for.
# FAKE_STAYS=SECONDS: told to quit, or to end, it stays that long.
# FAKE_DIES=WORD: it ends at that question, without an answer. FAKE_QUIET=WORD: it never answers it.
# FAKE_AROUND=1: d, a box, is used by q.txt outside of it, and uses d/a.txt in it.
# FAKE_FIND=1: it can be asked for what is not on the map (find). It has d/far.txt,
# which comes only while it is selected. The words choose the answer: `far` finds
# it, and d/a.txt, which is on the map; `near` only d/b.txt, on the map too; `many` as many as asked for, and more;
# `row` rows on pages (FAKE_TABS), one after another: `log` 1 k40 and 2 k50 of d/a.txt, a tab it doesn't have, one of d/far.txt, one of a
# node that never comes;
# `lost` a node that never comes; `busy` is refused; `late` comes after FAKE_LATE seconds (1);
# anything else is not found.
# FAKE_FOUND=1 (with FAKE_FIND): d/b.txt has the tab `texts`; once a search was asked for, `found` stands before it.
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
flags="layout-given"
[ "${FAKE_UNPLACED:-}" = 1 ] && flags=""
[ "${FAKE_RELATIVE:-}" = 1 ] && flags="$flags boxes-relative"
[ "${FAKE_INSIGHT:-}" = 1 ] && flags="$flags in-sight"
[ "${FAKE_FIND:-}" = 1 ] && flags="$flags find"
far=0 # d/far.txt is selected (FAKE_FIND)
found="" # a search was asked for (FAKE_FOUND)
paused=0
dropped=0 # d/a.txt is out of the index (FAKE_DROP)
word1=page # a page's first word: its cell can be changed (edit: write e:w1)
grains=""
[ "${FAKE_GRAINS:-}" = 1 ] && grains="alpha beta"
missing=""
if [ -n "${FAKE_MISSING:-}" ]; then
    [ "$(cat "$FAKE_MISSING" 2> /dev/null)" = beta ] && grains="alpha" && missing='beta start it with more\ngamma\nalpha is there'
fi
[ "${FAKE_LIT:-}" = 1 ] && flags="$flags lit"
chosen="" # what was selected at the grain before (FAKE_LIT)

# with FAKE_PARTS, TEXT and SPANS of a page (rows, bytes), or of the panel about a KEY: escaped, a tab between them
parts_text() { # ID NAME KEY (no KEY: the page)
    awk -v id="$1" -v name="$2" -v about="$3" -v page="$(($# < 3))" '
        function say(words) { text = text words "\\n"; line++ }
        function span(col, len, class, key, note, dst, edit) { # its last fields only as far as there is something in them
            words = line "\\t" col "\\t" len "\\t" class
            if (key note dst edit != "") words = words "\\t" key "\\t" note
            if (dst edit != "") words = words "\\t" dst
            if (edit != "") words = words "\\t" edit
            spans = spans words "\\n"
        }
        function heading(words) { say(words); span(1, length(words), 6) }
        function row(key, deep, what, at, size, type, value, edit,   words) { # every row as wide as the widest, folded or not
            words = sprintf("%-14s  %-6s  %-4s  %-8s  %s", sprintf("%" (deep * 2) "s%s", "", what), at, size, type, value)
            say(words)
            span(deep * 2 + 1, length(what), "", key, what " of " about)
            span(31, length(type), 5)
            span(41, length(value), 3, key, "the value of " what, "", edit)
        }
        BEGIN {
            if (page && name == "bytes") {
                for (r = 1; r <= 3; r++) {
                    say("00 01 02 03 04 05 06 07  08 09 0a 0b 0c 0d 0e 0f")
                    for (b = 0; b < 16; b++) span(1 + b * 3 + int(b / 8), 2, "", "r" r "-" int(b / 4))
                }
            } else if (page && name == "rows") {
                for (k = 1; k <= 8; k++) { say("k" k "  a line of " id); span(1, 2, "", "k" k, "the note of k" k) }
            } else if (!page && name == "rows" && about != "k7") {
                if (ENVIRON["FAKE_PARTS"] != "bare") say("about " about)
                if (about != "k5" && about != "k6") {
                    heading("fields")
                    heading(sprintf("%-14s  %-6s  %-4s  %-8s  %s", "name", "offset", "size", "type", "value"))
                    row("k1", 0, "title", "0x00", 16, "text", "\"one\"")
                    row("k2", 0, "count", "0x10", 4, "number", "60", "e:k2")
                    row("k3", 0, "home", "0x18", 16, "record", "{ two, { 3 } }")
                    row("k3.city", 1, "city", "0x18", 12, "text", "\"two\"")
                    row("k3.zip", 1, "zip", "0x24", 4, "record", "{ 3 }")
                    row("k3.zip.code", 2, "code", "0x24", 4, "number", "3")
                    row("k4", 0, "next", "0x28", 8, "record", "nothing")
                    for (n = 1; about == "k8" && n <= 60; n++) row("m" n, 0, "more" n, sprintf("0x%x", 40 + n * 8), 8, "number", n)
                    say("")
                }
                if (about != "k6") {
                    heading("read as")
                    heading("type    value  in hex")
                    say("number  60     0x3c"); span(1, 6, 5); span(9, 2, 3)
                    say("text    <      0x3c"); span(1, 4, 5); span(9, 1, 2)
                    say("")
                }
                if (about != "k6" && id == "d/a.txt") {
                    heading("source")
                    say("a line of its own")
                    say("first seen in b"); span(15, 1, "", "", "", "d/b.txt", "\\t\\tbytes\\t1")
                }
            }
            printf "%s\t%s", text, spans
        }'
}

answer() {
    n=$(printf '%s' "$2" | wc -c)
    if [ -n "${FAKE_TWICE:-}" ] && [ -f "$FAKE_TWICE" ] && [ "$(cat "$FAKE_TWICE")" = "$word" ]; then
        rm -f "$FAKE_TWICE"
        # both in one write: the second is there before the next question is asked, however slow the machine is
        printf '%s\t%d\n%s%s\t%d\n%s' "$1" $((n)) "$2" "$1" $((n)) "$2" > "$tmpbody"
        cat "$tmpbody"
        return
    fi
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
    if [ -n "${FAKE_LOG_PAGES:-}" ]; then # d/a.txt goes, and comes again
        dropped=0; [ "$(cat "$FAKE_LOG_PAGES" 2>/dev/null)" = away ] && dropped=1
    fi
    [ "$dropped" = 0 ] && printf 'n\td/a.txt\td\tfile\th2\t1\t2\ta.txt\n'
    printf 'n\td/b.txt\td\tfile\th3\t1\t1\tb.txt\n'
    if [ "${FAKE_TEXTLESS:-}" = 1 ]; then
        printf 'n\td/lib.so\td\tfile\th9\t0\t0\tlib.so\n'
        printf 'b\td/lib.so\t%d.00\t%d.00\t30.00\t14.00\t0.00\t0\t0\n' $((60 - dx)) $((30 - dy))
    fi
    if [ -n "${FAKE_DEEP:-}" ]; then # a box so many boxes down, their names long
        up=d; at=60
        for k in $(seq 1 "$FAKE_DEEP"); do
            printf 'n\t%s\t%s\tdir\th2%s\t0\t0\t%s\n' "$up/k$k" "$up" $k "a-box-with-a-long-name-$k"
            printf 'b\t%s\t%d.00\t40.00\t%d.00\t%d.00\t0.00\t0\t0\n' "$up/k$k" $((at + k)) $((20 + 2 * (FAKE_DEEP + 1 - k))) $((20 + 2 * (FAKE_DEEP + 1 - k)))
            up=$up/k$k
        done
        printf 'n\t%s\t%s\tparcel\th30\t1\t1\tdeep.txt\na\t%s\tpages\t2\n' "$up/deep.txt" "$up" "$up/deep.txt"
        printf 'b\t%s\t%d.00\t44.00\t10.00\t6.00\t0.00\t0\t0\n' "$up/deep.txt" $((at + FAKE_DEEP + 2))
    fi
    # a line to the box around d/b.txt, and one from that box to d/a.txt in it
    [ "${FAKE_AROUND:-}" = 1 ] && printf 'n\tq.txt\t.\tfile\th7\t0\t0\tq.txt\nb\tq.txt\t200.00\t10.00\t30.00\t14.00\t0.00\t0\t0\ne\tuse\tq.txt\td\t1\tsaid\ne\tuse\td\td/a.txt\t1\tsaid\n'
    [ "${FAKE_NOBOX:-}" = 1 ] && printf 'n\td/nobox.txt\td\tfile\th8\t1\t1\tnobox.txt\n'
    if [ "${FAKE_LONG:-}" = 1 ]; then
        # three ids the same for their first 1024 bytes: one of just that length, two a byte longer
        long=d/$(printf '%01022d' 0)
        for end in "" 1 2; do
            printf 'n\t%s%s\td\tfile\thl%s-%s\t1\t1\tlong%s\n' "$long" "$end" "$end" "$moved" "$end"
            printf 'b\t%s%s\t%d.00\t%d.00\t24.00\t4.00\t0.00\t1\t20\n' "$long" "$end" $((8 + 28 * ${end:-0} - dx)) $((40 - dy))
        done
    fi
    [ "${FAKE_WHAT:-}" = 1 ] && printf 'a\td\twhat\tdeployment\na\td/a.txt\twhat\tpod\na\td/b.txt\twhat\tpo\\nd\n'
    [ "${FAKE_COPY:-}" = 1 ] && printf 'a\td/b.txt\tcopy:path\t/real/b-%s\na\td/b.txt\tcopy:address\tb:80\na\td/b.txt\tcopy:name\tbee\na\td/b.txt\tcopy:two\tls\\nrm x\na\td/b.txt\tcopy:escape\tls\033[2K\na\td/b.txt\tcopy:z1\t1\na\td/b.txt\tcopy:z2\t2\na\td/b.txt\tcopy:z3\t3\na\td/b.txt\tcopy:z4\t4\na\t.\tcopy:path\t/real\n' "$moved"
    if [ -n "${FAKE_PARTS:-}" ]; then
        parts=" parts" tint="tint"; [ "$FAKE_PARTS" = old ] && parts="" tint=""
        for id in d/a.txt d/b.txt; do printf 'a\t%s\ttabs\trows\\t1\\t\\tfirst panel%s\\nbytes\\t1\\t\\t%s\n' "$id" "$parts" "$tint"; done
    fi
    [ "${FAKE_FOUND:-}" = 1 ] && printf 'a\td/b.txt\ttabs\t%stexts\\t1\n' "$found"
    [ "${FAKE_PAGES:-}" = 1 ] && printf 'a\td/a.txt\tpages\t3\na\td/b.txt\tpages\t2\n'
    if [ -n "${FAKE_TABS:-}" ]; then
        # pages of the log: as FAKE_LOG_PAGES says now; events are gone while that file says `gone`
        n=2; [ -n "${FAKE_LOG_PAGES:-}" ] && [ -f "$FAKE_LOG_PAGES" ] && n=$(cat "$FAKE_LOG_PAGES")
        events='\nevents\t1\t3 of them'; [ "$n" = gone ] && { events=""; n=2; }; case "$n" in mute | read | away | wide | onelink | bytes | titles) n=2 ;; esac
        [ "$dropped" = 0 ] && printf 'a\td/a.txt\ttabs\t%s\n' "log\\t$n\\t\\tend panel${FAKE_FLAGS:+ $FAKE_FLAGS}$events\\nyaml\\t1\\tcan't be read"
        row='log\t1\tnone\nevents\t1\nyaml\t3\t\tstrange first'
        if [ "$FAKE_TABS" = many ]; then
            row=""; for i in 1 2 3 4 5 6 7 8 9 10 11 12; do row="$row\\ntopic number $i\\t1"; done
            row=${row#??}
        fi
        printf 'a\td/b.txt\ttabs\t%s\n' "$row"
    fi
    if [ -n "${FAKE_COLOURS:-}" ]; then
        printf 'a\t.\tlayer:plan\tkind\na\t.\tlayer-ran:plan\t2\n'
        printf 'a\t.\tlayer-colour:plan:create\t1 green\na\t.\tlayer-colour:plan:change\t2 amber\n'
        printf 'a\t.\tlayer-colour:plan:replace\t3 magenta\na\t.\tlayer-colour:plan:destroy\t4 red\n'
        printf 'a\t.\tlayer-colour:plan:read\t5 blue\na\t.\tlayer-colour:plan:other\t6 cyan\n'
        if [ "$FAKE_COLOURS" = 2 ]; then
            printf 'a\t.\tlayer-colour:plan:destroy\t9 blue\na\t.\tlayer-colour:plan:create\tpink\n'
            printf 'a\td/a.txt\tplan\tchange\na\td/b.txt\tplan\tcreate\n'
            [ "$viewed" = 1 ] && printf 'a\td/v.txt\tplan\tdestroy\n'
        else
            [ "$dropped" = 0 ] && printf 'a\td/a.txt\tplan\tdestroy\n'
            printf 'a\td/b.txt\tplan\tmystery\n'
            [ "$viewed" = 1 ] && printf 'a\td/v.txt\tplan\tcreate\n'
        fi
    fi
    if [ -n "${FAKE_ALL:-}" ]; then
        printf 'e\tcall\td/a.txt\td/b.txt\t1\tname\n'
        # (a type of line that a live map has at one moment and not at the next)
        if [ "$FAKE_ALL" != use-comes-and-goes ] || [ $((moved % 2)) = 0 ]; then
            printf 'e\tuse\td/b.txt\td/a.txt\t1\tname\n'
        fi
        [ "$FAKE_ALL" = 1 ] && printf 'a\t.\tall-links:call\t1\n'
        [ "$FAKE_ALL" = star ] && printf 'a\t.\tall-links:*\t1\n'
        [ "$FAKE_ALL" = beta ] && [ "$grain" = beta ] && printf 'a\t.\tall-links:call\t1\n'
        # (a live map that crosses a limit of its source: asked for at every second refresh)
        [ "$FAKE_ALL" = now-and-then ] && [ $((moved % 2)) = 0 ] && printf 'a\t.\tall-links:call\t1\n'
    fi
    # an edge to a node not sent: out of sight, for a source that builds what is in sight
    [ "${FAKE_INSIGHT:-}" = 1 ] && printf 'e\tcall\td/a.txt\td/out-of-sight.txt\t1\tname\n'
    printf 'b\t.\t0.00\t0.00\t100.00\t60.00\t8.00\t0\t0\n'
    printf 'b\td\t4.00\t10.00\t90.00\t46.00\t6.00\t0\t0\n'
    acols=1
    [ "${FAKE_NCOL:-}" = 1 ] && acols=4000000000
    [ "$dropped" = 0 ] && printf 'b\td/a.txt\t%d.00\t%d.00\t24.00\t6.00\t0.00\t%s\t20\n' $((8 - dx)) $((20 - dy)) "$acols"
    printf 'b\td/b.txt\t%d.00\t%d.00\t24.00\t4.00\t0.00\t1\t20\n' $((x - dx)) $((20 - dy))
    [ "$grain $chosen" = "beta d/at-alpha.txt" ] && printf 'a\td/a.txt\tlit\t1\na\td\tlit\t0.25\n'
    if [ -n "$grains" ]; then
        printf 'n\td/at-%s.txt\td\tfile\th5\t1\t1\tat-%s.txt\n' "$grain" "$grain"
        printf 'b\td/at-%s.txt\t%d.00\t%d.00\t24.00\t4.00\t0.00\t1\t20\n' "$grain" $((40 - dx)) $((40 - dy))
    fi
    if [ "$far" = 1 ]; then
        printf 'n\td/far.txt\td\tfile\th7\t1\t1\tfar.txt\n'
        printf 'b\td/far.txt\t%d.00\t%d.00\t24.00\t4.00\t0.00\t1\t20\n' $((60 - dx)) $((40 - dy))
        [ -n "${FAKE_TABS:-}" ] && printf 'a\td/far.txt\ttabs\tlog\\t1\\t\\tpanel\n'
    fi
    if [ "${FAKE_GROWS:-}" = 1 ] && [ "$moved" -ge 2 ]; then
        printf 'n\td/amany.txt\td\tfile\th6\t1\t1\tamany.txt\n'
        printf 'b\td/amany.txt\t%d.00\t%d.00\t24.00\t4.00\t0.00\t1\t20\n' $((60 - dx)) $((48 - dy))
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
    [ "${FAKE_DIES:-}" = "$word" ] && exit 0
    if [ "${FAKE_QUIET:-}" = "$word" ]; then # until it is ended, and then its sleep with it
        sleep 1000 > /dev/null 2>&1 < /dev/null &
        trap 'kill $! 2>/dev/null; exit 0' TERM
        wait
    fi
    case "$word" in
        hello) # which protocol: FAKE_PROTOCOL says another (a source too old or too new)
            case "${FAKE_HELLO:-}" in
                no) answer no "what is hello?" ;;       # one from before there was a hello
                empty) answer ok "" ;;                  # ok, and nothing
                greeting) printf 'Welcome to the fake machine!\n' ;; # a shell's startup file got there first
                *) answer ok "${FAKE_PROTOCOL:-3}${tab}the fake 1.0" ;;
            esac ;;
        open) # DIR GRAIN, then the arguments it was given, a field each
            given=$(cut -s -f3- "$tmpbody" | tr '\t' '|')
            [ -n "${FAKE_LOG:-}" ] && [ -n "$given" ] && printf 'arguments: %s\n' "$given" >> "$FAKE_LOG"
            [ "${FAKE_CHATTY:-}" = 1 ] && printf 'loading the fake...\n'
            asked=$(cut -f2 "$tmpbody")
            case " $grains " in *" $asked "*) [ -n "$asked" ] && grain=$asked ;; esac
            answer ok "/fake${tab}fake${tab}$flags${tab}$grains${tab}$missing" ;;
        grain)
            if [ -n "$grains" ]; then
                grain=$(cut -f1 "$tmpbody"); chosen=$(cut -s -f2 "$tmpbody"); answer ok ""
            else
                answer no "no grains here"
            fi ;;
        refresh) # its flags, a line; the view, a line, when it changed; what it has to say after the answer
            paused=0
            case " $(sed -n 1p "$tmpbody") " in *" paused "*) paused=1 ;; esac
            if [ "${FAKE_HANG:-}" = 1 ]; then # until it is ended, and then its sleep with it
                sleep 1000 > /dev/null 2>&1 < /dev/null &
                trap 'kill $! 2>/dev/null; exit 0' TERM
                wait
            fi
            if [ -n "${FAKE_INDEX_NOW:-}" ] && [ "$(cat "$FAKE_INDEX_NOW" 2>/dev/null)" = quiet ]; then
                answer ok "0${tab}0${tab}0"
                continue
            fi
            if [ -n "${FAKE_LOG_PAGES:-}" ] && [ "$(cat "$FAKE_LOG_PAGES")" = read ]; then # only what is read changed
                answer ok "2${tab}0${tab}0"
                continue
            fi
            [ "$paused" = 0 ] && moved=$((moved + 1))
            [ -n "$(sed -n 2p "$tmpbody")" ] && [ "${FAKE_VIEW:-}" = 1 ] && viewed=1
            if [ "${FAKE_FIND:-}" = 1 ] && [ -n "$(sed -n 2p "$tmpbody")" ]; then
                far=0
                [ "$(sed -n 2p "$tmpbody" | cut -f6)" = d/far.txt ] && far=1
            fi
            if [ "${FAKE_DROP:-}" = 1 ] && [ -n "$(sed -n 2p "$tmpbody")" ]; then
                dropped=0
                [ "$(sed -n 2p "$tmpbody" | cut -f6)" = d/b.txt ] && dropped=1
            fi
            news=""
            if [ "${FAKE_SAY:-}" = 1 ] && [ "$said" = 0 ]; then said=1; news="
say${tab}d/a.txt${tab}hello from the fake"; fi
            if [ "${FAKE_WARN:-}" = 1 ] && [ "$moved" = 1 ]; then
                news="$news
warn${tab}${tab}no grammar installed for: %.*s  (shown as text)${tab}fakelang"
            fi
            if [ "${FAKE_KINDS:-}" = 1 ] && [ "$moved" = 1 ]; then
                news="$news
kind${tab}grew${tab}more lines than before"
            fi
            if [ "${FAKE_STAT:-}" = 1 ]; then
                news="$news
stat${tab}memory${tab}heap${tab}$((moved * 10)) MB${tab}0.$((moved % 10))${tab}d/a.txt
stat${tab}memory${tab}a name far too long for the panel${tab}1 GB${tab}${tab}${tab}all of it\\nand more${FAKE_STAT_TIP:-}
stat${tab}threads${tab}main${tab}38%${tab}0.38"
                if [ "${FAKE_MANYSTATS:-}" = 1 ]; then
                    for n in $(seq 1 30); do news="$news
stat${tab}classes${tab}Class$n${tab}$n KB${tab}0.$((n % 10))"; done
                fi
                news="$news"
            fi
            answer ok "1${tab}0${tab}0$news" ;;
        find) # MAX WORDS
            max=$(cut -f1 "$tmpbody"); words=$(cut -f2 "$tmpbody")
            found='found\t1\n'
            hit="d/far.txt${tab}far.txt${tab}file${tab}d > the far end"
            case "$words" in
                far) answer ok "0
$hit
d/a.txt${tab}a.txt${tab}file${tab}d" ;;
                row) # rows on pages: two of one tab, one of a tab that isn't there, one in a node that isn't on the map
                    a="d/a.txt${tab}an event${tab}row${tab}d > a.txt"
                    answer ok "0
$a${tab}log${tab}1${tab}k40
$a${tab}log${tab}2${tab}k50
$a${tab}no such${tab}3${tab}k1
d/far.txt${tab}far off${tab}row${tab}d > the far end${tab}log${tab}1${tab}k40
d/lost.txt${tab}lost${tab}row${tab}nowhere${tab}log${tab}1${tab}k40" ;;
                near) answer ok "0
d/b.txt${tab}b.txt${tab}file${tab}d" ;;
                many)
                    hits=""
                    for n in $(seq 1 "$max"); do hits="$hits
d/many-$n.txt${tab}many-$n.txt${tab}file${tab}d"; done
                    answer ok "1$hits" ;;
                lost) answer ok "?
d/lost.txt${tab}lost.txt${tab}file${tab}nowhere" ;;
                busy) answer no "still reading" ;;
                late) sleep "${FAKE_LATE:-1}"; answer ok "0
$hit" ;;
                *) answer ok "0" ;;
            esac ;;
        edit) # write e:w1 HASH TEXT: a page's first word, to four letters; the undo writes the old one back
            op=$(cut -f1 "$tmpbody"); what=$(cut -f2 "$tmpbody"); to=$(cut -f4 "$tmpbody")
            if [ "$op" != write ] || [ "$what" != e:w1 ]; then
                answer ok "0${tab}${tab}the fake changes only a page's first word${tab}"
            elif [ ${#to} != 4 ]; then
                answer ok "0${tab}${tab}four letters, no more and no less${tab}"
            else
                was=$word1; word1=$to; done=1; why=""
                [ "${FAKE_HALF:-}" = 1 ] && done=0 && why="only half of it was done" && FAKE_HALF=""
                answer ok "$done${tab}write\\te:w1\\t\\t$was${tab}$why${tab}"
            fi ;;
        files) # a t record a line: the same text for every file, no colours, no changes;
               # for ID K, page K: its spans a colour, two cells of one key, and a link that is a cell too
            out=""
            while IFS= read -r path; do
                [ -n "$path" ] || continue
                case "$path" in
                    *"$tab"*)
                        id=${path%%"$tab"*}; k=${path#*"$tab"}
                        [ "${FAKE_NEAREST:-}" = 1 ] && k=1
                        spans="1\\t1\\t4\\t4\\tw1\\tthe word page\\t\\te:w1\\n2\\t5\\t6\\t\\tw2\\ta link\\td/b.txt\\n2\\t1\\t3\\t\\tw1\\n"
                        text="$word1 $k of $id\\nthe second line of page $k\\n"
                        now=""
                        [ -n "${FAKE_PAGE_NOW:-}" ] && [ -f "$FAKE_PAGE_NOW" ] && now=$(cat "$FAKE_PAGE_NOW")
                        case "$now" in
                            before)
                                text="fresh row\\n$text"
                                spans="1\\t1\\t5\\t4\\tw0\\ta new row\\t\\te:w0\\n2\\t1\\t4\\t4\\tw1\\tthe word page\\t\\te:w1\\n" ;;
                            gone)
                                spans="1\\t1\\t4\\t4\\tw1\\tthe word page\\n" ;;
                            other)
                                spans="1\\t1\\t4\\t4\\tw1\\tthe word page\\t\\te:w1x\\n" ;;
                        esac
                        case "$k" in
                            *"$tab"*) # ID K NAME: a page of a tab
                                name=${k#*"$tab"}; k=${k%%"$tab"*}
                                about=no; case "$name" in *"${tab}panel${tab}"*) about=${name#*"${tab}panel${tab}"}; name=${name%%"$tab"*}; nth=""; case "$about" in *"$tab"*) nth=${about#*"$tab"}; about=${about%%"$tab"*} ;; esac ;; esac
                                looked=""; case "$name" in *"${tab}find${tab}"*) looked=${name#*"${tab}find${tab}"}; name=${name%%"$tab"*} ;; esac
                                text="$name, page $k of $id\\n"; spans=""
                                for i in 1 2 3 4 5 6 7 8 9; do text="${text}line $i\\n"; done
                                if [ "$name" = yaml ] && [ "$k" = 2 ]; then # a line of 300 letters, a cell at each end
                                    text="near$(printf '%0292d' 0)far!\\nshort\\n"; spans="1\\t1\\t4\\t\\tk1\\tnear\\n1\\t297\\t4\\t\\tk2\\tfar\\n"
                                fi
                                if [ "$name" = log ]; then # a log that grows by what FAKE_GREW says, before it or after
                                    [ -n "${FAKE_GREW:-}" ] && [ -f "$FAKE_GREW" ] && . "$FAKE_GREW"
                                    text=""; spans=""; at=0
                                    for i in ${grown_before:-} $(seq 1 60) ${grown_after:-}; do
                                        at=$((at + 1)); text="${text}entry $i of page $k\\n"
                                        spans="$spans$at\\t1\\t$((6 + ${#i}))\\t3\\tk$i\\tentry $i\\n"
                                    done
                                    if [ -n "${FAKE_LOG_PAGES:-}" ] && [ "$(cat "$FAKE_LOG_PAGES")" = bytes ]; then # rows of bytes, four to a KEY; and a table
                                        text=""; spans=""
                                        for i in 1 2 3; do
                                            text="${text}00 01 02 03 04 05 06 07  08 09 0a 0b 0c 0d 0e 0f\\n"
                                            for b in $(seq 0 15); do spans="$spans$i\\t$((1 + b * 3 + b / 8))\\t2\\t\\tr$i-$((b / 4))\\n"; done
                                        done
                                        text="${text}one          two\\n"; spans="${spans}4\\t1\\t3\\t\\tt1\\n4\\t14\\t3\\t\\tt2\\n"
                                    fi
                                    if [ -n "${FAKE_LOG_PAGES:-}" ] && [ "$(cat "$FAKE_LOG_PAGES")" = titles ]; then # chunks, each under its title
                                        text="three of them\\n"; spans=""; at=1
                                        for c in 1 2 3; do
                                            text="${text}Chunk$c  0x10$c  8 B, made_here\\n"; at=$((at + 1))
                                            spans="$spans$at\\t1\\t6\\t6\\n$at\\t9\\t5\\t\\tto$c\\tits address\\td/b.txt\\n"
                                            for r in 0 1; do
                                                text="${text}+$r  00 01 02 03\\n"; at=$((at + 1))
                                                for b in 0 1 2 3; do spans="$spans$at\\t$((5 + b * 3))\\t2\\t\\tc$c-$r-$b\\ta byte\\t\\te:c$c-$r-$b\\n"; done
                                            done
                                        done
                                    fi
                                    if [ -n "${FAKE_LOG_PAGES:-}" ] && [ "$(cat "$FAKE_LOG_PAGES")" = onelink ]; then # its one cell far up
                                        spans="2\\t1\\t5\\t\\tk2\\ta link\\td/b.txt\\n"
                                    fi
                                    if [ -n "${FAKE_LOG_PAGES:-}" ] && [ "$(cat "$FAKE_LOG_PAGES")" = wide ]; then # a table, its head marked
                                        text="NAME$(printf '%0290d' 0 | tr 0 ' ')LAST\\n"; spans="1\\t1\\t298\\t6\\n"
                                        for i in $(seq 1 60); do
                                            text="${text}row $i$(printf "%0$((290 - ${#i}))d" 0 | tr 0 ' ')end\\n"
                                            spans="$spans$((i + 1))\\t1\\t$((4 + ${#i}))\\t3\\tr$i\\trow $i\\n"
                                        done
                                    fi
                                elif [ "$name" = events ]; then # links: into a tab, at a cell; and to one that is not there
                                    spans="2\\t1\\t6\\t\\tk1\\tto b\\td/b.txt\\t\\t2\\tlog\\t1\\tk40\\n"
                                    spans="${spans}3\\t1\\t6\\t\\tk2\\tto b\\td/b.txt\\t\\t\\tno such\\t3\\tk1\\n"
                                    # and to two that aren't on the map: one that comes while it is selected, one that never does
                                    spans="${spans}4\\t1\\t6\\t\\tk3\\tfar\\td/far.txt\\t\\t\\tlog\\t1\\tk40\\n5\\t1\\t6\\t\\tk4\\tlost\\td/lost.txt\\n"
                                fi
                                if [ -n "${FAKE_PARTS:-}" ]; then
                                    if [ "$about" = no ]; then text=$(parts_text "$id" "$name"); else text=$(parts_text "$id" "$name" "$about"); fi
                                    spans=${text#*"$tab"}; text=${text%%"$tab"*}
                                fi
                                [ "$id" = d/a.txt ] && [ "$dropped" = 1 ] && { text=""; spans=""; } # gone: nothing of it
                                # (one that forgets to say which tab the page is of)
                                [ "$name" = events ] && [ -n "${FAKE_LOG_PAGES:-}" ] && [ "$(cat "$FAKE_LOG_PAGES")" = mute ] && name=""
                                ends=$name
                                if [ -n "$looked" ]; then # found in all of the tab: two pages of it
                                    text="found by $looked: 2, and that is all\\nentry 7 of page 1\\nentry 8 of page 1\\n"
                                    spans="2\\t1\\t7\\t3\\tk7\\tentry 7\\n3\\t1\\t7\\t3\\tk8\\tentry 8\\n"
                                    ends="$name${tab}find${tab}$looked${tab}2"
                                fi
                                [ "$about" != no ] && [ -n "${FAKE_PARTS:-}" ] && ends="$name${tab}panel${tab}$about${nth:+$tab$nth}"
                                if [ "$about" != no ] && [ -z "${FAKE_PARTS:-}" ]; then # the panel: a heading, a link, a value; of k57 there is nothing to say
                                    ends="$name${tab}panel${tab}$about${nth:+$tab$nth}"; which=""
                                    [ -n "${FAKE_PANEL:-}" ] && [ -f "$FAKE_PANEL.old" ] && ends="$name${tab}panel${tab}$about" # knows no N
                                    case "$nth" in 0 | "") ;; *) which=" number $nth" ;; esac
                                    text="about $about$which\nfirst seen in b\nvalue 41\n"
                                    [ -n "${FAKE_PANEL:-}" ] && [ -f "$FAKE_PANEL" ] && text="$(cat "$FAKE_PANEL")\n$text"
                                    at=$(printf "$text" | grep -n '^about' | cut -d: -f1)
                                    spans="$at\t1\t$((6 + ${#about}))\t6\n$((at + 1))\t15\t1\t\t\t\td/b.txt\t\t\tevents\t1\n"
                                    spans="$spans$((at + 2))\t7\t2\t3\tv\tits value\t\te:$about\n"
                                    # (its value has the KEY of what it is about, and there is more after it)
                                    [ -n "${FAKE_PANEL:-}" ] && [ -f "$FAKE_PANEL.keyed" ] && {
                                        text="$text$(cat "$FAKE_PANEL.keyed")"
                                        spans=$(echo "$spans" | sed "s/\\\\tv\\\\tits value/\\\\t$about\\\\tits value/")
                                    }
                                    [ "$about" = k57 ] && { text=""; spans=""; }
                                fi
                                out="${out}t${tab}$id${tab}$text${tab}$spans${tab}${tab}$k${tab}$ends
" ;;
                            *) out="${out}t${tab}$id${tab}$text${tab}$spans${tab}${tab}$k
" ;;
                        esac ;;
                    *) out="${out}t${tab}${path}${tab}one line\\nanother line\\n${tab}${tab}
" ;;
                esac
            done < "$tmpbody"
            answer ok "$out" ;;
        index-delta)
            now=""
            [ -n "${FAKE_INDEX_NOW:-}" ] && [ -f "$FAKE_INDEX_NOW" ] && now=$(cat "$FAKE_INDEX_NOW")
            [ "$now" = cut ] && exit 0
            if [ "$now" = empty ]; then
                version=$((version + 1))
                answer ok "full $version
lopan${tab}1
n${tab}.${tab}${tab}dir${tab}h0${tab}0${tab}0${tab}fake
"
            elif [ "$now" = stray ]; then
                answer ok "delta 900 901
"
            elif [ "${FAKE_DELTA:-}" != 1 ]; then
                version=$((version + 1))
                answer ok "full $version
$(index)
"
            elif [ "$version" = 0 ] || [ "$(cat "$tmpbody")" != "$version" ]; then
                version=$((version + 1)); sent_view=$viewed
                answer ok "full $version
$(index)
"
            elif [ "$viewed" = 1 ] && [ "$sent_view" = 0 ]; then
                kind=""; [ "${FAKE_SHOWN:-}" = 1 ] && kind="${tab}shown"
                from=$version; version=$((version + 1)); sent_view=1
                pushed=""
                coloured=""
                [ -n "${FAKE_COLOURS:-}" ] && coloured="a${tab}d/v.txt${tab}plan${tab}create
"
                [ "${FAKE_PUSH:-}" = 1 ] && pushed="t${tab}d/v.txt${tab}pushed text\\n${tab}1\\t1\\t6\\t4\\n${tab}
"
                answer ok "delta $from $version
node${tab}d/v.txt$kind
n${tab}d/v.txt${tab}d${tab}file${tab}h4${tab}1${tab}1${tab}v.txt
b${tab}d/v.txt${tab}8.00${tab}40.00${tab}24.00${tab}4.00${tab}0.00${tab}1${tab}20
$coloured$pushed"
            elif [ "${FAKE_KINDS:-}" = 1 ]; then
                from=$version; version=$((version + 1))
                answer ok "delta $from $version
node${tab}d/a.txt${tab}grew
n${tab}d/a.txt${tab}d${tab}file${tab}h2${FAKE_COUNTS:+$version}${tab}1${tab}2${tab}a.txt${FAKE_COUNTS:+  $version lines}
b${tab}d/a.txt${tab}8.00${tab}20.00${tab}24.00${tab}6.00${tab}0.00${tab}1${tab}20
node${tab}d${tab}busy
n${tab}d${tab}.${tab}dir${tab}h1${tab}0${tab}0${tab}d
b${tab}d${tab}4.00${tab}10.00${tab}90.00${tab}46.00${tab}6.00${tab}0${tab}0
"
            else
                answer ok "delta $version $version
"
            fi ;;
        quit)
            [ -n "${FAKE_STAYS:-}" ] && trap '' TERM && sleep "$FAKE_STAYS"
            exit 0 ;;
        *) answer ok "" ;;
    esac
done
