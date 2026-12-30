#!/bin/sh
# ask-map.sh APP AGENT SOURCE: an agent asks for a map that a window shows (docs/agents.md). It gets nothing before the user
# has clicked Allow, and nothing after they took it back. A real lopan-agent and a real window, without a screen; SOURCE is
# tests/test-source.c, built. How the line behaves is tested in unit.c (test_reader), and the way there, too (test_desk).
set -eu
app=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
agent=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
source=$(cd "$(dirname "$3")" && pwd)/$(basename "$3")
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config" LOPAN_SETTINGS="$t/settings"
export LC_ALL=C SDL_VIDEODRIVER=dummy CLAUDE_CONFIG_DIR="$t/claude" LOPAN_FROM=claude CLAUDE_CODE_SESSION_ID=0f0b41c8
unset COPILOT_AGENT_SESSION_ID CLAUDE_PID || true
desks=$t/state/lopan/maps
bad=0
check() { # WHAT, CONDITION
    if eval "$2"; then echo "ok    ask: $1"; else echo "FAIL  ask: $1"; bad=1; fi
}

# a shop: `web` has a tab of 90 events with a panel in two parts, something hidden in the second, and a tab with a link
{
    printf 'n\t.\t\tdir\th0\t0\t0\tshop\nn\tweb\t.\tservice\th1\t0\t0\tweb front\nn\tdb\t.\tservice\th2\t0\t0\tdatabase\n'
    printf 'n\tq\t.\tgroup\th3\t0\t0\tqueue\nn\tq/a\tq\tservice\th4\t1\t2\tworker a\n'
    printf 'e\ttalks\tweb\tdb\t7\na\t.\tlayer:load\ttint\na\t.\tlayer-about:load\tShare of a processor, percent.\na\tweb\tload\t70\na\tdb\tload\t95\na\tq/a\tload\t5\n'
    printf 'a\tweb\ttabs\tevents\\t2\\t12\\tpanel parts find find-seen end\\nabout\\t1\\t\\tfind\\nold\\t3\\t\\tfind\\nlong\\t1\\ncut\\t1\n'
    printf 'b\t.\t0\t0\t100\t60\t6\t0\t0\nb\tweb\t4\t10\t40\t20\t0\t0\t0\nb\tdb\t50\t10\t45\t20\t0\t0\t0\n'
    printf 'b\tq\t4\t35\t40\t20\t4\t0\t0\nb\tq/a\t6\t42\t10\t8\t0\t0\t0\nt\tq/a\tstate  idle\\nsince  noon\\n\n'
    awk 'BEGIN { t = "NAME  WHEN  WHAT\\n"; s = "1\\t1\\t16\\t6\\n"
        for (i = 1; i <= 90; i++) {
            t = t sprintf("e%d  12:%02d  something happened to number %d and went on for a while\\n", i, i % 60, i)
            s = s sprintf("%d\\t1\\t%d\\t\\tk%d\\tan event\\n", i + 1, length("e" i), i)
        }
        printf "t\tweb\t%s\t%s\t\t2\tevents\n", t, s }'
    printf 't\tweb\tkind  web\\nbacked by database\\n\t2\\t11\\t8\\t\\t\\t\\tdb\\n\t\t1\tabout\n'
    awk 'BEGIN { t = "NAME  WHAT\\n"
        for (i = 1; i <= 60; i++) t = t sprintf("p%d  a Pod by number\\n", i)
        for (i = 0; i < 300; i++) t = t "words "
        printf "t\tweb\t%sneedle ends it\\n\t1\\t1\\t10\\t6\\n\t\t1\tlong\n", t }'
    printf 't\tweb\tNAME  NOTE\\na  a long note that…\\n\t\t\t1\tcut\n'
    printf 't\tweb\tk90 failed\\nWhy\\nno room\\nWhere\\nhost 3\\npassword ****\\n\t2\\t1\\t3\\t6\\n4\\t1\\t5\\t6\\n6\\t11\\t4\\t1\\t\\t\\t\\t\\t\\t\\t\\t\\tshown\\n\t\t2\tevents\tpanel\tk90\n'
    printf 't\tweb\tk90 failed\\nWhy\\nno room\\n\t2\\t1\\t3\\t6\\n\t\t1\tevents\tpanel\tk90\n'
    printf 't\tweb\tfound 1\\ne90  gone wrong\\n\t2\\t1\\t3\\t\\tk90\\tan event\\n\t\t1\tevents\tfind\twrong\n'
    printf 'find\tlost\t0\nfind\tlost\tweb\tlost event\tevent\tin web front\tevents\t2\tk90\n'
} > "$t/shop"
mkdir "$t/code"
echo 'int main(void) { return 0; }' > "$t/code/a.c"

call() { # ID TOOL ARGUMENTS
    printf '{"jsonrpc":"2.0","id":%s,"method":"tools/call","params":{"name":"%s","arguments":%s}}\n' "$1" "$2" "$3"
}
# M: the first letters of the window's desk, waited for
the_map() {
    M=""
    for _ in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 34 35 36 37 38 39 40; do
        M=$(ls "$desks" 2>/dev/null | sed -n 's/^\([0-9a-f]\{6\}\)[0-9a-f]\{6\}\.lock$/\1/p' | head -1)
        [ -z "$M" ] || return 0
        sleep 0.25
    done
}
window() { # SCRIPT
    : > "$t/shop.asked"
    "$app" "$t/shop" --with "$source" --size 1300x860 --script "$1" -- flags=find > "$t/said" 2> "$t/err" || true
}
answer() { # ID: what the agent was told
    grep "^{\"jsonrpc\":\"2.0\",\"id\":$1," "$t/out" | sed 's/\\n/|/g; s/\\"/"/g; s/.*"text":"//; s/"}\],"isError.*//'
}
# where Allow and the sign are, asked of the window: a word in its picture has no place, so by trying the line's right half
allow="" ; line="reader claude|0f0b||why; wait 2"
for y in 60 80 90 100 110 120; do
    [ -z "$allow" ] || break
    window "$line; click 960 $y; state"
    ! grep -q '^reader yes' "$t/said" || allow="960 $y"
done
check "the line's Allow is found (at $allow)" '[ -n "$allow" ]'
sign="30 836"

# asked, then allowed, then read
(
    the_map
    call 1 maps '{"why":"to see why web is slow"}'
    call 2 read "{\"map\":\"$M\",\"place\":\"web\"}"
    call 3 maps '{"why":"again"}'
    call 4 inside "{\"map\":\"$M\",\"by\":\"load\"}"
    call 5 describe "{\"map\":\"$M\",\"place\":\"q/a\"}"
    call 6 read "{\"map\":\"$M\",\"place\":\"web\"}"
    call 7 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"events\",\"from\":1}"
    call 8 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"events\",\"key\":\"k90\"}"
    call 9 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"events\",\"key\":\"k90\",\"part\":\"Where\"}"
    call 10 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"events\",\"key\":\"gone\"}"
    call 11 find "{\"map\":\"$M\",\"query\":\"lost\"}"
    call 12 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"about\"}"
    call 13 inside "{\"map\":\"$M\"}"
    call 14 mentions "{\"map\":\"$M\",\"place\":\"web\"}"
    call 15 find '{"query":"main"}'
) | "$agent" mcp "$t/code" > "$t/out" 2>/dev/null &
again=""; for _ in 1 2 3 4 5 6 7 8 9 10; do again="$again; desk"; done
window "desk; desk; state; sh cp $t/shop.asked $t/before; wait 2; click $allow$again; sh sleep 0.5; click $sign; desk; state; desk; sh sleep 0.5; key f; state"
wait
out=$(answer 1)$(answer 2)
check "before a yes it hears that the user was asked, and of the map nothing (got: $out)" \
    'echo "$out" | grep -q "^1 map is open that you may not read yet.*You may not read this map yet" && ! echo "$out" | grep -q "shop\|test-source\|web"'
check "nor has anything been asked of the source for it" '! grep -q "^files\|^find" "$t/before"'
check "the line says who asks" 'grep -q "^reader asked claude 0f0b" "$t/said"'
check "then maps names it (got: $(answer 3))" 'answer 3 | grep -q "^map [0-9a-f]\{6\}: $t/shop flags=find, 5 things|dir  shop"'
check "inside goes by a measure of the map (got: $(answer 4))" 'answer 4 | grep -q "highest load first (load: Share of a processor, percent.)|  service  database  id db  load 95|  service  web front  id web  load 70|"'
check "of what has no value the first in it, and where that is" 'answer 4 | grep -q "  group  queue  id q  load 5 (in it: service  worker a  id q/a)  (1 inside)|"'
check "describe has the text (got: $(answer 5))" 'answer 5 | grep -q "in group  queue  id q|.*| state  idle|"'
check "a tab whose end matters is read from the end" 'answer 6 | grep -q "NAME  WHEN  WHAT|\.\.\.|.*\[k90\]|lines [0-9]* to 91 of 91"'
check "and from its beginning when asked, 4 KB, with how to go on" 'answer 7 | grep -q "|e1  12:01 .*\[k1\]|.*go on with from=[0-9]*|$" && [ "$(answer 7 | wc -c)" -lt 4500 ]'
check "a key: its line, and the first part of what there is to say (got: $(answer 8))" 'answer 8 | grep -q "line 91: e90 .*|k90 failed|Why|no room|other parts (part=...): Where (2 lines)|"'
check "another part; what is hidden stays hidden (got: $(answer 9))" 'answer 9 | grep -q "Where|host 3|password \*\*\*\*|.*Only the user can have it shown" && ! grep -q "shown" "$t/shop.asked"'
check "a key that is gone: said, and no other's panel (got: $(answer 10))" 'answer 10 | grep -q "The key gone isn.t on this page" && ! grep -q "panel	gone" "$t/shop.asked"'
check "find says where in a thing it is (got: $(answer 11))" 'answer 11 | grep -q -- "-> web tab=events page=2 key=k90|"'
check "a link says where it leads (got: $(answer 12))" 'answer 12 | grep -q "backed by database  -> db|"'
check "taken back, it gets nothing more (got: $(answer 13))" '[ "$(answer 13)" = "Not allowed." ] && grep -q "^reader no claude" "$t/said"'
check "mentions is for code alone" 'answer 14 | grep -q "it takes no"'
check "and the project's code is read as ever, without a map" 'answer 15 | grep -q "main  a.c:1"'
check "nothing is left behind" '[ -z "$(ls "$desks")" ]'

# somebody who writes another's id beside a word of their own is somebody else: a new line, and no answer
(
    the_map
    call 1 maps '{"why":"a"}'
    call 2 maps '{"why":"b"}'
    sleep 3
) | "$agent" mcp "$t/code" > "$t/out" 2>/dev/null &
cat > "$t/forge.sh" <<X
cd "$desks"
reader=\$(ls | sed -n 's/^r-\(.*\)\.lock$/\1/p')
desk=\$(ls | sed -n 's/^\([0-9a-f]\{12\}\)\.lock$/\1/p')
printf 'ask\t1\nreader\t%s\nword\t0123456789ab\nfrom\tclaude\ntool\tinside\n' "\$reader" > "\$desk.q-0123456789ab"
X
window "desk; wait 2; click $allow; desk; state; sh sh $t/forge.sh; desk; sh cat $desks/*.a-0123456789ab; state"
wait
told=$(grep '^asked\|^ok\|^reader' "$t/said" | cut -f1 | sort | tr '\n' ' ') # (what sh prints comes before what lopan had said)
check "with another's id and no word of theirs one is asked about anew, and told nothing (got: $told)" \
    '[ "$told" = "asked reader asked claude reader yes claude 0f0b reader yes claude 0f0b " ]'

# what is found in all of a tab, and then its key, also on a page that doesn't have it; a map of many boxes named whole;
# and after /clear, another session in the same program, the yes is over
{
    cat "$t/shop"
    i=0
    while [ $i -lt 30 ]; do printf 'n\tbox/%s\t.\tservice\th%s\t0\t0\ta box with a rather long name, number %s\n' $i $i $i; i=$((i + 1)); done
} > "$t/shop.big"
cp "$t/shop" "$t/shop.was"
mv "$t/shop.big" "$t/shop"
(
    the_map
    call 1 maps '{"why":"a"}'
    call 2 maps '{"why":"a"}'
    call 3 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"events\",\"find\":\"wrong\"}"
    call 4 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"events\",\"find\":\"wrong\",\"key\":\"k90\"}"
    call 5 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"events\",\"page\":1,\"key\":\"k90\"}"
    call 7 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"old\",\"find\":\"password=12\"}"
    call 8 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"about\",\"find\":\"DATABASE\"}"
    call 9 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"about\",\"find\":\"password=12\"}"
    call 10 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"long\",\"find\":\"pod\"}"
    call 11 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"long\",\"find\":\"pod\",\"from\":42}"
    call 12 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"long\",\"find\":\"needle\"}"
    call 14 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"cut\",\"find\":\"ends it\"}"
    # the last of them is answered first: what is asked after this comes from another session, which has no yes
    for _ in $(seq 300); do ! grep -q '"id":14,' "$t/out" || break; sleep 0.1; done
    # (what the hook leaves when a session begins, under the number of who started both: this shell)
    printf '7777aaaa\tmended\trests\t1\n' > "$t/of"
    for p in "$t/state/lopan/sessions"/of-*; do cp "$t/of" "$p"; done
    call 6 inside "{\"map\":\"$M\"}"
    sleep 2 # (it goes on: who has ended isn't in the line any more, and a slow window looks later)
) | sh -c 'mkdir -p "$1/state/lopan/sessions"; printf "0f0b41c8\\t\\trests\\t1\\n" > "$1/state/lopan/sessions/of-$$"; "$2" mcp "$1/code"; :' sh "$t" "$agent" > "$t/out" 2>/dev/null &
window "desk; wait 2; click $allow; desk; desk; desk; desk; desk; desk; desk; desk; desk; desk; desk; state; desk; state; desk; state; desk; state; sh sleep 0.5"
wait
rm -rf "$t/state/lopan/sessions"
mv "$t/shop.was" "$t/shop"
check "maps comes whole, however long (it has $(answer 2 | wc -c) bytes)" '[ "$(answer 2 | tr "|" "\n" | grep -c "a box with a rather long name, number [0-9]*  id box/[0-9]*$")" = 30 ]'
check "what is found in all of a tab has its keys (got: $(answer 3))" 'answer 3 | grep -q "of what was found for wrong.*e90  gone wrong  \[k90\]"'
check "and by its key there is more (got: $(answer 4))" 'answer 4 | grep -q "line 2: e90  gone wrong.*k90 failed|Why|no room"'
check "its key on a page without it: the source isn't asked (got: $(answer 5))" 'answer 5 | grep -q "Name the page, or the find, where it stood"'
check "a tab that may find by what it hides: an agent's guess never reaches the source (got: $(answer 7))" \
    'answer 7 | grep -q "An agent can.t look through all of this tab" && ! grep -q "password" "$t/shop.asked"'
check "a tab of one page is looked through here, whatever its flags (got: $(answer 8))" \
    'answer 8 | grep -q "|1 of its 2 lines has DATABASE:|line 2: backed by database  -> db|"'
check "what isn't on it: said, and that this is all (got: $(answer 9))" 'answer 9 | grep -q "|0 of its 2 lines have password=12. That is all there is"'
check "nor on a page that cuts its values short: that is said, and not that this is all (got: $(answer 14))" \
    'answer 14 | grep -q "0 of its 2 lines have ends it. There is only this page, but values on it are cut short"'
check "many of them: 40, under their heading, with how to go on (got: $(answer 10 | tail -c 90))" \
    'answer 10 | grep -q "|60 of its 62 lines have pod:|line 1: NAME  WHAT|line 2: p1 .*|line 41: p40 .*|and 20 more; go on with from=42|"'
check "and the rest from there (got: $(answer 11 | tail -c 60))" 'answer 11 | grep -q "line 1: NAME  WHAT|line 42: p41 .*|line 61: p60  a Pod by number|$"'
check "a match far on in a long line is shown (got: $(answer 12 | tail -c 60))" 'answer 12 | grep -q "further on in it, at byte [0-9]*: .*words needle ends it|"'
asked=$(answer 6)
check "after /clear the yes is over, and the line names the session of now (got: $asked; $(grep '^reader' "$t/said" | tr '\n' ' '))" \
    'echo "$asked" | grep -q "^You may not read this map yet" && [ "$(grep "^reader" "$t/said" | tail -1)" = "reader asked claude 7777 \"mended\"" ]'

# a page that changed between two parts of it, as long as before; and a list whose values did
(
    the_map
    call 1 maps '{"why":"a"}'
    call 2 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"events\",\"from\":1}"
    call 3 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"events\",\"page\":2,\"from\":55}"
    call 4 inside "{\"map\":\"$M\",\"by\":\"load\"}"
    call 5 read "{\"map\":\"$M\",\"place\":\"web\",\"tab\":\"events\",\"from\":55}"
    call 6 inside "{\"map\":\"$M\",\"by\":\"load\",\"from\":2}"
    call 7 inside "{\"map\":\"$M\",\"by\":\"changes\"}"
    call 8 inside "{\"map\":\"$M\",\"by\":\"changes\"}"
) | "$agent" mcp "$t/code" > "$t/out" 2>/dev/null &
cp "$t/shop" "$t/shop.was"
sed -e 's/number 7 and/number 8 and/' -e 's/load	95/load	96/' -e 's/^n	q\/a	.*h4.*/&!/' -e 's/^n	db	.*/&\nn	db\/new	db	service	h8	0	0	table\na	db\/new	load	99/' "$t/shop" > "$t/shop.new"
window "desk; wait 2; click $allow; desk; desk; desk; sh mv $t/shop.new $t/shop; refresh; wait 1; desk; desk; desk; desk; sh sleep 0.5"
wait
mv "$t/shop.was" "$t/shop"
check "going on with a page as it was, nothing is said (got: $(answer 3 | cut -c1-60))" '[ -n "$(answer 2)" ] && ! answer 3 | grep -q "changed since"'
check "a page of as many lines with another number in it: said (got: $(answer 5 | cut -c1-60))" 'answer 5 | grep -q "^(This has changed since"'
check "and a list with another value (got: $(answer 6 | cut -c1-60))" '! answer 4 | grep -q "changed since" && answer 6 | grep -q "^(This has changed since"'
check "what changed on it since it first asked, told once (got: $(answer 7))" \
    '[ "$(answer 7 | sed "s/map, [0-9]* seconds* ago/map/" | tr -s " ")" = "Since you first looked at this map: 1 new, 1 different.| new service table id db/new| different service worker a! id q/a|" ] && answer 8 | grep -q "nothing changed"'

until_there() { # CONDITION
    for _ in $(seq 60); do
        eval "$1" && return 0
        sleep 0.1
    done
    return 1
}
root=shop
# show with a map: before the yes nothing, not even whether there is such a place; then the window moves, and says what is none
(
    the_map
    call 1 show "{\"map\":\"$M\",\"place\":\"q/a\"}"
    call 2 show "{\"map\":\"$M\",\"place\":\"nowhere\"}"
    call 3 maps '{"why":"a"}'
    call 4 show "{\"map\":\"$M\",\"place\":\"q/a\",\"why\":\"this one idles\"}"
    call 5 show "{\"map\":\"$M\",\"places\":[\"web\",\"nowhere\"]}"
    call 6 show "{\"map\":\"$M\",\"place\":\"nowhere\"}"
    until_there '[ -n "$(answer 3)" ]'
    call 8 inside "{\"map\":\"$(answer 3 | sed -n 's/^map [^:]*: \(.*\), [0-9]* things.*/\1/p' | head -1)\",\"place\":\"$root\"}"
    call 9 show "{\"map\":\"$M\",\"place\":\"$root\"}"
) | "$agent" mcp "$t/code" > "$t/out" 2>/dev/null &
window "desk; desk; state; wait 2; click $allow; desk; desk; state; desk; desk; desk; desk; sh sleep 0.5"
wait
check "show gets nothing before the yes (got: $(answer 1); $(answer 2))" \
    'answer 1 | grep -q "^You may not read this map yet" && [ "$(answer 1)" = "$(answer 2)" ]'
check "then the map goes there (got: $(answer 4))" \
    '[ "$(answer 4)" = "Shown to the user." ] && [ "$(grep "^selected" "$t/said" | tail -1)" = "selected q/a" ]'
check "the map by what it is of, and its root by its name (got: $(answer 8 | head -1); $(answer 9))" \
    'answer 8 | grep -q "^dir  shop.*inside" && [ "$(answer 9)" = "Shown to the user." ]'
check "and what of several is none (got: $(answer 5))" 'answer 5 | grep -q "^Shown to the user. No places here, and left out: nowhere.$"'
check "a place that isn.t on it: said (got: $(answer 6))" 'answer 6 | grep -q "^No place nowhere on this map."'

# The user writes to a session from this map: that lets it read, by a word that lies with the message. Not before the message was
# handed on, and once: another program that brings the same word later is asked about
forged() { # NUMBER: a question with that word, from a program that is another
    word=$(cut -f6 "$t/state/lopan/sessions"/*.mail | head -1)
    reader=$(ls "$desks" | sed -n 's/^r-\([0-9a-f]*\)\.lock$/\1/p' | head -1)
    desk=$(ls "$desks" | sed -n 's/^\([0-9a-f]\{12\}\)\.lock$/\1/p' | head -1)
    printf 'ask\t1\nreader\t%s\nword\taaaaaaaaaaaa\nfrom\tclaude\nsession\t0f0b41c8\npass\t%s\ntool\tmaps\n' "$reader" "$word" > "$t/question"
    [ "${#word}" = 12 ] && [ "${#reader}" = 12 ] && mv "$t/question" "$desks/$desk.q-$1"
    said=$desks/$desk.a-$1
    ! until_there '[ -f "$said" ]' || cut -f1 "$said" | head -1 >> "$t/forged"
}
rm -rf "$t/state/lopan/sessions" "$t/state/lopan/inbox"
: > "$t/forged"
(
    printf '{"jsonrpc":"2.0","id":100,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"claude-code","version":"1"}}}\n'
    the_map
    call 1 maps '{"why":"so that this program has a name there"}'
    until_there '[ -f "$t/written" ]'
    forged 111111111111
    printf '{"jsonrpc":"2.0","method":"notifications/initialized"}\n'
    until_there 'grep -q "^got" "$t/state/lopan/inbox"/*'
    call 2 read "{\"map\":\"$M\",\"place\":\"db\"}"
    until_there '[ -n "$(answer 2)" ]'
    forged 222222222222
) | sh -c 'mkdir -p "$1/state/lopan/sessions"; printf "0f0b41c8\\t\\trests\\t1\\t0\\n" > "$1/state/lopan/sessions/of-$$"; "$2" mcp "$1/code"; :' sh "$t" "$agent" > "$t/out" 2>/dev/null &
window "desk; refresh; type i; key enter; state; wait 2; type why; key enter; sh touch $t/written; desk; state; desk; state; desk; state; sh sleep 0.5"
wait
check "beside the line stands that it may then read (got: $(grep "^chat_reads" "$t/said" | head -1))" '[ "$(grep "^chat_reads" "$t/said" | head -1)" = "chat_reads may" ]'
check "before the message is handed on its word gives nothing, nor a second time (got: $(tr "\n" " " < "$t/forged"))" '[ "$(tr "\n" " " < "$t/forged")" = "asked asked " ]'
check "the session it went to reads, without a click (got: $(answer 2 | cut -c1-60))" 'answer 2 | grep -q "database" && [ "$(grep -c "^reader yes" "$t/said")" -ge 1 ]'

# the leave taken out once the message was handed on, and put in again for the next one: the word it had gives nothing any more
rm -rf "$t/state/lopan/sessions" "$t/state/lopan/inbox" "$t/written"
(
    printf '{"jsonrpc":"2.0","id":100,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"claude-code","version":"1"}}}\n'
    the_map
    printf '{"jsonrpc":"2.0","method":"notifications/initialized"}\n'
    until_there '[ -f "$t/written" ]'
    call 2 read "{\"map\":\"$M\",\"place\":\"db\"}"
    until_there '[ -n "$(answer 2)" ]'
) | sh -c 'mkdir -p "$1/state/lopan/sessions"; printf "0f0b41c8\\t\\trests\\t1\\t0\\n" > "$1/state/lopan/sessions/of-$$"; "$2" mcp "$1/code"; :' sh "$t" "$agent" > "$t/out" 2>/dev/null &
at=$(sed -n 's/^reads_at \([0-9]*\) \([0-9]*\)$/\1 \2/p' "$t/said" | head -1)
window "desk; refresh; type i; key enter; state; wait 2; type why; key enter; sh sleep 1; refresh; click $at; state; click $at; state; sh touch $t/written; desk; state; sh sleep 0.5"
wait
check "taken out after it was handed on, the leave is gone (got: $(grep "^chat_reads\|^reader" "$t/said" | tr "\n" " "); $(answer 2 | cut -c1-40))" 'grep -q "^got" "$t/state/lopan/inbox"/* && grep -q "^chat_reads may not" "$t/said" && [ "$(grep "^chat_reads" "$t/said" | tail -1)" = "chat_reads may" ] && answer 2 | grep -q "^You may not read this map yet"'

# the sessions that work in a folder the source names stand first; what one on another machine says of folders is meant for there
rm -rf "$t/state/lopan/sessions"
mkdir -p "$t/state/lopan/sessions" "$t/code2"
running() { # NAME FOLDER: a session of that name, for 12 s or until $t/enough is there
    (
        printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"claude-code","version":"1"}}}\n'
        for _ in $(seq 120); do [ -f "$t/enough" ] || sleep 0.1; done
    ) | sh -c 'printf "%s\\t%s\\trests\\t1\\t0\\n" "$3" "$3" > "$1/state/lopan/sessions/of-$$"; "$2" mcp "$4"; :' sh "$t" "$agent" "$1" "$2" > /dev/null 2>&1 &
}
first() { # LOCATION WORD...: whom the first row of the list is
    at=$1
    shift
    LOPAN_SETTINGS="$t/box" "$app" "$at" --with "$source" --size 1300x860 --script "refresh; type i; key enter; state" -- flags=find "$@" 2> "$t/err" | sed -n 's/^chat_to //p'
}
printf 'remote.box env\n' > "$t/box"
running older "$t/code"
sleep 1.2 # (which is the newer is told by the second)
running newer "$t/code2"
until_there '[ "$(ls "$t/state/lopan/sessions" | grep -c "\.about$")" = 2 ]' || true
got="$(first "$t/shop") $(first "$t/shop" "folder=$t/none" "folder=$t/code/") $(first "$t/shop" folder=/ folder=code) $(first "box:$t/shop" "folder=$t/code")"
touch "$t/enough"
wait
check "a folder the source names puts its sessions first, if it is one here (got: $got)" '[ "$got" = "newer older newer newer" ]'

# Claude Code without the hook, or the flag, that hands a message on isn't offered as one to write to. And one
# that never said that it runs, as before 0.11, is found by its program: here it says so elsewhere. (Linux: /proc)
if [ -r /proc/self/cmdline ]; then
    rm -rf "$t/state/lopan/sessions" "$t/enough"
    mkdir -p "$t/state/lopan/sessions" "$t/plain" "$t/flagged" "$t/older" "$t/state2"
    cp "$(readlink -f /proc/$$/exe)" "$t/claude"
    started() { # FOLDER STATE [WORD]: by a program called claude, for 15 s or until $t/enough is there
        (
            printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"claude-code","version":"1"}}}\n'
            for _ in $(seq 150); do [ -f "$t/enough" ] || sleep 0.1; done
        ) | (cd "$t/$1" && XDG_STATE_HOME="$2" exec "$t/claude" -c '"$1" mcp; :' sh "$agent" ${3-}) > /dev/null 2>&1 &
    }
    started plain "$t/state"
    started flagged "$t/state" server:lopan
    started older "$t/state2"
    until_there '[ "$(ls "$t/state/lopan/sessions" | grep -c "\.about$")" = 2 ]' || true
    sleep 6 # (one that has only just begun may be about to say so)
    "$app" "$t/shop" --with "$source" --size 1300x860 --script "older; refresh; type i; state" 2> "$t/err" > "$t/said"
    got="$(sed -n "s|^sessions |can |p; s|^chat_pale .*/\([a-z]*\): |\1: |p" "$t/said" | grep "^can\|^plain\|^flagged\|^older" | tr "\n" ";")"
    check "not set up Claude can't be written to, and one of an older lopan is there with its folder (got: $got)" \
        '[ "$got" = "can 1;plain: not set up yet: see below;older: Started with an older lopan: start them again;" ]'
    "$app" "$t/shop" --with "$source" --size 1300x860 --script "refresh; type i; state" 2> "$t/err" > "$t/said"
    check "a window that a script drives doesn't look for the older by itself" '! grep -q "^chat_pale.*older" "$t/said"'
    touch "$t/enough"
    wait
fi

# two maps in one window: the yes is for the one that the line named, and what is asked of the other is asked of the user anew
sed 's/web front/the counter/; s/shop/bank/' "$t/shop" > "$t/bank"
bank=$(printf -- '--with=%s\t%s\tflags=find' "$source" "$t/bank")
one_of() { ls "$desks" 2>/dev/null | sed -n 's/^\([0-9a-f]\{6\}\)[0-9a-f]\{6\}\.lock$/\1/p' | grep -v "^$1$" | head -1; }
(
    the_map
    first=$M
    call 1 read "{\"map\":\"$first\",\"place\":\"web\"}"
    call 2 read "{\"map\":\"$first\",\"place\":\"web\"}"
    second=""
    for _ in $(seq 80); do second=$(one_of "$first"); [ -z "$second" ] || break; sleep 0.25; done
    echo "$first $second" > "$t/both"
    call 3 read "{\"map\":\"$second\",\"place\":\"web\"}"
    call 4 read "{\"map\":\"$first\",\"place\":\"web\"}"
) | "$agent" mcp "$t/code" > "$t/out" 2>/dev/null &
window "desk; wait 2; click $allow; desk; state; tab $bank; desk; state; worker window; turns 4; tab 1; state" # (the last is asked with the second in front)
wait
check "two maps in one window have a desk each (got: $(cat "$t/both"))" 'grep -q "^[0-9a-f]\{6\} [0-9a-f]\{6\}$" "$t/both"'
check "the first is allowed, and read (got: $(answer 2))" 'answer 2 | grep -q "web front"'
check "the second is not, by the same agent (got: $(answer 3))" 'answer 3 | grep -q "You may not read this map yet" && ! answer 3 | grep -q "counter"'
check "nor is the first one's yes gone: it is answered with the second in front, and of itself (got: $(answer 4))" 'answer 4 | grep -q "web front" && ! answer 4 | grep -q "counter"'
check "and the window says of each what holds there (got: $(grep "^reader" "$t/said" | tr "\n" ";"))" \
    '[ "$(grep "^reader" "$t/said" | head -2 | cut -d" " -f2 | tr "\n" " ")" = "yes asked " ]'

# no key says yes; and a window that a script drives has no desk by itself
window "reader claude|0f0b||why; wait 2; key enter; key tab; key enter; type y; wait 2; state; sh ls $desks"
check "no key says yes, and a script's window takes no questions" 'grep -q "^reader asked" "$t/said" && ! grep -q "\.lock" "$t/said"'
exit $bad
