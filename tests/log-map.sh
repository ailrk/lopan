#!/bin/sh
# log-map.sh MAP [WORD=VALUE...]: writes a map for tests/test-source.c: two boxes that are read by topics, d/a.txt and d/b.txt, for the
# checks of the editor, its tabs, pages and panels. A check's script calls it again to have the map otherwise.
#
# d/a.txt has a log of two pages, which opens at its end and has a panel, events (their links lead to d/b.txt and to what isn't on the
# map) and yaml; d/b.txt has a log of one page, events and yaml, three pages, the second with a line of 300 letters, and opens on that.
#
#   pages=N         so many pages of d/a.txt's log
#   before=, after= entries before the 60 of a page of the log, and after them: before="n1 n2"
#   log=            what a page of the log is, if no entries. bytes: rows of bytes, four to a KEY, and a table; titles: chunks of bytes, each
#                   under its title; wide: a table of 300 columns; onelink: entries, the only cell on the second line
#   flags=WORDS     more flags for d/a.txt's log
#   find=WORDS      looked for in all of d/a.txt's log, WORDS are on two pages of two lines
#   panel=FILE      its lines, written as in a map, stand first in the panel; keyed=FILE: last, and the value has the KEY of what it is about
#   which=no        the panel doesn't say which of two rows with one KEY it is about
#   without=events  d/a.txt has none; without=a: it is not on the map
#   with=far        d/far.txt is on the map
#   parts=1         other tabs instead: rows, with a panel in parts, and bytes (tint). A KEY k1 to k8 in each row. Its panel: a line, then the
#                   parts `fields` (a table; k3 has two rows in it, k3.zip one more in that; the value of k2 can be changed), `read as` (a
#                   table) and `source` (a link). Of k5 there is no `fields`, of k6 no part, of k7 nothing to say, k8 has sixty rows more in
#                   its `fields`; d/b.txt has no `source`. parts=old: the same without the words parts and tint, as a source from before
#                   them; parts=bare: no line before the first part
LC_ALL=C
export LC_ALL
map=$1
shift
pages=2 before="" after="" log="" flags="" find="" panel="" keyed="" which="" without="" with="" parts=""
for word; do
    case "$word" in
        pages=* | before=* | after=* | log=* | flags=* | find=* | panel=* | keyed=* | which=* | without=* | with=* | parts=*)
            value=${word#*=}
            eval "${word%%=*}=\$value" ;;
        *) echo "log-map.sh: no such word: $word" >&2; exit 1 ;;
    esac
done
# (a file's lines come through the environment: awk's -v would read their \n)
[ -z "$panel" ] || panel=$(cat "$panel")
[ -z "$keyed" ] || keyed=$(cat "$keyed")
export pages before after log flags find panel keyed which without with parts
awk '
    function is(name, value) { return ENVIRON[name] == value }
    function start() { text = spans = ""; line = 0 }
    function say(words) { text = text words "\\n"; line++ }
    # what is said of a piece of the line said last; the last fields only as far as there is something in them
    function span(col, len, class, key, note, dst, edit, page, tab, k, at,   f, n, words) {
        split("", f); f[1] = key; f[2] = note; f[3] = dst; f[4] = edit; f[5] = page; f[6] = tab; f[7] = k; f[8] = at
        for (n = 8; n && f[n] == ""; n--) ;
        words = line "\\t" col "\\t" len "\\t" class
        for (at = 1; at <= n; at++) words = words "\\t" f[at]
        spans = spans words "\\n"
    }
    function record(id, ends) { print "t\t" id "\t" text "\t" spans "\t\t" ends }
    function bytes(   r, b) {
        for (r = 1; r <= 3; r++) {
            say("00 01 02 03 04 05 06 07  08 09 0a 0b 0c 0d 0e 0f")
            for (b = 0; b < 16; b++) span(1 + b * 3 + int(b / 8), 2, "", "r" r "-" int(b / 4))
        }
    }
    function log_page(k,   i, n, c, r, b, entry) {
        start()
        if (is("log", "bytes")) {
            bytes()
            say("one          two"); span(1, 3, "", "t1"); span(14, 3, "", "t2")
        } else if (is("log", "titles")) {
            say("three of them")
            for (c = 1; c <= 3; c++) {
                say("Chunk" c "  0x10" c "  8 B, made_here"); span(1, 6, 6); span(9, 5, "", "to" c, "its address", "d/b.txt")
                for (r = 0; r < 2; r++) {
                    say("+" r "  00 01 02 03")
                    for (b = 0; b < 4; b++) span(5 + b * 3, 2, "", "c" c "-" r "-" b, "a byte", "", "e:c" c "-" r "-" b)
                }
            }
        } else if (is("log", "wide")) {
            say(sprintf("%-294sLAST", "NAME")); span(1, 298, 6)
            for (i = 1; i <= 60; i++) { say(sprintf("%-294send", "row " i)); span(1, 4 + length(i), 3, "r" i, "row " i) }
        } else {
            n = split(entries, entry, " ")
            for (i = 1; i <= n; i++) {
                say("entry " entry[i] " of page " k)
                if (!is("log", "onelink")) span(1, 6 + length(entry[i]), 3, "k" entry[i], "entry " entry[i])
                else if (i == 2) span(1, 5, "", "k2", "a link", "d/b.txt")
            }
        }
    }
    function plain_page(id, tab, k) {
        start()
        if (tab == "yaml" && k == 2) {
            say(sprintf("near%0292dfar!", 0)); span(1, 4, "", "k1", "near"); span(297, 4, "", "k2", "far")
            say("short")
            return
        }
        say(tab ", page " k " of " id)
        for (n = 1; n <= 9; n++) {
            say("line " n)
            if (tab != "events") continue
            if (n == 1) span(1, 6, "", "k1", "to b", "d/b.txt", "", 2, "log", 1, "k40")
            if (n == 2) span(1, 6, "", "k2", "to b", "d/b.txt", "", "", "no such", 3, "k1")
            if (n == 3) span(1, 6, "", "k3", "far", "d/far.txt", "", "", "log", 1, "k40")
            if (n == 4) span(1, 6, "", "k4", "lost", "d/lost.txt")
        }
    }
    function log_panel(key, nth,   words) {
        start()
        if (key == "k57") return
        words = ENVIRON["panel"]
        while (match(words, /\\n/)) { say(substr(words, 1, RSTART - 1)); words = substr(words, RSTART + 2) }
        say("about " key (nth ? " number " nth : "")); span(1, 6 + length(key), 6)
        say("first seen in b"); span(15, 1, "", "", "", "d/b.txt", "", "", "events", 1)
        say("value 41"); span(7, 2, 3, ENVIRON["keyed"] == "" ? "v" : key, "its value", "", "e:" key)
        text = text ENVIRON["keyed"]
    }
    function a_log(id, k, has_panel,   i, n, entry, key, seen) {
        log_page(k); record(id, k "\tlog")
        if (!has_panel || ENVIRON["log"] != "") return
        n = split(entries, entry, " "); split("", seen)
        for (i = 1; i <= n; i++) {
            key = "k" entry[i]
            log_panel(key, seen[key] + 0); record(id, k "\tlog\tpanel\t" key (seen[key] && !is("which", "no") ? "\t" seen[key] : ""))
            seen[key]++
        }
    }
    function heading(words) { say(words); span(1, length(words), 6) }
    function row(key, deep, what, at, size, type, value, about, edit) { # every row as wide as the widest, folded or not
        say(sprintf("%-14s  %-6s  %-4s  %-8s  %s", sprintf("%" (deep * 2) "s%s", "", what), at, size, type, value))
        span(deep * 2 + 1, length(what), "", key, what " of " about)
        span(31, length(type), 5)
        span(41, length(value), 3, key, "the value of " what, "", edit)
    }
    function parts_panel(id, about,   n) {
        start()
        if (about == "k7") return
        if (!is("parts", "bare")) say("about " about)
        if (about == "k6") return
        if (about != "k5") {
            heading("fields")
            heading(sprintf("%-14s  %-6s  %-4s  %-8s  %s", "name", "offset", "size", "type", "value"))
            row("k1", 0, "title", "0x00", 16, "text", "\"one\"", about)
            row("k2", 0, "count", "0x10", 4, "number", "60", about, "e:k2")
            row("k3", 0, "home", "0x18", 16, "record", "{ two, { 3 } }", about)
            row("k3.city", 1, "city", "0x18", 12, "text", "\"two\"", about)
            row("k3.zip", 1, "zip", "0x24", 4, "record", "{ 3 }", about)
            row("k3.zip.code", 2, "code", "0x24", 4, "number", "3", about)
            row("k4", 0, "next", "0x28", 8, "record", "nothing", about)
            for (n = 1; about == "k8" && n <= 60; n++) row("m" n, 0, "more" n, sprintf("0x%x", 40 + n * 8), 8, "number", n, about)
            say("")
        }
        heading("read as")
        heading("type    value  in hex")
        say("number  60     0x3c"); span(1, 6, 5); span(9, 2, 3)
        say("text    <      0x3c"); span(1, 4, 5); span(9, 1, 2)
        say("")
        if (id == "d/a.txt") {
            heading("source")
            say("a line of its own")
            say("first seen in b"); span(15, 1, "", "", "", "d/b.txt", "", "", "bytes", 1)
        }
    }
    function in_parts(id,   k, old) {
        old = is("parts", "old")
        print "a\t" id "\ttabs\trows\\t1\\t\\tfirst panel" (old ? "" : " parts") "\\nbytes\\t1\\t\\t" (old ? "" : "tint")
        start()
        for (k = 1; k <= 8; k++) { say("k" k "  a line of " id); span(1, 2, "", "k" k, "the note of k" k) }
        record(id, "1\trows")
        start(); bytes(); record(id, "1\tbytes")
        for (k = 1; k <= 8; k++) { parts_panel(id, "k" k); record(id, "1\trows\tpanel\tk" k) }
    }
    function box(id, name, h, lines, x, y, high) {
        print "n\t" id "\td\tfile\t" h "\t1\t" lines "\t" name
        print "b\t" id "\t" x "\t" y "\t24\t" high "\t0\t1\t20"
        print "t\t" id "\tone line\\nanother line\\n\t\t"
    }
    BEGIN {
        entries = ENVIRON["before"]
        for (n = 1; n <= 60; n++) entries = entries " " n
        entries = entries " " ENVIRON["after"]
        print "n\t.\t\tdir\th0\t0\t0\tlogs\nn\td\t.\tdir\th1\t0\t0\td"
        print "b\t.\t0\t0\t100\t60\t8\t0\t0\nb\td\t4\t10\t90\t46\t6\t0\t0"
        if (!is("without", "a")) box("d/a.txt", "a.txt", "h2", 2, 8, 20, 6)
        box("d/b.txt", "b.txt", "h3", 1, 40, 20, 4)
        if (ENVIRON["parts"] != "") { in_parts("d/a.txt"); in_parts("d/b.txt"); exit }
        if (!is("without", "a")) {
            print "a\td/a.txt\ttabs\tlog\\t" ENVIRON["pages"] "\\t\\tend panel" (is("flags", "") ? "" : " " ENVIRON["flags"]) (is("without", "events") ? "" : "\\nevents\\t1\\t3 of them") "\\nyaml\\t1\\tcan\047t be read"
            for (n = 1; n <= ENVIRON["pages"]; n++) a_log("d/a.txt", n, 1)
            if (!is("without", "events")) { plain_page("d/a.txt", "events", 1); record("d/a.txt", "1\tevents") }
            plain_page("d/a.txt", "yaml", 1); record("d/a.txt", "1\tyaml")
            for (n = 1; !is("find", "") && n <= 2; n++) {
                start(); say("found by " ENVIRON["find"] ": 2, and that is all")
                say("entry 7 of page 1"); span(1, 7, 3, "k7", "entry 7")
                say("entry 8 of page 1"); span(1, 7, 3, "k8", "entry 8")
                record("d/a.txt", n "\tlog\tfind\t" ENVIRON["find"] "\t2")
            }
        }
        print "a\td/b.txt\ttabs\tlog\\t1\\tnone\\nevents\\t1\\nyaml\\t3\\t\\tstrange first"
        a_log("d/b.txt", 1, 0)
        plain_page("d/b.txt", "events", 1); record("d/b.txt", "1\tevents")
        for (y = 1; y <= 3; y++) { plain_page("d/b.txt", "yaml", y); record("d/b.txt", y "\tyaml") }
        if (is("with", "far")) {
            box("d/far.txt", "far.txt", "h7", 1, 60, 40, 4)
            print "a\td/far.txt\ttabs\tlog\\t1\\t\\tpanel"
            a_log("d/far.txt", 1, 1)
        }
    }' > "$map.new" && mv "$map.new" "$map"
