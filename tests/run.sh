#!/bin/sh
# run.sh LOPAN: end-to-end tests on a small project made here.
set -eu
lopan=$(realpath "$1")
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
# nothing of the tests goes to the user's own cache or state
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config"
# nor is it an agent's that runs them: its session would stand in the messages
unset CLAUDE_CODE_SESSION_ID CLAUDE_PID COPILOT_AGENT_SESSION_ID
fails=0 last_check="the beginning" suite_ended=0
# a command that fails outside of a check ends the suite (set -e): said, and after what, or nobody knows what was not tried
over() {
    [ "$suite_ended" = 1 ] || printf 'FAIL  the suite stopped before its end; the last check was: %s\n' "$last_check"
    rm -rf "$t"
}
trap over EXIT
ok()   { printf 'ok    %s\n' "$1"; last_check=$1; }
fail() { printf 'FAIL  %s\n' "$1"; last_check=$1; fails=$((fails + 1)); }
skip() { printf 'SKIP  %s\n' "$1"; }                          # what this system can't try, and why
check() { if eval "$2"; then ok "$1"; else fail "$1"; fi; }    # name, shell condition
has()  { grep -qP "$2" "$1"; }                                 # file, pattern (tabs as \t)

p=$t/proj
mkdir -p "$p/src/util" "$p/docs"
cat > "$p/src/util/num.h" <<'X'
#ifndef NUM_H
#define NUM_H

#define internal static

/* what a number is */
typedef enum {
    Num_Zero,
    Num_Small = 1,
    Num_Big,
} NumKind;

struct Pair {
    int a, b;
};

typedef struct {
    struct Pair p;
    NumKind kind;
} Tagged;

extern int num_table[];

int num_add(int a, int b);
NumKind num_kind(int v);

#define NUM_SWAP(x, y) do { \
        int t_ = (x);       \
        (x) = (y);          \
        (y) = t_;           \
    } while (0)

#endif
X
cat > "$p/src/util/num.c" <<'X'
#include "num.h"

int num_table[] = { 1, 2, 3 };

static int limit = 10;

/* adds two numbers
 * (and nothing else) */
int num_add(int a, int b) {
    return a + b;
}

internal int helper(int v) {
    return v > limit ? num_table[0] : v;
}

__attribute__((noinline)) NumKind num_kind(int v) {
    if (helper(v) == 0) return Num_Zero;
    return v < 10 ? Num_Small : Num_Big;
}
X
cat > "$p/src/main.c" <<'X'
#include "util/num.h"
#include <stdio.h>

static int helper(int v) { return v * 2; }

typedef int (*op_fn)(int, int);
static const op_fn ops[] = { num_add };

int main(void) {
    int x = 1, y = 2;
    NUM_SWAP(x, y);
    struct Pair pr = { .a = x, .b = y };
    char const *s = "num_kind( // not a call";
    printf("%d %d %s\n", helper(num_add(pr.a, pr.b)), num_kind(x) == Num_Big, s);
    return ops[0](num_table[1], 2);
}
X
printf 'notes\n\nplain text, two lines\n' > "$p/docs/notes.md"
printf '\000\001\002binary' > "$p/docs/blob.bin"

# a comment at the end of a line of code is that line's, not the next definition's: two #defines stay two
dc=$t/defcomment
mkdir -p "$dc"
printf '#define ITEM_H 2 /* a row */\n#define COLS 3\n\nint f(void) { return COLS + ITEM_H; }\n' > "$dc/a.c"
got=$("$lopan" scan "$dc" 2>/dev/null | grep '^n' | cut -f2,6,7 | grep '#' | tr '\t\n' ' |')
check "scan: a comment ending a #define's line doesn't put it inside the next one (got: $got)" '[ "$got" = "a.c#COLS 2 2|a.c#ITEM_H 1 1|a.c#f 4 4|" ]'
"$lopan" scan "$p" > "$t/a.idx"
"$lopan" scan "$p" > "$t/b.idx"
check "scan is deterministic" 'cmp -s "$t/a.idx" "$t/b.idx"'
"$lopan" cat "$t/a.idx" > "$t/c.idx"
check "an index survives being read and written" 'cmp -s "$t/a.idx" "$t/c.idx"'

# the translations: each keeps the % fields of its English, in their order, and the spaces at its ends (another
# text is put beside them), and has every word of the window
for f in "$here/../lang/i18n/"*.txt; do
    l=$(basename "$f" .txt)
    bad=$(grep -v '^#' "$f" | awk -F'\t' '{ a = $1; b = $2; sa = ""; sb = "";
        while (match(a, /%(\.\*s|llu|\.0f|[sudg])/)) { sa = sa substr(a, RSTART, RLENGTH); a = substr(a, RSTART + RLENGTH) }
        while (match(b, /%(\.\*s|llu|\.0f|[sudg])/)) { sb = sb substr(b, RSTART, RLENGTH); b = substr(b, RSTART + RLENGTH) }
        if (sa != sb) print $1 }')
    check "translation $l keeps the % fields" '[ -z "$bad" ]'
    # (a full-width colon has its space in itself: "%u 步：")
    bad=$(grep -v '^#' "$f" | awk -F'\t' 'NF >= 2 {
        match($1, /^ */); a = RLENGTH; match($2, /^ */); b = RLENGTH
        match($1, / *$/); c = RLENGTH; match($2, / *$/); d = RLENGTH
        if (a != b || (c != d && !($2 ~ /：$/))) printf "[%s] [%s]; ", $1, $2 }')
    check "translation $l keeps the spaces at the ends ($bad)" '[ -z "$bad" ]'
    check "translation $l has every word of the window" '[ -z "$("$here/../tools/i18n-strings.sh" "$f")" ]'
done

# TypeScript names the file a module becomes: ./b.js is b.ts when there is no b.js
ts="$t/tsproj"; mkdir -p "$ts/src/lib" "$ts/src/ui"
printf 'export function clamp(x: number) { return x; }\n' > "$ts/src/lib/b.ts"
printf "import { clamp } from '../lib/b.js';\nexport const y = clamp(2);\n" > "$ts/src/ui/a.ts"
printf 'export const z = 1;\n' > "$ts/src/lib/c.js"
printf "import { z } from './c.js';\nexport const w = z;\n" > "$ts/src/lib/d.ts"
"$lopan" scan "$ts" > "$t/ts.idx"
check "an import of x.js finds x.ts" 'grep -q "^e	import	src/ui/a.ts[^	]*	src/lib/b.ts	" "$t/ts.idx"'
check "a real x.js is found first" 'grep -q "^e	import	src/lib/d.ts[^	]*	src/lib/c.js	" "$t/ts.idx"'

i=$t/a.idx
check "the root is the project"     'has $i "^n\t\\.\t\tdir\t[0-9a-f]{32}\t0\t0\tproj$"'
check "directories are nodes"       'has $i "^n\tsrc/util\tsrc\tdir\t"'
check "a text file has its lines"   'has $i "^n\tdocs/notes.md\tdocs\tfile\t[0-9a-f]{32}\t1\t3\tnotes.md$"'
check "a binary file has no text"   'has $i "^n\tdocs/blob.bin\tdocs\tfile\t[0-9a-f]{32}\t0\t0\t"'
check "a function, from its comment" 'has $i "^n\tsrc/util/num.c#num_add\tsrc/util/num.c\tfn\t[0-9a-f]{32}\t7\t11\tnum_add$"'
check "a function after an attribute" 'has $i "^n\tsrc/util/num.c#num_kind\tsrc/util/num.c\tfn\t"'
check "an enum by its typedef name" 'has $i "^n\tsrc/util/num.h#NumKind\tsrc/util/num.h\tenum\t[0-9a-f]{32}\t6\t11\t"'
check "a struct by its tag"         'has $i "^n\tsrc/util/num.h#Pair\tsrc/util/num.h\tstruct\t"'
check "an anonymous typedef struct" 'has $i "^n\tsrc/util/num.h#Tagged\tsrc/util/num.h\tstruct\t"'
check "a multi-line macro"          'has $i "^n\tsrc/util/num.h#NUM_SWAP\tsrc/util/num.h\tmacro\t"'
check "an initialized table"        'has $i "^n\tsrc/main.c#ops\tsrc/main.c\tvar\t"'
check "the text between symbols"    'has $i "^n\tsrc/util/num.h#@after:Tagged\tsrc/util/num.h\ttext\t[0-9a-f]{32}\t22\t25\t$"'
check "prototypes are not symbols"  '! has $i "^n\tsrc/util/num.h#num_add\t"'

check "a call across files"         'has $i "^e\tcall\tsrc/main.c#main\tsrc/util/num.c#num_add\t1\tname$"'
check "a call to a macro"           'has $i "^e\tcall\tsrc/main.c#main\tsrc/util/num.h#NUM_SWAP\t"'
check "a local static wins"         'has $i "^e\tcall\tsrc/main.c#main\tsrc/main.c#helper\t"'
check "a static of another file is not reachable" '! has $i "\tsrc/main.c#[a-z]*\tsrc/util/num.c#helper\t"'
check "a macro meaning static counts" 'has $i "^e\tcall\tsrc/util/num.c#num_kind\tsrc/util/num.c#helper\t"'
check "an enumerator is its enum"   'has $i "^e\tuse\tsrc/main.c#main\tsrc/util/num.h#NumKind\t"'
check "a type in a struct"          'has $i "^e\tuse\tsrc/util/num.h#Tagged\tsrc/util/num.h#Pair\t"'
check "a function in a table"       'has $i "^e\tuse\tsrc/main.c#ops\tsrc/util/num.c#num_add\t"'
check "an extern variable"          'has $i "^e\tuse\tsrc/main.c#main\tsrc/util/num.c#num_table\t"'
check "a name in a string is not a call" '! has $i "^e\tcall\tsrc/main.c#main\tsrc/util/num.c#num_kind\t2\t"'
check "a member is not a reference" '! has $i "^e\tuse\tsrc/main.c#main\tsrc/main.c#ops\t2"'
check "an include by path"          'has $i "^e\timport\tsrc/main.c#@head\tsrc/util/num.h\t1\tpath$"'
check "an include next to the file" 'has $i "^e\timport\tsrc/util/num.c#@head\tsrc/util/num.h\t"'

# a change in one function changes its hash and those above it, nothing else
cp -r "$p" "$t/proj2" && mv "$p" "$t/proj1" && mv "$t/proj2" "$p"
sed -i 's/return a + b;/return b + a;/' "$p/src/util/num.c"
"$lopan" scan "$p" > "$t/d.idx"
grep -P '^n\t' "$t/a.idx" | cut -f2,5 > "$t/h1"
grep -P '^n\t' "$t/d.idx" | cut -f2,5 > "$t/h2"
changed=$(diff "$t/h1" "$t/h2" | grep '^>' | cut -c3- | cut -f1 | tr '\n' ' ')
check "hashes change along one path (got: $changed)" '[ "$changed" = ". src src/util src/util/num.c src/util/num.c#num_add " ]'

# layout
"$lopan" layout "$t/a.idx" > "$t/a.lay"
"$lopan" layout "$t/a.idx" > "$t/b.lay"
check "layout is deterministic" 'cmp -s "$t/a.lay" "$t/b.lay"'
check "every node has a box" '[ "$(grep -cP "^n\t" "$t/a.idx")" = "$(grep -cP "^b\t" "$t/a.lay")" ]'
bad=$(awk -F'\t' '
    $1 == "n" { parent[$2] = $3; ids[++n] = $2 }
    $1 == "b" { x[$2] = $3; y[$2] = $4; w[$2] = $5; h[$2] = $6 }
    END {
        e = 0.011
        for (i = 1; i <= n; i++) {
            a = ids[i]; p = parent[a]
            if (p != "" && (x[a] < x[p] - e || y[a] < y[p] - e || x[a] + w[a] > x[p] + w[p] + e || y[a] + h[a] > y[p] + h[p] + e)) bad++
            for (j = i + 1; j <= n; j++) {
                b = ids[j]
                if (parent[b] != p) continue
                if (x[a] < x[b] + w[b] - e && x[b] < x[a] + w[a] - e && y[a] < y[b] + h[b] - e && y[b] < y[a] + h[a] - e) bad++
            }
        }
        print bad + 0
    }' "$t/a.idx" "$t/a.lay")
check "children are inside their parent and apart ($bad bad)" '[ "$bad" = 0 ]'

# the page
"$lopan" html --root "$p/../proj1" "$t/a.idx" "$t/a.lay" > "$t/a.html"
(cd "$t" && "$lopan" map proj1 -o b.html 2>/dev/null) || true
# proj1 is named differently from proj only in the root's name
check "the page has the code in it" 'grep -q "return a + b;" "$t/a.html"'
check "the page has no marker left" '! grep -q "__LOPAN_DATA__" "$t/a.html"'
check "html needs boxes" '! "$lopan" html --root "$p" "$t/a.idx" > /dev/null 2>&1'
if command -v node > /dev/null 2>&1; then
    check "the page data is valid JSON" 'node -e "
        const s = require(\"fs\").readFileSync(process.argv[1], \"utf8\");
        const d = JSON.parse(s.split(\"<script type=\\\"application/json\\\" id=\\\"data\\\">\")[1].split(\"</script>\")[0]);
        if (d.nodes.length < 10 || d.files.length != 4 || d.edges.some(e => e[0] >= d.nodes.length)) process.exit(1);
        if (d.nodes.some((n, i) => n[0] >= i)) process.exit(1);      // parents come first
    " "$t/a.html"'
    # colours are read from what the frontend said only when asked for: the
    # same whether it said it just now or it was kept from the last time
    rm -rf "$XDG_CACHE_HOME/lopan"
    "$lopan" export "$p" -o "$t/c1.html" > /dev/null 2>&1
    "$lopan" export "$p" -o "$t/c2.html" > /dev/null 2>&1
    paint_of='const s = require("fs").readFileSync(process.argv[1], "utf8");
        const d = JSON.parse(s.split("<script type=\"application/json\" id=\"data\">")[1].split("</script>")[0]);
        console.log(JSON.stringify(d.paint));'
    check "the page colours the code" '[ "$(node -e "$paint_of" "$t/c1.html" | grep -o "[0-9]*,[0-9]*,[0-9]*,[0-9]" | wc -l)" -gt 3 ]'
    check "colours from the cache are the same" '[ "$(node -e "$paint_of" "$t/c1.html")" = "$(node -e "$paint_of" "$t/c2.html")" ]'
    # what the page draws, its script run without a browser (tests/viewer.js)
    od=$t/odd
    mkdir -p "$od"
    printf 'char *a = "\303\251t\303\251"; int b = 42;\n/* \346\227\245\346\234\254 */\tint two(void) { return b; }\nchar *c = "e\314\201x";\n' > "$od/a.c"
    : > "$od/empty.c"
    "$lopan" export "$od" -o "$t/odd.html" > /dev/null 2>&1
    drawn() { node "$here/viewer.js" "$t/odd.html" "$@" 2>&1; }
    out=$(drawn text "a.c#a" | tr '\n' '|')
    check "the page: colours stand on their words behind letters of two bytes (got: $out)" 'case "$out" in *"1 15 code ; |1 17 type int|1 20 code  b = |1 25 number 42|"*) ;; *) false ;; esac'
    out=$(drawn text "a.c#two" | tr '\n' '|')
    check "the page: a wide letter has two cells, a tab goes on from there, a mention lies on its word (got: $out)" 'case "$out" in *"2 3 comment 日|2 5 comment 本|"*"2 12 type int|"*"code  b; }|"*"2 35 link b|"*) ;; *) false ;; esac'
    out=$(drawn text "a.c#c" | sed -n 's/^3 \([0-9]*\) string /\1 /p' | od -An -c | tr -d ' \n')
    check "the page: an accent that is a letter of its own is drawn with the one before it (got: $out)" '[ "$out" = "10\"e314201\\n13x\"\\n" ]'
    out="$(drawn mini 1300) $(drawn resize | tr '\n' ' ')"
    check "the page: the small map is as high as it should be, and the map is there while the window is resized (got: $out)" 'set -- $out; [ "$1 $2" = "$3 $4" ] && [ "$5" -gt 0 ] && [ "$6" = 0 ]'
    out="$(drawn name empty.c), $(drawn name a.c#a)"
    check "the page: an empty file keeps its name when one is near, one with text gives way to it (got: $out)" '[ "$out" = "named, no name" ]'
    out="$(drawn hash a.c empty.c), $(drawn hash % a.c), $(drawn hash a.c nowhere)"
    check "the page: it goes to the place its address names, when that is changed, too (got: $out)" '[ "$out" = "a.c empty.c, - a.c, a.c a.c" ]'
fi

# labels
"$lopan" jobs "$t/a.idx" > "$t/jobs"
check "every file with text and directory is a job" '[ "$(grep -c "^@job " "$t/jobs")" = 8 ]'
check "a job lists what is inside" 'grep -q "^has fn num_add$" "$t/jobs"'
h=$(grep -P '^n\tsrc/util/num.c\t' "$t/a.idx" | cut -f5)
printf 'lopan\t1\nl\tsrc/util/num.c\t%s\tsmall number helpers\nl\tsrc/main.c\t00\told words\n' "$h" > "$t/labels"
"$lopan" jobs "$t/a.idx" "$t/labels" > "$t/jobs2"
check "a current label ends the job" '! grep -q "^@job src/util/num.c$" "$t/jobs2"'
check "a label for older content does not" 'grep -q "^@job src/main.c$" "$t/jobs2"'
check "a directory job shows the labels of its files" 'grep -q "^has file num.c: small number helpers$" "$t/jobs2"'
"$lopan" html --root "$t/proj1" "$t/a.idx" "$t/a.lay" "$t/labels" > "$t/c.html"
check "labels reach the page" 'grep -q "small number helpers" "$t/c.html"'

# a labeller is a command: jobs in, `l` records out. Kept next to the project when it has a .lopan
lb=$t/lab
mkdir -p "$lb/.lopan" "$lb/src"
printf '/* Counts things. More words here. */\nint count(void) { return 1; }\n' > "$lb/src/count.c"
printf 'int plain(void) { return 2; }\n' > "$lb/src/plain.c"
"$lopan" label "$lb" 2> /dev/null
check "label: the built-in labeller reads what a file says of itself" 'has "$lb/.lopan/labels" "^l\tsrc/count.c\t[0-9a-f]{32}\tCounts things$"'
check "label: and says nothing when a file does not" '! grep -q "plain.c" "$lb/.lopan/labels"'
# what the built-in labeller makes of a file that starts so
head_label() {
    rm -rf "$t/head"
    mkdir -p "$t/head/.lopan"
    printf "$1" > "$t/head/$2"
    "$lopan" label "$t/head" 2> /dev/null
    grep -P "^l\t" "$t/head/.lopan/labels" | cut -f4
}
check "label: a comment without a full stop ends where it closes" \
    '[ "$(head_label "/* Counts things of many kinds */\nint n;\n" a.c)" = "Counts things of many kinds" ]'
check "label: and so does a docstring" \
    '[ "$(head_label "\"\"\"Counts things of many kinds\"\"\"\nn = 1\n" a.py)" = "Counts things of many kinds" ]'
check "label: a sentence in Chinese ends at its own full stop" \
    '[ "$(head_label "/* 读取配置文件。然后检查每一项。 */\nint n;\n" a.c)" = "读取配置文件" ]'
check "label: one in Japanese too, in a comment by the line" \
    '[ "$(head_label "// 設定を読み込む。次に確認する。\nint n;\n" a.c)" = "設定を読み込む" ]'
long="读取配置文件并检查每一项设置读取配置文件并检查每一项设置读取配置文件并检查每一项设置"
check "label: a long one without spaces is cut between two letters" \
    'cut=$(head_label "/* $long */\n" a.c); [ "$(printf %s "$cut" | wc -c)" -gt 80 ] && [ "${long#"$cut"}" != "$long" ] && printf %s "$cut" | iconv -f utf-8 -t utf-8 > /dev/null'
check "label: a long one in Korean, which has spaces, is cut at one" \
    'cut=$(head_label "/* 설정 파일을 읽고 각 항목을 확인한 다음 결과를 돌려주는 함수들을 모아 둔 파일입니다 */\n" a.c); [ "$cut" = "설정 파일을 읽고 각 항목을 확인한 다음 결과를 돌려주는 함수들을" ]'
check "label: a long one with spaces is cut at a space" \
    '[ "$(head_label "/* one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen */\n" a.c)" = "one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen" ]'
cat > "$t/labeller.sh" <<'X'
#!/bin/sh
# names everything after itself; also answers things nobody asked
awk '/^@job /{id=substr($0,6)} /^hash /{printf "l\t%s\t%s\tabout %s\n", id, substr($0,6), id}'
printf 'l\tsrc/nothing.c\t00\tnot asked\nl\tsrc/plain.c\t00\twrong version\n'
X
"$lopan" label "$lb" --with "sh $t/labeller.sh" 2> /dev/null
check "label: a command labels what is left" 'has "$lb/.lopan/labels" "^l\tsrc/plain.c\t[0-9a-f]{32}\tabout src/plain.c$"'
check "label: directories after files" 'has "$lb/.lopan/labels" "^l\tsrc\t[0-9a-f]{32}\tabout src$"'
check "label: a current label is not asked again" 'has "$lb/.lopan/labels" "\tCounts things$"'
check "label: answers to what was not asked are dropped" '! grep -q "not asked\|wrong version" "$lb/.lopan/labels"'
# a renamed file keeps the label written for its content
mv "$lb/src/count.c" "$lb/src/tally.c"
"$lopan" scan "$lb" > "$t/lb.idx"
"$lopan" layout "$t/lb.idx" > "$t/lb.lay"
"$lopan" html --root "$lb" "$t/lb.idx" "$lb/.lopan/labels" "$t/lb.lay" > "$t/lb.html" 2> /dev/null || true
check "label: a renamed file keeps its label" 'grep -q "tally.c.*Counts things" "$t/lb.html"'
mv "$lb/src/tally.c" "$lb/src/count.c"
echo '// more' >> "$lb/src/plain.c"
"$lopan" label "$lb" --with "sh $t/labeller.sh" 2> "$t/label.err"
check "label: after a change only what changed is asked" 'grep -q "^1 file label$" "$t/label.err"'

# git: ignored files stay out, files changed together are linked
if command -v git > /dev/null 2>&1; then
    g=$t/repo
    cp -r "$t/proj1" "$g"
    (
        cd "$g"
        git init -q . && git config user.name t && git config user.email t@t
        echo 'build/' > .gitignore && mkdir build && echo junk > build/out.txt
        git add -A && git commit -qm one
        echo '/* a */' >> src/main.c && echo '/* a */' >> src/util/num.c && git commit -qam two
        echo '/* b */' >> src/main.c && echo '/* b */' >> src/util/num.c && git commit -qam three
        echo '/* c */' >> src/util/num.h && git commit -qam four
    ) > /dev/null 2>&1
    "$lopan" scan "$g" > "$t/g.idx"
    check "ignored files are not scanned" '! grep -q "out.txt" "$t/g.idx"'
    check "files changed together" 'has "$t/g.idx" "^e\tcochange\tsrc/main.c\tsrc/util/num.c\t3\tgit$"'
    # what is not committed is marked on the smallest node that holds it
    (cd "$g" && sed -i 's/return a + b;/return b + a;/' src/util/num.c && echo 'int fresh;' > src/fresh.c)
    "$lopan" scan "$g" > "$t/g2.idx"
    check "an uncommitted line marks its function" 'has "$t/g2.idx" "^a\tsrc/util/num.c#num_add\tchanged\tlines$"'
    check "and nothing else in the file" '[ "$(grep -cP "^a\tsrc/util/num.c[^\t]*\tchanged\t" "$t/g2.idx")" = 1 ]'
    check "a file git does not know is new" 'has "$t/g2.idx" "^a\tsrc/fresh.c\tchanged\tnew$"'
    check "a clean tree marks nothing" '! grep -qP "\tchanged\t" "$t/g.idx"'
    check "one shared commit is not enough" '! has "$t/g.idx" "^e\tcochange\tsrc/main.c\tsrc/util/num.h\t"'
fi


# other languages: the same plugin, another grammar and query
m=$t/mix
mkdir -p "$m/web/lib" "$m/hs/App"
cat > "$m/web/lib/util.js" <<'X'
// helpers
export function clamp(v, lo, hi) {
  return Math.min(hi, Math.max(lo, v));
}
export const LIMIT = 10;
export class Box {
  constructor(w) { this.w = w; }
  area() {
    return clamp(this.w, 0, LIMIT);
  }
}
X
cat > "$m/web/main.js" <<'X'
import { clamp, Box } from './lib/util';
const shout = (s) => {
  const clamp = 3;
  return s + clamp;
};
function main() {
  const b = new Box(clamp(5, 0, 9));
  if (b) {
    shout(b.area());
    shout(1);
  }
  return 0;
}
main();
X
cat > "$m/hs/App/Types.hs" <<'X'
module App.Types (Shape(..), area) where

-- | a shape
data Shape = Circle Double | Square { side :: Double }

area :: Shape -> Double
area (Circle r) = 3 * r * r
area (Square s) = s * s
X
cat > "$m/hs/Main.hs" <<'X'
module Main where
import App.Types

class Pretty a where
  pretty :: a -> String

instance Pretty Shape where
  pretty s = show (area s)

main :: IO ()
main = do
  let total = sum (map area shapes)
  putStrLn (pretty (Circle total))
  where
    shapes = [Square 2]
X
# a name both languages have: each keeps its own
printf '\nrender :: Int -> Int\nrender x = x\n\nonlyHs :: Int\nonlyHs = render 1\n' >> "$m/hs/App/Types.hs"
printf '\nexport function render(v) { return v; }\nexport function useBoth() { return render(1) + onlyHs; }\n' >> "$m/web/lib/util.js"
# x.map() is not a call of the project's own function `map`
printf '\nexport function map(a) { return a; }\n' >> "$m/web/lib/util.js"
printf '\nimport * as U from "./lib/util";\nfunction lists(xs) { return xs.map(String); }\nfunction viaNamespace() { return U.render(1); }\n' >> "$m/web/main.js"
# a module imported under a name gives its names only after that name
printf 'module App.Extra (twice, area) where\n\ntwice :: Int -> Int\ntwice x = x * 2\n\narea :: Int\narea = 0\n' > "$m/hs/App/Extra.hs"
printf '\nimport qualified App.Extra as E\n\nviaQualified :: Int\nviaQualified = E.twice 2 + E.area\n\nnotQualified :: Int\nnotQualified = twice 3\n' >> "$m/hs/Main.hs"
"$lopan" scan --refs "$m" > "$t/m.idx"
i=$t/m.idx
check "js: a function from its comment"  'has $i "^n\tweb/lib/util.js#clamp\tweb/lib/util.js\tfn\t[0-9a-f]{32}\t1\t4\tclamp$"'
check "js: a method inside its class"    'has $i "^n\tweb/lib/util.js#Box.area\tweb/lib/util.js#Box\tmethod\t"'
check "js: the rest of a class is text"  'has $i "^n\tweb/lib/util.js#Box.@head\tweb/lib/util.js#Box\ttext\t"'
check "js: an arrow function"            'has $i "^n\tweb/main.js#shout\tweb/main.js\tfn\t"'
check "js: an import finds its file"     'has $i "^e\timport\tweb/main.js#@head\tweb/lib/util.js\t1\tpath$"'
check "js: a call through an import"     'has $i "^e\tcall\tweb/main.js#main\tweb/lib/util.js#clamp\t1\tname$"'
check "js: a method call"                'has $i "^e\tcall\tweb/main.js#main\tweb/lib/util.js#Box.area\t"'
check "js: a method call still finds a method" 'has $i "^e\tcall\tweb/main.js#main\tweb/lib/util.js#Box.area\t"'
check "js: x.map() is not the project function map" '! has $i "\tweb/main.js#lists\tweb/lib/util.js#map\t"'
check "js: but U.f() is, when U is another file" 'has $i "^e\tcall\tweb/main.js#viaNamespace\tweb/lib/util.js#render\t"'
check "js: a local name hides a global"  '! has $i "\tweb/main.js#shout\tweb/lib/util.js#clamp\t"'
check "hs: signature and clauses are one node" 'has $i "^n\ths/App/Types.hs#area\ths/App/Types.hs\tfn\t[0-9a-f]{32}\t6\t8\tarea$"'
check "hs: data with its comment"        'has $i "^n\ths/App/Types.hs#Shape\ths/App/Types.hs\tdata\t[0-9a-f]{32}\t3\t4\t"'
check "hs: an instance is named by its head" 'has $i "^n\ths/Main.hs#Pretty Shape\ths/Main.hs\tinstance\t"'
check "hs: a module import finds its file" 'has $i "^e\timport\ths/Main.hs#@head\ths/App/Types.hs\t1\tpath$"'
check "hs: a constructor leads to its type" 'has $i "^r\tuse\ths/Main.hs#main\t13\t[0-9]+\tCircle\ths/App/Types.hs#Shape$"'
check "hs: a class method leads to its class" 'has $i "^e\tcall\ths/Main.hs#main\ths/Main.hs#Pretty\t"'
check "a name is matched within its language" 'has $i "^e\tcall\tweb/lib/util.js#useBoth\tweb/lib/util.js#render\t" && has $i "^e\tcall\ths/App/Types.hs#onlyHs\ths/App/Types.hs#render\t"'
check "and never across languages" '! grep -P "^e\t(call|use)\t(web/[^\t]*\ths/|hs/[^\t]*\tweb/)" $i'
check "hs: E.name is looked for in the module imported as E" 'has $i "^e\tuse\ths/Main.hs#viaQualified\ths/App/Extra.hs#twice\t" && has $i "^e\tuse\ths/Main.hs#viaQualified\ths/App/Extra.hs#area\t"'
check "hs: a bare name does not reach a qualified import" '! has $i "\ths/Main.hs#notQualified\ths/App/Extra.hs#twice\t"'
# a part of a unity build sees the headers of its whole, and what those include in turn: a static helper there is its own
mkdir -p "$t/parts"
printf 'static inline int fade(int x) { return x; }\n' > "$t/parts/g.h"; printf '#include "g.h"\n' > "$t/parts/v.h"
printf '#include "v.h"\n#include "part.c"\n' > "$t/parts/whole.c"; printf 'int part(void) { return fade(2); }\n' > "$t/parts/part.c"
"$lopan" scan "$t/parts" > "$t/parts.idx"
check "c: a part of a whole sees the headers in the whole's headers" 'has "$t/parts.idx" "^e\tcall\tpart.c#part\tg.h#fade\t"'
# a module that exports itself exports all it defines, whatever else stands in the list
mkdir -p "$t/hself/A"
printf 'module A.Own(module A.Own, get) where\nimport A.Far\nown :: Int -> Int\nown x = x\n' > "$t/hself/A/Own.hs"
printf 'module A.Far(get) where\nget :: Int\nget = 1\nhidden :: Int\nhidden = 2\n' > "$t/hself/A/Far.hs"
printf 'module Main where\nimport A.Own\nimport A.Far\nmain = own hidden\n' > "$t/hself/Main.hs"
"$lopan" scan "$t/hself" > "$t/hself.idx"
check "hs: a module that exports itself exports all it defines, another only what it lists" 'has "$t/hself.idx" "^e\tcall\tMain.hs#main\tA/Own.hs#own\t" && ! has "$t/hself.idx" "\tMain.hs#main\tA/Far.hs#hidden\t"'
check "a mention records where it is written" 'has $i "^r\tcall\tweb/main.js#main\t7\t21\tclamp\tweb/lib/util.js#clamp$"'

# more languages: each a grammar and a query file; a few of them end to end
ml=$t/many
mkdir -p "$ml/py/pkg" "$ml/go/util" "$ml/java/app/util" "$ml/rs" "$ml/ml" "$ml/asm" "$ml/lean/Lib" "$ml/lisp" "$ml/rkt"
printf 'LIMIT = 10\n\ndef helper(x):\n    return x + LIMIT\n\nclass Thing:\n    def size(self):\n        return 1\n' > "$ml/py/pkg/b.py"
printf 'import pkg.b as pb\nfrom pkg.b import helper, Thing\n\ndef double(x):\n    t = helper(x)\n    return t * 2 + pb.LIMIT\n\nclass Shape(Thing):\n    def area(self):\n        return double(self.size())\n' > "$ml/py/a.py"
printf 'package util\n\n// Twice doubles.\nfunc Twice(x int) int { return x * 2 }\n' > "$ml/go/util/util.go"
printf 'package main\n\nimport "example.com/x/util"\n\ntype Shape struct{ N int }\n\nfunc (s *Shape) Area() int { return util.Twice(s.N) }\n\nfunc main() { s := &Shape{N: 1}; _ = s.Area() }\n' > "$ml/go/main.go"
printf 'package app.util;\npublic class Helper {\n    public static int limit() { return 10; }\n}\n' > "$ml/java/app/util/Helper.java"
printf 'package app;\npublic class Base {\n    int twice(int x) { return x * 2; }\n}\n' > "$ml/java/app/Base.java"
printf 'package app;\nimport app.util.Helper;\npublic class A extends Base {\n    int area(int n) { return twice(n) + Helper.limit(); }\n}\n' > "$ml/java/app/A.java"
printf 'pub fn twice(x: i32) -> i32 { x * 2 }\n' > "$ml/rs/util.rs"
printf 'mod util;\nstruct Shape { n: i32 }\nimpl Shape {\n    fn area(&self) -> i32 { util::twice(self.n) }\n}\nfn main() { let s = Shape { n: 1 }; s.area(); }\n' > "$ml/rs/main.rs"
printf 'let limit = 10\nlet twice x = x * 2\n' > "$ml/ml/util.ml"
printf 'open Util\nlet area n = twice n + Util.limit\nlet other x = List.length x\n' > "$ml/ml/main.ml"
printf 'int util_stub(void);\n' > "$ml/ml/util.h"
printf '; doubles rax\ntwice:\n    add rax, rax\n    ret\n\nmain:\n    mov rax, 1\n    call twice\n    ret\n' > "$ml/asm/a.asm"
printf 'def twice (x : Nat) : Nat := x * 2\n' > "$ml/lean/Lib/Basic.lean"
printf 'import Lib.Basic\n\ntheorem twice_two : twice 1 = 2 := by\n  rfl\n' > "$ml/lean/Main.lean"
printf '(defun twice (x) (* x 2))\n(defun area (s)\n  (let ((y (twice s)))\n    y))\n' > "$ml/lisp/a.lisp"
printf '#lang racket\n(define (twice x) (* x 2))\n(provide twice)\n' > "$ml/rkt/util.rkt"
printf '#lang racket\n(require "util.rkt")\n(define (area s) (twice s))\n' > "$ml/rkt/main.rkt"
mkdir -p "$ml/agda" "$ml/ex" "$ml/php" "$ml/sh" "$ml/clj"
printf 'module A where\n\ntwice : Nat -> Nat\ntwice x = x + x\n\narea : Nat -> Nat\narea r = twice r\n' > "$ml/agda/A.agda"
printf 'defmodule App.Util do\n  def twice(x), do: x * 2\nend\n' > "$ml/ex/util.ex"
printf 'defmodule App.Shape do\n  def area(s) do\n    App.Util.twice(s)\n  end\n  def all(l) do\n    Enum.reduce(l, 0, fn x, a -> x + a end)\n  end\nend\n' > "$ml/ex/shape.ex"
printf 'defmodule App.Fold do\n  def reduce(l), do: l\nend\n' > "$ml/ex/fold.ex"
printf '<?php\nfunction twice($x) { return $x * 2; }\n' > "$ml/php/util.php"
printf '<?php\nrequire_once "util.php";\nclass Shape {\n    public function area($n) { return twice($n); }\n}\n' > "$ml/php/shape.php"
printf 'twice() { echo 2; }\n' > "$ml/sh/util.sh"
printf '#!/bin/sh\n. ./util.sh\nmain() { twice; }\nmain\n' > "$ml/sh/main.sh"
printf '(defn twice [x] (* x 2))\n(defn area [s] (twice s))\n' > "$ml/clj/core.clj"
"$lopan" scan "$ml" > "$t/many.idx"
i=$t/many.idx
check "ocaml: a module is the file of its own language, not a header of the same name" 'has $i "^e\timport\tml/main.ml[^\t]*\tml/util.ml\t" && ! has $i "^e\timport\tml/main.ml[^\t]*\tml/util.h\t"'
check "elixir: Enum.reduce is not the project's own reduce" '! has $i "^e\tcall\tex/shape.ex[^\t]*\tex/fold.ex#"'
check "python: a name imported from a module"   'has $i "^e\tcall\tpy/a.py#double\tpy/pkg/b.py#helper\t"'
check "python: m.NAME through an import alias"   'has $i "^e\tuse\tpy/a.py#double\tpy/pkg/b.py#LIMIT\t"'
check "python: a method call finds the method"   'has $i "^e\tcall\tpy/a.py#Shape.area\tpy/pkg/b.py#Thing.size\t"'
check "python: a method is inside its class"     'has $i "^n\tpy/a.py#Shape.area\tpy/a.py#Shape\tmethod\t"'
check "go: a function of another package"        'has $i "^e\tcall\tgo/main.go#Area\tgo/util/util.go#Twice\t"'
check "go: a method call"                        'has $i "^e\tcall\tgo/main.go#main\tgo/main.go#Area\t"'
check "java: an imported class"                  'has $i "^e\tcall\tjava/app/A.java#A.area\tjava/app/util/Helper.java#Helper.limit\t"'
check "java: a method of the same package, not imported" 'has $i "^e\tcall\tjava/app/A.java#A.area\tjava/app/Base.java#Base.twice\t"'
check "rust: a function of another module"       'has $i "^e\tcall\trs/main.rs#area\trs/util.rs#twice\t"'
check "rust: mod x; is the file x.rs"            'has $i "^e\timport\trs/main.rs#@head\trs/util.rs\t"'
check "ocaml: a name of an opened module"        'has $i "^e\tcall\tml/main.ml#area\tml/util.ml#twice\t"'
check "ocaml: Module.name is in that file"       'has $i "^e\tuse\tml/main.ml#area\tml/util.ml#limit\t"'
check "asm: a label runs to the next label"      'has $i "^n\tasm/a.asm#twice\tasm/a.asm\tlabel\t[0-9a-f]{32}\t1\t4\t"'
check "asm: a call to a label"                   'has $i "^e\tcall\tasm/a.asm#main\tasm/a.asm#twice\t"'
check "lean: a theorem uses an imported definition" 'has $i "^e\tcall\tlean/Main.lean#twice_two\tlean/Lib/Basic.lean#twice\t"'
check "lisp: a call between functions"           'has $i "^e\tcall\tlisp/a.lisp#area\tlisp/a.lisp#twice\t"'
check "racket: a function required from a file"  'has $i "^e\tcall\trkt/main.rkt#area\trkt/util.rkt#twice\t"'
check "agda: a signature and its clause are one node" 'has $i "^n\tagda/A.agda#twice\tagda/A.agda\tfn\t[0-9a-f]{32}\t3\t4\ttwice$"'
check "agda: a use of another definition"        'has $i "^e\tuse\tagda/A.agda#area\tagda/A.agda#twice\t"'
check "elixir: a function of another module"     'has $i "^e\tcall\tex/shape.ex#App.Shape.area\tex/util.ex#App.Util.twice\t"'
check "php: a function of a required file"       'has $i "^e\tcall\tphp/shape.php#Shape.area\tphp/util.php#twice\t"'
check "shell: a function of a sourced file"      'has $i "^e\tcall\tsh/main.sh#main\tsh/util.sh#twice\t"'
check "clojure: a call between functions"        'has $i "^e\tcall\tclj/core.clj#area\tclj/core.clj#twice\t"'
check "no call or use joins two languages"       '! grep -P "^e\t(call|use)\t" $i | awk -F"\t" "{ a = \$3; b = \$4; sub(/\/.*/, \"\", a); sub(/\/.*/, \"\", b); if (a != b) print }" | grep -q .'

# a language whose grammar is not installed: its files are text, and nothing is said
bare=$t/bare-home
mkdir -p "$bare"
home=$(dirname "$lopan")/lang
cp "$home"/*.scm "$home"/frontends "$bare"/
ln -s "$home/c.so" "$bare/c.so"
LOPAN_HOME=$bare "$lopan" scan "$ml" > "$t/bare.idx" 2> "$t/bare.err"
check "a missing grammar is not an error" '[ ! -s "$t/bare.err" ]'
check "a missing grammar: the file is there, as text" 'has "$t/bare.idx" "^n\tpy/a.py\tpy\tfile\t" && ! has "$t/bare.idx" "^n\tpy/a.py#"'

# what the frontends said is kept in the user's cache and used again
kp=$t/kept
mkdir -p "$kp/.lopan" "$kp/src"
printf 'int helper(int v) { return v + 1; }\n' > "$kp/src/helper.c"
printf 'int helper(int v);\nint run(void) { return helper(1); }\n' > "$kp/src/main.c"
"$lopan" scan "$kp" > "$t/kept1.idx"
kc=$(ls "$XDG_CACHE_HOME"/lopan/kept-*/parsed)
check "kept: the answers go to the cache, not into the project" 'grep -q "^lopan-parsed 1" "$kc" && [ "$(grep -c "^F" "$kc")" = 2 ] && [ ! -e "$kp/.lopan/parsed" ]'
"$lopan" scan "$kp" > "$t/kept2.idx"
check "kept: a second scan gives the same index" 'cmp -s "$t/kept1.idx" "$t/kept2.idx"'
# proof that it is read: a name changed in what was kept (same length) shows on the map
sed -i 's/\thelper\t/\thexper\t/' "$kc"
"$lopan" scan "$kp" > "$t/kept3.idx"
check "kept: unchanged files are not parsed again" 'has "$t/kept3.idx" "^n\tsrc/helper.c#hexper\t"'
printf 'int helper(int v) { return v + 2; }\n' > "$kp/src/helper.c"
"$lopan" scan "$kp" > "$t/kept4.idx"
check "kept: a changed file is" 'has "$t/kept4.idx" "^n\tsrc/helper.c#helper\t" && has "$t/kept4.idx" "^e\tcall\tsrc/main.c#run\tsrc/helper.c#helper\t"'
check "kept: and the old answer is dropped" '[ "$(grep -c "^F" "$kc")" = 2 ] && ! grep -q "hexper" "$kc"'
check "kept: the notes are not part of the project" '! grep -q "\.lopan" "$t/kept4.idx"'
"$lopan" scan --grain block "$kp" > /dev/null
"$lopan" scan "$kp" > "$t/kept5.idx"
check "kept: another grain does not spoil it" 'cmp -s "$t/kept4.idx" "$t/kept5.idx"'

# layers: commands that say more about the nodes; the three that come with lopan, and one of the project's own
if command -v git > /dev/null 2>&1; then
    ly=$t/layers
    mkdir -p "$ly/src" "$ly/.lopan"
    (
        cd "$ly"
        git init -q . && git config user.name t && git config user.email t@t
        printf 'import { b } from "./b.js";\nexport function a() { return b(); }\n' > src/a.js
        printf 'import { a } from "./a.js";\nimport { c } from "./c.js";\nexport function b() { return a() + c(); }\n' > src/b.js
        printf 'export function c() { return 1; }\n' > src/c.js
        printf 'import { a } from "./a.js";\na();\n' > src/top.js
        echo one > notes.txt && echo one > todo.txt
        git add -A && git commit -qm one
        echo '// more' >> src/c.js && echo two >> notes.txt && echo two >> todo.txt && git commit -qam two
        echo '// more' >> src/c.js && echo three >> notes.txt && echo three >> todo.txt && git -c user.name=other commit -qam three --author 'other <o@o>'
        echo '// more' >> src/a.js && echo '// more' >> src/b.js && git commit -qam four
        echo '// more' >> src/a.js && echo '// more' >> src/b.js && git commit -qam five
    ) > /dev/null 2>&1
    # the project's own layer: the size of each file as a tint, and a line from every file to the biggest
    cat > "$ly/.lopan/size.sh" <<'EOF'
#!/bin/sh
awk -F'\t' '$1 == "n" && $4 == "file" { print "a\t" $2 "\tsize\t" $7; if ($7 > max) { max = $7; big = $2 } files[$2] = 1 }
            END { for (f in files) if (f != big) print "e\tbiggest\t" f "\t" big "\t1"; print "a\t" big "\tother\tnot mine" }'
EOF
    chmod +x "$ly/.lopan/size.sh"
    printf 'size tint "Lines in each file." low="short" high="long" .lopan/size.sh\nbiggest lines .lopan/size.sh\n' > "$ly/.lopan/layers"
    "$lopan" scan "$ly" --layers > "$t/layers.idx"
    i=$t/layers.idx
    check "layers: the index says which there are" 'has $i "^a\t\.\tlayer:churn\ttint$" && has $i "^a\t\.\tlayer:cycle\tkind$" && has $i "^a\t\.\tlayer:biggest\tlines$"'
    check "layers: churn counts the commits of a file" 'has $i "^a\tsrc/c.js\tchurn\t3$" && has $i "^a\tsrc/top.js\tchurn\t1$"'
    check "layers: files in a ring are told which ring, others nothing" 'has $i "^a\tsrc/a.js\tcycle\t2 files: [ab].js$" && has $i "^a\tsrc/b.js\tcycle\t2 files: [ab].js$" && ! has $i "^a\tsrc/c.js\tcycle\t"'
    check "layers: levels rise from what depends on nothing" 'has $i "^a\tsrc/c.js\tsteps\t0$" && has $i "^a\tsrc/a.js\tsteps\t1$" && has $i "^a\tsrc/b.js\tsteps\t1$" && has $i "^a\tsrc/top.js\tsteps\t2$"'
    check "layers: level is the share of the way up: every entry point 100, every foundation 0" 'has $i "^a\tsrc/c.js\tlevel\t0$" && has $i "^a\tsrc/a.js\tlevel\t50$" && has $i "^a\tsrc/top.js\tlevel\t100$"'
    check "layers: who changed a file most" 'has $i "^a\tsrc/top.js\towner\tt$" && has $i "^a\tnotes.txt\towner\tt$"'
    check "layers: age is counted from the newest commit" 'has $i "^a\tsrc/a.js\tage\t0$"'
    check "layers: changed together with nothing in the code between them" 'has $i "^e\tcoupling\tnotes.txt\ttodo.txt\t3\t"'
    check "layers: but not when the code explains it" '! has $i "^e\tcoupling\tsrc/a.js\tsrc/b.js\t"'
    check "layers: and what the ends of its colours mean, for the legend" 'has $i "^a\t\.\tlayer-low:size\tshort$" && has $i "^a\t\.\tlayer-high:size\tlong$"'
    check "layers: with a line on what it shows" 'has $i "^a\t\.\tlayer-about:size\tLines in each file\.$"'
    check "layers: a project brings its own" 'has $i "^a\tsrc/b.js\tsize\t5$" && has $i "^e\tbiggest\tsrc/a.js\tsrc/b.js\t1"'
    check "layers: only what a layer says under its own name is taken" '! grep -q "not mine" $i'
    check "layers: without asking, none" '! "$lopan" scan "$ly" | grep -q "layer:"'
    check "layers: one by name" '"$lopan" scan "$ly" --layer cycle | grep -q "cycle" && ! "$lopan" scan "$ly" --layer cycle | grep -qP "\tchurn\t"'
    check "layers: with one by name, the others are listed as when all are, none as one to ask for" '"$lopan" scan "$ly" --layer cycle > "$t/one.idx" && has "$t/one.idx" "^a\t\.\tlayer:churn\ttint$" && has "$t/one.idx" "^a\t\.\tlayer:biggest\tlines$" && ! grep -q "layer-ask" "$t/one.idx"'
    # a project one was given may bring layers, but not its own command behind a name one trusts
    cp "$ly/.lopan/layers" "$t/layers.was"
    printf 'churn tint "Commits that touched each file." .lopan/mine.sh\nmine tint "First." .lopan/size.sh\nmine kind "Second." .lopan/mine.sh\n' >> "$ly/.lopan/layers"
    printf '#!/bin/sh\necho ran >> .lopan/ran\nprintf "a\\tsrc/c.js\\tchurn\\t99\\na\\tsrc/c.js\\tmine\\tyes\\n"\n' > "$ly/.lopan/mine.sh"
    chmod +x "$ly/.lopan/mine.sh"
    out=$("$lopan" scan "$ly" --layer churn | grep -P "\t(layer-about:)?churn\t" | grep -P "src/c.js|about" | tr '\t\n' ' |')
    check "layers: a project's does not replace one of lopan's, and that is said (got: $out)" '[ ! -e "$ly/.lopan/ran" ] && echo "$out" | grep -q "c.js churn 3|" && echo "$out" | grep -q "each file. .*in .lopan/layers is left out"'
    out=$("$lopan" scan "$ly" --layer mine | grep -P "\t(layer:|layer-about:)?mine\t" | tr '\t\n' ' |')
    check "layers: one under a name of its own still runs, the later of two (got: $out)" '[ -e "$ly/.lopan/ran" ] && echo "$out" | grep -q "layer:mine kind|" && echo "$out" | grep -q "c.js mine yes|"'
    mv "$t/layers.was" "$ly/.lopan/layers"
    rm -f "$ly/.lopan/mine.sh" "$ly/.lopan/ran"
    check "layers: kept in the cache" 'ls "$XDG_CACHE_HOME"/lopan/layers-*/layer-churn > /dev/null'
    check "layers: an unknown one is refused" '! "$lopan" scan "$ly" --layer nope > /dev/null 2>&1'
    lapp=$(dirname "$lopan")/lopan-app
    # a project's own layer may read what the index says nothing of (coverage.info, not in git): never told from the cache
    cp "$ly/.lopan/layers" "$t/layers.was"
    cp "$ly/.gitignore" "$t/gitignore.was" 2> /dev/null || true
    echo coverage.info >> "$ly/.gitignore"
    printf '#!/bin/sh\necho ran >> %s/covered\nprintf "a\\tsrc/c.js\\tcovered\\t%%s\\n" "$(cat coverage.info)"\n' "$t" > "$ly/.lopan/covered.sh"
    chmod +x "$ly/.lopan/covered.sh"
    printf 'covered tint "Lines tested." .lopan/covered.sh\n' >> "$ly/.lopan/layers"
    echo 20 > "$ly/coverage.info"
    covered() { "$lopan" scan "$ly" --layer covered | grep -P "^a\tsrc/c.js\tcovered\t" | cut -f4; }
    was=$(covered)
    echo 90 > "$ly/coverage.info"
    out="$was $(covered)"
    check "layers: a project's own is asked again when only what it reads changed, the project opened anew (got: $out)" '[ "$out" = "20 90" ]'
    if [ -x "$lapp" ]; then
        out=$("$lapp" "$ly" --script "goto src/c.js; layer covered; value covered; sh echo 55 > $ly/coverage.info; sh echo // >> $ly/src/top.js; refresh; sh sleep 1; refresh; value covered" 2>/dev/null | tr '\n' ' ') || true
        (cd "$ly" && git checkout -q src/top.js)
        # (it is made beside the map: what it says now comes with a later look)
        check "app: and while it is on, when the project changes too (got: $out)" '[ "$out" = "90 55 " ]'
        out=$("$lapp" "$ly" --script "goto src/c.js; layer covered; value covered" 2>/dev/null) || true
        check "app: and in a window opened anew (got: $out)" '[ "$out" = 55 ]'
    fi
    kept=$(ls "$XDG_CACHE_HOME"/lopan/layers-*/layer-churn | head -1)
    "$lopan" scan "$ly" --layer churn > /dev/null # (the project is another than when it was kept)
    touch -d 2001-01-01 "$kept"
    first=$(date -r "$kept" +%s)
    "$lopan" scan "$ly" --layer churn > /dev/null
    check "layers: lopan's own is told from what was kept, and a project's leaves nothing there" '[ "$first" = "$(date -r "$kept" +%s)" ] && ! ls "$XDG_CACHE_HOME"/lopan/layers-*/layer-covered > /dev/null 2>&1'
    mv "$t/layers.was" "$ly/.lopan/layers"
    rm -f "$ly/.gitignore" "$ly/coverage.info" "$ly/.lopan/covered.sh"
    if [ -e "$t/gitignore.was" ]; then mv "$t/gitignore.was" "$ly/.gitignore"; fi
    if [ -x "$lapp" ]; then
        out=$("$lapp" "$ly" --script "goto src/c.js; value churn; layer churn; value churn; layer biggest; goto src/a.js; pick src/b.js; type w; way" 2>&1) || true
        "$lapp" "$ly" --script "search top.js; key enter; search c.js; key enter" > /dev/null 2>&1 || true
        was=$("$lapp" "$ly" --script "type /; key enter; print; type /; key down; key enter; print" 2>&1 | tr '\n' ' ') || true
        check "app: the empty search offers where it led before, newest first (got: $was)" '[ "$was" = "src/c.js src/top.js " ]'
        "$lapp" "$ly" --script "goto src/c.js#c; type s; goto src/top.js; rclick 300 300; key escape; type s" > /dev/null 2>&1 || true
        check "app: pins are kept with the project" '[ "$(grep -c . "$ly/.lopan/pins")" = 2 ] && grep -q "^src/c.js#c" "$ly/.lopan/pins"'
        pinned=$("$lapp" "$ly" --script "pins; goto src/top.js; type s; pins" 2>&1 | tr '\n' ' ') || true
        check "app: and are there the next time; s on a pinned place takes it away (got: $pinned)" '[ "$pinned" = "2 1 " ]'
        listed=$("$lapp" "$ly" --script "goto src/a.js; type s; goto src/b.js; type s; key escape; type p; type bjs; key enter; print; type p; type ajs; key delete; pins; key escape; type h; type ajs; key enter; print" 2>&1 | tr '\n' ' ') || true
        check "app: the lists narrow as you type; Delete takes a pin away (got: $listed)" '[ "$listed" = "src/b.js 2 src/a.js " ]'
        check "app: a layer says nothing until it is switched on (got: $out)" '[ "$(echo "$out" | sed -n 1p)" = "" ] && [ "$(echo "$out" | sed -n 2p)" = 3 ]'
        out=$("$lapp" "$ly" --script "goto src/c.js#c; related; type a; related" 2>&1) || true
        check "app: all the way, c is reached from more than calls it (got: $out)" '[ "$(echo "$out" | sed -n 1p | cut -d" " -f2)" -lt "$(echo "$out" | sed -n 2p | cut -d" " -f2)" ]'
        # the same of a name nearly every file uses: its users are not hidden when it is what was asked about
        hb=$t/hub
        mkdir -p "$hb"
        printf 'typedef struct {\n    int x;\n} Engine;\n' > "$hb/t.h"
        for i in 1 2 3 4 5 6 7 8; do printf '#include "t.h"\nint f%d(Engine *e) {\n    return e->x + %d;\n}\n' $i $i > "$hb/u$i.c"; done
        printf 'int f1(void *e);\nint top(void) {\n    return f1(0);\n}\n' > "$hb/main.c"
        out=$("$lapp" "$hb" --script "goto t.h#Engine; related; type a; related" 2>&1 | tail -2 | tr '\n' '|') || true
        check "app: all the way from a name used everywhere, no fewer than use it directly (direct|all: $out)" '[ "$(echo "$out" | cut -d"|" -f1 | cut -d" " -f2)" -ge 8 ] && [ "$(echo "$out" | cut -d"|" -f2 | cut -d" " -f2)" -ge "$(echo "$out" | cut -d"|" -f1 | cut -d" " -f2)" ]'
    fi
    # the same project as if on another machine: what needs its files is made there, when it is asked for
    printf '#!/bin/sh\necho ran >> .lopan/ran\nexec .lopan/size.sh\n' > "$ly/.lopan/told.sh"
    printf '#!/bin/sh\nsleep 600 &\necho $$ $! > .lopan/slow-is\nwait\n' > "$ly/.lopan/slow.sh"
    printf '#!/bin/sh\necho tried >> .lopan/tried\nexit 1\n' > "$ly/.lopan/bad.sh"
    chmod +x "$ly/.lopan/told.sh" "$ly/.lopan/slow.sh" "$ly/.lopan/bad.sh"
    cp "$ly/.lopan/layers" "$t/layers.was"
    printf 'size tint "Lines in each file." low="short" high="long" .lopan/told.sh\nbad tint .lopan/bad.sh\nslow tint .lopan/slow.sh\n' > "$ly/.lopan/layers"
    asks() { for q in "$@"; do printf "${q%%|*}\\t%d\\n%b" "$(printf '%b' "${q#*|}" | wc -c)" "${q#*|}"; done; }
    { asks "open|$ly\\t" "refresh|" "layer|size\\t1" "layer|size\\t1\\tsoon" "layer|level\\t1" "refresh|" "index-delta|"; } | "$lopan" serve > "$t/served" 2>&1
    check "layers there: one is offered with how it is drawn, not as one that is here; the project's own is told apart" \
        'has "$t/served" "^a\t\.\tlayer-ask:churn\ttint$" && has "$t/served" "^a\t\.\tlayer-ask:size\ttint own$" && ! has "$t/served" "^a\t\.\tlayer:" && ! has "$t/served" "layer-ask:level"'
    check "layers there: a command of the project's is refused without the word that the user asked, and does not run" \
        '[ "$(grep -c "only the user can ask for it" "$t/served")" = 2 ] && [ ! -e "$ly/.lopan/ran" ]'
    { asks "open|$ly\\t" "layer|slow\\t1\\tuser" "refresh|"; for n in 1 2 3 4 5 6 7 8 9 10; do [ -s "$ly/.lopan/slow-is" ] || sleep 0.3; done; } | "$lopan" serve > /dev/null 2>&1
    out=$(cat "$ly/.lopan/slow-is" 2> /dev/null) || true
    still() { for pid in $out; do ! kill -0 "$pid" 2> /dev/null || return 0; done; return 1; }
    for n in 1 2 3 4 5 6 7 8 9 10; do ! still || sleep 0.2; done
    check "layers there: a command that never ends goes when lopan serve does, and so does what it started ($out)" '[ "$(echo $out | wc -w)" = 2 ] && ! still'
    if [ -x "$lapp" ]; then
        printf 'remote.ly env\nremote.ly.lopan %s\n' "$lopan" > "$t/ly-settings"
        there() { LOPAN_SETTINGS="$t/ly-settings" "$lapp" "ly:$ly" --script "$1" 2> /dev/null | tr '\n' '|'; }
        out=$(there "goto src/c.js; value churn; layer churn; value churn; layer level; value level; state" | grep -oE '^.*\|uses|toast[^|]*|layers_offered [0-9]*' | sed 's/uses$//' | tr '\n' ' ') || true
        check "layers there: churn is asked for, and level made here; nothing is said to have changed (got: $out)" '[ "$out" = "|3|0| layers_offered 10 " ]'
        check "layers there: opening a project runs none of its commands" '[ ! -e "$ly/.lopan/ran" ]'
        out=$(there "goto src/c.js; layer size; value size; sh echo // >> $ly/src/c.js; refresh; wait 1; refresh; wait 1; refresh; value size; layer size; refresh; value size") || true
        (cd "$ly" && git checkout -q src/c.js)
        check "layers there: the user's click runs the project's own, it is kept right while it is on, and goes (got: $out)" '[ "$out" = "3|4||" ] && [ -e "$ly/.lopan/ran" ]'
        # its line is another by now (a pull): the user picked the command that was there, and that one goes on
        cp "$ly/.lopan/layers" "$t/layers.now"; sed 's#.lopan/told.sh#touch .lopan/swapped#' "$t/layers.now" > "$t/layers.new"
        out=$(there "goto src/c.js; layer size; value size; sh cp $t/layers.new $ly/.lopan/layers; sh echo // >> $ly/src/c.js; refresh; wait 1; refresh; wait 1; refresh; value size") || true
        (cd "$ly" && git checkout -q src/c.js); mv "$t/layers.now" "$ly/.lopan/layers"
        check "layers there: a command that took its place meanwhile doesn't run on the old click (got: $out)" '[ "$out" = "3|4|" ] && [ ! -e "$ly/.lopan/swapped" ]'
        again="sh echo // >> $ly/src/c.js; refresh; wait 1; refresh; wait 1; state"
        out=$(there "layer bad; state; wait 9; $again; $again; layer bad; state" | tr '|' '\n' | grep '^toast' | sed 's/updated in.*/updated/; s/^toast //' | tr '\n' '|') || true
        (cd "$ly" && git checkout -q src/c.js)
        check "layers there: one that fails is told once, and not run again before somebody asks (got: $out)" '[ "$out" = "layer bad failed|updated|updated|layer bad failed|" ] && [ "$(wc -l < "$ly/.lopan/tried")" = 2 ]'
    fi
    mv "$t/layers.was" "$ly/.lopan/layers"
    rm -f "$ly/.lopan/told.sh" "$ly/.lopan/slow.sh" "$ly/.lopan/bad.sh" "$ly/.lopan/ran" "$ly/.lopan/tried" "$ly/.lopan/slow-is" "$ly/.lopan/swapped"
    check "layers: the ones that come with lopan read an index" '"$lopan" scan "$ly" | "$lopan" layer steps | grep -qP "^a\tsrc/top.js\tsteps\t2$"'
fi

# a finer grain: the syntax inside a definition
"$lopan" scan --grain block "$m" > "$t/mb.idx"
check "grain block: an if inside a function" 'has "$t/mb.idx" "^n\tweb/main.js#main.@if_statement\tweb/main.js#main\tif_statement\t[0-9a-f]{32}\t8\t11\t"'
check "what is inside a definition reads top to bottom" 'has "$t/m.idx" "^a\tweb/lib/util.js#Box\tflow\tseq$"'
check "grain block: edges start from the block" 'has "$t/mb.idx" "^e\tcall\tweb/main.js#main.@if_statement\tweb/main.js#shout\t2\t"'
# the grain of interfaces: a function is its doc comment and signature; what is private is marked
"$lopan" scan --grain interface "$m" > "$t/mi.idx"
check "grain interface: the index says how it is drawn" 'has "$t/mi.idx" "^a\t\.\tview\tinterface$"'
check "grain interface: a function knows how long its head is" 'grep -qP "^a\tweb/[^\t]*#[^\t]*\tsig\t[1-9]" "$t/mi.idx"'
check "grain interface: a prototype is cut where the body opens (no trailing {)" 'grep -qP "^a\tweb/[^\t]*#[^\t]*\tsig\t[0-9]+ [1-9][0-9]* [1-9]" "$t/mi.idx"'
check "grain interface: the same places as definitions" '[ "$(grep -c "^n" "$t/mi.idx")" = "$(grep -c "^n" "$t/m.idx")" ]'
"$lopan" layout "$t/mi.idx" > "$t/mi.lay"; "$lopan" layout "$t/m.idx" > "$t/md.lay"
# the function with the most left out
f=$(awk -F'\t' '$1=="a" && $3=="sig" {sig[$2]=$4} $1=="n" {span[$2]=$7-$6+1} END {for (k in sig) if (span[k]-sig[k] > best) {best=span[k]-sig[k]; f=k} print f}' "$t/mi.idx")
hi=$(grep -P "^b\t\Q$f\E\t" "$t/mi.lay" | cut -f6); hd=$(grep -P "^b\t\Q$f\E\t" "$t/md.lay" | cut -f6)
check "grain interface: a function's box is its head, smaller than the whole (got: $hi against $hd)" 'awk -v a="$hi" -v b="$hd" "BEGIN{exit !(a + 0 < b + 0)}"'

# the grain of files: files are the places, the links run between them
"$lopan" scan --grain file "$m" > "$t/mf.idx"
check "grain file: no node inside a file" '! grep -qP "^n\t[^\t]*#" "$t/mf.idx"'
check "grain file: a call is an edge between files" 'has "$t/mf.idx" "^e\tcall\tweb/main.js\tweb/lib/util.js\t"'
check "grain file: no edge from a file to itself" '! grep -qP "^e\t[^\t]*\t([^\t]*)\t\1\t" "$t/mf.idx"'
"$lopan" layout "$t/mf.idx" > "$t/mf.lay"
check "grain file: one box per node" '[ "$(grep -cP "^n\t" "$t/mf.idx")" = "$(grep -cP "^b\t" "$t/mf.lay")" ]'

# a layout given the one before keeps what was there where it was
"$lopan" layout "$t/m.idx" > "$t/m.lay"
printf '\nexport function added(v) {\n  return clamp(v, 1, 2);\n}\n' >> "$m/web/lib/util.js"
sed -i 's/  return s + clamp;/  return s + clamp;\n  \/\/ one more line/' "$m/web/main.js"
"$lopan" scan "$m" > "$t/m2.idx"
"$lopan" layout "$t/m2.idx" "$t/m.lay" > "$t/m2.lay"
resized=$(awk -F'\t' 'FNR == NR { if ($1 == "b") old[$2] = $5 " " $6; next }
    $1 == "b" && ($2 in old) && old[$2] != $5 " " $6 { n++ } END { print n + 0 }' "$t/m.lay" "$t/m2.lay")
check "after an edit only what holds the edit changes size ($resized boxes)" '[ "$resized" -le 9 ]'
check "the new function has a box" 'has "$t/m2.lay" "^b\tweb/lib/util.js#added\t"'
# the other half of the project may be pushed as a whole, but not rearranged
inside() { awk -F'\t' '$1 == "b" && $2 == "hs" { x = $3; y = $4 } $1 == "b" && $2 ~ /^hs/ { printf "%s %.2f %.2f %s %s\n", $2, $3 - x, $4 - y, $5, $6 }' "$1"; }
check "a region without edits keeps its inside" '[ "$(inside "$t/m.lay")" = "$(inside "$t/m2.lay")" ]'
"$lopan" layout "$t/m.idx" "$t/m.lay" > "$t/m1.lay"
check "a layout given itself does not move" 'cmp -s "$t/m.lay" "$t/m1.lay"'
"$lopan" layout --fresh "$t/m2.idx" "$t/m.lay" > "$t/m3.lay"
"$lopan" layout "$t/m2.idx" > "$t/m4.lay"
check "layout --fresh forgets the boxes it was given" 'cmp -s "$t/m3.lay" "$t/m4.lay"'

# many things in one folder, and some grow: the others make room
many() { awk -v long="$1" 'BEGIN { print "lopan\t1\nn\t.\t\tdir\t0\t0\t0\tp"
    for (i = 0; i < 5000; i++) printf "n\tf%d\t.\tfile\t%d\t1\t%d\tf%d\n", i, i, i % 100 == 50 ? long : 10 + i % 7, i }'; }
many 10 > "$t/many.idx"; many 400 > "$t/many2.idx"
"$lopan" layout "$t/many.idx" > "$t/many.lay"
"$lopan" layout "$t/many2.idx" "$t/many.lay" > "$t/many2.lay"
overlaps=$(grep -P "^b\tf" "$t/many2.lay" | sort -t"$(printf '\t')" -k3,3n | awk -F'\t' '{ x[NR] = $3; y[NR] = $4; w[NR] = $5; h[NR] = $6 }
    END { for (i = 1; i <= NR; i++) for (j = i + 1; j <= NR && x[j] < x[i] + w[i] - 0.01; j++)
        if (y[j] < y[i] + h[i] - 0.01 && y[i] < y[j] + h[j] - 0.01) n++; print n + 0 }')
check "5,000 files in a folder, 50 grow: none overlaps another (got: $overlaps)" '[ "$(grep -cP "^b\tf" "$t/many2.lay")" = 5000 ] && [ "$overlaps" = 0 ]'
# a layout can say anything of the space between boxes: a huge one takes no longer
awk -F'\t' -v OFS='\t' '$1 == "b" && $2 == "." { $7 = "1e15" } { print }' "$t/many.lay" > "$t/many3.lay"
check "a layout with an enormous gap is laid out at once" 'timeout 20 "$lopan" layout "$t/many2.idx" "$t/many3.lay" > /dev/null'

# a file that moves takes the imports that name it along
mv=$t/mv
mkdir -p "$mv/src/base" "$mv/src/app" "$mv/web/lib" "$mv/web/ui"
printf '#ifndef B\nint base(void);\n#endif\n' > "$mv/src/base/base.h"
printf '#include "base.h"\nint base(void) { return 1; }\n' > "$mv/src/base/base.c"
printf '#include "base/base.h"\n#include "../base/base.h"\nint main(void) { return base(); }\n' > "$mv/src/app/main.c"
printf 'export function twice(x) { return x * 2; }\n' > "$mv/web/lib/util.js"
printf 'export function a() {}\n' > "$mv/web/lib/index.js"
printf "import { twice } from '../lib/util';\nimport { a } from '../lib';\nimport './style.css';\nexport const v = twice(2);\n" > "$mv/web/ui/view.js"
printf 'body {}\n' > "$mv/web/ui/style.css"
cp -r "$mv" "$t/mv-before"
"$lopan" edit "$mv" move src/base/base.h '' src/app > "$t/mu1"
check "move: an include from a root is named from that root still" 'grep -q "^#include \"app/base.h\"" "$mv/src/app/main.c"'
check "move: an include beside the importer is written from there" 'grep -q "^#include \"./base.h\"" "$mv/src/app/main.c" && grep -q "^#include \"../app/base.h\"" "$mv/src/base/base.c"'
"$lopan" edit "$mv" move web/ui/view.js '' web > "$t/mu2"
check "move: the imports of the file that moved" 'grep -q "from ../lib/util.;" "$mv/web/view.js" && grep -q "import ../ui/style.css.;" "$mv/web/view.js"'
"$lopan" edit "$mv" rename web/lib '' core > "$t/mu3"
check "move: a directory renamed, and what speaks for it" 'grep -q "from ../core/util.;" "$mv/web/view.js" && grep -q "from ../core.;" "$mv/web/view.js"'
"$lopan" edit "$mv" rename web/core/index.js '' main.js > "$t/mu4"
check "move: a file that spoke for its directory is named itself" 'grep -q "from ../core/main.;" "$mv/web/view.js"'
"$lopan" scan "$mv" > "$t/mv.idx"
check "move: the map still has the lines" 'has "$t/mv.idx" "^e\tcall\tweb/view.js[^\t]*\tweb/core/util.js#twice\t" && has "$t/mv.idx" "^e\timport\tsrc/app/main.c[^\t]*\tsrc/app/base.h\t"'
for u in 4 3 2 1; do "$lopan" edit "$mv" - < "$t/mu$u" > /dev/null; done
check "move: undone exactly" 'diff -r "$mv" "$t/mv-before" > /dev/null'

# and the ones written as module names
dm=$t/dm
mkdir -p "$dm/hs/App/Types" "$dm/py/pkg"
printf 'module App.Types (area) where\narea :: Int -> Int\narea x = x\n' > "$dm/hs/App/Types.hs"
printf 'module Main where\nimport App.Types\nimport qualified App.Types as T\nmain = print (area 1 + T.area 2 + App.Types.area 3)\n' > "$dm/hs/Main.hs"
printf 'library\n  exposed-modules: App.Types\n                   App.Types.Extra\n' > "$dm/hs/app.cabal"
printf 'module App.Types.Extra where\nimport App.Types\nextra = area 2\n' > "$dm/hs/App/Types/Extra.hs"
printf 'def helper():\n    return 1\n' > "$dm/py/pkg/b.py"
printf 'from pkg.b import helper\nimport pkg.b as m\ndef f():\n    return helper()\n' > "$dm/py/a.py"
cp -r "$dm" "$t/dm-before"
"$lopan" edit "$dm" rename hs/App '' Core > "$t/du1"
check "move: a module's name follows its directory" 'grep -q "^import Core.Types$" "$dm/hs/Main.hs" && grep -q "^import qualified Core.Types as T$" "$dm/hs/Main.hs"'
check "move: and the module says its new name"      'grep -q "^module Core.Types (area) where$" "$dm/hs/Core/Types.hs"'
check "move: the list of modules in a build file"    'grep -q "exposed-modules: Core.Types$" "$dm/hs/app.cabal" && grep -q "^  *Core.Types.Extra$" "$dm/hs/app.cabal"'
check "move: a name used through the whole module name" 'grep -q "Core.Types.area 3" "$dm/hs/Main.hs"'
"$lopan" edit "$dm" move hs/Core/Types.hs '' hs > "$t/du2"
check "move: a module moved up loses the prefix"    'grep -q "^import Types$" "$dm/hs/Main.hs" && grep -q "^module Types (area) where$" "$dm/hs/Types.hs"'
check "move: a module under it that stayed keeps its name" 'grep -q "^module Core.Types.Extra where$" "$dm/hs/Core/Types/Extra.hs" && grep -q "^  *Core.Types.Extra$" "$dm/hs/app.cabal" && grep -q "exposed-modules: Types$" "$dm/hs/app.cabal"'
"$lopan" edit "$dm" rename py/pkg '' lib > "$t/du3"
check "move: python's dotted imports"               'grep -q "^from lib.b import helper$" "$dm/py/a.py" && grep -q "^import lib.b as m$" "$dm/py/a.py"'
"$lopan" scan "$dm" > "$t/dm.idx"
check "move: the map still has the lines (modules)" 'has "$t/dm.idx" "^e\tcall\ths/Main.hs#main\ths/Types.hs#area\t" && has "$t/dm.idx" "^e\tcall\tpy/a.py#f\tpy/lib/b.py#helper\t"'
for u in 3 2 1; do "$lopan" edit "$dm" - < "$t/du$u" > /dev/null; done
check "move: undone exactly (modules)" 'diff -r "$dm" "$t/dm-before" > /dev/null'

# Python's relative ones: a dot is the importer's folder, each further one the folder above
rl=$t/relative
mkdir -p "$rl/app/core" "$rl/app/ui"
for d in . core ui; do : > "$rl/app/$d/__init__.py"; done
printf 'def f():\n    return 1\n' > "$rl/app/core/util.py"
printf 'from .util import f\nx = f()\n' > "$rl/app/core/near.py"; printf 'from ..core.util import f\ny = f()\n' > "$rl/app/ui/far.py"
printf 'from app.core import util\nz = util.f()  # util\n' > "$rl/app/top.py"
cp -r "$rl" "$t/rl-before"
"$lopan" scan "$rl" > "$t/rl.idx" 2>/dev/null
check "python: an import with two dots is a line on the map" 'has "$t/rl.idx" "^e\tcall\tapp/ui/far.py#y\tapp/core/util.py#f\t"'
follows() { # WHAT near.py AND far.py BEGIN WITH AFTER IT, OPERATION...
    want=$1; shift
    said=$("$lopan" edit "$rl" "$@" 2>&1 > "$t/rl-undo")
    got=$(find "$rl" -name near.py -o -name far.py | sort -r | xargs head -qn1 | tr '\n' '|')
    "$lopan" edit "$rl" - < "$t/rl-undo" > /dev/null 2>&1
    check "move: relative imports follow $* (got: $got $said)" '[ "$got" = "$want" ] && diff -r "$rl" "$t/rl-before" > /dev/null'
}
follows "from ..core.tools import f|from .tools import f|" rename app/core/util.py '' tools.py
check "move: ... and nobody is left with the old name (got: $said)" '[ "$said" = "3 imports and names rewritten" ]'
follows "from .util import f|from ..ui.util import f|" move app/core/util.py '' app/ui
follows "from ..core.util import f|from .core.util import f|" move app/core/near.py '' app
follows "from ..kernel.util import f|from .util import f|" rename app/core '' kernel
follows "from .core.util import f|from .util import f|" move app/core '' app/ui
follows "from .util import f|from ..core.util import f|" move app/core/near.py '' .
check "move: ... one that no dots reach any more is named (got: $said)" '[ "${said##*: }" = "near.py" ]'

# two files of one name: import model is the one at the top, not one inside a package elsewhere
al=$t/alike
mkdir -p "$al/lib/sub" "$al/app"
for d in lib lib/sub app; do : > "$al/$d/__init__.py"; done
echo 'M = 1' > "$al/model.py"; echo 'M = 2' > "$al/lib/sub/model.py"
echo 'import model' > "$al/app/core.py"; echo 'import model' > "$al/lib/sub/x.py"; echo 'from lib.sub.model import M' > "$al/app/y.py"
"$lopan" scan "$al" > "$t/al.idx" 2>/dev/null
check "python: a name is imported from a folder Python looks in, not from inside a package" 'has "$t/al.idx" "^e\timport\tapp/core.py\tmodel.py\t" && has "$t/al.idx" "^e\timport\tlib/sub/x.py\tmodel.py\t" && has "$t/al.idx" "^e\timport\tapp/y.py\tlib/sub/model.py\t"'
"$lopan" edit "$al" rename lib/sub/model.py '' fresh.py > /dev/null 2>&1
check "move: ... and an import of the other of that name stays" 'grep -qx "import model" "$al/app/core.py" && grep -qx "from lib.sub.fresh import M" "$al/app/y.py"'

# the module is called something else, and the code goes on calling it what it did: import util2 as util
as=$t/alias
mkdir -p "$as/pkg" "$as/sub"; : > "$as/sub/__init__.py"
printf 'def f():\n    return 1\nutil = 3\n' > "$as/util.py"; printf 'def f():\n    return 2\n' > "$as/pkg/tool.py"; echo 'X = 1' > "$as/pkg/other.py"
echo 'from . import tool' > "$as/pkg/__init__.py"
printf 'import os, util  # util\nutil.f()\n' > "$as/a.py"; printf 'import util as u\nu.f()\n' > "$as/b.py"; printf 'from util import f\nf()\n' > "$as/c.py"
printf 'from pkg import (\n    other,  # tool\n    tool,\n)\n' > "$as/d.py"; printf 'from sub import x\nx.f()\n' > "$as/e.py"; printf 'from sub import x as z, y\n' > "$as/g.py"
printf 'def f():\n    return 4\n' > "$as/sub/x.py"; echo 'Y = 1' > "$as/sub/y.py"
cp -r "$as" "$t/as-before"
"$lopan" edit "$as" rename util.py '' util2.py > "$t/as1" 2>/dev/null
got=$(cat "$as/a.py" "$as/b.py" "$as/c.py" | tr '\n' '|')
check "move: import util goes on being util in the file (got: $got)" '[ "$got" = "import os, util2 as util  # util|util.f()|import util2 as u|u.f()|from util2 import f|f()|" ] && cmp -s "$as/util2.py" "$t/as-before/util.py"'
"$lopan" edit "$as" rename util2.py '' util.py > /dev/null 2>&1
check "move: ... and called util again, it is import util as before" 'diff -r "$as" "$t/as-before" > /dev/null'
"$lopan" edit "$as" rename sub/x.py '' z.py > "$t/as2" 2>/dev/null
got=$(cat "$as/e.py" "$as/g.py" | tr '\n' '|')
check "move: a module imported out of its package, the same (got: $got)" '[ "$got" = "from sub import z as x|x.f()|from sub import z, y|" ]'
"$lopan" edit "$as" - < "$t/as2" > /dev/null 2>&1
said=$("$lopan" edit "$as" rename pkg/tool.py '' kit.py 2>&1 > "$t/as3")
check "move: a package that gives the module itself is mended, and those who take it there need nothing (got: $said)" '[ "$(cat "$as/pkg/__init__.py")" = "from . import kit as tool" ] && cmp -s "$as/d.py" "$t/as-before/d.py" && [ "$said" = "1 import rewritten" ]'
"$lopan" edit "$as" - < "$t/as3" > /dev/null 2>&1
said=$("$lopan" edit "$as" move sub/x.py '' pkg 2>&1 > "$t/as4")
got=$(cat "$as/e.py" "$as/g.py" | tr '\n' '|')
check "move: to another package, where one line can say so; else its file is named (got: $got $said)" '[ "$got" = "from pkg import x|x.f()|from sub import x as z, y|" ] && [ "${said##*: }" = "g.py" ]'
"$lopan" edit "$as" - < "$t/as4" > /dev/null 2>&1
check "move: undone exactly (names kept)" 'diff -r "$as" "$t/as-before" > /dev/null'

# a new name that the language can't import: the file has it, the imports stay as they are, and who has them is said
un=$t/unimportable
mkdir -p "$un/pkg" "$un/my-dir" "$un/hs/App" "$un/lua"
printf 'def f():\n    return 1\n' > "$un/util.py"; cp "$un/util.py" "$un/pkg/util.py"; : > "$un/pkg/__init__.py"; echo 'x = 1' > "$un/my-dir/z.py"
printf 'import os, util\nprint(util.f())\n' > "$un/a.py"; printf 'from util import f\n' > "$un/b.py"
printf 'import pkg.util\nprint(pkg.util.f())\n# see pkg.util\n' > "$un/c.py"; printf 'from pkg import util\n' > "$un/d.py"
printf 'from .util import f\n' > "$un/pkg/e.py"; printf 'from . import util\n' > "$un/pkg/g.py"
printf 'module App.Types where\nt = 1\n' > "$un/hs/App/Types.hs"; printf 'module Main where\nimport App.Types\nmain = print t\n' > "$un/hs/Main.hs"
printf 'return 1\n' > "$un/lua/util.lua"; printf 'local u = require "util"\n' > "$un/lua/main.lua"
cp -r "$un" "$t/un-before"
left_alone() { # WHO STILL HAS THE OLD NAME, OPERATION...: they are named; no text differs; the undo is exact
    who=$1; shift
    said=$("$lopan" edit "$un" "$@" 2>&1 > "$t/un-undo")
    texts=$(cd "$un" && find . -type f -exec cat {} + | sort | cksum); was=$(cd "$t/un-before" && find . -type f -exec cat {} + | sort | cksum)
    "$lopan" edit "$un" - < "$t/un-undo" > /dev/null 2>&1
    check "move: $* leaves the imports, and says whose (got: $said)" '[ "${said##*imported: }" = "$who" ] && [ "$texts" = "$was" ] && diff -r "$un" "$t/un-before" > /dev/null'
}
left_alone "a.py, b.py" rename util.py '' my-util.py
left_alone "a.py, b.py" rename util.py '' class.py
left_alone "a.py, b.py" rename util.py '' 2util.py
left_alone "a.py, b.py" rename util.py '' my.util.py
left_alone "c.py, d.py, pkg/e.py, pkg/g.py" rename pkg/util.py '' my-util.py
left_alone "c.py, d.py" rename pkg '' my-pkg
left_alone "a.py, b.py" move util.py '' my-dir
left_alone "c.py, d.py, pkg/e.py, pkg/g.py" move pkg/util.py '' my-dir
left_alone "hs/Main.hs" rename hs/App/Types.hs '' My-Types.hs
"$lopan" edit "$un" rename lua/util.lua '' my-util.lua > "$t/un-undo" 2>/dev/null
check "move: a language that takes any name gets it" 'grep -q "require \"my-util\"" "$un/lua/main.lua"'

# editing by naming nodes; every operation prints what undoes it
ed=$t/ed
cp -r "$m" "$ed"
before=$(cd "$ed" && find . -type f | sort | xargs md5sum)
"$lopan" edit "$ed" move 'web/main.js#shout' '' web/lib/util.js > "$t/u1"
check "edit: a function moves to another file" 'grep -q "const shout" "$ed/web/lib/util.js" && ! grep -q "const shout" "$ed/web/main.js"'
"$lopan" edit "$ed" rename 'web/lib/util.js#clamp' '' clampTo > "$t/u2"
check "edit: a rename reaches the definition" 'grep -q "export function clampTo(v" "$ed/web/lib/util.js"'
check "edit: a rename reaches a call in another file" 'grep -q "new Box(clampTo(5" "$ed/web/main.js"'
check "edit: a rename reaches an import" 'grep -q "import { clampTo, Box }" "$ed/web/main.js"'
check "edit: a rename leaves a local of the same name" 'grep -q "const clamp = 3" "$ed/web/lib/util.js"'
"$lopan" edit "$ed" rename 'hs/App/Types.hs#area' '' areaOf > "$t/u3"
check "edit: a rename reaches signature, clauses and export list" '[ "$(grep -c areaOf "$ed/hs/App/Types.hs")" = 4 ] && ! grep -qw area "$ed/hs/App/Types.hs"'
"$lopan" edit "$ed" move web/lib '' hs > "$t/u4"
check "edit: a directory moves" '[ -f "$ed/hs/lib/util.js" ] && [ ! -e "$ed/web/lib" ]'
"$lopan" edit "$ed" new file web/notes/todo.txt "$(printf 'one\ntwo')" > "$t/u5"
check "edit: a new file, with its directories" '[ "$(cat "$ed/web/notes/todo.txt")" = "$(printf "one\ntwo")" ]'
"$lopan" edit "$ed" remove 'hs/Main.hs#Pretty Shape' > "$t/u6"
check "edit: a definition is removed" '! grep -q "instance Pretty" "$ed/hs/Main.hs" && grep -q "^main ::" "$ed/hs/Main.hs"'
check "edit: a missing node is refused" '! "$lopan" edit "$ed" remove "web/main.js#nope" > /dev/null 2>&1'
check "edit: a stale hash is refused" '! "$lopan" edit "$ed" remove "web/main.js#main" 00000000 > /dev/null 2>&1'
check "edit: a path outside the project is refused" '! "$lopan" edit "$ed" new file ../x.txt > /dev/null 2>&1'
for u in u6 u5 u4 u3 u2 u1; do "$lopan" edit "$ed" - < "$t/$u" > /dev/null; done
after=$(cd "$ed" && find . -type f | sort | xargs md5sum)
check "edit: undoing everything gives back every byte" '[ "$before" = "$after" ]'
check "edit: undo leaves no empty directory" '[ ! -e "$ed/web/notes" ] && [ ! -e "$ed/hs/lib" ]'

# the window, without a screen
app=$(dirname "$lopan")/lopan-app
if [ -x "$app" ]; then
    # our code allocates from arenas only; what a leak checker finds at exit
    # is in the system libraries SDL loads
    export ASAN_OPTIONS=detect_leaks=0
    # a map made up for a test (tests/test-source.c): records as docs/format.md has them, | for a tab, from the standard input into
    # FILE. Written beside it and renamed, as the source may be reading it. `on FILE ...` opens it in the window
    made=$t/test-source
    ${CC:-cc} -std=c11 -O1 -o "$made" "$here/test-source.c"
    map() { tr '|' '\t' > "$1.new"; mv "$1.new" "$1"; }
    on() { opened=$1; shift; "$app" "$opened" --with "$made" "$@"; }
    # a post office: two rooms, who asks whom, and a name in Chinese
    post=$t/post.map
    map "$post" <<'X'
n|.||dir||0|0|post
n|front|.|dir||0|0|front
n|front/desk|front|file||1|3|desk
n|front/till|front|file||1|1|till
n|front/shout|front|file||1|1|shout
n|back|.|dir||0|0|back
n|back/sort|back|file||1|2|sort
n|back/漢|back|file||1|1|漢字漢字漢字漢字漢字漢字漢字漢字a
e|call|front/desk|front/till|1|name
e|call|front/till|back/sort|1|name
e|call|front/desk|back/sort|1|name
e|call|back/sort|front/shout|1|name
e|call|back/sort|front/desk|1|name
e|call|front/shout|back/漢|1|name
t|front/desk|take a letter\nask what it costs\ngive it to the back\n||
t|front/till|say what it costs\n||
t|back/sort|by town\nby street\n||
X
    out=$(on "$post" --size 1200x800 --script "goto front/desk; print; search sort; key enter; print; key backspace; print; shot $t/shot.png" 2>&1) || true
    check "app: goto selects" '[ "$(echo "$out" | sed -n 1p)" = "front/desk" ]'
    rows=$(on "$post" --script "type /; type front; state; key escape; type /; type sort; state" 2>/dev/null | grep "^search_row \(front\|sort\)$(printf '\t')" | cut -c12- | tr '\t\n' '>|') || true
    check "app: a hit says what it is in, and nothing at the top of the map (got: $rows)" '[ "$rows" = "front>|sort>back|" ]'
    check "app: search finds and goes" '[ "$(echo "$out" | sed -n 2p)" = "back/sort" ]'
    check "app: back returns" '[ "$(echo "$out" | sed -n 3p)" = "front/desk" ]'
    check "app: a picture is written" '[ -s "$t/shot.png" ]'
    # words typed apart are one name, in their order; a name with a space comes first
    map "$t/spaces.map" <<'X'
n|.||dir||0|0|spaces
n|1|.|file||1|1|write_pack_file
n|2|.|file||1|1|pack_write
n|3|.|file||1|1|my note.md
n|4|.|file||1|1|my_note.md
X
    rows=$(on "$t/spaces.map" --script "search write pack; state; search my note; state; search pack write; state; search pack note; state" 2>/dev/null | grep '^search_row\|^search_none' | cut -f1 | tr '\n' '|') || true
    check "app: a search of words apart finds the name they make (got: $rows)" '[ "$rows" = "search_row write_pack_file|search_row my note.md|search_row my_note.md|search_row pack_write|search_none|" ]'
    # a change on disk shows up, and `c` goes to it
    out=$("$app" "$m" --script "sh printf '\nfunction late() { return 1 }\n' >> $m/web/main.js; refresh; type c; print" 2>&1) || true
    check "app: a new function is found after a change (got: $out)" '[ "$out" = "web/main.js#late" ]'
    # w: the way from one picked place to another, along calls
    out=$(on "$post" --script "goto front/till; pick front/shout; type w; way" 2>&1) || true
    check "app: the way between two picked places (got: $out)" '[ "$out" = "front/till -> back/sort -> front/shout" ]'
    out=$(on "$post" --script "goto back/漢; pick front/till; type w; way" 2>&1) || true
    check "app: picked the other way round, it is the same way" '[ "$out" = "front/till -> back/sort -> front/shout -> back/漢" ]'
    # a step where only the name stands (a function put into a table) is said to be no call; one that is called and named is one
    wt=$t/waytable; mkdir -p "$wt"
    printf 'int last(void) { return 1; }\nint work(void) { return last(); }\nint (*job)(void);\nvoid setup(void) { job = work; }\nint first(void) { setup(); return 0; }\nint both(void) { job = last; return last(); }\n' > "$wt/a.c"
    said=""
    for from in first both; do
        said="$said$("$app" "$wt" --script "goto a.c#$from; pick a.c#last; type w; state; way" 2>/dev/null | grep '^toast\|^a.c#' | tr '\n' '|')" || true
    done
    check "app: the way says which of its steps are no calls (got: $said)" '[ "$said" = "toast steps: 3, without a call: 1  ·  first  →  setup  mentions  work  →  last|a.c#first -> a.c#setup -> a.c#work -> a.c#last|toast 1 step:  both  →  last|a.c#both -> a.c#last|" ]'
    # one of many steps in a narrow window: both its ends are named, and what doesn't fit is left out in the middle
    steps() { # HOW MANY: a map of so many places in a row, each asking the one before it
        { printf 'n|.||dir||0|0|row\n'; for n in $(seq 1 "$1"); do printf 'n|s%s|.|fn||1|1|step_number_%s\n' "$n" "$n"; [ "$n" = 1 ] || printf 'e|call|s%s|s%s|1|name\n' "$n" $((n - 1)); done; } | map "$t/row.map"
    }
    steps 18
    said=$(on "$t/row.map" --size 900x700 --script "goto s18; pick s1; type w; state" 2>/dev/null | sed -n 's/^toast //p') || true
    check "app: a way too long for the window is cut in the middle, not at its end (got: $said)" 'echo "$said" | grep -qE "^17 steps:  step_number_18  →  step_number_17 .*  …  →  .*step_number_2  →  step_number_1$"'
    # its names, one over another, moved over the window's upper edge pixel by pixel: each finds its place (at a scale that doesn't come
    # out even, two were compared for ever, and the window hung: so it is ended here if it has to be)
    moves=$(for n in $(seq 1 60); do printf '; drag 450 400 450 389; shot %s' "$t/way.png"; done)
    said=""
    for scale in 1.1 1.75; do
        said="$said$(timeout -k 2 60 "$app" "$t/row.map" --with "$made" --size 900x700 --script "set scale $scale; goto s12; pick s1; type w; zoom 0.37$moves; way" 2>/dev/null | grep -c '^s12 -> .*s1$') "
    done
    on "$t/row.map" --script "set scale" > /dev/null 2>&1 || true
    check "app: a way whose names cover each other is drawn wherever it is moved (got: $said)" '[ "$said" = "1 1 " ]'
    # one with more steps than are kept is said to be that, and not to be none
    steps 40
    said=$(on "$t/row.map" --size 1300x700 --script "goto s40; pick s1; type w; state; goto s24; pick s1; type w; way" 2>/dev/null | grep "^toast\|^s24" | cut -c1-90 | tr '\n' '|') || true
    check "app: a way of too many steps is said to be too long, one that just fits is shown (got: $said)" 'echo "$said" | grep -q "^toast the path between them has 39 steps: too long to show (23 at most)|s24 -> "'
    # settings: written to the user's configuration, and they say where the cache is
    on "$post" --script "set theme; set editor myed +{line} {file}; set cache $t/elsewhere" > /dev/null 2>&1 || true
    check "settings: kept in a file" 'grep -q "^theme light$" "$t/config/lopan/settings" && grep -q "^editor myed +{line} {file}$" "$t/config/lopan/settings"'
    "$lopan" scan "$m" > /dev/null
    check "settings: the cache is where the user said, for every program" 'ls "$t"/elsewhere/lopan/*/parsed > /dev/null'
    "$app" "$m" --script "set cache; set theme x; set theme" > /dev/null 2>&1 || true
    rm -f "$t/config/lopan/settings"
    # the settings file is its owner's: a change edits one line, and the rest stays as written; a link to
    # the file stays a link, its mode stays, and a file that may not be written is left alone and said
    mkdir -p "$t/dotfiles"
    printf '# mine\n\n  scale   1.0\nodd.key  kept\n' > "$t/dotfiles/settings"
    chmod 600 "$t/dotfiles/settings"
    ln -s "$t/dotfiles/settings" "$t/config/lopan/settings"
    on "$post" --script "set scale 1.5; set editor myed" > /dev/null 2>&1 || true
    printf '# mine\n\n  scale   1.5\nodd.key  kept\neditor myed\n' > "$t/settings.want"
    check "settings: one line changed, one added, the rest as it was written (got: $(tr '\n' '|' < "$t/dotfiles/settings"))" 'cmp -s "$t/dotfiles/settings" "$t/settings.want"'
    check "settings: a link to the file stays a link, and the file keeps its mode" '[ -L "$t/config/lopan/settings" ] && [ "$(stat -c %a "$t/dotfiles/settings" 2>/dev/null || stat -f %Lp "$t/dotfiles/settings")" = 600 ]'
    chmod 400 "$t/dotfiles/settings"
    out=$(on "$post" --script "set scale 2; state" 2>/dev/null | grep '^toast' || true)
    check "settings: a file that may not be written is left as it is, and that is said (got: $out)" 'cmp -s "$t/dotfiles/settings" "$t/settings.want" && echo "$out" | grep -q "can.t be written"'
    chmod 600 "$t/dotfiles/settings"
    rm -f "$t/config/lopan/settings"
    # a trail: a link taken selects its other end and is kept as a step; Backspace goes a step back,
    # a link to an earlier step closes a ring and keeps every step, a place off the trail ends it
    out=$(on "$post" --size 1200x800 --script "goto front/desk; step back/sort; print; state; key backspace; print; step back/sort; step front/desk; state; goto front; state" 2>&1) || true
    check "trail: a link taken is a step, and its far end is selected (got: $(echo "$out" | grep -E '^trail |^(front|back)/' | tr '\n' '|'))" '[ "$(echo "$out" | sed -n 1p)" = "back/sort" ] && echo "$out" | grep -q "^trail 2 at 2$" && echo "$out" | grep -q "^trail_step 2 back/sort"'
    check "trail: Backspace is a step back; a link to an earlier step is a ring, with every step kept" 'echo "$out" | grep -qx "front/desk" && echo "$out" | grep -q "^trail 2 at 1$" && echo "$out" | grep -q "^trail_ring 2 1$" && echo "$out" | grep -q "^toast back at step 1: a ring of 2"'
    check "trail: a place selected off the trail ends it (trail lines in the last state: $(echo "$out" | awk "/^selected front\$/ {f=1} f && /^trail/" | wc -l))" 'echo "$out" | grep -q "^selected front$" && [ "$(echo "$out" | awk "/^selected front\$/ {f=1} f && /^trail/" | wc -l)" = 0 ]'
    # at its start Backspace goes on to where the reader was before it, as with no trail, and not round and round
    back="key backspace; print"
    before="goto front/shout; goto front/desk"
    out=$(on "$post" --script "$before; step front/till; step back/sort; $back; $back; $back; $back" 2>/dev/null | tr '\n' ' ') || true
    plain=$(on "$post" --script "$before; goto front/till; goto back/sort; $back; $back; $back" 2>/dev/null | tr '\n' ' ') || true
    check "trail: back past its start leads to before it (got: $out; without a trail: $plain)" '[ "$plain" = "front/till front/desk front/shout " ] && [ "$(echo "$out" | cut -d" " -f1-3) " = "$plain" ] && [ "$(echo "$out" | cut -d" " -f4)" != "front/desk" ]'
    out=$(on "$post" --script "goto front/desk; step front/till; step back/sort; $back; $back; $back; $back; state" 2>/dev/null | grep -v '^trail_\|^[a-z_]* ' | tr '\n' ' ') || true
    check "trail: with nothing before it, back ends there (got: $out)" '[ "$(echo "$out" | cut -d" " -f1-2)" = "front/till front/desk" ] && ! echo "$out" | cut -d" " -f3- | grep -q till'
    # a layer's command says the place and the colour of its words, for its own layer and on the root only
    ks=$t/kinds
    mkdir -p "$ks/.lopan" "$ks/shop"
    printf 'gone\n' > "$ks/shop/old.txt"
    printf 'tool\n' > "$ks/tool.txt"
    cat > "$ks/.lopan/plan.sh" <<'KINDS'
#!/bin/sh
awk -F'\t' '$1 == "n" && $4 == "file" { printf "a\t%s\tplan\t%s\n", $2, ($2 ~ /old\.txt$/ ? "destroy" : "create") }'
printf 'a\t.\tlayer-colour:plan:create\t2 green\na\t.\tlayer-colour:plan:destroy\t1 red\n'
printf 'a\t.\tlayer-colour:other:create\t1 blue\na\tshop\tlayer-colour:plan:create\t1 blue\n'
KINDS
    chmod +x "$ks/.lopan/plan.sh"
    printf 'plan kind "What happens to each file." .lopan/plan.sh\n' > "$ks/.lopan/layers"
    out=$("$app" "$ks" --size 1200x800 --script "wait 1; layer plan; wait 1; state" 2>/dev/null | grep '^kind' | tr '\t\n' ' |') || true
    check "layers: a layer's command gives its words their places and colours (got: $out)" '[ "$out" = "kind destroy red|kind create green|" ]'
    # a long name in the trail's list is cut in its middle, where characters end: what is shown is whole characters
    out=$(on "$post" --size 1200x800 --script "goto front/shout; step back/漢; state" 2>/dev/null | sed -n 's/^trail_word 2 //p')
    check "trail: a name is never cut inside a character (got: $out)" '[ "$out" = "漢字漢…字漢字a" ]'
    # the trail alone: T hides the links of the place and leaves the links taken; T again brings them back
    out=$(on "$post" --size 1200x800 --script "goto front/desk; step back/sort; wait 1; type T; state; type T; state; goto front/till; type T; state" 2>&1 | grep -E '^trail_only|^link_mid|^toast' | sed 's/^link_mid.*/links/' | tr '\n' '|') || true
    check "trail: T leaves only the trail, T again shows the links of the place, and without a trail it says so (got: $out)" '[ "$out" = "toast only the trail|trail_only|toast the trail, and the links here|links|toast no trail yet: click a line to start one|links|" ]'
    # a toast wider than the window
    said=$(on "$post" --size 200x500 --script "type T; state" 2>/dev/null | sed -n 's/^shown_toast //p') || true
    wide=$(on "$post" --size 1200x800 --script "type T; state" 2>/dev/null | sed -n 's/^shown_toast //p') || true
    check "app: a toast too long for the window is cut at its end, so its beginning is read (got: $said; wide: $wide)" 'echo "$said" | awk "{exit !(\$1 + 0 < \$3 + 0)}" && echo "$said" | grep -q ": no trail yet.*…$" && echo "$wide" | grep -q ": no trail yet: click a line to start one$"'
    # a right click offers what can be done there; here, the first thing that copies
    out=$("$app" "$m" --size 1200x800 --script "goto web/lib/util.js#clamp; rclick 700 400; menu Copy location; copied" 2>&1 | tail -1) || true
    check "app: the menu copies the location of a place (got: $out)" 'echo "$out" | grep -Eq "^web/lib/util.js:[0-9]+$"'
    # Ctrl+V in the search box: a name copied from elsewhere, with what came along with it
    out=$(on "$post" --script "clipboard \\n  sort\\t \\nand more; type /; key ctrl+v; key enter; print; clipboard one\\ttwo; type /; key ctrl+v; typed" 2>/dev/null | tr '\n' '|') || true
    check "app: a paste into the search: its first line, a tab as a space (got: $out)" '[ "$out" = "back/sort|one two|" ]'
    long=$(printf 'xx'; for k in $(seq 1 60); do printf '漢'; done)
    out=$(on "$post" --script "clipboard $long; type /; key ctrl+v; typed" 2>/dev/null) || true
    check "app: a paste too long for the box is cut between characters (kept: $(printf '%s' "$out" | wc -c) bytes)" '[ "$(printf "%s" "$out" | wc -c)" = 158 ] && printf "%s" "$out" | iconv -f UTF-8 -t UTF-8 > /dev/null 2>&1'
    out=$(on "$post" --script "goto front/desk; clipboard sort; key ctrl+v; typed; print; key enter; print" 2>/dev/null | tr '\n' '|') || true
    check "app: Ctrl+V on the map opens the search with it, and goes nowhere before Enter (got: $out)" '[ "$out" = "sort|front/desk|back/sort|" ]'
    # (whether a box is open: a letter is typed into it, or else is a key of the map)
    out=$(on "$post" --script "key ctrl+v; type z; typed; clipboard \\n \\t \\n; key ctrl+v; type z; typed" 2>/dev/null | tr '\n' '|') || true
    check "app: with nothing copied, or no text in it, Ctrl+V opens nothing (got: $out)" '[ "$out" = "||" ]'
    out=$(on "$post" --script "clipboard sort; type ,; key ctrl+v; typed; key escape; type h; key ctrl+v; typed" 2>/dev/null | tr '\n' '|') || true
    check "app: nor over the settings or a list (got: $out)" '[ "$out" = "||" ]'
    # what docs/remote.md says a source may say, on a map of two boxes: `room` is the map, `then_said` what is there after a refresh
    # that finds another map
    room() { # what the map has besides
        { printf 'n|.||dir||0|0|room\nn|box|.|dir||0|0|box\nn|box/cup|box|file||1|1|cup\nn|box/jug|box|file||1|1|jug\nn|lid|.|file||1|1|lid\n'; printf "$@"; } | map "$t/room.map"
    }
    then_said() { # SCRIPT, WHAT LINES OF THE STATE, what the map has then
        first=$1 lines=$2; shift 2
        mv "$t/room.map" "$t/room-1.map"; room "$@"; mv "$t/room.map" "$t/room-2.map"; mv "$t/room-1.map" "$t/room.map"
        on "$t/room.map" --size 1300x860 --script "$first; sh mv $t/room-2.map $t/room.map; refresh; state" 2>/dev/null | grep -E "$lines" | tr '\n' '|'
    }
    printf 'open no\nnobody is in before nine\n' > "$t/room.map.answer"; room ""
    out=$(on "$t/room.map" --script "print" 2>&1 | head -1) || true
    check "source: one that opens nothing says why, and that is what one reads (got: $out)" 'echo "$out" | grep -q "nobody is in before nine"'
    out=$(on "$t/room.map" --script "goto lid; print" -- "flags=sings in-sight dances" 2>&1) || true
    check "source: a flag that nobody knows is passed over (got: $out)" '[ "$out" = "lid" ]'
    out=""
    for kind in new removed written busy grew shrank sideways; do
        room ""; out="$out$(then_said "goto lid" '^(feed|sel_change|legend) ' "node|lid|$kind\n")
"
    done
    check "source: each kind of change is told as that, busy is none for the log, and one not known is a plain change (got: $(echo "$out" | tr '\n' ' '))" \
        '[ "$(echo "$out" | sed "s/sel_change //; s/feed //; s/legend //")" = "1|new|1|
1|removed|1|
1|written|1|
0|busy|1|
1|grew|1|
1|shrank|1|
1|plain|" ]'
    # named without a kind, or with one the window doesn't know: another hash is a plain change, the same or none isn't lit
    named() { # HASHES, ITS MARK: a node with the first of them, that has a line more and the second then
        room "n|pot|.|file|${1% *}|1|1|pot\n"; then_said "goto pot" '^(feed|sel_change) ' "n|pot|.|file|${1#* }|1|2|pot\n${2:-}"
    }
    out="another $(named 'h1 h2') the same $(named 'h1 h1') none $(named ' ') a kind not known $(named 'h1 h1' 'node|pot|sideways\n')"
    check "source: a node named without a kind is lit and in the log if its hash is another (got: $out)" '[ "$out" = "another feed 1|sel_change plain| the same feed 0| none feed 0| a kind not known feed 1|sel_change plain|" ]'
    # what a kind means here is in the tip of its row, in place of what it means everywhere
    room ""; at=$(then_said "wait 0" '^legend_row' 'node|lid|grew\n' | sed 's/legend_row //; s/|//')
    tip_with() { room "$1"; cp "$t/room.map" "$t/room-1.map"; room "$1node|lid|grew\n"; mv "$t/room.map" "$t/room-2.map"; mv "$t/room-1.map" "$t/room.map"
        on "$t/room.map" --size 1300x860 --script "sh mv $t/room-2.map $t/room.map; refresh; move $at; wait 1; state" 2>/dev/null | sed -n 's/^tip [-0-9]* [-0-9]* \([0-9]*\) .*/\1/p'; }
    plain=$(tip_with ""); short=$(tip_with "kind|grew|up\n"); other=$(tip_with "kind|sideways|up\n")
    check "source: what a kind means here is said in its row's tip, and one not known says nothing (its width: $plain, $short, $other)" '[ -n "$short" ] && [ "$short" -lt "$plain" ] && [ "$other" = "$plain" ]'
    # a node that goes by a delta, and one that only goes out of sight
    room 'e|call|lid|box/jug|1|name\n'; : > "$t/room.map.asked"
    grep -v '	box/jug	' "$t/room.map" > "$t/room-2.map"
    out=$(on "$t/room.map" --script "goto box/jug; print; sh mv $t/room-2.map $t/room.map; refresh; print; search jug; state" 2>/dev/null | grep '^box\|^search_none' | tr '\n' '|')
    check "source: a node that a delta drops is gone, from the search too (got: $out; asked: $(grep -c "^index-delta	1$" "$t/room.map.asked"))" '[ "$out" = "box/jug|search_none|" ] && grep -q "^index-delta	1$" "$t/room.map.asked"'
    rm -f "$t/room.map.asked"
    room ""; { grep -v '	box/jug	' "$t/room.map"; printf 'drop\tbox/jug\thidden\n'; } > "$t/room-2.map"
    out=$(on "$t/room.map" --script "sh mv $t/room-2.map $t/room.map; refresh; state; search jug; state" 2>/dev/null | grep '^search_none\|^feed \|^legend ' | tr '\n' '|')
    check "source: one that only goes out of sight is gone, and is no change (got: $out)" '[ "$out" = "feed 0|search_none|feed 0|" ]'
    # its stats: they stay when an answer has none, go with a bare line, and a row's chart begins anew under another name; 60 at the most
    stats() { sed -n 's/^\(stats\|stat_history\) //p' | tr '\n' ' '; }
    room 'stat|g|heap|1|0.5\n'; cp "$t/room.map" "$t/room-0.map"
    room ""; mv "$t/room.map" "$t/room-1.map"; room 'stat|g|pile|1|0.5\n'; mv "$t/room.map" "$t/room-2.map"; room 'stat\n'; mv "$t/room.map" "$t/room-3.map"; mv "$t/room-0.map" "$t/room.map"
    out=$(on "$t/room.map" --size 1300x860 --script "set stats open; refresh; refresh; refresh; state; sh mv $t/room-1.map $t/room.map; refresh; state; sh mv $t/room-2.map $t/room.map; refresh; state; sh mv $t/room-3.map $t/room.map; refresh; state" 2>/dev/null | stats)
    check "source: stats stay when an answer has none, a row of another name begins its chart anew, and a bare line takes them away (rows and chart: $out)" '[ "$out" = "1 3 1 3 1 1 " ]'
    room 'stat|g|heap|1|0.5\n'
    out=$(on "$t/room.map" --size 1300x860 --script "$(printf 'refresh; %.0s' $(seq 1 64)) state" 2>/dev/null | stats)
    check "source: a chart has the last sixty (got: $out)" '[ "$out" = "1 60 " ]'
    # what it says
    room ""; out=$(then_said "wait 0" '^feed |^toast' 'whisper|box|a word nobody knows\nsay||in no place\nsay|not/there|elsewhere\n')
    check "source: what it says is in the log, by whatever word, in no place, or in one that isn't there (got: $out)" '[ "$out" = "toast test-source: elsewhere|feed 3|" ]'
    room ""; out=$(then_said "set language zh" '^toast' 'warn||something else\nwarn||no grammar installed for: %%.*s  (shown as text)|fakelang\n')
    sed -i.bak '/^language /d; /^stats /d' "$t/config/lopan/settings"
    check "source: of its warnings the last is a note on the map, in the window's language, with what it names put in (got: $out)" '[ "$out" = "toast 未安装以下语言的语法：fakelang  （按纯文本显示）|" ]'
    # layers of its own, one of each drawing; one that never ran can't be turned on; 32 at the most, their names no longer than 47 bytes
    out=""
    for how in tint fade scale kind mark lines; do
        room "a|.|layer:heavy|$how\na|.|layer-ran:heavy|2\na|.|layer-about:heavy|how heavy it is\na|box/cup|heavy|5\na|lid|heavy|2000000\n"
        out="$out$how $(on "$t/room.map" --size 1200x800 --script "wait 1; layer heavy; wait 1; state" 2>/dev/null | grep '^layer_range\|^kind\|^toast' | tr '\t\n' '  ')|"
    done
    check "layers: a source's own are drawn as it says, and a big number is written in full (got: $out)" '[ "$out" = "tint layer_range 5 2000000 |fade layer_range 5 2000000 |scale layer_range 5 2000000 |kind kind 5 blue kind 2000000 amber |mark |lines |" ]'
    # one value alone: nothing stands out, so its boxes are pale, a closed one that holds them, too, and the legend has it once
    out=""
    for how in tint fade scale; do
        room "a|.|layer:heavy|$how\na|.|layer-ran:heavy|2\na|.|layer-low:heavy|light\na|.|layer-high:heavy|heavy\na|box/cup|heavy|2000000\na|lid|heavy|2000000\n"
        out="$out$how $(on "$t/room.map" --size 1200x800 --script "wait 1; layer heavy; wait 1; goto lid; state; goto box; state" 2>/dev/null | grep '^layer_range\|^sel_tint' | uniq | tr '\n' ' ')|"
    done
    check "layers: one value alone is painted pale, and told once (got: $out)" '[ "$out" = "tint sel_tint 0.00 layer_range 2000000 sel_tint 0.00 layer_range 2000000 |fade sel_tint 0.00 layer_range 2000000 sel_tint 0.00 layer_range 2000000 |scale sel_tint 0.50 layer_range 2000000 sel_tint 0.50 layer_range 2000000 |" ]'
    # a kind layer on a closed box with no word of its own: every word in it is kept for its stripes,
    # also one that is two boxes down among many of another, and whose id comes before theirs; a box whose files agree has the one
    room "a|.|layer:plan|kind\na|.|layer-ran:plan|11\na|.|layer-colour:plan:create|2 green\na|.|layer-colour:plan:destroy|1 red\nn|shop|.|dir||0|0|shop\nn|shop/in|shop|dir||0|0|in\nn|shop/in/deep|shop/in|dir||0|0|deep\nn|an old one|shop/in/deep|file||1|1|old\na|an old one|plan|destroy\na|box/cup|plan|create\n$(for n in 1 2 3 4 5 6 7 8 9; do printf 'n|w%s|shop/in|file||1|1|w%s\\na|w%s|plan|create\\n' $n $n $n; done)"
    out=$(on "$t/room.map" --size 1200x800 --script "wait 1; layer plan; wait 1; goto shop; state; goto box; state" 2>/dev/null | grep '^sel_kinds' | tr '\n' '|') || true
    check "layers: a closed box keeps every word in it, one deep inside too (got: $out)" '[ "$out" = "sel_kinds destroy create|sel_kinds create|" ]'
    room 'a|.|layer:never|tint\na|lid|never|5\n'
    out=$(on "$t/room.map" --script "wait 1; layer never; state" 2>/dev/null | grep '^toast') || true
    check "layers: one that a source never ran can't be turned on (got: $out)" '[ "$out" = "toast no layer called never" ]'
    offered() { on "$t/room.map" --script "wait 1; state" 2>/dev/null | sed -n 's/^layers_offered //p'; }
    room "$(for n in $(seq 1 40); do printf 'a|.|layer:l%s|tint\\na|.|layer-ran:l%s|1\\n' "$n" "$n"; done)"; out=$(offered)
    room "$(for n in 47 48; do printf "a|.|layer:%0${n}d|tint\\\\na|.|layer-ran:%0${n}d|1\\\\n" 0 0; done)"; out="$out $(offered)"
    room 'a|.|layer-ask:heavy|kind own\na|.|layer:heavy|tint\na|.|layer-ran:heavy|1\na|lid|heavy|5\n'
    said=$(on "$t/room.map" --script "wait 1; layer heavy; wait 1; state" 2>/dev/null | grep '^layers_offered\|^kind\|^layer_range' | tr '\n' ' ')
    check "layers: one that is here and can be asked for as well is one row, and shown (got: $said)" '[ "$said" = "layers_offered 1 layer_range 5 " ]'
    check "layers: 32 of a source at the most, and none with a name of more than 47 bytes (got: $out)" '[ "$out" = "32 1" ]'
    # a node that is only shown another way keeps its text, if its hash is the same and it has one; else it is asked for again
    asked=""
    for hashes in "h1 h1" "h1 h2" " "; do
        room "n|pot|.|file|${hashes% *}|1|1|pot\nt|pot|one\n"
        mv "$t/room.map" "$t/room-1.map"
        room "n|pot|.|file|${hashes#* }|1|1|pot\na|pot|heavy|5\nt|pot|one\nnode|pot|shown\n"
        mv "$t/room.map" "$t/room-2.map"; mv "$t/room-1.map" "$t/room.map"; : > "$t/room.map.asked"
        on "$t/room.map" --size 1300x860 --script "goto pot; wait 1; sh mv $t/room-2.map $t/room.map; refresh; wait 1; state" > /dev/null 2>&1 || true
        asked="$asked$(grep '^files' "$t/room.map.asked" | tr '|' '\n' | grep -c 'pot') "
        rm -f "$t/room.map.asked"
    done
    check "source: the text of a node only shown another way is kept if its hash is the same, and asked for again if not, or if it has none (asked: $asked)" '[ "$asked" = "1 2 2 " ]'
    # the words it has for a node: as long as they may be, and longer
    room "$(printf 'a|lid|copy:%s|fits\\na|lid|copy:%s|too long\\na|lid|what|%s\\n' 123456789012345678901234 1234567890123456789012345 12345678901234567890123456789012345678901)"
    out=$(on "$t/room.map" --size 1300x860 --script "goto lid; rclick 650 430; menu Copy 123456789012345678901234; copied; state; rclick 650 430; menu Copy 1234567890123456789012345" 2>&1 | grep '^fits\|^info_meta\|no such row' | cut -c1-60 | tr '\n' '|') || true
    check "source: a word of 24 bytes can be copied by, one of 25 not; what a node is has 40 (got: $out)" 'echo "$out" | grep -q "fits|info_meta 1234567890123456789012345678901234567890  · " && echo "$out" | grep -q "no such row in the menu"'
    # a field more at the end of its lines, as a later lopan may know: passed over
    room 'n|new|.|file||1|1|new|more\ne|call|new|lid|1|name|more\nstat|g|heap|1|0.5|lid|a tip|more\nt|new|its text\\n|||\n'
    out=$(on "$t/room.map" --size 1300x860 --script "set stats open; refresh; search new; key enter; print; state" 2>/dev/null | grep '^new$\|^info_count\|^stats ' | tr '\n' '|')
    check "source: a field more at a line's end is passed over (got: $out)" '[ "$out" = "new|info_count depends on  1 box|stats 1|" ]'
    sed -i.bak '/^stats /d' "$t/config/lopan/settings"
    # paused: it says nothing, whatever there is; and says it when one goes on
    room ""; cp "$t/room.map" "$t/room-1.map"; room 'n|new|.|file||1|1|new\nsay|lid|psst\n'; mv "$t/room.map" "$t/room-2.map"; mv "$t/room-1.map" "$t/room.map"
    out=$(on "$t/room.map" --size 1300x860 --script "key space; sh mv $t/room-2.map $t/room.map; refresh; state; goto new; print; key space; refresh; wait 1; state; goto new; print" -- flags=in-sight 2>/dev/null | grep '^feed \|^toast test\|^new$' | tr '\n' '|')
    check "source: nothing is said in a pause, and all of it after (got: $out)" '[ "$out" = "feed 0|toast test-source: psst|feed 2|new|" ]'
    # what is chosen is told with the grain; a source that says no to it is opened again at its own root, and what it doesn't know of it is no matter
    room ""; : > "$t/room.map.asked"
    out=$(on "$t/room.map" --script "goto box/cup; type g; type 2; wait 1; print" -- grains=near,far flags=lit 2>/dev/null)
    check "grain: what is chosen goes with it, and stays chosen where it is still there (got: $out; asked: $(grep '^grain' "$t/room.map.asked"))" '[ "$out" = "box/cup" ] && grep -q "^grain	far	box/cup$" "$t/room.map.asked"'
    : > "$t/room.map.asked"; printf 'grain no\nnot now\n' > "$t/room.map.answer"
    on "$t/room.map" --script "type g; type 2; wait 1" -- grains=near,far > /dev/null 2>&1 || true
    check "grain: refused, the same place is opened again at that grain (asked: $(grep '^open' "$t/room.map.asked" | sed "s#$t/##" | tr '\n' '|'))" '[ "$(grep "^open" "$t/room.map.asked" | sed "s#$t/##" | tr "\n" "|")" = "open	room.map		grains=near,far|open	room.map	far	grains=near,far|" ]'
    # its texts and pages: the changes of a text, a page more with a delta, tabs of one name, and what an edit made is selected
    room 't|lid|a new line\\nand an old one\\n||1\\t1\\t0\\tas it was\\\\n\\n\n'
    out=$(on "$t/room.map" --size 1300x860 --script "goto lid; wait 1; state" 2>/dev/null | grep '^hunks\|^old ' | tr '\n' '|')
    check "source: what changed in a text is marked beside it (got: $out)" 'echo "$out" | grep -q "^hunks 1|old [1-9]"'
    at=$(on "$t/room.map" --size 1300x860 --script "goto lid; wait 1; state" 2>/dev/null | sed -n 's/^gutter //p')
    out=$(on "$t/room.map" --size 1300x860 --script "goto lid; wait 1; move $at; state" 2>/dev/null | grep '^hover_diff')
    check "app: its mark, under the pointer, opens the old lines (the mark at: $at)" '[ "$out" = "hover_diff 1" ]'
    room 'a|lid|pages|2\n'; cp "$t/room.map" "$t/room-1.map"; room 'a|lid|pages|3\n'; mv "$t/room.map" "$t/room-2.map"; mv "$t/room-1.map" "$t/room.map"
    out=$(on "$t/room.map" --size 1300x860 --script "goto lid; unfold; wait 1; state; sh mv $t/room-2.map $t/room.map; refresh; wait 1; state" 2>/dev/null | grep '^pager ' | tr '\n' '|')
    check "source: a page that comes with a delta is one more to turn to (got: $out)" '[ "$out" = "pager 2 1|pager 3 1|" ]'
    room 'a|lid|tabs|log\\t1\\nlog\\t2\\n\\t1\\nyaml\\t1\\n%s\\t1\n' "$(printf '%0121d' 0)"
    out=$(on "$t/room.map" --size 1300x860 --script "goto lid; type o; wait 1; state" 2>/dev/null | sed -n 's/^editor_tab [01] //p' | tr '\n' '|')
    check "tabs: the second of one name, one without and one with too long a name are left out (got: $out)" '[ "$out" = "1 log|1 yaml|" ]'
    room ""; { cat "$t/room.map"; printf 't\tlid\tread this\t\t\t2\n'; } > "$t/room-2.map"; : > "$t/room.map.asked"
    out=$(on "$t/room.map" --script "refresh; sh mv $t/room-2.map $t/room.map; refresh; state" 2>/dev/null | grep '^feed ')
    check "source: only what is read changed, and nothing is open: nothing is asked for (got: $out; asked: $(cut -f1 "$t/room.map.asked" | tr '\n' ' '))" '[ "$out" = "feed 0" ] && [ "$(grep -c "^index-delta" "$t/room.map.asked")" = 1 ] && [ "$(grep -c "^files" "$t/room.map.asked")" = 1 ]'
    room 'a|lid|pages|1\nt|lid|word\\n|1\\t1\\t4\\t\\tk\\tnote\\t\\te1\\n||1\n'; printf 'edit ok\n1\twrite\\te1\\t\\tword\tdone\tbox/jug' > "$t/room.map.answer"; : > "$t/room.map.asked"
    out=$(on "$t/room.map" --size 1300x860 --script "goto lid; unfold; wait 1; type e; type new; key enter; wait 1; print" 2>/dev/null)
    check "source: what it says that an edit made is selected (got: $out; asked: $(grep '^edit' "$t/room.map.asked"))" '[ "$out" = "box/jug" ] && grep -q "^edit	write	e1		new$" "$t/room.map.asked"'
    rm -f "$t/room.map.asked"
    # the inbox: another program tells the map something, or asks it to show a place
    "$lopan" tell "$m" --from tester --at web/lib/util.js "util has a new helper"
    check "inbox: tell writes a line" 'grep -q "^say	[0-9]*	tester	web/lib/util.js	util has a new helper$" "$XDG_STATE_HOME"/lopan/inbox/*'
    # from a folder of what is open: its places are told as the open map names them; one that isn't in it is left as written
    for place in lib/util.js lib/util.js:2 ./lib/util.js#clamp lib . web/lib/util.js "no such"; do
        "$lopan" tell "$m/web" --from folder --at "$place" "x"
    done
    "$lopan" tell "$m/web" --from folder --focus "lib/util.js:2"
    out=$(cat "$XDG_STATE_HOME"/lopan/inbox/* | awk -F'\t' '$3 == "folder" { print $4 }' | tr '\n' '|')
    check "inbox: a place told from a folder of the project is the one meant (got: $out)" '[ "$out" = "web/lib/util.js|web/lib/util.js:2|web/lib/util.js#clamp|web/lib|web|web/lib/util.js|no such|web/lib/util.js:2|" ]'
    out=$("$app" "$m" --script "sh \"$lopan\" tell \"$m\" --from tester --focus web/lib/util.js#clamp; refresh; print" 2>&1 | tail -1) || true
    check "inbox: a focus moves the map (got: $out)" '[ "$out" = "web/lib/util.js#clamp" ]'
    out=$("$app" "$m" --script "goto web/main.js#main; sh \"$lopan\" tell \"$m\" --from tester --focus web/lib/util.js:2; refresh; print" 2>&1 | tail -1) || true
    check "inbox: path:line is the place over that line (got: $out)" 'echo "$out" | grep -q "^web/lib/util.js#"'
    out=$("$app" "$m" --script "set agents show; goto web/main.js#main; sh \"$lopan\" tell \"$m\" --from tester --focus web/lib/util.js#clamp; refresh; print; set agents" 2>&1 | tail -1) || true
    check "inbox: not when the settings say agents only show (got: $out)" '[ "$out" = "web/main.js#main" ]'
    # an inbox grown past its size is cut: what was said before the window opened stays unsaid
    old=$t/oldinbox; mkdir -p "$old"
    echo 'int main(void) { return 0; }' > "$old/a.c"; echo 'int zed(void) { return 0; }' > "$old/z.c"
    "$app" "$old" --script "fit" > /dev/null 2>&1 || true
    inbox=$(ls "$XDG_STATE_HOME"/lopan/inbox/oldinbox-*)
    awk 'BEGIN { for (i = 0; i < 11000; i++) printf "say\t1\tolder\t\t%d %090d\n", i, 0; printf "focus\t1\tolder\tz.c\t\n" }' > "$inbox"
    out=$("$app" "$old" --script "goto a.c#main; sh \"$lopan\" tell \"$old\" --from tester new; refresh; print; state" 2>/dev/null) || true
    check "inbox: cut as it grows, it says nothing old again (got: $(echo "$out" | head -1), log: $(echo "$out" | sed -n 's/^feed //p'))" '[ "$(echo "$out" | head -1)" = "a.c#main" ] && [ "$(echo "$out" | sed -n "s/^feed //p")" = 1 ] && [ "$(wc -c < "$inbox")" -lt 1000000 ]'
    # many who write while it is cut: each message is there after
    awk 'BEGIN { for (i = 0; i < 9500; i++) printf "say\t1\tolder\t\t%d %090d\n", i, 0 }' > "$inbox"
    long=$(printf '%0900d' 0)
    seq 200 | xargs -P 32 -I %% "$lopan" tell "$old" --from crowd "%% $long"
    got=$(grep -c "	crowd	" "$inbox") || true
    check "inbox: nothing said while it is cut is lost (got: $got of 200)" '[ "$got" = 200 ] && head -1 "$inbox" | grep -q "^cut	"'
    # where no lock is to be had (a folder is in its place) all is written, and the cut comes later, but it comes
    lock=$XDG_STATE_HOME/lopan/inbox.lock; rm -f "$lock"; mkdir "$lock"
    sizes=
    for lines in 20000 40000; do
        awk -v n=$lines 'BEGIN { for (i = 0; i < n; i++) printf "say\t1\tolder\t\t%d %090d\n", i, 0 }' > "$inbox"
        "$lopan" tell "$old" --from lockless "there"
        sizes="$sizes$(grep -c "	lockless	" "$inbox") $(grep -c "^cut	" "$inbox")|" || true
    done
    rmdir "$lock"
    check "inbox: without a lock it is written, and cut only when it is far too big (got: $sizes)" '[ "$sizes" = "1 0|1 1|" ]'
    rm -f "$t/config/lopan/settings"
    # lopan-agent: the map as MCP tools, and an agent's events to the inbox
    agent=$(dirname "$lopan")/lopan-agent
    if [ -x "$agent" ]; then
        answers=$(cd "$m" && printf '%s\n' \
            '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"claude-code","version":"1"}}}' \
            '{"jsonrpc":"2.0","method":"notifications/initialized"}' \
            '{"jsonrpc":"2.0","id":2,"method":"tools/list"}' \
            '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"find","arguments":{"query":"clamp"}}}' \
            '{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"describe","arguments":{"place":"web/lib/util.js#clamp"}}}' \
            '{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"say","arguments":{"text":"tidying clamp","place":"web/lib/util.js"}}}' \
            '{"jsonrpc":"2.0","id":6,"method":"server/discover"}' | "$agent" mcp)
        check "agent: one answer a request, none to a notification" '[ "$(echo "$answers" | wc -l)" = 6 ]'
        check "agent: the handshake gives the client its version" 'echo "$answers" | grep -q "\"id\":1,\"result\":{\"protocolVersion\":\"2025-06-18\""'
        check "agent: the tools" 'echo "$answers" | grep "\"id\":2," | grep -q "\"name\":\"describe\""'
        check "agent: find finds" 'echo "$answers" | grep "\"id\":3," | grep -q "clamp  web/lib/util.js:"'
        check "agent: describe says what uses it" 'echo "$answers" | grep "\"id\":4," | grep -q "used by"'
        # a name with more than one definition to choose from is matched by guess: describe says so, as the window dots it
        gp=$t/guessp; cp -r "$here/golden/project" "$gp"
        told=$(cd "$gp" && printf '%s\n' \
            '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"claude-code","version":"1"}}}' \
            '{"jsonrpc":"2.0","method":"notifications/initialized"}' \
            '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"describe","arguments":{"place":"c/main.c#area"}}}' \
            '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"describe","arguments":{"place":"c/u.c#twice"}}}' | "$agent" mcp)
        check "agent: describe counts the guesses among what a place depends on (got: $(echo "$told" | grep '"id":2,' | cut -c60-260))" \
            'echo "$told" | grep "\"id\":2," | grep -q "depends on (1, 1 of them a guess)"'
        check "agent: describe marks the guess" 'echo "$told" | grep "\"id\":2," | grep -q "twice  c/u.c:3  (a guess: matched by name"'
        check "agent: and from the other end too" 'echo "$told" | grep "\"id\":3," | grep -q "area  c/main.c:2  (a guess: matched by name"'
        none=$(cd "$gp" && printf '%s\n' \
            '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"claude-code","version":"1"}}}' \
            '{"jsonrpc":"2.0","method":"notifications/initialized"}' \
            '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"find","arguments":{"query":"zzzq"}}}' \
            '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"describe","arguments":{"place":"c/main.c#area"}}}' | "$agent" mcp)
        check "agent: find that finds nothing says where it looked, and in what (got: $(echo "$none" | grep '"id":2,' | cut -c60-200))" \
            'echo "$none" | grep "\"id\":2," | grep -q "Nothing called zzzq in guessp. Only names are searched, not the text in files."'
        check "agent: describe says none found, and what it can miss" 'echo "$none" | grep "\"id\":3," | grep -q "used by (none found: names are matched, so a use through a macro or a string isn.t seen)"'
        said=$(python3 "$here/agent-namesakes.py" "$agent" "$t/namesakes" 2>&1) || true
        check "agent: mentions of a name with several definitions are told, and not as nothing (wrong: $said)" '[ -z "$said" ]'
        check "agent: say writes the inbox, as claude" 'grep -q "^say	[0-9]*	claude	web/lib/util.js	tidying clamp$" "$XDG_STATE_HOME"/lopan/inbox/*'
        check "agent: an unknown method is refused (a client then uses the handshake)" 'echo "$answers" | grep "\"id\":6," | grep -q "\"code\":-32601"'
        echo "{\"hook_event_name\":\"Stop\",\"cwd\":\"$m/web\",\"last_assistant_message\":\"done with clamp\"}" | "$agent" hook --from claude
        check "agent: a hook brings the reply, from a directory inside the project" 'grep -q "^say	[0-9]*	claude		done with clamp$" "$XDG_STATE_HOME"/lopan/inbox/*'
        echo "{\"hook_event_name\":\"PostToolUse\",\"cwd\":\"$m\",\"tool_name\":\"Read\",\"tool_input\":{\"file_path\":\"$m/web/lib/util.js\",\"offset\":3}}" | "$agent" hook --from claude
        check "agent: a tool it runs becomes a line of what it is doing" 'grep -q "^act	[0-9]*	claude	web/lib/util.js:3	reading util.js$" "$XDG_STATE_HOME"/lopan/inbox/*'
        ctx=$(echo "{\"hook_event_name\":\"UserPromptSubmit\",\"cwd\":\"$m\",\"prompt\":\"hi\"}" | "$agent" hook --from claude)
        check "agent: with a prompt, it is asked to narrate on the map" 'echo "$ctx" | grep -q "say tool"'
        # which of its sessions each message is of: also from a server that has lived through a /clear
        said=$(python3 "$here/agent-session.py" "$agent" "$m" 2>&1) || true
        check "agent: each message says which session it is of, after /clear too ($said)" '[ -z "$said" ]'
        said=$(python3 "$here/agent-inside.py" "$agent" "$t/insides" 2>&1) || true
        check "agent: inside tells the largest first, is short, and says what is missing ($said)" '[ -z "$said" ]'
        said=$(python3 "$here/agent-changes.py" "$agent" "$t/changes" 2>&1) || true
        check "agent: what changed since it last asked, the innermost places only, each told once ($said)" '[ -z "$said" ]'
        said=$(python3 "$here/agent-calls.py" "$agent" "$t/calls" 2>&1) || true
        check "agent: callers over several levels, the way between two places, what nobody uses, plain names ($said)" '[ -z "$said" ]'
        # what is written to one of two sessions reaches it alone, when it rests, and its answer comes back
        said=$(python3 -I "$here/agent-chat.py" "$agent" "$lopan" 2>&1) && rc=0 || rc=$?
        check "agent: a message to one of two open sessions, there and back ($(echo "$said" | grep -v '^ok'))" '[ "$rc" = 0 ]'
        "$lopan" tell "$m" --from tests --session run-3 "from a shell"
        check "tell: a session may be named" 'grep -q "^say	[0-9]* run-3	tests		from a shell$" "$XDG_STATE_HOME"/lopan/inbox/*'
        fh="$t/agent-home"; mkdir -p "$fh/.claude"
        echo '{"theme":"dark","hooks":{"Stop":[{"hooks":[{"type":"command","command":"mine"}]}]}}' > "$fh/.claude/settings.json"
        printf '#!/bin/sh\nexit 1\n' > "$t/fake-claude"; chmod +x "$t/fake-claude"
        HOME="$fh" LOPAN_AGENT_CLAUDE="$t/fake-claude" COPILOT_HOME= CLAUDE_CONFIG_DIR= "$agent" setup claude >/dev/null
        HOME="$fh" LOPAN_AGENT_CLAUDE="$t/fake-claude" COPILOT_HOME= CLAUDE_CONFIG_DIR= "$agent" setup claude >/dev/null
        check "agent: setup adds its hooks once, keeping yours" '[ "$(grep -c "lopan-agent hook" "$fh/.claude/settings.json")" = 5 ] && grep -q "\"mine\"" "$fh/.claude/settings.json" && grep -q "\"theme\": \"dark\"" "$fh/.claude/settings.json"'
        # what lopan 0.10 set up came after some tools alone: setup, run again, widens it
        fn="$t/agent-narrow"; mkdir -p "$fn/.claude"
        echo "{\"hooks\":{\"PostToolUse\":[{\"matcher\":\"Read|Grep|Glob|Bash|Task|Agent|WebFetch|WebSearch\",\"hooks\":[{\"type\":\"command\",\"command\":\"$agent hook --from claude\"}]},{\"matcher\":\"Read\",\"hooks\":[{\"type\":\"command\",\"command\":\"mine\"}]}]}}" > "$fn/.claude/settings.json"
        HOME="$fn" LOPAN_AGENT_CLAUDE="$t/fake-claude" COPILOT_HOME= CLAUDE_CONFIG_DIR= "$agent" setup claude > /dev/null
        check "agent: setup again widens its older hook, and leaves yours" '[ "$(grep -c "lopan-agent hook" "$fn/.claude/settings.json")" = 5 ] && ! grep -q "Read|Grep" "$fn/.claude/settings.json" && grep -q "\"mine\"" "$fn/.claude/settings.json"'
        HOME="$fh" COPILOT_HOME= "$agent" setup copilot >/dev/null
        check "agent: setup for copilot, in the home directory only" '[ -f "$fh/.copilot/hooks/lopan.json" ] && grep -q "\"lopan\"" "$fh/.copilot/mcp-config.json"'
        HOME="$fh" LOPAN_AGENT_CLAUDE="$t/fake-claude" CLAUDE_CONFIG_DIR= "$agent" remove claude >/dev/null
        HOME="$fh" COPILOT_HOME= "$agent" remove copilot >/dev/null
        check "agent: remove takes back only what setup added" '! grep -q lopan "$fh/.claude/settings.json" && grep -q "\"mine\"" "$fh/.claude/settings.json" && [ ! -f "$fh/.copilot/hooks/lopan.json" ] && grep -q "\"theme\":\"dark\"" "$fh/.claude/settings.json.before-lopan"'
        # hooks of the user's own that have the name in them: one that logs to such a file, one in the same entry as ours
        fo="$t/agent-own"; mkdir -p "$fo/.claude"
        agent_for() { HOME="$1" LOPAN_AGENT_CLAUDE="$t/fake-claude" COPILOT_HOME= CLAUDE_CONFIG_DIR= "$agent" "$2" claude; }
        echo '{"hooks":{"Stop":[{"hooks":[{"type":"command","command":"date >> ~/lopan-agent.log"}]}]}}' > "$fo/.claude/settings.json"
        agent_for "$fo" setup > /dev/null
        check "agent: a hook of yours with lopan-agent in it is not taken for lopan's" '[ "$(grep -c "lopan-agent hook" "$fo/.claude/settings.json")" = 5 ]'
        sed -i 's/"command": "[^"]*lopan-agent hook --from claude"/"command": "own-notify" }, { &/' "$fo/.claude/settings.json"
        agent_for "$fo" remove > /dev/null
        check "agent: remove leaves your hooks, in an entry shared with lopan's too" '[ "$(grep -c own-notify "$fo/.claude/settings.json")" = 5 ] && grep -q "lopan-agent.log" "$fo/.claude/settings.json" && ! grep -q "lopan-agent hook" "$fo/.claude/settings.json"'
        # two commands of yours in a row, the first and the last word quoted: no path of ours has a bare quote in it
        python3 - > "$fo/.claude/settings.json" <<'X'
import json
yours = ["'/a/x' && '/b/lopan-agent'", '"/a/x" && "/b/lopan-agent"', "'/a/x' '/b/lopan-agent'", "'/b/lopan-agent\""]
print(json.dumps({"hooks": {"Stop": [{"hooks": [{"type": "command", "command": c + " hook --from claude"} for c in yours]}]}}))
X
        agent_for "$fo" remove > /dev/null
        check "agent: remove leaves a command of yours that begins and ends in a quote" '[ "$(grep -o "/b/lopan-agent" "$fo/.claude/settings.json" | wc -l)" = 4 ]'
        # settings only you may read, linked into place: so is the copy setup keeps of them
        fp="$t/agent-private"; mkdir -p "$fp/.claude" "$fp/dotfiles"
        echo '{"env":{"TOKEN":"made-up"}}' > "$fp/dotfiles/settings.json"; chmod 600 "$fp/dotfiles/settings.json"
        ln -s "$fp/dotfiles/settings.json" "$fp/.claude/settings.json"
        agent_for "$fp" setup > /dev/null
        modes=$(cd "$fp" && ls -l dotfiles/settings.json .claude/settings.json.before-lopan | cut -c1-10 | tr '\n' ' ')
        check "agent: the copy of private settings is as private (got: $modes)" '[ "$modes" = "-rw------- -rw------- " ] && grep -q made-up "$fp/.claude/settings.json.before-lopan"'
        # what setup can't do it says, touches nothing, and doesn't call done
        fw="$t/agent-wrong"; mkdir -p "$fw/.claude"
        refused() { # the settings are left as they were, with no "Done" and an exit that says so
            cp -p "$fw/.claude/settings.json" "$fw/was"
            said=$(agent_for "$fw" setup 2>&1) && return 1
            cmp -s "$fw/was" "$fw/.claude/settings.json" && ! echo "$said" | grep -q "^Done\|as it was before lopan"
        }
        for hooks in 'null' '"x"' '[]' '{"Stop":{}}'; do
            echo "{\"hooks\":$hooks}" > "$fw/.claude/settings.json"
            check "agent: setup leaves hooks it can't make sense of alone, and says so: $hooks" 'refused'
        done
        rm -f "$fw/.claude/settings.json.before-lopan"
        echo '{"theme":"dark"}' > "$fw/.claude/settings.json"; chmod 400 "$fw/.claude/settings.json"
        check "agent: setup leaves a read-only settings file alone, and says so" 'refused && [ ! -e "$fw/.claude/settings.json.before-lopan" ]'
        # a hook of lopan's that was moved to another event by hand goes too
        fm="$t/agent-moved"; mkdir -p "$fm/.claude"
        echo '{"hooks":{"PreToolUse":[{"hooks":[{"type":"command","command":"lopan-agent hook --from claude"}]}],"Stop":[]}}' > "$fm/.claude/settings.json"
        agent_for "$fm" remove > /dev/null
        check "agent: remove finds its hooks under any event" '! grep -q "lopan-agent" "$fm/.claude/settings.json" && grep -q "\"Stop\": \[\]" "$fm/.claude/settings.json"'
        # lopan-agent in a folder with an odd name: what setup writes still runs it, and it alone
        fq="$t/agent-odd"; odd="$fq/a b;touch oops'\"c"; mkdir -p "$fq/.claude" "$odd"
        cp "$agent" "$odd/lopan-agent"
        printf '#!/bin/sh\n[ "$2" = add ] && printf "%%s\\n" "$@" > "%s/claude-args"\n[ "$2" != get ]\n' "$fq" > "$fq/claude"; chmod +x "$fq/claude"
        # (no lopan-agent on the PATH: setup then writes where this one is)
        odd_agent() { PATH="$fq" HOME="$fq" LOPAN_AGENT_CLAUDE="$fq/claude" COPILOT_HOME= CLAUDE_CONFIG_DIR= "$odd/lopan-agent" "$@"; }
        (cd "$fq" && odd_agent setup claude && odd_agent setup copilot) > /dev/null 2>&1 || true
        check "agent: from an odd folder, claude is given the whole path" 'grep -qxF "$odd/lopan-agent" "$fq/claude-args"'
        python3 - "$fq" > "$t/odd-commands" 2>/dev/null <<'X' || true
import json, sys
claude = json.load(open(sys.argv[1] + "/.claude/settings.json"))
copilot = json.load(open(sys.argv[1] + "/.copilot/hooks/lopan.json"))
print(claude["hooks"]["Stop"][0]["hooks"][0]["command"])
print(copilot["hooks"]["subagentStop"][0]["command"])
X
        while IFS= read -r command; do
            echo "{\"hook_event_name\":\"Stop\",\"cwd\":\"$m\",\"last_assistant_message\":\"odd but well\"}" | (cd "$fq" && sh -c "$command") || true
        done < "$t/odd-commands"
        check "agent: and the hooks run it" '[ "$(cat "$XDG_STATE_HOME"/lopan/inbox/* | grep -c "odd but well")" = 2 ] && [ -z "$(find "$fq" -name "oops*" -maxdepth 1)" ]'
        (cd "$fq" && odd_agent remove claude) > /dev/null 2>&1 || true
        check "agent: and remove finds them" '[ -f "$fq/.claude/settings.json" ] && ! grep -q "lopan-agent" "$fq/.claude/settings.json"'
        # a hook setup wrote before, for a lopan-agent that is elsewhere now: set right, not doubled
        echo '{"hooks":{"Stop":[{"hooks":[{"type":"command","command":"/old place/lopan-agent hook --from claude"}]}]}}' > "$fo/.claude/settings.json"
        agent_for "$fo" setup > /dev/null
        check "agent: setup again sets the path of its hooks right" '! grep -q "old place" "$fo/.claude/settings.json" && [ "$(grep -c "hook --from claude" "$fo/.claude/settings.json")" = 5 ]'
        # an agent at work in a folder of the project names places from there; the map, from its root
        call() { printf '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"%s","arguments":{"place":"%s","%s":"%s"}}}\n' "$1" "$2" "$3" "$4"; }
        (cd "$m/web" && { call show lib/util.js#clamp why sub-show; call say lib/util.js:2 text sub-say; call say . text sub-root; } | "$agent" mcp) > /dev/null
        echo "{\"hook_event_name\":\"PostToolUse\",\"cwd\":\"$m/web\",\"tool_name\":\"Read\",\"tool_input\":{\"file_path\":\"$m/web/lib/util.js\"}}" | "$agent" hook --from sub-hook
        echo "{\"hook_event_name\":\"PostToolUse\",\"cwd\":\"$m/web\",\"tool_name\":\"Grep\",\"tool_input\":{\"pattern\":\"x\",\"path\":\"lib\"}}" | "$agent" hook --from sub-grep
        places=$(cat "$XDG_STATE_HOME"/lopan/inbox/* | grep "sub-" | cut -f4 | tr '\n' ' ')
        check "agent: started in a folder of the project, it points at the right places (got: $places)" '[ "$places" = "web/lib/util.js#clamp web/lib/util.js:2 web web/lib/util.js web/lib " ]'
        # text is never cut inside a character, and an answer is always UTF-8, whatever a file is called
        long=$(printf 'x'; for k in 1 2 3 4 5 6 7 8 9 10; do printf '漢字漢字'; done)
        echo "{\"hook_event_name\":\"PostToolUse\",\"cwd\":\"$m\",\"tool_name\":\"Grep\",\"tool_input\":{\"pattern\":\"$long\"}}" | "$agent" hook --from cutter
        check "agent: a long pattern is cut where a character ends" 'grep -ah "	cutter	" "$XDG_STATE_HOME"/lopan/inbox/* > "$t/cut-line" && iconv -f UTF-8 -t UTF-8 "$t/cut-line" > /dev/null 2>&1'
        lt="$t/latin"; mkdir -p "$lt"
        if (echo 'int e;' > "$lt/$(printf 'caf\351.c')") 2> /dev/null; then
            printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"inside","arguments":{}}}' | "$agent" mcp "$lt" > "$t/latin-answer"
            check "agent: an answer is UTF-8 even when a file's name is not" 'grep -aq "caf" "$t/latin-answer" && iconv -f UTF-8 -t UTF-8 "$t/latin-answer" > /dev/null 2>&1'
        else
            skip "agent: a file whose name is not UTF-8 (this system's disk takes no such name)"
        fi
        mkdir -p "$t/not-open"
        echo "{\"hook_event_name\":\"Stop\",\"cwd\":\"$t/not-open\",\"last_assistant_message\":\"x\"}" | "$agent" hook
        check "agent: where lopan is not open, a hook leaves nothing at all" '! ls "$XDG_STATE_HOME"/lopan/inbox/ | grep -q not-open'
        check "agent: a hook says nothing and never fails" '[ -z "$(echo garbage | "$agent" hook)" ] && echo "{}" | "$agent" hook'
    fi
    # [ and ]: back and forward through what was looked at
    out=$(on "$post" --script "goto front/desk; goto back/sort; goto front; type [; print; type [; print; type ]; print" 2>&1 | tr '\n' ' ') || true
    check "app: [ and ] walk the places looked at (got: $out)" '[ "$out" = "back/sort front/desk back/sort " ]'
    # g opens a picker: straight to blocks, and straight back
    out=$("$app" "$m" --script "type g; type b; goto web/main.js#main.@if_statement; print; type g; type d; goto web/main.js#main; print" 2>&1) || true
    check "app: the grain is picked, not cycled through (got: $out)" '[ "$(echo "$out" | sed -n 1p)" = "web/main.js#main.@if_statement" ] && [ "$(echo "$out" | sed -n 2p)" = "web/main.js#main" ]'
    # and [ goes back over it: the map is cut as it was, and forward again
    out=$("$app" "$m" --script "goto web/main.js#main; type g; type b; goto web/main.js#main.@if_statement; type [; type [; state; print; type ]; type ]; state; print" 2>/dev/null | grep -v '^toast nothing' | sed -n 's/^toast detail: //p; /^web/p; s/^history //p' | tr '\n' '|') || true
    check "app: [ goes back over another grain, and ] on again (got: $out)" '[ "$out" = "def|4 1|web/main.js#main|block|4 3|web/main.js#main.@if_statement|" ]'
    # following: a change on disk is gone to without being asked
    out=$("$app" "$m" --script "type f; sh printf '\nfunction followed() { return 2 }\n' >> $m/web/main.js; refresh; print" 2>&1) || true
    check "app: follow goes to what changed (got: $out)" '[ "$out" = "web/main.js#followed" ]'
    # a frontend that stays running answers batch after batch
    out=$("$app" "$m" --script "sh printf '\nlateOne :: Int\nlateOne = 1\n' >> $m/hs/Main.hs; refresh; sh printf '\nlateTwo :: Int\nlateTwo = 2\n' >> $m/hs/Main.hs; refresh; goto hs/Main.hs#lateOne; goto hs/Main.hs#lateTwo; print" 2>&1) || true
    check "app: two changes in a row to a Haskell file (got: $out)" '[ "$out" = "hs/Main.hs#lateTwo" ]'
    # what can't be opened from the start screen is said there: the picture is another one after it (the two before are one)
    for place in "$t/not-there" "$here/run.sh"; do
        "$app" "$m" --size 1000x700 --script "close; shot $t/start1.png; shot $t/start2.png; open $place; shot $t/start3.png" > /dev/null 2> "$t/start-said" || true
        check "app: the start screen says what could not be opened ($(basename "$place"): $(cat "$t/start-said"))" 'cmp -s "$t/start1.png" "$t/start2.png" && [ -s "$t/start3.png" ] && ! cmp -s "$t/start1.png" "$t/start3.png" && grep -q "^lopan: not a directory" "$t/start-said"'
    done
    # the level editor: rename, remove, new file, undo; all through the view
    ae=$t/appedit
    cp -r "$ed" "$ae"
    before=$(cd "$ae" && find . -type f | sort | xargs md5sum)
    out=$("$app" "$ae" --script "goto web/lib/util.js#clamp; key f2; type X; key enter; print" 2>&1) || true
    check "app: rename from the window (got: $out)" '[ "$out" = "web/lib/util.js#clampX" ] && grep -q "clampX(5" "$ae/web/main.js"'
    "$app" "$ae" --script "goto web/lib/util.js#LIMIT; key delete; goto web; type n; type fresh.js; key enter" > /dev/null 2>&1 || true
    check "app: remove and new file from the window" '! grep -q "const LIMIT" "$ae/web/lib/util.js" && [ -f "$ae/web/fresh.js" ]'
    # a rename leaves the renamed thing where it was on the map
    rn=$t/rename
    cp -r "$ed" "$rn" && mkdir "$rn/.lopan"
    "$app" "$rn" --script "fit" > /dev/null 2>&1 || true
    was=$(grep -P "^b\tweb/lib/util.js#clamp\t" "$rn/.lopan/layout" | cut -f3-6)
    "$app" "$rn" --script "goto web/lib/util.js#clamp; key f2; key backspace; key backspace; key backspace; key backspace; key backspace; type limit; key enter" > /dev/null 2>&1 || true
    now=$(grep -P "^b\tweb/lib/util.js#limit\t" "$rn/.lopan/layout" | cut -f3-6)
    check "app: a renamed function keeps its place ($was -> $now)" '[ -n "$was" ] && [ "$was" = "$now" ]'
    # a file watch that tells late, or here never, as a Mac's does: a script's refresh looks for itself (tests/mac/like.c)
    like=""
    if [ "$(uname)" = Linux ] && ${CC:-cc} -shared -fPIC -o "$t/like.so" "$here/mac/like.c" -ldl 2>/dev/null; then like=$t/like.so; fi
    as_mac() { LD_PRELOAD="$like" ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}verify_asan_link_order=0" "$@"; }
    if [ -n "$like" ]; then
        slow="$t/late-watch"; mkdir -p "$slow"; echo 'int one(void) { return 1; }' > "$slow/a.c"; echo 'int followed(void) { return 2; }' > "$t/late-more"
        out=$(LATE_WATCH=1000000 as_mac "$app" "$slow" --script "goto a.c#one; refresh; sh cat $t/late-more >> $slow/a.c; refresh; goto a.c#followed; print; goto a.c#one; sh \"$lopan\" tell $slow --from tester --focus a.c#followed; refresh; print" 2>/dev/null | tr '\n' '|') || true
        check "app: a refresh sees a change, and a message, that the watch has not told (got: $out)" '[ "$out" = "a.c#followed|a.c#followed|" ]'
    fi
    # one of a set refused, and what was done before it can't be taken back (a folder stands where its text is written
    # first): the undo of that part is kept, and gives the text back once it can
    if [ "$(id -u)" != 0 ] && [ -x "$(dirname "$lopan")/lopan-one" ]; then
        half="$t/half-set"; mkdir -p "$half/a" "$half/z"; echo first > "$half/a/one.txt"; echo keep > "$half/a/two.txt"; echo last > "$half/z/one.txt"
        chmod 555 "$half/z"
        # (by a call, so that the program that writes is the one this script is a child of: `just one`)
        out=$("$(dirname "$lopan")/lopan-one" "$half" --script "goto a/one.txt; pick z/one.txt; sh mkdir $half/a/one.txt.tmp\$PPID; key delete; state; sh rmdir $half/a/one.txt.tmp\$PPID; sh cat $half/a/one.txt || echo it is gone; type u; state" 2>&1) || true
        chmod 755 "$half/z"
        check "ui: what is left of a set that failed half way can be undone (got: $(echo "$out" | grep -E '^toast|gone' | tr '\n' '|'))" 'echo "$out" | grep -q "it is gone" && echo "$out" | grep -q "^toast .*could not be taken back" && [ "$(cat "$half/a/one.txt" 2>&1)" = first ] && [ "$(cat "$half/z/one.txt")" = last ]'
    fi
    # an undo and a redo that fail half way: only what is not done is tried again, what stays done is undone from the other side
    if [ "$(uname)" = Linux ] && ${CC:-cc} -shared -fPIC -o "$t/refuse.so" "$here/refuse.c" -ldl 2>/dev/null; then
        half="$t/half-undo"
        for way in "undo; type u" "undo; key ctrl+y; type u; type u" "redo; type u" "redo; type u; key ctrl+y; type u"; do
            rm -rf "$half"; mkdir -p "$half/a" "$half/z"; echo first > "$half/a/one.txt"; echo last > "$half/z/one.txt"; echo keep > "$half/two.txt"
            : > "$t/refuse"
            case "$way" in
                undo*) refuse="sh printf 'write a/one.txt\nremove z/one.txt\n' > $t/refuse; type u" ;;
                *) refuse="type u; sh printf 'remove z/one.txt\nwrite a/one.txt\n' > $t/refuse; key ctrl+y" ;;
            esac
            out=$(REFUSE="$t/refuse" LD_PRELOAD="$t/refuse.so" ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}verify_asan_link_order=0" \
                "$app" "$half" --script "goto a/one.txt; pick z/one.txt; key delete; $refuse; state; sh : > $t/refuse; ${way#*; }; state" 2>&1 | grep '^toast' | tr '\n' '|') || true
            check "ui: every text comes back, though it failed half way: $way (got: $out)" 'echo "$out" | grep -q "could not be taken back" && [ "$(cat "$half/a/one.txt" "$half/z/one.txt" "$half/two.txt" 2>&1 | tr "\n" " ")" = "first last keep " ]'
        done
        # one operation of many files, refused in the middle, and what it did by then can't be put back: `u` has that too,
        # here, on another machine (its answer brings the undo) and on the command line
        printf 'remote.half env\nremote.half.lopan %s\n' "$lopan" > "$t/config/lopan/settings"
        for way in "" "half:"; do
            for op in "key delete|remove a/2.txt|write a/1.txt" "key f2; type b; key enter|remove a/2.txt|remove ab/1.txt"; do
                rm -rf "$half"; mkdir -p "$half/a"; for i in 1 2 3; do echo "text $i" > "$half/a/$i.txt"; done; echo keep > "$half/two.txt"
                was=$(cd "$half" && find . -type f | sort | xargs md5sum); : > "$t/refuse"
                out=$(REFUSE="$t/refuse" LD_PRELOAD="$t/refuse.so" ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}verify_asan_link_order=0" \
                    "$app" "$way$half" --script "goto a; sh echo '${op#*|}' | tr '|' '\n' > $t/refuse; ${op%%|*}; state; sh : > $t/refuse; type u; state" 2>&1 | grep '^toast' | tr '\n' '|') || true
                check "ui: one operation left half done can be undone: ${way:-here} ${op%%|*} (got: $out)" 'echo "$out" | grep -q "could not be put back as they were: .*u to undo|toast undone" && [ "$was" = "$(cd "$half" && find . -type f | sort | xargs md5sum)" ]'
            done
        done
        rm -f "$t/config/lopan/settings"
        printf 'remove a/2.txt\nwrite a/1.txt\n' > "$t/refuse"
        REFUSE="$t/refuse" LD_PRELOAD="$t/refuse.so" ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}verify_asan_link_order=0" "$lopan" edit "$half" remove a > "$t/half.undo" 2> "$t/half.why" || true
        gone=$([ -e "$half/a/1.txt" ] || echo gone)
        "$lopan" edit "$half" - < "$t/half.undo" > /dev/null 2>&1 || true
        check "edit: an operation left half done prints the undo of that half ($(cat "$t/half.why"))" '[ "$gone" = gone ] && [ "$was" = "$(cd "$half" && find . -type f | sort | xargs md5sum)" ]'
    fi
    # the window says what stays behind of the folders it takes away: each, and a long name never cut inside a character
    kept="$t/kept"; long=$(printf '很长的文件夹名字%.0s' 1 2 3 4 5 6 7 8)
    mkdir -p "$kept/aa" "$kept/bb" "$kept/$long"; echo x > "$kept/top.txt"; printf '.env\n' > "$kept/.gitignore"
    for d in aa bb "$long"; do echo s > "$kept/$d/.env"; echo a > "$kept/$d/a.txt"; done
    (cd "$kept" && git init -q . && git add -A)
    out=$("$app" "$kept" --script "goto aa; pick bb; key delete; state; type u; goto $long; key delete; state" 2>&1 | grep '^toast') || true
    check "ui: what stays of the folders removed is said (got: $(echo "$out" | tr '\n' '|'))" 'echo "$out" | sed -n 1p | grep -q "stays in aa; what the map doesn.t show stays in bb  .*u to undo" && echo "$out" | sed -n 2p | grep -q "stays in 很长.*u to undo" && echo "$out" | iconv -f UTF-8 -t UTF-8 > /dev/null 2>&1'
    # a file or a folder picked with something in it, whichever came first, and places of both kinds: all picked go,
    # one undo brings all back, and if one can't, none has gone
    sums() { (cd "$1" && find . -type f | sort | xargs md5sum); }
    gone() { (cd "$ed" && find . -type f | sort) > "$t/had"; (cd "$1" && find . -type f | sort) | diff "$t/had" - | sed -n 's/^< //p' | tr '\n' ' '; }
    said=
    for picks in "web/lib/util.js; pick web/lib/util.js#clamp" "web/lib/util.js#clamp; pick web/lib/util.js" "web; pick web/lib/util.js#clamp; pick web/lib"; do
        rm -rf "$ae.6"; cp -r "$ed" "$ae.6"
        "$app" "$ae.6" --script "goto $picks; key delete" > /dev/null 2>&1 || true
        said="$said$(gone "$ae.6")| "
        rm -rf "$ae.6"; cp -r "$ed" "$ae.6"
        "$app" "$ae.6" --script "goto $picks; key delete; type u" > /dev/null 2>&1 || true
        [ "$before" = "$(sums "$ae.6")" ] || said="$said not undone: $picks | "
    done
    check "app: a file or a folder picked with something in it goes, and comes back (got: $said)" '[ "$said" = "./web/lib/util.js | ./web/lib/util.js | ./web/lib/util.js ./web/main.js | " ]'
    rm -rf "$ae.6"; cp -r "$ed" "$ae.6"
    "$app" "$ae.6" --script "goto web/lib/util.js; pick web/main.js#main; key delete" > /dev/null 2>&1 || true
    check "app: a file and a function of another, picked together, both go" '[ "$(gone "$ae.6")" = "./web/lib/util.js " ] && ! grep -q "function main" "$ae.6/web/main.js" && grep -q "^import" "$ae.6/web/main.js"'
    if [ "$(id -u)" != 0 ]; then
        rm -rf "$ae.6"; cp -r "$ed" "$ae.6"; chmod 444 "$ae.6/web/main.js"
        out=$("$app" "$ae.6" --script "goto web/lib/util.js; pick web/main.js#main; key delete; state" 2>/dev/null | sed -n 's/^toast //p') || true
        check "app: if one of several can't be removed, none is (got: $out)" '[ "$before" = "$(sums "$ae.6")" ] && echo "$out" | grep -q "cannot write web/main.js"'
    fi
    # like names picked together: removing one renumbers those after it (three~3 becomes three~2), and still the ones
    # picked go, in whatever order they were picked, what is in one of them too; and u brings them back
    tw="$t/twins"; said=
    for picks in "three~2; pick a.c#three~3" "three~3; pick a.c#three~2" "three; pick a.c#three~4; pick a.c#three~2"; do
        rm -rf "$tw"; mkdir -p "$tw"
        printf 'int three(void) { return 1; }\nint a(void) { return 0; }\nint three(void) { return 2; }\nint b(void) { return 5; }\nint three(void) { return 3; }\nint c(void) { return 6; }\nint three(void) { return 3; }\n' > "$tw/a.c"
        cp "$tw/a.c" "$t/twins.was"
        "$app" "$tw" --script "goto a.c#$picks; key delete" > /dev/null 2>&1 || true
        said="$said$(sed -n 's/.*return \([0-9]\).*/\1/p' "$tw/a.c" | tr -d '\n') "
        cp "$t/twins.was" "$tw/a.c"
        "$app" "$tw" --script "goto a.c#$picks; key delete; type u" > /dev/null 2>&1 || true
        cmp -s "$tw/a.c" "$t/twins.was" || said="$said(not undone) "
    done
    # what stands between two like names picked too: gone, it would make one of them
    rm -rf "$tw"; mkdir -p "$tw"
    printf 'int f(void) { return 1; }\nint o(void) { return 2; }\nint f(void) { return 3; }\nint g(void) { return 4; }\n' > "$tw/b.c"
    "$app" "$tw" --script "goto b.c#o; pick b.c#f; pick b.c#g; key delete" > /dev/null 2>&1 || true
    said="$said$(sed -n 's/.*return \([0-9]\).*/\1/p' "$tw/b.c" | tr -d '\n') "
    # each would give the other's name to another: said, and nothing is done
    rm -rf "$tw"; mkdir -p "$tw"
    for n in f h f h; do printf 'int %s(void) { return 7; }\n' "$n"; done > "$tw/a.c"; cp "$tw/a.c" "$t/twins.was"
    out=$("$app" "$tw" --script "goto a.c#h; pick a.c#f~2; key delete; state" 2>/dev/null | sed -n 's/^toast //p') || true
    check "app: picks that no order is right for are refused in words (got: $out)" 'cmp -s "$tw/a.c" "$t/twins.was" && case "$out" in *"one after the other"*) ;; *) false ;; esac'
    # moved, too: f and f~2 are one place once o has gone from between them, and no other than the picked one goes
    rm -rf "$tw"; mkdir -p "$tw"
    printf 'int f(void) { return 1; }\nint o(void) { return 2; }\nint f(void) { return 3; }\nint p(void) { return 4; }\nint f(void) { return 5; }\n' > "$tw/a.c"
    printf 'int z(void) { return 9; }\n' > "$tw/b.c"
    stands() { "$app" "$tw" --size 1400x900 --script "goto .; fit; wait 1; pick $1; state" 2>/dev/null | sed -n 's/^sel_at //p' | tail -1; }
    o=$(stands a.c#o) f=$(stands a.c#f~2) z=$(stands b.c#z)
    "$app" "$tw" --size 1400x900 --script "goto .; fit; wait 1; click $o; sclick $f; type m; drag $f $z" > /dev/null 2>&1 || true
    moved=$(cat "$tw/a.c" "$tw/b.c" | sed -n 's/.*return \([0-9]\).*/\1/p' | tr -d '\n')
    check "app: ... and moved elsewhere the same (got: $moved)" '[ "$moved" = 145932 ] || [ "$moved" = 145923 ]'
    rm -rf "$tw"; mkdir -p "$tw"
    printf 'class A:\n    def f(self):\n        return 1\n\n    def g(self):\n        return 2\n\n\ndef h():\n    return 5\n\n\nclass A:\n    def f(self):\n        return 3\n\n    def g(self):\n        return 4\n' > "$tw/a.py"
    "$app" "$tw" --script "goto a.py#A; pick a.py#A~2.f; key delete" > /dev/null 2>&1 || true
    said="$said$(sed -n 's/.*return \([0-9]\).*/\1/p' "$tw/a.py" | tr -d '\n')"
    check "app: of like names the ones picked are removed, and no other (got: $said)" '[ "$said" = "10563 10563 0536 3 54" ]'
    # what was done is said in the language of the window, its verb too
    rm -rf "$ae.6"; cp -r "$ed" "$ae.6"; printf 'language zh\n' >> "$t/config/lopan/settings"
    said=$("$app" "$ae.6" --script "goto web/lib/util.js; key delete; state" 2>/dev/null | sed -n 's/^toast //p') || true
    sed -i "/^language zh$/d" "$t/config/lopan/settings"
    check "app: what was done is said in the window's language (got: $said)" 'echo "$said" | grep -q "^删除完成"'
    # many places with long paths picked: all of them go, however long the list of them is
    deep="$t/deep"; at=$(printf 'a_folder_with_quite_a_long_name_%.0s/' 1 2 3 4 5 6 7 8 9 10 11 12 13 14); at=${at%/}
    mkdir -p "$deep/$at"; for k in $(seq 60); do echo "$k" > "$deep/$at/$k.txt"; done
    picks=$(for k in $(seq 2 60); do echo "pick $at/$k.txt;"; done)
    "$app" "$deep" --script "goto $at/1.txt; $picks key delete" > /dev/null 2>&1 || true
    left=$(find "$deep" -name '*.txt' | wc -l)
    check "app: Delete takes all of many places picked, though their paths are long (left: $left)" '[ "$left" = 0 ]'
    # a project with a .lopan directory keeps its layout and labels there
    "$app" "$lb" --script "fit" > /dev/null 2>&1 || true
    check "app: the layout is kept with the project" '[ "$(grep -c "^b" "$lb/.lopan/layout")" -ge 5 ]'
    cp -r "$ed" "$ae.2"
    "$app" "$ae.2" --script "goto web/lib/util.js#clamp; key f2; type X; key enter; goto hs/Main.hs; key delete; type u; type u" > /dev/null 2>&1 || true
    check "app: undo twice gives back every byte" '[ "$before" = "$(cd "$ae.2" && find . -type f | sort | xargs md5sum)" ]'
    # a rename reaches every file that uses the name, however many (it once stopped at 256)
    rn=$t/many
    mkdir -p "$rn" && printf 'int helper(int x);\n' > "$rn/h.h" && printf '#include "h.h"\nint helper(int x) { return x; }\n' > "$rn/h.c"
    for i in $(seq 1 300); do printf '#include "h.h"\nint f%d(void) { return helper(%d); }\n' "$i" "$i" > "$rn/f$i.c"; done
    hh=$("$lopan" scan "$rn" 2>/dev/null | awk -F'\t' '$1=="n" && $2=="h.c#helper" {print $5}')
    "$lopan" edit "$rn" rename h.c#helper "$hh" assist > "$t/many.undo" 2>/dev/null || true
    check "edit: a rename reaches 300 files (got $(grep -l 'assist(' "$rn"/f*.c | wc -l))" '[ "$(grep -l "assist(" "$rn"/f*.c | wc -l)" = 300 ]'
    "$lopan" edit "$rn" - < "$t/many.undo" > /dev/null 2>&1 || true
    check "edit: and its undo takes all of them back" '[ "$(grep -l "helper(" "$rn"/f*.c | wc -l)" = 300 ]'

    # what the window shows, through `state` (key value lines) and its coordinates: a made-up map of functions. top calls mid, mid
    # calls low, and sixty call hub. A text is a file's: a function is some lines of it
    st() { echo "$1" | awk -v k="$2" '$1==k { $1=""; sub(/^ /, ""); print; exit }'; }
    views=$t/views.map
    { printf 'n|.||dir||0|0|views\nn|a|.|file||1|7|a.c\nn|low|a|fn||1|3|low\nn|mid|a|fn||5|7|mid\nn|b|.|file||1|3|b.c\nn|top|b|fn||1|3|top\nn|hub|.|file||1|3|hub\nn|far|.|dir||0|0|far\n'
      printf 't|a|int low(int x) {\\n    return x + 1;\\n}\\n\\nint mid(int x) {\\n    return low(x) + low(x + 1);\\n}\\n||\nt|b|int top(void) {\\n    return mid(3);\\n}\\n||\nt|hub|int hub(int x) {\\n    return x;\\n}\\n||\n'
      printf 'e|call|top|mid|1|name\nr|call|top|2|12|mid|mid\ne|call|mid|low|2|name\nr|call|mid|6|12|low|low\nr|call|mid|6|21|low|low\n'
      for k in $(seq 1 60); do printf 'n|far%s|far|file||1|3|far%s\nt|far%s|int far%s(int x) {\\n    return hub(x) * %s;\\n}\\n||\ne|call|far%s|hub|1|name\nr|call|far%s|2|12|hub|hub\n' $k $k $k $k $k $k $k; done; } | map "$views"
    ui=$t/ui
    cp -r "$m" "$ui"
    # the uses of a selection, and j to the first of them (the lists open, as the settings say)
    mkdir -p "$t/config/lopan" && printf 'info open\n' > "$t/config/lopan/settings"
    out=$(on "$views" --size 1200x800 --script "goto mid; state; type j; state" 2>/dev/null) || true
    rm -f "$t/config/lopan/settings"
    check "app: the uses of the selection are counted (got: $(st "$out" uses))" '[ "$(st "$out" uses)" = 1 ]'
    check "app: j goes to the first use" '[ "$(echo "$out" | awk "\$1==\"use_at\"" | tail -1 | cut -d" " -f2)" = 1 ]'
    check "app: the panel lists lines of code under its rows" '[ "$(st "$out" info_code_rows)" -ge 1 ]'
    # a call in a function too long and too wide to be read whole: its line at a size to read (a row is 12 high)
    wf=$t/widefn; mkdir -p "$wf"
    { echo 'int swept(int x) { return x; }'; echo 'int host(void) {'; echo '    int n = 0;'
      echo "    n +=$(seq -s ' + ' 1 90);"; for n in $(seq 1 280); do [ "$n" = 200 ] && echo '    n += swept(1);' || echo "    n += $n;"; done
      echo '    return n;'; echo '}'; } > "$wf/a.c"
    out=$("$app" "$wf" --size 1300x800 --script "goto a.c#swept; type j; wait 1; state" 2>/dev/null | awk '$1 == "sel_box" { y = $3 + $5 / 2 } $1 == "sel_at" { at = $3 } $1 == "camera" { c = $3 } END { printf "%.0f", 2 * (at - 400) / (y - c) }') || true
    check "app: a call in a long, wide function can be read when one goes to it (a row is $out high)" '[ "$out" -ge 12 ]'
    # what the selection depends on and what uses it: folded until opened
    out=$(on "$views" --script "goto mid; state" 2>/dev/null) || true
    check "app: the selection's lists start folded" '[ "$(st "$out" info_folded)" = 1 ]'
    # the layout lopan makes for a source's map is kept (by a script only in a folder .lopan of the map's own: `kept_for` makes it)
    kept_for() { # NAME: what the map $t/NAME.map is kept in; NAME is its root's name, too
        on "$t/$1.map" --script "print" > /dev/null 2>&1 || true
        kept=$(echo "$XDG_STATE_HOME/lopan/remote/$1"-*)/.lopan
        mkdir -p "$kept"
    }
    map "$t/shelf.map" <<'X'
n|.||dir||0|0|shelf
n|up|.|dir||0|0|up
n|up/tin|up|file||1|1|tin
n|up/box|up|file||1|1|box
n|low|.|file||1|1|low
e|call|low|up/tin|1|name
X
    kept_for shelf
    on "$t/shelf.map" --script "fit" > /dev/null 2>&1 || true
    cp "$kept/layout" "$t/good-layout"
    { cat "$t/shelf.map"; printf 'n\tnew\t.\tfile\t\t1\t1\tnew\n'; } > "$t/shelf-2.map"; mv "$t/shelf-2.map" "$t/shelf.map"
    on "$t/shelf.map" --script "fit" > /dev/null 2>&1 || true
    check "app: opened again, what was there is where it was" 'has "$kept/layout" "^b\tnew\t" && [ "$(grep -P "^b\t(up|low)" "$t/good-layout")" = "$(grep -P "^b\t(up|low)" "$kept/layout")" ]'
    # a broken line in what was saved costs that line, not the window
    printf 'lopan\t1\nb\tbroken\n' > "$kept/layout"
    if out=$(on "$t/shelf.map" --script "fit; state" 2>/dev/null); then opened=1; else opened=0; fi
    check "app: a broken line in the saved layout does not stop the window" '[ "$opened" = 1 ] && [ -n "$(st "$out" camera)" ]'
    # a place that is no number (a project may come with its layout) is none: that thing is placed anew, the rest stay
    cp "$kept/layout" "$t/good-layout"
    for odd in nan inf 1e999; do
        for field in 3 5 7; do
            awk -F'\t' -v OFS='\t' -v odd=$odd -v k=$field '$1 == "b" && $2 == "low" { $k = odd } { print }' "$t/good-layout" > "$kept/layout"
            grep -q "$odd" "$kept/layout" || echo "$odd in field $field: not written"
            on "$t/shelf.map" --script "fit" > /dev/null 2>&1 || echo "$odd in field $field: did not open"
            grep -qiE "nan|inf([^a-z]|$)" "$kept/layout" && echo "$odd in field $field: kept"
            [ "$(grep -P "^b\tup/tin\t" "$t/good-layout")" = "$(grep -P "^b\tup/tin\t" "$kept/layout")" ] || echo "$odd in field $field: others moved"
        done
    done > "$t/odd-boxes"
    check "app: a saved box that is no number is placed anew, and the others stay ($(tr '\n' ';' < "$t/odd-boxes"))" '[ ! -s "$t/odd-boxes" ]'
    # of a map with boxes of its own nothing is kept, whatever is moved: they come with it
    map "$t/given.map" <<'X'
n|.||dir||0|0|given
n|one|.|file||1|1|one
n|two|.|file||1|1|two
b|.|0|0|60|30|4|0|0
b|one|4|8|24|4|0|1|20
b|two|32|8|24|4|0|1|20
X
    kept_for given
    on "$t/given.map" --script "fit; goto two; refresh; wait 1; fit" > /dev/null 2>&1 || true
    check "app: of a map with boxes of its own no layout is kept (there: $(ls "$kept" | tr '\n' ' '))" '[ ! -e "$kept/layout" ]'
    # its boxes are the layout as they come, and after a refresh, where they are then
    boxes_of() { grep '^sel_box' | cut -d' ' -f2- | tr '\n' '|'; }
    sed 's/^b	two	32	/b	two	33	/' "$t/given.map" > "$t/given-2.map"; cp "$t/given.map" "$t/given-1.map"; : > "$t/given.map.asked"
    out=$(on "$t/given.map" --size 1200x800 --script "goto two; state; sh mv $t/given-2.map $t/given.map; refresh; goto two; state" 2>/dev/null | boxes_of)
    check "source: its own boxes are the layout, after a refresh where it has moved them (got: $out)" '[ "$out" = "32.00 8.00 24.00 4.00|33.00 8.00 24.00 4.00|" ]'
    # a look is one question, the view in it; and the texts a frame lacks come in one question, not one each
    asked=$(cut -f1 "$t/given.map.asked" | sort -u | tr '\n' ' ')
    check "source: a look is one question, with what is in sight and what is selected (asked: $asked; $(grep '^refresh' "$t/given.map.asked" | tail -1))" \
        '[ "$asked" = "files hello index-delta open quit refresh " ] && grep -qE "^refresh	[a-z ]*\|(-?[0-9.]+	){5}two	[0-9.]+\|?$" "$t/given.map.asked"'
    check "source: the texts a frame lacks come in one question (got: $(grep '^files' "$t/given.map.asked" | head -1))" 'grep -qE "^files	one\|two\|?$" "$t/given.map.asked"'
    rm -f "$t/given.map.asked"; mv "$t/given-1.map" "$t/given.map"
    out=$(on "$t/given.map" --size 1200x800 --script "type g; type b; goto two; print; state" 2>/dev/null) || true
    check "source: with no grains of its own, another grain opens the same place again (got: $(echo "$out" | head -1))" '[ "$(echo "$out" | head -1)" = two ]'
    out=$(on "$t/given.map" --size 1200x800 --script "state" -- flags=no-frontends 2>/dev/null) || true
    check "source: one that reads no code (no-frontends) is not told it has no frontends" 'echo "$out" | grep -q "^camera " && ! echo "$out" | grep -q "frontends"'
    # boxes-relative: corners from the parent's corner, the same places once added up
    map "$t/inside.map" <<'X'
n|.||dir||0|0|inside
n|in|.|dir||0|0|in
n|in/a|in|file||1|1|a
n|in/b|in|file||1|1|b
b|.|0|0|100|60|8|0|0
b|in|4|10|90|46|6|0|0
b|in/a|4|10|24|6|0|1|20
b|in/b|36|10|24|4|0|1|20
X
    out=$(on "$t/inside.map" --size 1200x800 --script "goto in/b; state; goto in/a; state" -- flags=boxes-relative 2>/dev/null | boxes_of)
    check "source: boxes relative to their parent end where absolute ones do (got: $out)" '[ "$out" = "40.00 20.00 24.00 4.00|8.00 20.00 24.00 6.00|" ]'
    # its own grains, switched on its connection (one open)
    room 'n|coarse|.|file||1|1|coarse\n'; mv "$t/room.map" "$t/room.map.far"; room 'n|fine|.|file||1|1|fine\n'; : > "$t/room.map.asked"
    out=$(on "$t/room.map" --size 1200x800 --script "goto fine; print; type g; type 2; goto coarse; print" -- grains=near,far 2>/dev/null | tr '\n' '|')
    check "grain: a source's own is picked, on its connection (got: $out, opened $(grep -c "^open" "$t/room.map.asked") times)" '[ "$out" = "fine|coarse|" ] && [ "$(grep -c "^open" "$t/room.map.asked")" = 1 ]'
    rm -f "$t/room.map.far"
    # a node that only came into sight (shown) is no change, a new one is; one that comes with its text is not asked for it
    came() { # MARK, WORDS: what is said of a node that comes, and how often its text is asked for
        room ""; mv "$t/room.map" "$t/room-1.map"; room "n|new|.|file|h|1|1|new\nt|new|its text\\\\n||\n$1"; mv "$t/room.map" "$t/room-2.map"; mv "$t/room-1.map" "$t/room.map"; : > "$t/room.map.asked"
        on "$t/room.map" --size 1200x800 --script "fit; sh mv $t/room-2.map $t/room.map; refresh; state; goto new; print; wait 1; zoom 8; wait 1; zoom 8; wait 1" -- $2 2>/dev/null | grep '^feed \|^new$' | tr '\n' ' '
        grep '^files' "$t/room.map.asked" | grep -cE '[	|]new(\||$)' || true
    }
    out="$(came '' '')|$(came 'node|new|shown\n' '')|$(came '' push)"
    check "source: what only came into sight is there, and no change; a text sent with it is not asked for (log, node, asked for: $out)" '[ "$out" = "feed 1 new 1|feed 0 new 1|feed 1 new 0" ]'
    rm -f "$t/room.map.asked"
    # the outermost box is selected by a click on its own ground, as any box is, and let go by another there or by one beside the map
    edge() { # MAP NODE: of the outermost box, half way down on the left: just inside, just outside; from where it and NODE, not near its middle, stand
        on "$1" --size 1400x900 --script "goto .; fit; wait 1; state; pick $2; state" 2>/dev/null | awk '
            /^sel_box/ { x[++n] = $2 + $4 / 2; y[n] = $3 + $5 / 2; w[n] = $4 } /^sel_at/ { px[n] = $2; py[n] = $3 }
            END { dx = x[2] - x[1]; dy = y[2] - y[1]; s = dx * dx > dy * dy ? (px[2] - px[1]) / dx : (py[2] - py[1]) / dy
                  left = px[1] - w[1] / 2 * s; printf "%d %d %d %d", left + 5, py[1], left - 8, py[1] }'
    }
    clicks() { # MAP NODE: what is selected after each
        spot=$(edge "$1" "$2"); ground=${spot% * *}; off=${spot#* * }
        on "$1" --size 1400x900 --script "goto .; fit; wait 1; key escape; print; click $ground; print; click $ground; print; click $ground; click $off; print" 2>/dev/null | tr '\n' '|'
    }
    room ""; laid=$(clicks "$t/room.map" lid); given=$(clicks "$t/given.map" one)
    check "app: a click on the outermost box's ground selects it, a second or one beside the map lets go (got: $laid; with boxes of its own: $given)" \
        '[ "$laid" = "|.|||" ] && [ "$given" = "|.|||" ]'
    # a source's stats panel: a row that leads somewhere; the card starts folded, as it is often tall
    room 'stat|memory|heap|10 MB|0.1|lid\nstat|memory|a name far too long for the panel|1 GB|||all of it\\nand more\nstat|threads|main|38%%|0.38\n'
    folded=$(on "$t/room.map" --size 1400x800 --script "refresh; state" 2>/dev/null | grep -c '^stat_row' || true)
    check "source: its stats card starts folded (rows to click: $folded)" '[ "$folded" = 0 ]'
    row_in() { on "$t/room.map" --size "$1" --script "set stats open; refresh; state" 2>/dev/null | sed -n 's/^stat_row //p'; }
    row=$(row_in 1400x800)
    out=$(on "$t/room.map" --size 1400x800 --script "refresh; click $row; print" 2>/dev/null) || true
    check "source: a stats row with a place leads there (got: $out, at $row)" '[ -n "$row" ] && [ "$out" = lid ]'
    # the tip of a row: no wider than one can read, no longer than eight lines, beside its card and not over it, in the
    # window; and none for a row that the editor covers
    room 'a|lid|tabs|log\\t1\nt|lid|a line\\n|||1|log\nstat|memory|heap|10 MB|0.1|lid\n'
    { printf 'stat\tmemory\tlong\t1 GB\t\t\tall of it'; for n in $(seq 40); do printf '%s' "\\n/a/long/path/to/some/thing/that/no/tip/has/room/for/on/a/line/of/its/own/$n and more"; done; echo; } >> "$t/room.map"
    tip_of() { # SIZE SCRIPT: x y w h lines of the tip of the second row
        on "$t/room.map" --size "$1" --script "refresh; $2; move ${row% *} $((${row#* } + 21)); state" 2>/dev/null | sed -n 's/^tip //p'
    }
    for size in 1300x860 900x700; do
        row=$(row_in $size)
        set -- $(tip_of $size "wait 1") 0 0 0 0 0
        x=$1 y=$2 w=$3 h=$4 n=$5
        check "tip: long text in a window of $size: wrapped, beside its card (got: $x $y $w $h, $n lines; the row is at $row)" \
            '[ "$n" = 8 ] && [ "$w" -le 460 ] && [ "$x" -ge 0 ] && [ $((x + w)) -lt $((${row% *} - 100)) ] && [ "$y" -ge 0 ] && [ $((y + h)) -le "${size#*x}" ]'
    done
    row=$(row_in 1000x700); bare=$(tip_of 1000x700 "wait 1")
    printf 'editor-place floating\neditor-size 0 0 900 600\n' >> "$t/config/lopan/settings"
    covered=$(tip_of 1000x700 "goto lid; unfold; wait 1")
    check "tip: none for a row the editor covers (without it: $bare; with it: $covered)" '[ -n "$bare" ] && [ -z "$covered" ]'
    sed -i.bak '/^editor-place /d; /^editor-size /d' "$t/config/lopan/settings"
    room "$(for n in $(seq 1 33); do printf 'stat|classes|Class%s|%s KB|0.5\\n' $n $n; done)"
    over=$(on "$t/room.map" --size 1400x900 --script "refresh; state" 2>/dev/null | sed -n 's/^stats_over //p')
    check "source: stats too many for their room stop above the small map and scroll (over by: $over)" '[ -n "$over" ] && [ "$over" -gt 0 ]'
    sed -i.bak '/^stats /d' "$t/config/lopan/settings"
    # a page written of a project elsewhere has its files' texts and colours, as one written there; more of them than one question asks
    xp=$t/export-there; mkdir -p "$xp/many"; printf '/* say <b> */\nint one(void) { return 1; }\n' > "$xp/a.c"
    for k in $(seq 1 70); do echo "int f$k;" > "$xp/many/f$k.c"; done
    printf 'remote.xp env\nremote.xp.lopan %s\n' "$lopan" > "$t/config/lopan/settings"
    texts() { sed -n '/^"files":/,$p' "$1"; }
    "$app" "$xp" --script "type x" > /dev/null 2>&1 || true
    texts "$xp/map.html" > "$t/texts-here"; rm -f "$xp/map.html"
    XDG_STATE_HOME="$t/state-export" "$app" "xp:$xp" --script "type x" > "$t/export-said" 2>&1 || true
    texts "$t"/state-export/lopan/remote/*/map.html > "$t/texts-there" 2>&1 || true
    check "remote: a page of a project elsewhere has the texts of its files ($(cat "$t/export-said"))" 'grep -q "int f70;" "$t/texts-here" && cmp -s "$t/texts-here" "$t/texts-there" && ! grep -q "changed since" "$t/export-said"'
    # the same page when the index comes in parts of a few hundred bytes, before and after a change
    printf '#!/bin/sh\ntee -a "%s" | "%s" "$@"\n' "$t/parts-asked" "$lopan" > "$t/parts-lopan"; chmod +x "$t/parts-lopan"
    printf 'remote.xp env\nremote.xp.lopan %s\n' "$t/parts-lopan" > "$t/config/lopan/settings"
    printf 'int f1;\nint f1_again;\n' > "$t/f1-later.c"
    for part in 0 400; do
        : > "$t/parts-asked"; echo "int f1;" > "$xp/many/f1.c";
        LOPAN_PART=$part XDG_STATE_HOME="$t/state-parts-$part" "$app" "xp:$xp" --script "sh cp $t/f1-later.c $xp/many/f1.c; refresh; type x" > /dev/null 2>&1 || true
        cp "$t"/state-parts-$part/lopan/remote/*/map.html "$t/page-$part" 2>/dev/null || true
        eval "parts_$part=\$(grep -o index-part \"$t/parts-asked\" | wc -l)"
    done
    check "remote: an index that comes in parts is the same one (asked for more: $parts_0 and $parts_400 times)" 'grep -q f1_again "$t/page-0" && cmp -s "$t/page-0" "$t/page-400" && [ "$parts_0" = 0 ] && [ "$parts_400" -gt 4 ]'
    # when the texts don't come, as the source ends or refuses, no page is written, the one that was there stays, and it is said
    # (200 texts: too small to be drawn, so none is here before the page asks)
    { printf 'n|.||dir||0|0|xp\n'; for k in $(seq 1 200); do printf 'n|f%s|.|file||1|1|f%s\nt|f%s|its text\\n||\n' $k $k $k; done; } | map "$t/xp.map"
    xport() { XDG_STATE_HOME="$t/state-export2" on "$t/xp.map" --script "sh printf '$1' > $t/xp.map.answer; type x; state; type x; state" 2>&1 | grep '^toast\|^trouble' | sed "s#/.*/##" | tr '\n' '|'; }
    XDG_STATE_HOME="$t/state-export2" on "$t/xp.map" --script "type x" > /dev/null 2>&1 || true
    page=$(ls "$t"/state-export2/lopan/remote/*/map.html); before=$(cksum < "$page")
    for how in 'files gone' 'files no\nnot now'; do
        rm -f "$t/xp.map.answer"
        out=$(xport "$how")
        check "remote: $how: no page is written, and that is said, a second time too (got: $out)" '[ "$(echo "$out" | tr "|" "\n" | grep -c "^toast could not write map.html")" = 2 ] && ! echo "$out" | grep -q wrote && [ "$before" = "$(cksum < "$page")" ]'
    done
    rm -f "$t/config/lopan/settings"
    # the layout kept for a map outlives one that never came
    kept_for shelf
    on "$t/shelf.map" --script "fit" > /dev/null 2>&1 || true
    cp "$kept/layout" "$t/kept-layout"
    printf 'index-delta gone\n' > "$t/shelf.map.answer"
    out=$(on "$t/shelf.map" --script "fit; print" 2>&1) || true
    check "source: a connection cut before the first index is said, and is no empty map (got: $(echo "$out" | head -1))" 'echo "$out" | grep -q "the connection ended before the map came"'
    check "source: and it leaves the kept layout alone" '[ -s "$t/kept-layout" ] && cmp -s "$t/kept-layout" "$kept/layout"'
    cp "$t/shelf.map" "$t/shelf-1.map"; grep '^n	\.	' "$t/shelf-1.map" > "$t/shelf.map"
    on "$t/shelf.map" --script "fit" > /dev/null 2>&1 || true
    check "source: and so does one with nothing to show" 'cmp -s "$t/kept-layout" "$kept/layout"'
    mv "$t/shelf-1.map" "$t/shelf.map"
    # cut while it changes its grain: the map still held is the other grain's, and is not kept as this one's
    change="sh rm -f $kept/layout; type g; type 2; sh ls $kept > $t/kept-files"
    on "$t/shelf.map" --script "fit; $change" -- grains=near,far > /dev/null 2>&1 || true
    check "grain: another one's layout is kept (got: $(cat "$t/kept-files"))" 'grep -qx layout "$t/kept-files"'
    on "$t/shelf.map" --script "fit; sh echo index-delta gone > $t/shelf.map.answer; $change" -- grains=near,far > /dev/null 2>&1 || true
    check "grain: but not when the connection was cut before its map came (got: $(cat "$t/kept-files"))" '! grep -qx layout "$t/kept-files"'
    # an index refused: the map there was stays, and it is asked for at the next look, whether or not something changed
    # since. What changed since a version the window doesn't have is no use to it: it asks for the whole at once
    moves() { # SCRIPT, WHAT LINES OF THE STATE: the map given, and beside it the one where `two` has moved
        cp "$t/given.map" "$t/given-1.map"; sed 's/^b	two	32	/b	two	33	/' "$t/given.map" > "$t/given-2.map"
        printf 'index-delta ok\ndelta 900 901\n' > "$t/stray"; printf 'index-delta no\nnot now' > "$t/refused"; printf 'index-delta gone\n' > "$t/cut"; printf 'refresh ok\n0\t0\t0' > "$t/quiet"
        on "$t/given.map" --script "$1" 2>/dev/null | grep -E "$2" | cut -d' ' -f2 | tr '\n' ' '
        mv "$t/given-1.map" "$t/given.map"; rm -f "$t/given.map.answer"
    }
    then="sh mv $t/given-2.map $t/given.map" as="$t/given.map.answer"
    out=$(moves "$then; sh cp $t/refused $as; refresh; goto two; state; sh cp $t/quiet $as; refresh; goto two; state" '^sel_box')
    check "source: an index that did not come leaves the map there was, and is asked for again (its box at: $out)" '[ "$out" = "32.00 33.00 " ]'
    : > "$t/given.map.asked"; out=$(moves "$then; sh cp $t/stray $as; refresh; goto two; state" '^sel_box')
    check "source: changes since a version the window never had: the whole is asked for (its box at: $out; asked: $(grep '^index-delta' "$t/given.map.asked" | tr '\t\n' ' |'))" \
        '[ "$out" = "33.00 " ] && [ "$(grep "^index-delta" "$t/given.map.asked" | cut -f2 | tr "\n" "|")" = "|1||" ]'
    rm -f "$t/given.map.asked"
    # nor is it told as an update; the next that comes is
    out="there $(moves "wait 5; $then; refresh; state" '^toast updated in')"
    for how in refused cut; do out="$out$how $(moves "wait 5; $then; sh cp $t/$how $as; refresh; state" '^toast updated in')"; done
    out="${out}then $(moves "$then; sh cp $t/refused $as; refresh; wait 5; refresh; state" '^toast updated in')"
    check "source: an update that did not come is not said to be one (got: $out)" '[ "$out" = "there updated refused cut then updated " ]'
    # a search asks a source that says it can: what is not on the map stands under the hits, and Enter goes there
    finds='find|far|0\nfind|far|box/far|far|file|box > the far end\nfind|far|lid|lid|file|room\nfind|near|0\nfind|near|lid|lid|file|room\nfind|lost|?\nfind|lost|lost|lost|file|nowhere\nfind|many|1\n'
    finds="$finds$(for n in 1 2 3 4 5 6 7 8; do printf 'find|many|many-%s|many-%s|file|room\\n' $n $n; done)"
    found() { # SCRIPT, what the map has besides at the start: in $far it has what was looked for
        room "n|box/far|box|file||1|1|far\n$finds"; mv "$t/room.map" "$t/room-far.map"; room "$finds${2:-}"; : > "$t/room.map.asked"; rm -f "$t/room.map.paused"
        on "$t/room.map" --size 1200x800 --script "$1" -- "flags=${flags:-in-sight find}" 2>/dev/null
    }
    far="sh cp $t/room-far.map $t/room.map"
    out=$(found "type /; type far; wait 1; state" | grep '^find' | tr '\n' '|') || true
    check "find: what the source has and the view has not listed (got: $out), asked once for the whole word (asked: $(grep -c '^find' "$t/room.map.asked"))" '[ "$out" = "find test-source also has|find_row box/far|find_row lid|" ] && [ "$(grep "^find" "$t/room.map.asked")" = "find	8	far" ]'
    out=$(found "type /; type far; wait 1; key enter; $far; refresh; print; typed" | tr '\n' '|') || true
    check "find: Enter brings it onto the map and goes there (got: $out)" '[ "$out" = "box/far||" ] && grep -q "^refresh	.*	box/far	" "$t/room.map.asked"'
    # one on the map that the view does not list itself counts, too; one it lists stands there once
    out=$(found "type /; type near; wait 1; state; key enter; print; type /; type far; wait 1; state" | grep '^find\|^lid\|^seeking' | tr '\n' '|') || true
    check "find: a hit whose box is on the map is listed, and gone to at once (got: $out)" '[ "$out" = "find test-source also has|find_row lid|lid|find test-source also has|find_row box/far|find_row lid|" ]'
    out=$(found "key space; type /; type far; wait 1; key enter; sh cp $t/room-far.map $t/room.map.paused; refresh; print" | tr '\n' '|') || true
    check "find: while paused, too (got: $out)" '[ "$out" = "box/far|" ]'
    out=$(found "goto lid; type /; type lost; wait 1; key enter; state; refresh; refresh; print; refresh; print; state" | grep -E '^seeking|^lid|^toast' | tr '\n' '|') || true
    check "find: one that never comes is not shown as selected, and is let go with a word (got: $out)" '[ "$out" = "seeking lost|lid|lid|toast test-source found it, but did not put it on the map|" ]'
    out=$(found "type /; type lost; wait 1; key enter; goto lid; state; refresh; refresh; refresh; print; state" | grep -E '^seeking|^lid|did not put' | tr '\n' '|') || true
    check "find: going elsewhere meanwhile lets it go (got: $out)" '[ "$out" = "lid|" ]'
    printf 'find no\nstill reading' > "$t/busy"
    out=""
    for words in many busy zzz; do
        out="$out$(found "sh [ $words != busy ] || cp $t/busy $t/room.map.answer; type /; type $words; wait 1; state" | grep '^find ' | tr '\n' '|')"
    done
    check "find: more than fits, a refusal, and nothing are three answers (got: $out)" '[ "$out" = "find test-source has more than these: type more|find test-source: still reading|find nothing by that name, here or at test-source|" ]'
    # a search may change what the box found can be opened on (a tab for what was found): Enter has the window look at once, so
    # that `o` opens on it, whether the row was the source's (near) or the window's own (lid). Paused, nothing else comes with it
    opened() { # SCRIPT, with `then` where the source has the tab: where the box is, and the tab that is open
        tabs='t|lid|a line\\n|||1|texts\nt|lid|a line\\n|||1|found\na|lid|tabs|'
        room "$finds${tabs}found\\\\t1\\\\ntexts\\\\t1\n"; mv "$t/room.map" "$t/room-tab.map"
        grep -v '^n	box/jug	' "$t/room-tab.map" > "$t/room-more.map"
        found "$(echo "$1" | sed "s#then#sh cp $t/room-tab.map $t/room.map.paused; sh cp $t/room-${2:-tab}.map $t/room.map#")" "${tabs}texts\\\\t1\n" | sed -n 's/^editor_tab 1 1 //p; s/^sel_box \([^ ]*\) .*/at \1/p; s/^\(search_none\|search_row\).*/\1/p' | tr '\n' '|'
    }
    out=$(opened "type /; type near; wait 1; then; key enter; due; type o; wait 1; state") || true
    check "find: Enter on a row of the source's that is on the map looks at once, and o opens on the tab that is new (got: $out)" 'echo "$out" | grep -q "found|"'
    out=$(opened "type /; type lid; wait 1; then; key enter; due; type o; wait 1; state") || true
    check "find: and so on a row of the window's own (got: $out)" 'echo "$out" | grep -q "found|"'
    out=$(opened "goto lid; state; key space; type /; type near; wait 1; then; key enter; due; state; type o; wait 1; state; search jug; state" more) || true
    check "find: paused, the box stays where it is and what went is still there, and o opens on that tab (got: $out)" 'echo "$out" | grep -qE "^at ([0-9.]+)\|at \1\|" && echo "$out" | grep -q "found|" && echo "$out" | grep -q "search_row|" && ! echo "$out" | grep -q search_none'
    # the row chosen is held by what it is: something new above it is not what Enter takes
    room "n|amany|.|file||1|1|amany\n$finds"; mv "$t/room.map" "$t/room-grown.map"
    out=$(found "type /; type many; wait 1; key down; sh cp $t/room-grown.map $t/room.map; refresh; state; key enter; state" | grep -E '^seeking|^search_none|^search_row' | tr '\n' '|') || true
    check "find: what came above the chosen row is not what Enter takes (got: $out)" 'echo "$out" | grep -q "amany" && echo "$out" | grep -q "|seeking many-2|$"'
    out=$(found "type /; type f; wait 1; state" | grep '^find' | tr '\n' '|')$(grep -c '^find' "$t/room.map.asked") || true
    out=$out$(flags=in-sight; found "type /; type far; wait 1; wait 1; state" | grep '^find' | tr '\n' '|')$(grep -c '^find' "$t/room.map.asked") || true
    check "find: one letter is not asked for, and a source that doesn't say it can is never asked (got: $out)" '[ "$out" = 00 ] && [ -s "$t/room.map.asked" ]'
    rm -f "$t/room.map.asked" "$t/room.map.paused" "$t/config/lopan/settings"
    # an answer too many, to any question: it is let go, and the questions after get their own answers. (It comes with
    # the first. One that comes only as the next question is asked can't be told from that one's answer)
    look="goto two; state" as="$t/given.map.answer"
    printf 'refresh raw\nok\t5\n1\t0\t0ok\t5\n1\t0\t0' > "$t/twice-refresh"; printf 'index-delta raw\nok\t10\ndelta 1 1\nok\t10\ndelta 1 1\n' > "$t/twice-index-delta"
    cp "$t/given.map" "$t/given-1.map"
    for word in refresh index-delta; do
        for late in 0 20; do # (as on a slow machine: each answer comes that many ms late)
            for x in 33 34 35; do sed "s/^b	two	32	/b	two	$x	/" "$t/given-1.map" > "$t/given-$x.map"; done
            out=$(TEST_SOURCE_LATE=$late on "$t/given.map" --script "$look; sh cp $t/twice-$word $as; sh mv $t/given-33.map $t/given.map; refresh; sh mv $t/given-34.map $t/given.map; refresh; $look; sh mv $t/given-35.map $t/given.map; refresh; $look" 2>/dev/null | boxes_of | sed 's/ [^|]*//g')
            check "source: $word answered twice, and the map goes on (its box at: $out; each answer $late ms late)" '[ "$out" = "32.00|34.00|35.00|" ] && [ ! -e "$as" ]'
            cp "$t/given-1.map" "$t/given.map"; rm -f "$as"
        done
    done
    # pages: lines whose first ends in the node's id, a word to change in it
    map "$t/book.map" <<'X'
n|.||dir||0|0|book
n|one|.|file||1|2|one
n|two|.|file||1|2|two
a|one|pages|2
a|two|pages|2
t|one|page 1 of one\nits second line\n|1\t1\t4\t4\tw1\tthe word page\t\te:w1\n||1
t|one|page 2 of one\nits second line\n|||2
t|two|page 1 of two\nits second line\n|||1
b|.|0|0|60|30|4|0|0
b|one|4|8|24|6|0|1|20
b|two|32|8|24|6|0|1|20
X
    as="$t/book.map.answer"
    page=$(printf 't\tone\tpage 1 of one\\nits second line\\n\t\t\t1'); printf 'files raw\nok\t%s\n%s\nok\t%s\n%s\n' $((${#page} + 1)) "$page" $((${#page} + 1)) "$page" > "$t/twice-files"
    ask="fit; goto one; wait 1; sh cp $t/twice-files $as; unfold; goto two; wait 1"
    first=$(on "$t/book.map" --size 1300x860 --script "$ask; state" 2>/dev/null | sed -n 's/^pager_text //p')
    # (a double click on the end of its first line picks that word)
    out=$(on "$t/book.map" --size 1300x860 --script "$ask; dclick $((${first% *} + 83)) ${first#* }; key ctrl+c; copied" 2>/dev/null) || true
    check "source: a page answered twice is not taken for another node's (got: $out)" '[ "$out" = two ] && [ ! -e "$as" ]'
    # an answer that looks like the last one is not one too many: a source with one page left gives that for page 2
    printf 'files ok\n%s\n' "$page" > "$t/nearest"
    out=$(timeout 30 "$app" "$t/book.map" --with "$made" --script "goto one; unfold; wait 1; sh cp $t/nearest $as; page 2; wait 1; refresh; goto two; print" 2>/dev/null) || true
    check "source: one that gives another page than was asked does not stop the window (got: $out)" '[ "$out" = two ] && [ ! -e "$as" ]'
    # an edit whose answer never came may have been made; one asked of a connection that is gone was not
    edit="type e; type WXYZ; key enter; state"
    out=$(on "$t/book.map" --size 1300x860 --script "goto one; unfold; wait 1; sh echo edit gone > $as; $edit; $edit" 2>/dev/null | sed -n 's/^toast //p' | tr '\n' '|') || true
    check "source: an edit without an answer is not told as not made (got: $out)" '[ "$out" = "the connection ended before the answer came: this may have been done|the connection is gone|" ]'
    # a window told to close while a connection that has gone quiet is being opened: it closes. (On the driver that a
    # script's window is on: `offscreen` wants an EGL library on macOS, where SDL gives every window OpenGL. The hello
    # comes before the source knows its map: there one that never says anything stands in)
    slow_close=""
    printf '#!/bin/sh\nexec sleep 100\n' > "$t/says-nothing"; chmod +x "$t/says-nothing"
    for word in hello open index-delta; do
        with=$made; [ $word = hello ] && with=$t/says-nothing || echo "$word silent" > "$as"
        SDL_VIDEODRIVER=dummy SDL_RENDER_DRIVER=software "$app" "$t/book.map" --with "$with" > "$t/quiet-said" 2>&1 &
        window=$!
        sleep 1
        # one that had ended by then says why: "lopan-app: ..." is SDL's word, that there is no window to be had
        kill -TERM $window 2> /dev/null || slow_close="$slow_close $word:had-ended($(head -2 "$t/quiet-said" | tr '\n' ' '))"
        for n in $(seq 1 30); do kill -0 $window 2> /dev/null && sleep 0.1; done
        if kill -0 $window 2> /dev/null; then slow_close="$slow_close $word"; kill -KILL $window; fi
        wait $window 2> /dev/null || true
        [ ! -e "$as" ] || slow_close="$slow_close $word:never-asked"; rm -f "$as"
    done
    check "source: a window closes though what it opens has gone quiet (not at:$slow_close)" '[ -z "$slow_close" ]'
    # silence isn't "none": the card of what nothing leads to says so in words, and the search says what it didn't
    # look in. On code, names were matched ("none found"); on another program's map no line was sent, no more is known
    np=$t/nonep; mkdir -p "$np"
    printf 'int lone(int x) { return x; }\nint used(int x) { return x; }\nint main(void) { return used(1); }\n' > "$np/a.c"
    out=$("$app" "$np" --script "goto a.c#lone; state; goto a.c#used; state; goto .; state; type T; goto a.c#lone; state" 2>/dev/null | grep '^info_said' | tr '\n' '|') || true
    check "none: nothing leads to it, said on the card; not of what is used, nor of the whole project (got: $out)" '[ "$out" = "info_said used by: none found|info_said used by: none found|" ]'
    # called, but which of two definitions is meant isn't known: no line, and not "none"
    np2=$t/nonep2; mkdir -p "$np2"
    printf 'int stop(void) { return 1; }\n' > "$np2/a.c"; printf 'int stop(void) { return 2; }\n' > "$np2/b.c"; printf 'int go(void) { return stop(); }\n' > "$np2/c.c"
    out=$("$app" "$np2" --script "goto a.c#stop; state; goto b.c; state; goto c.c#go; state; pick a.c#stop; type w; state" 2>/dev/null | grep '^info_said\|^toast' | tr '\n' '|') || true
    check "none: a name with two definitions: not clear, on the card and for w (got: $out)" 'echo "$out" | grep -q "^info_said used by: not clear, as there are several definitions of one name|info_said used by: not clear, as there are several definitions of one name|info_said used by: none found|toast no path found (a name with several definitions isn.t followed)|info_said used by: not clear, as there are several definitions of one name|"'
    # some uses are known, more may be there: a + behind the number. What is called only from inside a folder doesn't count for the folder
    mkdir -p "$np2/far" "$np2/in"; printf 'int stop(void) { return 3; }\nint near(void) { return stop(); }\n' > "$np2/far/w.c"
    printf 'int twin(void) { return 1; }\n' > "$np2/in/x.c"; printf 'int twin(void) { return 2; }\n' > "$np2/in/y.c"; printf 'int ask(void) { return twin(); }\n' > "$np2/in/z.c"
    out=$("$app" "$np2" --script "goto far/w.c#stop; state; goto far/w.c#near; state; goto in; state" 2>/dev/null | grep '^info_said\|^info_count used' | tr '\n' '|') || true
    check "none: more uses than are known for sure are said to be possible (got: $out)" '[ "$out" = "info_count used by  1+|info_said used by: none found|info_said used by: none found|" ]'
    out=$("$app" "$np" --script "search zzzq; wait 1; state" 2>/dev/null | grep '^search_said' | tr '\n' '|') || true
    check "none: the search on code says it looked through names only (got: $out)" 'echo "$out" | grep -q "^search_said no name like that; the text in files isn.t searched|$"'
    out=$(on "$t/given.map" --script "goto two; state; search zzzq; wait 1; state" 2>/dev/null | grep -E '^info_said|^search_said' | tr '\n' '|') || true
    check "none: on another program's map only that it isn't known (got: $out)" '[ "$out" = "info_said used by: not known from this map|search_said nothing by that name|info_said used by: not known from this map|" ]'
    # a line to the box around it is told apart from none, and a box that uses what is in it is one that uses it
    room 'e|use|lid|box|1|said\ne|use|box|box/cup|1|said\n'
    out=$(on "$t/room.map" --script "goto box/jug; state; goto box/cup; state; goto lid; state" 2>/dev/null | grep -E '^info_said|^info_count' | tr '\n' '|') || true
    check "none: what leads to the box around it is said, and the box around it counts (got: $out)" '[ "$out" = "info_said used by: see box, the box around it|info_count used by  1 box|info_count depends on  1 box|info_said used by: not known from this map|" ]'
    # a source that ended is said over the map, and F5 opens it again; one on another machine by its connection
    printf 'remote.gn env\nremote.gn.lopan %s\n' "$made" > "$t/config/lopan/settings"
    dies="sh echo refresh gone > $t/given.map.answer; refresh"
    for place in "$t/given.map --with $made" "gn:$t/given.map"; do
        out=$("$app" $place --script "state; $dies; state; key f5; state; $dies; key f5; state; goto two; print" 2>/dev/null | grep -E '^trouble|^two' | tr '\n' '|') || true
        case "$place" in gn:*) want="the connection to gn is gone  ·  F5 connects again" ;; *) want="test-source has ended  ·  F5 starts it again" ;; esac
        check "source: one that is gone is said for as long as it is so, and F5 brings it back (got: $out)" '[ "$out" = "trouble $want|two|" ]'
    done
    rm -f "$t/config/lopan/settings" "$t/given.map.answer"
    # a source that doesn't end when it is told to doesn't hold the window
    printf '#!/bin/sh\ntrap "" TERM\n%s "$@"\nsleep 30\n' "$made" > "$t/stays"; chmod +x "$t/stays"
    from=$(date +%s)
    out=$("$app" "$t/given.map" --with "$t/stays" --script "goto two; print" 2>/dev/null) || true
    took=$(($(date +%s) - from))
    check "source: one that stays is ended when the window closes (after $took s; got: $out)" '[ "$took" -lt 12 ] && [ "$out" = two ]'
    # what is busy fades fast; and a click in the legend goes to a node lit so
    room 'node|lid|grew\nnode|box|busy\n'; mv "$t/room.map" "$t/room-0.map"
    lit() { room ""; cp "$t/room-0.map" "$t/room-2.map"; on "$t/room.map" --size 1300x860 --script "sh mv $t/room-2.map $t/room.map; refresh; $1" 2>/dev/null; }
    out=$(lit "goto box; state; wait 3; state; goto lid; state" | sed -n 's/^sel_change //p' | tr '\n' ' ')
    check "source: what is busy fades fast, what grew does not (got: $out)" '[ "$out" = "busy grew " ]'
    said=$(lit state); at=$(echo "$said" | sed -n 's/^legend_row //p')
    out="$(echo "$said" | sed -n 's/^legend //p') $(lit "click $at; print")"
    check "source: the legend has a row for each kind lit, and a click goes to a node lit so (got: $out)" 'case "$out" in "2 box" | "2 lid") ;; *) false ;; esac'
    # a box whose name says what changes in it (a count, a size) is still that box, by its id: selected, it stays so
    counts() { # SCRIPT: `more` in it is a look after which it has one line more (twice at the most)
        room 'n|pile|.|file|h1|1|1|pile, 1 line\n'; cp "$t/room.map" "$t/room-0.map"
        for n in 2 3; do room "n|pile|.|file|h$n|1|$n|pile, $n lines\n"; mv "$t/room.map" "$t/room-$n.map"; done
        mv "$t/room-0.map" "$t/room.map"
        on "$t/room.map" --size 1300x860 --script "$(echo "$1" | sed "s#more#sh mv $t/room-2.map $t/room.map; refresh#; s#more#sh mv $t/room-3.map $t/room.map; refresh#")" 2>/dev/null
    }
    out=$(counts "goto pile; print; more; print; more; print" | tr '\n' '|') || true
    check "source: a box whose name and text change stays selected (got: $out)" '[ "$out" = "pile|pile|pile|" ]'
    # and its open menu goes on being about it, as nothing is unsure there
    at=$(counts "goto pile; state" | sed -n 's/^sel_at //p') || true
    out=$(counts "goto pile; rclick $at; more; more; held; state" | sed -n 's/^held menu_node node \([^ ]*\) .*/\1/p') || true
    check "source: and so does its open menu (at $at; got: $out)" '[ "$out" = pile ]'
    # the card's numbers: on another program's map they say what they count, as a tab with the same words may stand beside
    room 'e|call|lid|box/jug|1|name\ne|use|box/jug|lid|1|name\n'
    out=$(on "$t/room.map" --script "goto lid; state" 2>/dev/null | grep '^info_count' | tr '\n' '|') || true
    code=$("$app" "$np" --script "goto a.c#main; state" 2>/dev/null | grep '^info_count' | tr '\n' '|') || true
    check "card: a number says what it counts on a source's map (got: $out), and is as it was on code (got: $code)" '[ "$out" = "info_count depends on  1 box|info_count used by  1 box|" ] && [ "$code" = "info_count depends on  1|" ]'
    # what a box is, in its source's own word: in the title, and on its card in place of the kind
    room 'a|box|what|deployment\na|lid|what|pod\na|box/jug|what|po\\nd\na|lid|pages|1\na|box/jug|pages|1\nt|lid|a line\\n|||1\nt|box/jug|a line\\n|||1\n'
    out=$(on "$t/room.map" --script "goto lid; unfold; wait 1; state; goto box; state; goto box/jug; wait 1; state" 2>/dev/null | sed -n 's/^info_meta \([^ ]*\).*/card \1/p; s/^editor_kind //p' | tr '\n' '|') || true
    check "what: a pod is said to be one, and a word of two lines is none (got: $out)" '[ "$out" = "card pod|pod|card deployment|pod|card file||" ]'
    # the editor's title is the whole name, where the source gives one to copy; else the map's
    room 'a|lid|copy:name|the whole lid\na|lid|pages|1\na|box/jug|pages|1\nt|lid|a line\\n|||1\nt|box/jug|a line\\n|||1\n'
    out=$(on "$t/room.map" --script "goto lid; unfold; wait 1; state; goto box/jug; wait 1; state" 2>/dev/null | sed -n 's/^editor_title //p' | tr '\n' '|') || true
    check "editor: its title is the whole name of the box (got: $out)" '[ "$out" = "the whole lid|jug|" ]'
    # a node read by topics (tabs): each with pages of its own, asked for only when it is opened
    # (the map is tests/log-map.sh's; $turn in a script and its words after it: the map is that from there on)
    printf 'remote.tb env\nremote.tb.lopan %s\n' "$made" > "$t/config/lopan/settings"
    log=$t/log.map turn="sh sh $here/log-map.sh $t/log.map"
    on_log() { # SIZE SCRIPT, the words for the map at the start: d/a.txt is opened, and its last state is in tab-said
        size=$1 script=$2; shift 2
        : > "$log.asked"; rm -f "$log.answer"; sh "$here/log-map.sh" "$log" "$@"
        "$app" "tb:$log" --size "$size" --script "goto d/a.txt; unfold; wait 1; $script; state" 2>/dev/null > "$t/tab-said" || true
    }
    tabbed() { # SCRIPT, words for the map: the open tab, its page and the cursor in the last state; then what was asked
        script=$1; shift; on_log 1300x860 "$script; wait 1" "$@"
        sed -n 's/^selected d.//p; s/^editor_tab 1 //p; s/^pager \([0-9]\)/page \1/p; s/^pager_cursor /at /p' "$t/tab-said" | tail -4 | tr '\n' '|'
        grep -v "panel" "$log.asked" | sed -n 's#^files.d/[ab].txt.\([0-9].*\)#\1#p' | sed 's/|*$//' | tr '\t\n' ' |' | sed 's/ |/|/g'
    }
    out=$(tabbed "wait 1")
    check "tabs: a log opens at the end of its last page, and nothing else is asked for (got: $out)" '[ "$out" = "a.txt|2 log|page 2 2|at 60 1|2 log|" ]'
    row=$(sed -n 's/^editor_tab //p' "$t/tab-said" | tr '\n' '|')
    check "tabs: their row, with what is said beside a name (got: $row)" '[ "$row" = "1 2 log|0 1 events | 3 of them|0 1 yaml | can'"'"'t be read|" ]'
    out=$(tabbed "$turn after=new; refresh"); deltas=$(grep -c '^index-delta' "$log.asked") || true
    check "tabs: at a log's end, the reader stays there as it grows, and as only what is read changed, no delta is asked for (deltas: $deltas; got: $out)" '[ "$deltas" = 1 ] && [ "$out" = "a.txt|2 log|page 2 2|at 61 1|2 log|2 log|" ]'
    out=$(tabbed "$turn pages=3; refresh")
    check "tabs: and goes on to its next page (got: $out)" 'echo "$out" | grep -q "^a.txt|3 log|page 3 3|at 60 1|"'
    out=$(tabbed "page 1; wait 1; key home; key down; key down; $turn 'before=n1 n2 n3'; refresh")
    check "tabs: elsewhere on it, the reader stays on the same cell, wherever it is now (got: $out)" 'echo "$out" | grep -q "^a.txt|2 log|page 2 1|at 6 1|"'
    out=$(tabbed "key tab; key shift+tab; key tab; wait 1; goto d/b.txt")
    check "tabs: the window stays on a topic from box to box (got: $out)" 'echo "$out" | grep -q "^b.txt|1 events|page 1 1|"'
    out=$(tabbed "type q; goto d/b.txt; type o")
    check "tabs: opened, it is on the tab the source says is first (got: $out)" 'echo "$out" | grep -q "^b.txt|3 yaml|page 3 1|"'
    out=$(tabbed "$turn pages=3; refresh; key pageup"; tabbed "$turn pages=3; refresh; page 1; wait 1; key pagedown")
    check "tabs: turned back to, a page of a log is at its end; read on to, at its start (got: $out)" 'echo "$out" | grep -q "^a.txt|3 log|page 3 2|at 60 1|.*a.txt|3 log|page 3 2|at 1 1|"'
    tabbed "type q; goto d/b.txt; unfold; wait 1; page 2; wait 1; state; key right; wait 1; state; key left" > /dev/null
    out=$(sed -n 's/^editor_size //p; s/^editor_across //p' "$t/tab-said" | tail -6 | tr '\n' '|')
    check "editor: a line of 300 letters doesn't make the window so wide; the cursor brings its end into sight, and its start (got: $out)" 'echo "$out" | grep -qE "^(1300 361)\|0\|\1\|1[0-9][0-9]\|\1\|0\|$"'
    tabbed "type q; goto d/b.txt; unfold; wait 1; page 2; wait 1; swheel 700 640 -2; wait 1; state; swheel 700 640 -900; wait 1; state; swheel 700 640 900" > /dev/null
    out=$(sed -n 's/^editor_across //p' "$t/tab-said" | tail -3 | tr '\n' '|')
    check "editor: Shift and the wheel read it sideways, and stop at both ends (got: $out)" 'echo "$out" | grep -qE "^12\|1[0-9][0-9]\|0\|$"'
    out=$(tabbed "page tab events; wait 1; $turn without=events; refresh")
    check "tabs: a tab that goes leaves the reader on the one the node opens on (got: $out)" 'echo "$out" | grep -q "^a.txt|2 log|page 2 2|"'
    link=$(tabbed "page tab events" > /dev/null; sed -n 's/^pager_link //p' "$t/tab-said" | tail -1)
    out=$(tabbed "page tab events; wait 1; click $link")
    check "tabs: a link leads into a tab, to a cell (got: $out)" 'echo "$out" | grep -q "^b.txt|1 log . none|page 1 1|at 40 1|"'
    page='page 1 of events\n'; printf 'files ok\nt\td/a.txt\t%s\t\t\t1\n' "$page" > "$t/mute" # (it forgets to say which tab that is of)
    out=$(tabbed "sh cp $t/mute $log.answer; page tab events; wait 1; state; $turn after=new; refresh")
    missed=$(grep -c '^pager_missing' "$t/tab-said") || true
    check "tabs: a page that doesn't come is said, and comes with the next change (said: $missed times; got: $out)" '[ "$missed" = 1 ] && echo "$out" | grep -q "^a.txt|1 events . 3 of them|page 1 1|at 2 1|"'
    at=$(tabbed "wait 1" > /dev/null; sed -n 's/^editor_tab_at \(.*\) yaml$/\1/p' "$t/tab-said" | tail -1)
    out=$(tabbed "click $at")
    check "tabs: a click opens one (got: $out)" 'echo "$out" | grep -q "^a.txt|1 yaml . can.t be read|page 1 1|"'
    # another project: what was read of the last one doesn't stand over it, though it has a file of that name; the same one
    # opened again (another connection to it): read on
    mkdir -p "$t/other/d"; echo 'int a;' > "$t/other/d/a.txt"
    out=$(tabbed "open $t/other; wait 1; state; open tb:$log; wait 1" > /dev/null; grep -c "^editor_title" "$t/tab-said") || true
    again=$(tabbed "open tb:$log; wait 1" > /dev/null; sed -n 's/^editor_title //p' "$t/tab-said" | tail -1)
    check "tabs: another project opened, the editor is closed (left open: $out); the same again, it is not (got: $again)" '[ "$out" = 0 ] && [ "$again" = a.txt ]'
    # the wheel moves the text and leaves the cursor: the first arrow goes on from what is seen, and the text stays
    seen() { # SCRIPT: how far the page is scrolled and where the cursor is, in each state
        tabbed "$1" > /dev/null
        sed -n 's/^bar page [0-9]* [0-9]* [0-9]* /from /p; s/^pager_cursor \([0-9]*\) .*/at \1/p' "$t/tab-said" | tr '\n' ' '
    }
    set -- $(seen "wheel 300 700 8; wait 0.2; state; key up; state; key up")
    before=$2 was=$4 after=$6 first=$8 second=${12}
    check "keys: after the wheel the first arrow takes the cursor to what is seen, the next goes on (page from $before, $after; cursor $was, $first, $second)" \
        '[ "$before" -lt 40 ] && [ "$was" = 60 ] && [ "$after" = "$before" ] && [ "$first" -gt "$before" ] && [ "$first" -lt 60 ] && [ "$second" = $((first - 1)) ]'
    set -- $(seen "key home; wheel 300 700 -5; wait 0.2; state; key down")
    from=$2 after=$6 at=$8
    check "keys: ... and downwards from the top of it (page from $from, $after; cursor $at)" '[ "$from" -gt 5 ] && [ "$after" = "$from" ] && [ "$at" = $((from + 1)) ]'
    set -- $(seen "key up; key up; wait 0.2; state; key up")
    first=$4 second=$8
    check "keys: ... in sight already, it goes a line as ever (got: $first, $second)" '[ "$first" = 58 ] && [ "$second" = 57 ]'
    # Enter on a link of the page, where there is no panel to go into
    out=$(tabbed "key tab; wait 1; key enter; wait 1")
    check "keys: Enter follows a link of a page without a panel, into its tab and to its cell (got: $out)" 'echo "$out" | grep -q "^b.txt|1 log | none|page 1 1|at 40 1|"'
    # a box with nothing to read says so, and doesn't show another's text; no key goes to what isn't seen, and it is there again with its box
    shows() { # SCRIPT: what the editor is about in each state: a box without a text, or a tab and where one is in it
        tabbed "$1" > /dev/null
        sed -n 's/^editor_nothing /nothing on /p; s/^editor_tab 1 [0-9]* /tab /p; s/^pager_cursor /at /p; s/^find [01] .*/searching/p' "$t/tab-said" | tr '\n' '|'
    }
    out=$(shows "key up; key up; wait 1; goto d; wait 1; key down; type e; type 95; key enter; type /; type x; key pageup; state; goto d/a.txt; wait 1")
    check "nothing to read: said, and the text before it stays as it was (got: $out)" '[ "$out" = "nothing on d|at 58 1|tab log|at 58 1|" ]'
    check "nothing to read: and nothing was written nor turned meanwhile" '! grep -q "^edit" "$log.asked" && ! grep -q "a.txt.1" "$log.asked"'
    out=$(shows "goto d; wait 1; state; goto d/b.txt; wait 1")
    check "nothing to read: a box that has something is read at once (got: $out)" 'case "$out" in "nothing on d|at 60 1|tab log"*) ;; *) false ;; esac'
    # a search in the editor: / where it has the keys, and it says what it looks through
    found() { # SCRIPT: each state's find line (the box has the keys, only matching lines, rows shown, words, which of how many), and the cursor
        tabbed "$1" > /dev/null
        sed -n 's/^pager_cursor /at /p; /^find [01]/p' "$t/tab-said" | tail -2 | tr '\n' '|'
    }
    out=$(found "type /; type 5")
    check "find: from a log's end, what was last (got: $out)" '[ "$out" = "at 59 7|find 1 0 60 5 | 16 of 16 on this page|" ]'
    out=$(found "type /; type entry 5; key shift+enter; key shift+enter; key enter")
    check "find: Enter the next, Shift+Enter the one before (got: $out)" '[ "$out" = "at 58 1|find 1 0 60 entry 5 | 10 of 11 on this page|" ]'
    out="$(found "type /; type ENTRY")$(found "type /; type zzz; key ctrl+l; type 1; key backspace")"
    check "find: a capital finds only itself; no line left is said, and nothing is changed there (got: $out)" '[ "$out" = "at 60 1|find 1 0 60 ENTRY | none on this page|at 60 1|find 1 1 0 zzz | none on this page|" ]'
    out=$(found "type /; type 5; key ctrl+l; key up; key up; key up")
    check "find: only matching lines, and the arrows go over the others (got: $out)" '[ "$out" = "at 56 1|find 0 1 15 5 | 13 of 16 on this page|" ]'
    out=$(found "type /; type 5; key ctrl+l; key end; $turn 'after=66 75'; refresh")
    check "find: it goes on as the log grows, and the reader with it (got: $out)" '[ "$out" = "at 62 1|find 0 1 16 5 | 17 of 17 on this page|" ]'
    out=$(found "type /; type 7; key tab; wait 1; key shift+tab; wait 1; goto d/b.txt; wait 1; wait 1")
    check "find: it stays from tab to tab and box to box (got: $out)" 'echo "$out" | grep -q "^at 7 7.find 1 0 60 7 | 1 of 6|$"'
    out=$(tabbed "type /; type 5; key escape; state; key escape; type /; type b" > /dev/null; sed -n 's/^\(find\) .*/\1/p; s/^pager_focused/keys/p; s/^search_row \([^\t]*\).*/map \1/p' "$t/tab-said" | tr '\n' '|')
    check "find: Esc ends it, Esc again gives the keys to the map, and / is the map's there (got: $out)" '[ "$out" = "keys 1|map b.txt|keys 0|" ]'
    out=$(found "key escape; key ctrl+f; type 7")
    check "find: Ctrl+F is the editor's from the map, too (got: $out)" 'echo "$out" | grep -q "find 1 0 60 7 | 6 of 6"'
    out=$(tabbed "type /; type 58; key ctrl+l; key escape; wait 1" > /dev/null; sed -n 's/^pager_cursor //p' "$t/tab-said")
    check "find: put away, all lines are there again and the reader on theirs (got: $out)" '[ "$out" = "58 7" ]'
    # the names in the row of tabs stand still, whichever is chosen: a bold one takes no more room
    places=$(for tab in log events yaml; do
        tabbed "page tab $tab; wait 1" > /dev/null
        sed -n 's/^editor_tab_at //p' "$t/tab-said" | tr '\n' '|'; echo
    done | sort -u)
    check "tabs: none moves when another is chosen ($(echo "$places" | tr '\n' ' '))" '[ "$(echo "$places" | wc -l)" = 1 ] && echo "$places" | grep -q "log|.*events|.*yaml|"'
    # more of them than there is room for: the row moves only for one that isn't wholly in sight
    room "$(for n in $(seq 12); do printf 't|lid|a line\\\\n|||1|topic number %s\\n' $n; done)\n"; printf 'a\tlid\ttabs\t%s\n' "$(for n in $(seq 12); do printf '%s' "topic number $n\\t1\\n"; done)" >> "$t/room.map"
    out=$(on "$t/room.map" --size 1000x860 --script "goto lid; unfold; wait 1; state; page tab topic number 3; wait 1; state; page tab topic number 9; wait 1; state; page tab topic number 8; wait 1; state; page tab topic number 1; wait 1; state" 2>/dev/null | awk '/^selected/ { if (n++) printf "|"; next } /^editor_tab_at/ { if (!($2 in seen)) printf "%s:%s ", $6, $2 }')
    first=$(echo "$out" | cut -d'|' -f1); later=$(echo "$out" | cut -d'|' -f3)
    check "tabs: the row stands still while the chosen one is in sight ($out)" '[ -n "$first" ] && [ "$first" = "$(echo "$out" | cut -d"|" -f2)" ] && [ "$first" != "$later" ] && [ "$later" = "$(echo "$out" | cut -d"|" -f4)" ] && [ "$first" = "$(echo "$out" | cut -d"|" -f5)" ]'
    # a tab whose source can look through all of it (its flag `find`): asked when Enter says so, and Esc leads back
    all_of() { # SCRIPT, how many lines of: what was found in all of it, the bar, the cursor and the page, in the last state; then what was asked
        words=$(echo "$1" | sed 's/^.*type \/; type \([^;]*\).*/\1/')
        tabbed "$1" flags=find "find=$words" > /dev/null
        sed -n '/^state/d; s/^pager \([0-9]\)/page \1/p; s/^pager_cursor /at /p; /^find_all [0-9]/p; s/^find [01] [01] [0-9]* //p' "$t/tab-said" | tail -${2:-3} | tr '\n' '|'
        sed -n 's#^files.d/[ab].txt.\([0-9].*find.*\)#\1#p' "$log.asked" | sed 's/|*$//' | tr '\t\n' ' |' | sed 's/ |/|/g'
    }
    out=$(all_of "type /; type person 7")
    check "find in all: offered, and nothing is asked while one types (got: $out)" '[ "$out" = "page 2 2|at 60 13|person 7 | none on this page|" ] && grep -q "^find_all_at" "$t/tab-said"'
    out=$(all_of "type /; type person 7; key enter; wait 1" 4)
    check "find in all: Enter where nothing matches asks the source, and shows its page (got: $out)" '[ "$out" = "page 2 1|at 2 1|find_all 1 2 person 7|person 7 | looked through all|1 log find person 7|" ]'
    out=$(all_of "type /; type person 7; key enter; wait 1; key down; key pagedown; wait 1; refresh" 4)
    check "find in all: its pages are turned (got: $out)" 'case "$out" in "page 2 2|at 2 1|find_all 2 2 person 7|person 7 | looked through all|1 log find person 7|2 log find person 7|"*) ;; *) false ;; esac'
    out=$(all_of "page 1; wait 1; key home; key down; key down; type /; type person 7; key enter; wait 1; key escape; wait 1" 2)
    check "find in all: Esc leads back to the page and the cell (got: $out)" '[ "$out" = "page 2 1|at 3 1|1 log find person 7|" ] && ! grep -q "^find" "$t/tab-said"'
    out=$(all_of "type /; type entry 5; key enter; wait 1")
    check "find in all: with a match on the page Enter goes to the next (got: $out)" 'case "$out" in "page 2 2|at 5"*"|") ;; *) false ;; esac; ! grep -q "find.entry" "$log.asked"'
    out=$(all_of "type /; type entry 5; key ctrl+enter; wait 1" 4)
    check "find in all: ... and Ctrl+Enter asks all the same (got: $out)" 'case "$out" in *"find_all 1 2 entry 5|entry 5 | looked through all|1 log find entry 5|") ;; *) false ;; esac'
    set -- $(all_of "type /; type entry 5" > /dev/null; sed -n 's/^find_all_at //p' "$t/tab-said")
    out=$(all_of "type /; type entry 5; click ${1:-0} ${2:-0}; wait 1" 1)
    check "find in all: ... and so does a click on the words (got: $out)" '[ "$out" = "entry 5 | looked through all|1 log find entry 5|" ]'
    out=$(all_of "type /; type zzz; key enter; wait 1; key tab; wait 1; key shift+tab; wait 1" 2)
    check "find in all: another tab ends it (got: $out)" '! grep -q "^find_all " "$t/tab-said" && case "$out" in "at 60 1|zzz | none on this page|"*) ;; *) false ;; esac'
    out=$(tabbed "type /; type person 7; key enter; key ctrl+enter; wait 1")
    check "find in all: a source that doesn't say it can is never asked (got: $out)" '! grep -q "find" "$log.asked" && ! grep -q "^find_all" "$t/tab-said"'
    # a panel in parts, as the made-up map has it: what the window is tried on is as docs/remote.md has it
    for how in 1 old bare; do sh "$here/log-map.sh" "$t/parts-$how.map" parts=$how; done
    parted() { # KEY, FILE, =old: the panel about it in d/FILE.txt, its lines, then its spans after a line ----, fields parted by |
        grep "^t	d/$2.txt	.*	1	rows	panel	$1$" "$t/parts-${3:-1}.map" |
            awk -F'\t' '{ n = split($3, l, /\\n/); for (i = 1; i < n; i++) print l[i]; print "----"; n = split($4, l, /\\n/); for (i = 1; i < n; i++) { gsub(/\\t/, "|", l[i]); print l[i] } }'
    }
    wrong=$(for k in 1 2 3 4 5 6 8; do for f in a b; do parted k$k $f | awk -F'|' -v of="k$k of $f" '
        /^----$/ && !spans { spans = 1; next }
        !spans { line[++n] = $0; next }
        { what = substr(line[$1], $2, $3); own = $2 == 1 && $3 == length(line[$1]) }
        length(what) != $3 || what ~ /^ | $/ { print of ": " $0 " is on [" what "]" }
        $4 == 6 && !own { print of ": a heading is not its whole line: " $0 }
        $4 == 6 { from = line[$1] ~ /  / ? $1 : 0; next } # a table begins, or a part
        from && line[$1 - 1] == "" { from = 0 }
        from && $2 > 1 && !($5 && substr(line[$1], 1, $2 - 1) ~ /^ *$/) && substr(line[from], $2 - 1, 2) !~ /^ [^ ]$/ { print of ": no column begins there: " $0 }
    '; done; done)
    check "parts: the made-up panel: each mark is on a word, a heading on its line, a cell under its column's name ($wrong)" '[ -z "$wrong" ]'
    out=$(for k in k3:a k3:b k5:a k6:a k7:a; do parted ${k%:*} ${k#*:} | awk -F'|' -v k=$k '/^----$/ && !s { s = 1; next } !s { l[++n] = $0; next } $4 == 6 && l[$1] !~ /   */ { p = p " " l[$1] "," } END { print k, n + 0 p }'; done | tr '\n' '|')
    check "parts: and which there are of which KEY (got: $out)" '[ "$out" = "k3:a 19 fields, read as, source,|k3:b 16 fields, read as,|k5:a 9 read as, source,|k6:a 1|k7:a 0|" ]'
    out=$(parted k3 a | sed -n '/^name/,/^$/p' | sed -n 's/^\( *\)\([a-z]*\).*/\1\2/p' | tr '\n' '|'); edits=$(parted k3 a | grep -c '|e:k2$')
    check "parts: its table has rows in a row, and one in one of those, and a value to change (got: $out)" '[ "$out" = "name|title|count|home|  city|  zip|    code|next||" ] && [ "$edits" = 1 ]'
    check "parts: a source from before them says the same, but for the words of its tabs" \
        '[ "$(parted k3 a)" = "$(parted k3 a old)" ] && [ "$(for f in 1 old; do grep "	tabs	" "$t/parts-$f.map" | grep -c "parts\|tint"; done | tr "\n" " ")" = "2 0 " ]'
    out=$(on "$t/parts-old.map" --size 1300x860 --script "goto d/a.txt; unfold; wait 1; key down; key down; wait 1; state" 2>/dev/null | sed -n 's/^\(panel [0-9]* .*\)/\1/p; s/^editor_tab \([01]\) 1 /tab \1 /p' | tr '\n' '|')
    check "parts: of such a source the window shows all of the panel, one part under the other (got: $out)" '[ "$out" = "tab 1 rows|tab 0 bytes|panel 19 0 k3 | about k3|" ]'
    # the window shows its parts as tabs, stays on the one chosen, and folds what a row holds
    printf 'editor-size 0 460\n' > "$t/parts-set"
    in_parts() { # SCRIPT: the parts (the one shown in brackets), then the rows that hold others (+ open, - closed), of the last state
        : > "$t/parts-1.map.asked"
        LOPAN_SETTINGS="$t/parts-set" on "$t/parts-1.map" --size 1300x860 --script "goto d/a.txt; unfold; wait 1; wait 1; $1; state" 2>/dev/null > "$t/parts-said" || true
        awk '/^selected/ { a = b = "" } /^part 1/ { sub(/^part 1 [0-9]+ [0-9]+ /, ""); a = a "[" $0 "] " } /^part 0/ { sub(/^part 0 [0-9]+ [0-9]+ /, ""); a = a $0 " " }
             /^fold/ { b = b ($2 ? "+" : "-") $5 } END { print a b }' "$t/parts-said"
    }
    down() { seq "$1" | sed 's/.*/key down;/' | tr '\n' ' '; }
    out=$(in_parts "key home; wait 1; wait 1")
    check "parts: the headings are tabs, the first is open, the row that holds others is folded (got: $out)" '[ "$out" = "[fields] read as source -3" ]'
    check "parts: such a panel has half of the width, for its tables" '[ "$(sed -n "s/^panel_edge \([0-9]*\) .*/\1/p" "$t/parts-said" | tail -1)" = 650 ]'
    fold=$(sed -n 's/^fold . \([0-9]* [0-9]*\) .*/\1/p' "$t/parts-said" | tail -1); as=$(sed -n 's/^part 0 \([0-9]* [0-9]*\) read as/\1/p' "$t/parts-said" | tail -1)
    places() { sed -n 's/^part [01] \([0-9]* [0-9]* .*\)/\1/p' "$t/parts-said" | tail -3 | tr '\n' '|'; } # where each stands
    before=$(places); in_parts "click $as; wait 1" > /dev/null; after=$(places)
    check "parts: none moves when another is chosen ($before then $after)" '[ -n "$before" ] && [ "$before" = "$after" ]'
    src=$(sed -n 's/^part 0 \([0-9]* [0-9]*\) source/\1/p' "$t/parts-said" | tail -1)
    out=$(in_parts "key home; wait 1; wait 1; click $fold; wait 1")
    check "parts: its triangle opens it, and what is in it that holds others is folded in turn (got: $out)" '[ "$out" = "[fields] read as source +3-1" ]'
    value="$((${fold% *} + 330)) ${fold#* }"
    out=$(in_parts "key home; wait 1; wait 1; click $value; wait 1"); again=$(in_parts "key home; wait 1; wait 1; click $value; wait 1; click $value; wait 1")
    check "parts: so does a click on its value, and another closes it (got: $out, $again)" '[ "$out" = "[fields] read as source +3-1" ] && [ "$again" = "[fields] read as source -3" ]'
    out=$(in_parts "key home; wait 1; wait 1; click $fold; refresh; wait 1; refresh; wait 1; $(down 1) wait 1; wait 1")
    check "parts: opened it stays so, read again and from cell to cell (got: $out)" '[ "$out" = "[fields] read as source +3-1" ]'
    out=$(in_parts "key home; wait 1; wait 1; click $as; $(down 3) wait 1; wait 1; goto d/b.txt; wait 1; wait 1; key home; wait 1; wait 1")
    check "parts: the one chosen stays, from cell to cell and box to box (got: $out)" '[ "$out" = "fields [read as] " ]'
    out=$(in_parts "key home; wait 1; wait 1; click $src; goto d/b.txt; wait 1; wait 1; key home; wait 1; wait 1; state; goto d/a.txt; wait 1; wait 1; key home; wait 1; wait 1")
    there=$(grep -n '^selected\|^part 1' "$t/parts-said" | sed 's/.*selected d/box d/; s/.*part 1 [0-9]* [0-9]* //' | tr '\n' ' ')
    check "parts: where it isn't there the first is shown, and it comes back where it is (got: $there)" '[ "$there" = "box d/b.txt fields box d/a.txt source " ]'
    out=$(in_parts "key home; $(down 4) wait 1; wait 1"); none=$(in_parts "key home; $(down 5) wait 1; wait 1")
    check "parts: a cell without the first opens on the next, and one without any has no tabs (got: $out and [$none])" '[ "$out" = "[read as] source " ] && [ -z "$none" ]'
    out=$(on "$t/parts-bare.map" --size 1300x860 --script "goto d/a.txt; unfold; wait 1; wait 1; key home; $(down 4) wait 1; wait 1; state" 2>/dev/null | sed -n 's/^part 1 [0-9]* [0-9]* //p; s/^head_line panel/over it line/p' | tr '\n' ' ')
    check "parts: a part's name isn't put over its rows in place of the table's head (got: $out)" '[ "$out" = "read as " ]'
    out=$(in_parts "key home; wait 1; wait 1; key enter; key tab; wait 1; state; key shift+tab; key home; $(down 2) key space; wait 1")
    check "parts: in the panel Tab goes on to the next, and Space opens the row one is on (got: $out)" 'grep -q "^part 1 [0-9]* [0-9]* read as" "$t/parts-said" && [ "$out" = "[fields] read as source +3-1" ]'
    # opened by the mouse the keys are the panel's: Down goes into the row, and nothing is typed on the page
    in_parts "key home; wait 1; wait 1; click $fold; key down; wait 1; wait 1" > /dev/null
    on=$(sed -n 's/^panel_cursor //p' "$t/parts-said" | tail -1); has=$(sed -n 's/^panel [0-9]* \([01]\) .*/\1/p' "$t/parts-said" | tail -1)
    out=$(awk '/^part 1/ { p = $5 } /^fold/ { f = f $2 } END { print p, f }' "$t/parts-said")
    check "parts: a row opened by the mouse, Down goes into it (on line $on, the keys the panel's: $has; $out)" '[ "$has" = 1 ] && [ "$out" = "fields 10" ]'
    in_parts "key home; wait 1; wait 1; click $as; wait 1; key down; wait 1" > /dev/null
    check "parts: nor does a click on a tab give the keys to the page" '[ "$(sed -n "s/^panel [0-9]* \([01]\) .*/\1/p" "$t/parts-said" | tail -1)" = 1 ]'
    # a field gone to in the panel takes the page's cursor along: one thing is lit, and the panel stays as it was
    in_parts "key home; wait 1; wait 1; click $fold; wait 1; key enter; key home; key down; wait 1; wait 1; wait 1" > /dev/null
    out=$(sed -n 's/^lit \(.*\) |.*/\1/p' "$t/parts-said" | tail -1); page=$(sed -n 's/^pager_cursor //p' "$t/parts-said" | tail -1)
    check "parts: on a field in the panel, the page's cursor is on it, too (lit $out, page at $page)" '[ "$out" = "k${page%% *}" ] && [ "$(sed -n "s/^fold \([01]\).*/\1/p" "$t/parts-said" | tail -2 | tr -d "\n")" = 10 ]'
    in_parts "key home; wait 1; wait 1; click $fold; wait 1; type e; type 9; key escape; key up; wait 1; wait 1; type e; type 7; key enter; wait 1" > /dev/null
    check "parts: with rows open, e writes to the row it is on (asked: $(grep '^edit' "$t/parts-1.map.asked" | tr '\n' ' '))" '[ "$(grep -c "^edit" "$t/parts-1.map.asked")" = 1 ] && grep "^edit" "$t/parts-1.map.asked" | grep -q "e:k2.*7"'
    # its panel: more about the cell under the cursor, asked for when the cursor rests there
    echo 'fresh\n' > "$t/fresh"
    paneled() { # SCRIPT, words for the map: the panel in the last state (its lines, who has the keys, the cell, its first line), its cursor; then what was asked of it
        tabbed "$@" > /dev/null
        sed -n '/^selected/h; /^panel /p; s/^panel_cursor /at /p; s/^pager_editing 1 /typing /p' "$t/tab-said" | tail -3 | tr '\n' '|'
        sed -n 's/^files.d\/a.txt.\([0-9]\).log.panel.\(.*\)/ask \1 \2/p; s/^edit.write.\(e:[a-z0-9]*\)..\(.*\)/write \1 \2/p' "$log.asked" | tr '\t' ' ' | sed 's/[[:space:]|]*$//; s/ 0$//' | tr '\n' '|' # (which of those with a key: said if it isn't the first)
    }
    out=$(paneled "wait 1")
    check "panel: what there is to say about the cell the cursor is on (got: $out)" '[ "$out" = "panel 3 0 k60 | about k60|at 2 15|ask 2 k60|" ]'
    out=$(paneled "key up; key up; wait 1; key up; key up; wait 1")
    check "panel: asked for where the cursor rests, not on the way (got: $out)" '[ "$out" = "panel 3 0 k56 | about k56|at 2 15|ask 2 k58|ask 2 k56|" ]'
    out=$(paneled "wait 1; key up; key up; key up; wait 1")
    check "panel: nothing to say, and there is none (got: $out)" '[ "$out" = "ask 2 k60|ask 2 k57|" ]'
    out=$(paneled "wait 1; key enter; key down; $turn panel=$t/fresh; refresh; wait 1")
    check "panel: asked for again when something changed, the reader where they were in it (got: $out)" '[ "$out" = "panel 4 1 k60 | fresh|at 4 7|ask 2 k60|ask 2 k60|" ]'
    out=$(paneled "wait 1; key enter; key down; type e; type 9; $turn panel=$t/fresh; refresh; wait 1")
    check "panel: a value being typed there goes with its cell (got: $out)" '[ "$out" = "typing 9|panel 4 1 k60 | fresh|at 4 7|ask 2 k60|ask 2 k60|" ]'
    out=$(paneled "wait 1; key enter; key down; key enter; type 42; key enter")
    check "panel: a value is changed there (got: $out)" 'echo "$out" | grep -q "|write e:k60 42|"'
    out=$(tabbed "wait 1; key enter; key enter; wait 1")
    check "panel: Enter goes in, and there along a link, into a tab (got: $out)" 'echo "$out" | grep -q "^b.txt|1 events|page 1 1|"'
    link=$(paneled "wait 1" > /dev/null; sed -n 's/^panel_link //p' "$t/tab-said" | tail -1)
    out=$(tabbed "wait 1; click $link; wait 1")
    check "panel: and so does a click (got: $out)" 'echo "$out" | grep -q "^b.txt|1 events|page 1 1|"'
    out=$(paneled "wait 1; key enter; key escape; key up; wait 1")
    check "panel: Esc gives the keys back to the page (got: $out)" '[ "$out" = "panel 3 0 k59 | about k59|at 2 15|ask 2 k60|ask 2 k59|" ]'
    out=$(paneled "wait 1; key tab; wait 1")
    check "panel: a tab without one has none (got: $out)" '[ "$out" = "ask 2 k60|" ]'
    forget() { sed '/^editor-/d' "$t/config/lopan/settings" > "$t/settings.new"; mv "$t/settings.new" "$t/config/lopan/settings"; }
    # two rows with one key: the panel is told which of them, and tells them apart
    twins="$turn before=60 which=WHICH; refresh; wait 1; key end; wait 1"
    out=$(paneled "$(echo "$twins" | sed s/WHICH//); key home; wait 1")
    check "panel: of two rows with one key it is told which (got: $out)" '[ "$out" = "panel 3 0 k60 | about k60|at 2 15|ask 2 k60 1|ask 2 k60|" ]'
    out=$(paneled "$(echo "$twins" | sed s/WHICH/no/)")
    check "panel: a source that says nothing of which is believed (got: $out)" 'echo "$out" | grep -q "^panel 3 0 k60 | about k60|"'
    # a link to what is not on the map: a source that can bring it does, and the editor goes on to the row
    link=$(tabbed "page tab events" > /dev/null; sed -n 's/^pager_link //p' "$t/tab-said" | tail -1)
    linked() { # WHICH, SCRIPT: the link so many lines under the first of the events followed, then where one is, in the map, the editor and the panel
        : > "$log.asked"; sh "$here/log-map.sh" "$log"
        "$app" "tb:$log" --size 1300x860 --script "goto d/a.txt; unfold; wait 1; key tab; wait 1; click ${link% *} $((${link#* } + $1 * 17)); $2 state" -- "${3-flags=find}" 2>/dev/null |
            sed -n 's/^selected /on /p; s/^editor_tab 1 1 /tab /p; s/^pager_cursor /at /p; s/^\(panel [0-9]\)/\1/p; s/^toast \(not on.*\)/\1/p; s/^seeking /seeking /p' | tr '\n' '|'
    }
    out=$(linked 2 "$turn with=far; refresh; wait 0.1;")
    check "link: to what isn't on the map: it comes, the editor stands on the row, its panel at once (got: $out)" '[ "$out" = "on d/far.txt|tab log|at 40 1|panel 3 0 k40 | about k40|" ]'
    out=$(linked 3 "refresh; refresh; refresh; refresh;")
    check "link: what never comes is let go with a word, and one is where one was (got: $out)" 'echo "$out" | grep -q "^on d/a.txt|not on the map now|"'
    out=$(linked 2 "goto d/b.txt; $turn with=far; refresh; wait 1;")
    check "link: gone elsewhere meanwhile, one stays there (got: $out)" 'echo "$out" | grep -q "^on d/b.txt|" && ! echo "$out" | grep -q "k40"'
    # a search that finds rows on pages: Enter opens the editor on the row, of a box on the map or of one that has yet to come
    { printf 'find|row|0\n'; for hit in 'a|log|1|k40' 'a|log|2|k50' 'a|no such|3|k1' 'far|log|1|k40' 'lost|log|1|k40'; do echo "find|row|d/${hit%%|*}.txt|an event|row|d > somewhere|${hit#*|}"; done; } | map "$t/rows"
    rowed() { # KEYS after the answer, SCRIPT before the search
        : > "$log.asked"; sh "$here/log-map.sh" "$log"; cat "$t/rows" >> "$log"
        "$app" "tb:$log" --size 1300x860 --script "refresh; $2 type /; type row; wait 1; $1 wait 1; state" -- flags=find 2>/dev/null |
            sed -n 's/^selected /on /p; s/^editor_tab 1 [0-9]* /tab /p; s/^pager_cursor /at /p; s/^find_row /row /p; s/^toast \(tb found.*\)/\1/p' | tr '\n' '|'
    }
    out=$(rowed "" "")
    check "find: rows on pages are listed each by itself (got: $out)" 'echo "$out" | grep -qF "row d/a.txt log 1 k40|row d/a.txt log 2 k50|row d/a.txt no such 3 k1|row d/far.txt log 1 k40|"'
    out=$(rowed "key enter;" "")
    check "find: Enter on one opens the editor on it (got: $out)" '[ "$out" = "on d/a.txt|tab log|at 40 1|" ]'
    asked=$(grep -v panel "$log.asked" | grep -c '^files.d/a.txt.[0-9]') || true
    check "find: and asks for that page alone (asked: $asked)" '[ "$asked" = 1 ]'
    out=$(rowed "key down; key enter;" "goto d/a.txt; unfold; wait 1; page tab events; wait 1; key escape;")
    check "find: with the editor open on another tab, it goes there (got: $out)" '[ "$out" = "on d/a.txt|tab log|at 50 1|" ]'
    out=$(rowed "key down; key down; key enter;" "")
    check "find: a tab that isn't there: the one the box opens on (got: $out)" 'echo "$out" | grep -q "^on d/a.txt|tab log|"'
    out=$(rowed "key down; key down; key down; key enter; $turn with=far; refresh; wait 0.1;" "")
    check "find: in a box that isn't on the map: it comes, and the editor opens on the row (got: $out)" '[ "$out" = "on d/far.txt|tab log|at 40 1|" ]'
    out=$(rowed "key up; key enter; refresh; refresh; refresh; refresh;" "goto d/b.txt;")
    check "find: ... that never comes: said, and nothing is opened (got: $out)" '[ "$out" = "on d/b.txt|tb found it, but did not put it on the map|" ]'
    out=$(linked 2 "refresh; wait 1;" flags=)
    check "link: a source that can't bring it is not asked (got: $out)" 'echo "$out" | grep -q "^on d/a.txt|not on the map now|"'
    # at the foot of the map: wide enough for the panel beside the page
    at_foot() { forget; printf 'editor-size 0 460\n' >> "$t/config/lopan/settings"; }
    at_foot
    # more than the panel has room for: its lines wrap, the wheel over it reads on, its edge can be drawn
    for n in $(seq 1 60); do printf '%s' "name$n  /a/long/path/to/something/that/no/panel/is/wide/enough/for/because/it/goes/on/and/on/$n\\n"; done > "$t/long-panel"
    long() { # SIZE SCRIPT, words for the map: rows, and the first in sight, of each state
        size=$1 script=$2; shift 2; on_log "$size" "wait 1; $script" "panel=$t/long-panel" "$@"
        sed -n 's/^panel_rows //p' "$t/tab-said" | tr '\n' '|'
    }
    edge=$(long 1300x860 "wait 1" > /dev/null; sed -n 's/^panel_edge //p' "$t/tab-said" | tail -1)
    ex=${edge% *}; ey=${edge#* }; over="$((ex + 60)) $((ey + 60))"
    out=$(long 1300x860 "state; wheel $over -3; wait 1; state; wheel $over -900; wait 1; state; wheel $over 900; wait 1")
    all=${out%% *}
    check "panel: its 63 lines wrap, and the wheel over it reads to the end and back, without a click (got: $out)" \
        '[ "$all" -ge 150 ] && echo "$out" | grep -qE "^$all 0\|$all 9\|$all [12][0-9][0-9]\|$all 0\|$"'
    across=$(sed -n 's/^pager_cursor //p' "$t/tab-said" | sort -u | wc -l)
    check "panel: and the page beside it stays where it is" '[ "$across" -eq 1 ]'
    out=$(long 1300x860 "state; drag $((ex + 1)) $((ey + 90)) $((ex - 300)) $((ey + 90)); wait 1")
    check "panel: drawn wider at its edge, its lines take fewer rows (got: $out)" '[ "${out%% *}" -gt "$(echo "$out" | cut -d"|" -f2 | cut -d" " -f1)" ]'
    at_foot
    mv=; for i in $(seq 1 12) $(seq 11 -1 0); do mv="$mv move $((ex + 1 + i * 12)) $((ey + 90)); state;"; done
    out=$(long 1300x860 "wheel $over -4; state; press $((ex + 1)) $((ey + 90)); $mv release $((ex + 1)) $((ey + 90)); wait 1")
    first=${out%%|*}; last=${out%|}; last=${last##*|}
    check "panel: its edge drawn there and back in small steps, it is where it was in its text (got: $first, then $last)" '[ -n "$first" ] && [ "$first" = "$last" ]'
    at_foot
    # settings that can't be written (a package manager's): what the reader draws and closes holds all the same
    if [ "$(id -u)" != 0 ]; then
        chmod 444 "$t/config/lopan/settings"; chmod 555 "$t/config/lopan"
        out=$(long 1300x860 "type \\; wait 1; state; type \\; wait 1; state; drag $((ex + 1)) $((ey + 90)) $((ex - 200)) $((ey + 90)); wait 1" > /dev/null; sed -n 's/^panel_edge /at /p; s/^selected.*/state/p' "$t/tab-said" | tr '\n' '|')
        chmod 755 "$t/config/lopan"; chmod 644 "$t/config/lopan/settings"
        check "layout: with settings that can't be written, the panel closes, comes back and is drawn all the same (got: $out)" '[ "$(echo "$out" | sed "s/ $ey|/|/g")" = "state|state|at $ex|state|at $((ex - 200))|" ]'
    fi
    out=$(long 540x700 "key enter; wait 1; state; key pageup; wait 1; state; key pagedown; wait 1" | tr '|' ' ')
    check "panel: beneath the page in a narrow window: Page Up and Down read it, and turn no page (got: $out)" \
        '[ "$(echo $out | cut -d" " -f4)" -lt "$(echo $out | cut -d" " -f2)" ] && [ "$(echo $out | cut -d" " -f6)" -gt "$(echo $out | cut -d" " -f4)" ] && grep -q "^pager 2 2" "$t/tab-said"'
    out=$(long 1300x860 "key enter; wait 1; state; key home; key down; key down; key down; wait 1")
    check "panel: Enter brings its first link into sight, far down (got: $out)" '[ "$(echo "$out" | cut -d"|" -f1 | cut -d" " -f2)" -gt 100 ]'
    at_foot
    # the bar at a text's right is held, and beside its handle a click goes on by what is in sight
    bar=$(long 1300x860 "wait 1" > /dev/null; sed -n 's/^bar panel //p' "$t/tab-said" | tail -1)
    right=$(sed -n 's/^editor_rect //p' "$t/tab-said" | tail -1 | awk '{ print $1 + $3 - 9 }')
    top=${bar%% *}; high=$(echo "$bar" | cut -d' ' -f2)
    out=$(long 1300x860 "drag $right $((top + 5)) $right $((top + high / 2)); wait 1; state; drag $right $((top + high / 2)) $right $((top + high + 90)); wait 1; state; click $right $((top + 3)); wait 1")
    half=$(echo "$out" | cut -d"|" -f1 | cut -d" " -f2); last=$(echo "$out" | cut -d"|" -f2 | cut -d" " -f2); up=$(echo "$out" | cut -d"|" -f3 | cut -d" " -f2)
    check "bar: its handle is dragged half way and to the end, and a click above it goes back by a page (bar: $bar; got: $out)" \
        '[ "$half" -gt $((last * 2 / 5)) ] && [ "$half" -lt $((last * 3 / 5)) ] && [ "$last" -gt 100 ] && [ "$up" -lt "$last" ] && [ "$up" -ge $((last - 30)) ]'
    check "bar: its handle is never too small to hold" '[ "$(echo "$bar" | cut -d" " -f3)" -ge 28 ]'
    # The layout is the reader's: it opens at the foot of the map, which has the rest. Three buttons in its title take it
    # to the right, over the map, and back; each place has a size of its own; and nothing that is read changes any of it
    laid() { # SCRIPT: the editor's rectangle and the panel's place in each state, one of a kind
        long 1300x860 "$1" > /dev/null
        sed -n 's/^editor_rect /at /p; s/^panel_edge /panel /p' "$t/tab-said" | sort -u | tr '\n' '|'
    }
    set_down() { sed -n 's/^\(editor-[ps][^p].*\)/\1/p' "$t/config/lopan/settings" | sort | tr '\n' '|'; }
    to() { sed -n "s/^place_at $1 //p" "$t/tab-said" | tail -1; } # where the button is, as it stood last
    around="state; page 1; wait 1; state; key end; wait 1; state; page tab yaml; wait 1; state; page tab log; wait 1; state; goto d/b.txt; wait 1; state; goto d/a.txt; wait 1; page tab log; wait 1"
    forget
    out=$(laid "$around")
    check "place: it opens at the foot, the panel beside the page, and nothing that is read changes it (got: $out)" \
        'echo "$out" | grep -qE "^at 0 499 1300 361\|panel 867 567\|$"'
    small=$(sed -n 's/^panels_button //p' "$t/tab-said" | tail -1)
    check "place: the map's own buttons stand over it (the corner button: $small)" '[ "${small##* }" -lt 499 ]'
    right=$(to right); float=$(to floating)
    out=$(laid "drag 600 499 600 399; wait 1; $around")
    check "place: its upper edge drawn, it is that high, over pages, tabs and boxes (got: $out)" 'echo "$out" | grep -qE "^at 0 399 1300 461\|panel 867 467\|$"'
    out=$(laid "wait 1")
    check "place: and in the next window (got: $out; settings: $(set_down))" 'echo "$out" | grep -q "^at 0 399 1300 461|" && [ "$(set_down)" = "editor-size 0 461 0 0|" ]'
    out=$(laid "drag 600 399 600 2; wait 1")
    check "place: however far it is drawn, the map keeps some (got: $out)" 'echo "$out" | grep -q "^at 0 160 1300 700|"'
    forget
    out=$(laid "click $right; wait 1; $around")
    check "place: its button takes it to the right, the panel under the page (got: $out; settings: $(set_down))" \
        'echo "$out" | grep -qE "^at 754 0 546 860\|panel 754 [0-9]*\|$" && [ "$(set_down)" = "editor-place right|" ]'
    out=$(laid "drag 754 300 654 300; wait 1"); foot=$(to foot)
    check "place: there its left edge is drawn (got: $out)" 'echo "$out" | grep -q "^at 654 0 646 860|"'
    out=$(laid "click $foot; wait 1; state; click $right; wait 1")
    check "place: each place keeps its own size (got: $out)" '[ "$(echo "$out" | tr "|" "\n" | grep -c "^at 0 499 1300 361$\|^at 654 0 646 860$")" = 2 ]'
    forget
    out=$(laid "click $float; wait 1; $around")
    check "place: and over the map, where it covers what it covers (got: $out)" 'echo "$out" | grep -qE "^at 305 200 820 460\|panel [0-9 ]*\|$" && [ "$(sed -n "s/^panels_button //p" "$t/tab-said" | tail -1 | cut -d" " -f2)" -gt 800 ]'
    out=$(laid "drag 600 215 500 115; wait 1; drag 1022 557 1122 657; wait 1; $around")
    check "place: there it is dragged by its title, and drawn at its corner (got: $out)" 'echo "$out" | grep -qE "^at 205 100 920 560\|panel [0-9 ]*\|$"'
    out=$(laid "drag 256 400 356 400; wait 1; state; drag 700 709 700 659; wait 1")
    check "place: and at its sides and foot (got: $out; settings: $(set_down))" 'echo "$out" | grep -q "at 355 150 820 560|" && [ "$(set_down)" = "editor-place floating|editor-size 0 0 820 510|" ]'
    out=$(laid "size 700 500; wait 1"); set -- $(echo "${out%|}" | sed 's/^at //; s/|panel / /'); right=$(($1 + $3)); foot=$(($2 + $4))
    check "place: lopan's window made smaller, all of it is inside (got: $out)" '[ "$right" -le 700 ] && [ "$foot" -le 500 ]'
    # a small window, as a big one on a screen drawn at 200 %: floating, it stands beside the box it is about
    beside() { # SCRIPT: of each state, where the floating editor ends, where the box begins and ends
        long 960x540 "$1" > /dev/null
        awk '/^selected/ { at = 0 } /^sel_box/ { w = $4 } /^sel_at/ && !at { at = $2 } /^code/ { from = at - w * $4 / 2 }
             /^editor_rect/ { print int($2), int($2 + $4), int(from), int(from + 2 * (at - from)) }' "$t/tab-said" | tr '\n' '|'
    }
    forget; echo "editor-place floating" >> "$t/config/lopan/settings"
    out=$(beside "wait 1")
    check "small: floating it stands beside the box it is about (it, then the box: $out)" '(set -- ${out%%|*}; [ $# = 4 ] && [ "$4" -gt "$3" ] && { [ "$2" -le "$3" ] || [ "$1" -ge "$4" ]; })'
    out=$(beside "drag 200 56 420 56; wait 1; state; key escape; key escape; goto d/a.txt; wait 1; unfold; wait 1" | tr '|' '\n' | cut -d' ' -f1 | tr '\n' ' ')
    check "small: where the reader puts it, it is when it is opened again (got: $out)" '(set -- $out; [ "$1" -gt 200 ] && [ "$1" = "$2" ])'
    forget; echo "editor-place right" >> "$t/config/lopan/settings"
    long 960x540 "wait 1" > /dev/null
    out="$(sed -n 's/^info_right //p' "$t/tab-said" | tail -1) $(sed -n 's/^minimap //p' "$t/tab-said" | tail -1)"
    check "small: at the right, the small map is beside the panel of the selection (that ends, then the map: $out)" '(set -- $out; [ $# = 5 ] && [ "$1" -lt "$2" ] && [ "$4" -gt 100 ])'
    # the panel's cross is beside its bar: held where the bar can be held, at its very top, that moves the text
    at_foot; was=$(long 1300x860 "wait 1" | cut -d'|' -f1); y=$(($(sed -n 's/^bar panel \([0-9]*\) .*/\1/p' "$t/tab-said") + 6))
    out=$(for x in 1284 1290 1295; do at_foot; long 1300x860 "drag $x $y $x $((y + 60)); wait 1" | cut -d'|' -f1; done | tr '\n' '|')
    check "panel: held at the top of its bar, it scrolls and isn't closed (was $was; got: $out)" '[ "$(echo "$out" | tr "|" "\n" | grep "^[0-9]" | grep -cv "^$was$")" = 3 ]'
    out=$(at_foot; long 1300x860 "click $(sed -n 's/^panel_close //p' "$t/tab-said" | tail -1); wait 1"; grep -c "^panel_open" "$t/tab-said")
    check "panel: and its cross closes it (got: $out)" '[ "$(echo "$out" | tail -1)" = 1 ]'
    forget
    forget; long 1300x860 "wait 1" > /dev/null; right=$(to right)
    long 1300x860 "key enter; wait 1; key end; wait 1; type e; type 7; click $right; wait 1; type 6; key enter; wait 1" > /dev/null
    check "place: changed while a value is typed, the value goes on and is written (asked: $(grep '^edit' "$log.asked" | tail -1))" 'grep "^edit" "$log.asked" | grep -q "76"'
    forget
    tip=$(long 1300x860 "wait 1" > /dev/null; to foot); long 1300x860 "move $tip; wait 0.1" > /dev/null
    check "place: each button says where it leads" 'grep -q "^tip " "$t/tab-said"'
    forget
    # the box read is in sight in what the map has left, wherever it was; closed, a map that was whole is whole again
    seen() { sed -n 's/^sel_at //p' "$t/tab-said" | tail -1; }
    long 1300x860 "state" > /dev/null; now=$(seen)
    check "place: the box that is read is in sight over it (its middle: $now)" '[ -n "$now" ] && [ "${now#* }" -gt 0 ] && [ "${now#* }" -lt 499 ]'
    at_foot
    set -- $(long 1300x860 "wait 1" > /dev/null; sed -n 's/^editor_rect //p; s/^panel_edge //p' "$t/tab-said" | tr '\n' ' '); x1=$1; y1=$2; w1=$3; h1=$4; px=$5; py=$6
    out=$(laid "drag $((px + 1)) $((py + 80)) $((px - 150)) $((py + 80)); wait 1; $around")
    check "layout: the edge of its panel stays as it is drawn (was $px; got: $out)" 'echo "$out" | grep -qE "^at $x1 $y1 $w1 $h1\|panel ($((px - 151))|$((px - 150))|$((px - 149))) $py\|$"'
    # the panel is there whatever the cursor is on, until the reader closes it
    long 1300x860 "key up; key up; key up; wait 1" > /dev/null # (of k57 there is nothing to say)
    check "layout: with nothing to say the panel keeps its room" 'grep -q "^panel_close " "$t/tab-said" && ! grep -q "^panel_rows" "$t/tab-said"'
    cross=$(sed -n 's/^panel_close //p' "$t/tab-said")
    out=$(long 1300x860 "click $cross; wait 1; state; page tab yaml; wait 1; page tab log; wait 1; state; goto d/b.txt; wait 1; goto d/a.txt; wait 1; page tab log; wait 1")
    handle=$(sed -n 's/^panel_open //p' "$t/tab-said" | sort -u)
    check "layout: closed by its cross it stays closed, from tab to tab and box to box (got: $out)" '[ -z "$out" ] && [ -n "$handle" ] && grep -q "^editor-panel closed$" "$t/config/lopan/settings"'
    out=$(long 1300x860 "click $handle; wait 1; wait 1; state; type \; wait 1; state; type \; wait 1; wait 1")
    check "layout: its strip brings it back, and so does the key that closes it (got: $out)" '[ "$(echo "$out" | tr "|" "\n" | grep -c " ")" = 2 ]'
    at_foot
    # the foot's line has its room on a page without cells, too
    long 1300x860 "goto d/b.txt; wait 1; wait 1; page tab yaml; wait 1; state; page 2; wait 1; state; page 1; wait 1" > /dev/null
    out=$(sed -n 's/^page_rect //p' "$t/tab-said" | tail -3 | sort -u | tr '\n' '|')
    check "layout: the page is one size on pages with cells and without (got: $out)" '[ -n "$out" ] && [ "$out" = "${out%%|*}|" ]'
    # a value being typed outlasts the window being drawn
    long 1300x860 "key enter; wait 1; key end; wait 1; type e; type 7; drag 400 $y1 400 $((y1 - 60)); wait 1; type 6; key enter; wait 1" > /dev/null
    check "layout: drawn while a value is typed, the value goes on and is written (asked: $(grep '^edit' "$log.asked" | tail -1))" 'grep "^edit" "$log.asked" | grep -q "76"'
    forget
    # lopan's own window made smaller: all of the editor is in sight
    out=$(laid "size 700 500; wait 1"); set -- $(echo "${out%|}" | sed 's/^at //; s/|panel / /'); right=$(($1 + $3)); foot=$(($2 + $4))
    check "layout: lopan's window made smaller, the editor is in it (got: $out)" '[ "$right" -le 700 ] && [ "$foot" -le 500 ]'
    # a log is at its end though its only cell is far up, and follows as it grows; read elsewhere, it stays there
    linked() { # SCRIPT: the first line in sight, from 0, in each state
        on_log 1300x860 "wait 1; $1" log=onelink
        sed -n 's/^bar page //p' "$t/tab-said" | cut -d' ' -f4 | tr '\n' '|'
    }
    forget
    out=$(linked "state; key home; wait 1; state; key end; wait 1; state"); last=${out%%|*}
    grew=$(linked "$turn log=onelink 'after=61 62 63 64 65'; refresh; wait 1")
    stay=$(linked "key home; wait 1; $turn log=onelink 'after=61 62 63 64 65'; refresh; wait 1")
    check "log: it opens at its last line though its only link is on the second, and End goes there (got: $out)" '[ "$last" -gt 30 ] && [ "$out" = "$last|1|$last|$last|" ]'
    check "log: it stays at the end as it grows, and at the link if one reads there (got: $grew and $stay)" '[ "$grew" = "$((last + 5))|" ] && [ "$stay" = "1|" ]'
    # one KEY is one thing on the page and in the panel: under the cursor, and under the pointer
    at_foot
    lit() { long 1300x860 "$1" > /dev/null; sed -n 's/^lit //p' "$t/tab-said" | tail -1; }
    out=$(lit "wait 1")
    check "light: the cursor's KEY, and none under a pointer elsewhere (got: $out)" '[ "$out" = "k60 | " ]'
    set -- $(sed -n 's/^editor_rect //p; s/^panel_edge //p' "$t/tab-said" | tr '\n' ' '); ey=$2; px=$5; py=$6
    out=$(lit "key home; wait 1; move 30 $((ey + 80)); wait 0.1")
    check "light: the KEY of the cell under the pointer, too (got: $out)" 'echo "$out" | grep -qE "^k1 \| k[1-9]$"'
    out=$(lit "key home; wait 1; move 700 $((ey + 80)); wait 0.1")
    check "light: right of a line's end there is none (got: $out)" '[ "$out" = "k1 | " ]'
    # a long panel opens at what the cursor is on, with what comes after it in sight, too
    for n in 1 2 3 4 5 6 7 8 9; do printf '%s' "after$n\\n"; done > "$t/keyed-panel"
    long 1300x860 "wait 1" "keyed=$t/keyed-panel" > /dev/null
    out=$(sed -n 's/^panel_at \([0-9]*\) of \([0-9]*\)$/\1 \2/p' "$t/tab-said" | tail -1)
    check "panel: it opens at the cell with the cursor's KEY, three rows after it in sight (got row: $out)" \
        '[ -n "$out" ] && [ "${out% *}" = $((${out#* } - 4)) ]'
    # over a row of bytes, letter by letter, the light never goes out, nor from row to row; between a table's columns it may
    lights() { # X0 X1 STEP Y0 Y1 STEP: the KEYs under the pointer on the way, each once, those with none as "-"
        steps=""
        for y in $(seq $4 $6 $5); do for x in $(seq $1 $3 $2); do steps="$steps move $x $y; wait 0.05; state;"; done; done
        on_log 1300x860 "wait 1; $steps" log=bytes; sed -n 's/^lit .*| *//p' "$t/tab-said" | sed 's/^$/-/' | uniq | tr '\n' ' '
    }
    forget; long 1300x860 "wait 1" > /dev/null; set -- $(sed -n 's/^editor_rect //p' "$t/tab-said"); ey=$2
    out=$(lights 16 370 4 $((ey + 76)) $((ey + 76)) 1)
    check "light: along a row of bytes it doesn't go out between two of them (got: $out)" '[ "$out" = "r1-0 r1-1 r1-2 r1-3 " ]'
    out=$(lights 20 20 1 $((ey + 70)) $((ey + 112)) 2)
    check "light: nor from one row to the next (got: $out)" '[ "$out" = "r1-0 r2-0 r3-0 " ]'
    out=$(lights 16 180 4 $((ey + 125)) $((ey + 125)) 1)
    check "light: between a table's columns it does, and beside its end (got: $out)" '[ "$out" = "t1 - t2 - " ]'
    # titles stand beside what they are over where there is room (flag aside), all of them or none; and it is one page
    sh "$here/log-map.sh" "$t/titles.map" log=titles flags=aside
    beside() { # SIZE SCRIPT: are they aside, the page's cursor, the KEY it is on
        printf 'editor-panel closed\n%s\n' "${AT:-}" > "$t/aside-set"; : > "$t/titles.map.asked"
        LOPAN_SETTINGS="$t/aside-set" on "$t/titles.map" --size "$1" --script "goto d/a.txt; unfold; wait 1; wait 1; $2; state" 2>/dev/null > "$t/aside-said" || true
        sed -n 's/^aside \([01]\) .*/\1/p; s/^pager_cursor //p; s/^lit \(.*\) |.*/\1/p' "$t/aside-said" | tail -3 | tr '\n' '|'
    }
    out=$(beside 1300x860 "key home; wait 1")
    check "aside: with room the titles are beside their first line, and take none (got: $out)" '[ "$out" = "2 5|1|c1-0-0|" ] || [ "$out" = "1|2 5|c1-0-0|" ] || [ "$(echo "$out" | tr "|" "\n" | sort | tr "\n" "|")" = "|1|2 5|c1-0-0|" ]'
    out=$(beside 1300x860 "key home; key right; key right; key right; key right; wait 1")
    check "aside: the arrow to the right goes on into the title (got: $out)" 'echo "$out" | grep -q "|to1|\|^to1|"'
    out=$(beside 1300x860 "key home; key down; key down; wait 1")
    check "aside: down goes from chunk to chunk, over no title (got: $out)" 'echo "$out" | grep -q "c2-0-0|"'
    out=$(AT="editor-place right" beside 700x860 "key home; key down; key down; wait 1; state; size 1900 860; wait 1; state; size 700 860; wait 1")
    how=$(sed -n 's/^aside \([01]\) .*/\1/p' "$t/aside-said" | tr -d '\n'); on=$(sed -n 's/^lit \(.*\) |.*/\1/p' "$t/aside-said" | uniq | tr '\n' ' ')
    check "aside: too narrow they have lines of their own; drawn wider and back it changes, and the reader stays (aside: $how, on: $on)" '[ "$how" = 010 ] && [ -n "$on" ] && [ "$on" = "${on%% *} " ]'
    beside 1300x860 "key home; key down; key right; type e; type 7; key enter; wait 1" > /dev/null
    check "aside: what is typed goes to the byte it stands on (asked: $(grep '^edit' "$t/titles.map.asked"))" 'grep "^edit" "$t/titles.map.asked" | grep -q "e:c1-1-1.*7"'
    # a table wider than the window: a bar at its foot, its head line stays, and where one is sideways stays too
    wide() { # SCRIPT: the page's foot bar and the line at the head, of each state
        on_log 700x700 "wait 1; $1" log=wide
        awk '/^selected/ { if (n++) print a, h; a = "-"; h = "-" } /^foot_bar page/ { a = $7 } /^head_line page/ { h = $3 } END { print a, h }' "$t/tab-said" | tr '\n' '|'
    }
    forget; echo "editor-place right" >> "$t/config/lopan/settings"
    wide "key home; wait 1" > /dev/null
    foot=$(sed -n 's/^foot_bar page //p' "$t/tab-said" | tail -1)
    fx=${foot%% *}; fy=$(echo "$foot" | cut -d' ' -f2); fw=$(echo "$foot" | cut -d' ' -f3)
    out=$(wide "key home; wait 1; state; drag $((fx + 4)) $fy $((fx + fw + 50)) $fy; wait 1; state; refresh; wait 1; refresh; wait 1; refresh; wait 1; state; goto d/b.txt; wait 1; wait 1")
    far=$(echo "$out" | cut -d'|' -f2 | cut -d' ' -f1)
    check "wide: a table of 300 columns is dragged to its end, stays there read again and on the next box (bar: $foot; got: $out)" \
        '[ "${far:-0}" -ge 200 ] && [ "$(echo "$out" | cut -d"|" -f3 | cut -d" " -f1)" = "$far" ] && [ "$(echo "$out" | cut -d"|" -f4 | cut -d" " -f1)" = "$far" ]'
    # the bar at the foot hangs at the foot, whatever is left of a row in a window of that height
    ways=
    for h in 400 405 410 415; do
        forget; printf 'editor-size 0 %s\neditor-panel closed\n' "$h" >> "$t/config/lopan/settings"
        wide "wait 1" > /dev/null
        ways="$ways$(awk '/^editor_rect/ { foot = $3 + $5 } /^foot_bar page/ { y = $4 } END { print foot - y }' "$t/tab-said") "
    done
    forget
    check "wide: its bar is always as far from the foot (got: $ways)" 'echo $ways | tr " " "\n" | sort -n | awk "NR == 1 { a = \$1 } { b = \$1 } END { exit !(NR == 4 && b - a <= 1) }"'
    out=$(wide "key home; wait 1; state; key end; wait 1")
    check "wide: its head line stays above it further down, and is not there twice at the top (got: $out)" \
        'echo "$out" | grep -qE "^0 -\|[0-9]+ 1\|$"'
    # the names in its title are links: to the box, by a click, by the list under the dots, by Alt and up; held, they drag
    deep_map() { # HOW MANY boxes deep, one in the other, their names long, and the innermost has something to read
        printf 'n|.||dir||0|0|deep\nn|d|.|dir||0|0|d\nb|.|0|0|100|60|8|0|0\nb|d|4|10|90|46|6|0|0\n'
        in=d
        for k in $(seq 1 "$1"); do
            wide=$((20 + 2 * ($1 + 1 - k)))
            printf 'n|%s|%s|dir||0|0|a-box-with-a-long-name-%s\nb|%s|%s|40|%s|%s|0|0|0\n' "$in/k$k" "$in" "$k" "$in/k$k" $((60 + k)) $wide $wide
            in=$in/k$k
        done
        printf 'n|%s|%s|parcel||1|1|deep.txt\nb|%s|%s|44|10|6|0|0|0\na|%s|pages|1\nt|%s|its page\\n|||1\n' "$in/deep.txt" "$in" "$in/deep.txt" $(($1 + 62)) "$in/deep.txt" "$in/deep.txt"
    }
    deep_map 4 | map "$t/deep.map"; deep_map 40 | map "$t/deeper.map"
    deep=d/k1/k2/k3/k4/deep.txt
    path() { # SCRIPT: what it says of the title's names, the window and the selection
        on "${deep_in:-$t/deep.map}" --size 1100x700 --script "goto $deep; unfold; wait 1; wait 1; $1; state" 2>/dev/null > "$t/path-said" || true
        sed -n 's/^selected \([^ ]*\).*/\1/p' "$t/path-said" | tr '\n' '|'
    }
    forget; printf 'editor-place right\neditor-size 610 0\n' >> "$t/config/lopan/settings"
    path "wait 1" > /dev/null
    in=$(sed -n 's/^path 0 //p' "$t/path-said"); dots=$(sed -n 's/^path -2 //p' "$t/path-said"); self=$(sed -n 's/^path -1 //p' "$t/path-said")
    check "path: the title names the innermost box, and the rest under dots (box: $in; dots: $dots)" '[ -n "$in" ] && [ -n "$dots" ] && [ -n "$self" ]'
    kind=$(sed -n 's/^editor_kind //p' "$t/path-said")
    long 1300x860 "wait 1" > /dev/null; plain=$(sed -n 's/^editor_kind //p' "$t/tab-said")
    check "path: what it is stands by the name, where that is more than a file (got: $kind; of a file: $plain)" '[ "$kind" = parcel ] && [ -z "$plain" ]'
    path "click $in; wait 1" > /dev/null; back=$(sed -n 's/^path -1 //p' "$t/path-said") # (that box has nothing to read)
    out=$(path "click $in; wait 1; state; click $back; wait 1; state; key backspace; wait 1")
    check "path: a click on a box selects it, the name beside it brings back, Backspace a step (got: $out)" '[ "$out" = "d/k1/k2/k3/k4|$deep|d/k1/k2/k3/k4|" ]'
    out=$(path "click $dots; wait 1; click ${dots% *} $((${dots#* } + 30)); wait 1")
    check "path: the dots list the outer boxes, the outermost first (got: $out)" '[ "$out" = "d|" ]'
    up=$(seq 1 40 | sed 's/^/k/' | tr '\n' '/')
    out=$(deep_in=$t/deeper.map; deep=d/${up}deep.txt; path "wait 1" > /dev/null
        dots=$(sed -n 's/^path -2 //p' "$t/path-said"); path "click $dots; wait 1; menu …; wait 1; menu d; wait 1")
    check "path: of forty boxes the outermost is reached, too, by a second list (got: $out)" '[ "$out" = "d|" ]'
    out=$(path "key alt+up; wait 1; state; key alt+up; wait 1")
    check "path: Alt and up goes a box out, and another (got: $out)" '[ "$out" = "d/k1/k2/k3/k4|d/k1/k2/k3|" ]'
    out=$(path "key alt+up; key alt+up; key alt+up; key alt+up; key alt+up; state; key alt+up; wait 1; state; key alt+up; wait 1")
    check "path: ... to the outermost box, and there it stays (got: $out)" '[ "$out" = "d|.|.|" ]'
    forget; printf 'editor-place floating\neditor-size 0 0 640 300\n' >> "$t/config/lopan/settings"
    path "wait 1" > /dev/null; in=$(sed -n 's/^path 0 //p' "$t/path-said")
    out=$(path "state; drag $in $((${in% *} - 60)) $((${in#* } + 50)); wait 1")
    moved=$(sed -n 's/^editor_rect //p' "$t/path-said" | cut -d' ' -f1,2 | tr '\n' '|')
    check "path: held and moved, a name drags the window and leads nowhere (got: $out, at $moved)" \
        '[ "$out" = "$deep|$deep|" ] && [ "$(echo "$moved" | cut -d"|" -f1)" != "$(echo "$moved" | cut -d"|" -f2)" ]'
    forget
    # the node goes while it is read: nothing on the screen goes with it, and a line says so
    left() { # SCRIPT: what is said and shown after it
        long 1300x860 "$1" > /dev/null
        sed -n '/^selected/h; s/^editor_gone [0-9][0-9]:[0-9][0-9] /gone /p; s/^editor_tab 1 //p; s/^editor_title /title /p; s/^pager_cursor /at /p; s/^\(panel [0-9]*\) .*/\1/p; s/^toast it/it/p' "$t/tab-said" | tail -6 | tr '\n' '|'
    }
    away="$turn without=a; refresh; wait 1"
    out=$(left "key up; wait 1; wait 1; $away; refresh; wait 1; refresh; wait 1")
    asked=$(grep -c '^files.d/a.txt.[0-9]' "$log.asked")
    check "gone: its page, tabs, title and panel stay, though the map comes again and again (got: $out)" '[ "$out" = "2 log|gone 1|title a.txt|at 59 1|panel 63|" ]'
    check "gone: and nothing more is asked of it (asked: $asked)" '[ "$asked" -le 4 ]'
    out=$(left "$away; page tab yaml; wait 1; state; page tab log; wait 1")
    was=$(grep '^editor_gone' "$t/tab-said" | cut -d' ' -f3 | tr '\n' ' ')
    check "gone: a tab not read before says so, and the one that was is there still (shown: $was; got: $out)" '[ "$was" = "0 1 " ]'
    out=$(left "key enter; wait 1; type e; type 9; $away; key enter; wait 1; type e")
    check "gone: a value being typed is not written, and e says why (got: $out)" '! grep -q "^edit" "$log.asked" && echo "$out" | grep -q "it is gone from the map: nothing of it can be changed|"'
    out=$(left "$away; wheel 400 400 9; wait 1; $turn panel=$t/long-panel; refresh; wait 1; wait 1")
    check "gone: back on the map it is read on (got: $out)" 'echo "$out" | grep -q "it is on the map again|" && ! grep "^editor_gone" "$t/tab-said"'
    out=$(left "$away; goto d/b.txt; wait 1")
    check "gone: another box is read as ever (got: $out)" 'echo "$out" | grep -q "title b.txt|" && ! grep "^editor_gone" "$t/tab-said"'
    rm -f "$log.asked"
    forget
    # a node with pages: unfolded, read page by page in a window that can be dragged; one question a page
    pages() { # THE FIRST WORD of its pages, before= gone= other=: how that word's row is on page 1 (a row before it, not to be changed, another value)
        printf 'n|.||dir||0|0|pages\nn|one|.|file||1|2|one\nn|two|.|file||1|1|two\na|one|pages|3\na|two|pages|2\nb|.|0|0|60|30|4|0|0\nb|one|4|8|24|6|0|1|20\nb|two|32|8|24|4|0|1|20\n'
        for of in one:1 one:2 one:3 two:1 two:2; do
            first="$1 ${of#*:} of ${of%:*}\\nthe second line of page ${of#*:}\\n"
            case "${2:-}:$of" in
                before:one:1) printf 't|one|fresh row\\n%s|1\\t1\\t5\\t4\\tw0\\ta new row\\t\\te:w0\\n2\\t1\\t4\\t4\\tw1\\tthe word page\\t\\te:w1\\n||1\n' "$first" ;;
                gone:one:1) printf 't|one|%s|1\\t1\\t4\\t4\\tw1\\tthe word page\\n||1\n' "$first" ;;
                other:one:1) printf 't|one|%s|1\\t1\\t4\\t4\\tw1\\tthe word page\\t\\te:w1x\\n||1\n' "$first" ;;
                *) printf 't|%s|%s|1\\t1\\t4\\t4\\tw1\\tthe word page\\t\\te:w1\\n2\\t5\\t6\\t\\tw2\\ta link\\ttwo\\n2\\t1\\t3\\t\\tw1\\n||%s\n' "${of%:*}" "$first" "${of#*:}" ;;
            esac
        done
    }
    on_pages() { # SCRIPT, with one selected and unfolded at its start
        pages page | map "$t/pages.map"; rm -f "$t/pages.map.answer"; : > "$t/pages.map.asked"
        on "$t/pages.map" --size 1300x860 --script "goto one; unfold; $1" 2>/dev/null || true
    }
    echo > "$t/config/lopan/settings"
    out=$(on_pages "state; page next; page next; page next; state; page prev; state")
    pages=$(echo "$out" | sed -n 's/^pager //p' | tr '\n' '|'); asked=$(grep -c '^files	one	[0-9]' "$t/pages.map.asked") || true
    check "source: a node's pages, unfolded and turned (got: $pages; asked: $asked)" '[ "$pages" = "3 1|3 3|3 2|" ] && [ "$asked" = 4 ]'
    link=$(echo "$out" | sed -n 's/^pager_link //p' | head -1)
    echo "editor-place floating" >> "$t/config/lopan/settings"
    at=$(on_pages "state" | sed -n 's/^pager_at //p'); px=${at% *}; py=${at#* }
    moved=$(on_pages "drag $((px + 40)) $((py + 15)) $((px + 140)) $((py + 115)); state" | sed -n 's/^pager_at //p')
    check "source: the pager is dragged by its title (from $at to $moved)" '[ "$moved" = "$((px + 100)) $((py + 100))" ]'
    sed -i.bak '/^editor-/d' "$t/config/lopan/settings"
    went=$(on_pages "click $link; print" | tail -1)
    check "source: a link on a page leads to its node (got: $went, at $link)" '[ -n "$link" ] && [ "$went" = two ]'
    aimed=$(on_pages "page 2; click $link; state" | sed -n 's/^pager //p')
    check "source: the pager follows the link, to its node's first page (got: $aimed)" '[ "$aimed" = "2 1" ]'
    # the pager follows the selection; the button by the box opens it; keys move its cursor cell by cell and turn its pages
    followed=$(on_pages "page 3; goto two; state" | sed -n 's/^pager //p')
    check "source: the pager follows what is selected, from its first page (got: $followed)" '[ "$followed" = "2 1" ]'
    button=$(on "$t/pages.map" --size 1300x860 --script "goto one; state" 2>/dev/null | sed -n 's/^unfold_at //p')
    opened=$(on "$t/pages.map" --size 1300x860 --script "goto one; click $button; state" 2>/dev/null | sed -n 's/^pager //p')
    check "source: the button by a box with pages opens the pager (at $button, got: $opened)" '[ -n "$button" ] && [ "$opened" = "3 1" ]'
    out=$(on_pages "key right; state; type k; type j; type l; state; key ctrl+n; key pagedown; state; type 2; key enter; state; key escape; key escape; state")
    cur=$(echo "$out" | sed -n 's/^pager_cursor //p' | head -2 | tr '\n' '|')
    note=$(echo "$out" | sed -n 's/^pager_note //p' | head -2 | tr '\n' '|')
    turned=$(echo "$out" | sed -n 's/^pager //p' | sed -n '3,4p' | tr '\n' '|')
    focus=$(echo "$out" | sed -n 's/^pager_focused //p' | tr '\n' ' ')
    check "source: the pager's cursor goes cell to cell (got: $cur), saying what each is, a cell without a note what its key says (got: $note)" '[ "$cur" = "2 1|2 5|" ] && [ "$note" = "the word page|a link|" ]'
    check "source: Ctrl+N and Page Down turn the page, a typed number goes to it (got: $turned), Esc gives the keys back (got: $focus)" '[ "$turned" = "3 3|3 2|" ] && [ "$focus" = "1 1 1 1 0 " ]'
    back=$(on_pages "goto two; type [; state; print" | sed -n 's/^pager //p; $p' | tr '\n' '|')
    check "source: [ goes back through what was looked at while the pager has the keys, and the pager follows (got: $back)" '[ "$back" = "3 1|one|" ]'
    first=$(on_pages "state" | sed -n 's/^pager_text //p')
    fx=${first% *}; fy=${first#* }
    copied=$(on_pages "drag $fx $fy $((fx + 23)) $fy; key ctrl+c; copied; dclick $((fx + 83)) $fy; key ctrl+c; copied" | tail -2 | tr '\n' '|')
    check "source: text on a page is selected by a drag, a word by a double click, and copied (got: $copied)" '[ "$copied" = "page|one|" ]'
    # a cell the source says can be changed: e, a value, Enter; the page comes again; u undoes; a refusal is said. What was typed
    # is what is asked, and what u sends is the undo that the answer gave
    as="$t/pages.map.answer"
    printf 'edit ok\n1\twrite\\te:w1\\t\\tback again\t\t' > "$t/made"
    printf 'edit ok\n0\twrite\\te:w1\\t\\tback again\tonly half of it was done\t' > "$t/half"
    printf 'edit ok\n0\t\tfour letters, no more and no less\t' > "$t/refused"
    for word in page WXYZ; do pages $word | map "$t/pages-$word.map"; done
    turn_to() { echo "sh cp $t/$1 $as; sh cp $t/pages-$2.map $t/pages.map"; } # an answer to the next edit, and what the first word is then
    edits() { sed -n 's/^edit	//p' "$t/pages.map.asked" | tr '\t\n' ' |'; }
    out=$(on_pages "type e; type WXYZ; state; $(turn_to made WXYZ); key enter; key ctrl+c; copied; $(turn_to made page); type u; key ctrl+c; copied")
    typing=$(echo "$out" | sed -n 's/^pager_editing //p'); wrote=$(echo "$out" | tail -2 | tr '\n' '|')
    check "source: a cell is changed from the pager (typing: $typing), and u puts it back (got: $wrote)" '[ "$typing" = "1 WXYZ" ] && [ "$wrote" = "WXYZ|page|" ]'
    check "source: it is asked for just what was typed, and to undo it with the words of its own answer (asked: $(edits))" 'edits | grep -qE "^write e:w1 [^ |]* WXYZ\|write e:w1  back again\|$"'
    out=$(on_pages "type e; type toolong; $(turn_to refused page); key enter; state" | sed -n 's/^toast //p')
    fixed=$(on_pages "key right; key right; type e; state" | sed -n 's/^toast //p; s/^pager_editing //p' | tr '\n' '|')
    check "source: a change it refuses is said in its words (got: $out); a cell that can't be changed says so (got: $fixed)" '[ "$out" = "four letters, no more and no less" ] && echo "$fixed" | grep -q "can.t be changed here|0 |"'
    # the value is typed in its cell: a frame over it, as wide as it needs; refused, what was typed stays to be put right
    typed() { # SCRIPT: the field, the value, why it was refused, whether that is in red
        on_pages "wait 1; type e; $1; state" | sed -n 's/^value_field /at /p; s/^value_why /why /p; s/^pager_editing /typed /p; s/^refusal 1/red/p' | tr '\n' '|'
    }
    one=$(typed "wait 0") many=$(typed "type a_longer_value")
    w1=$(echo "$one" | sed -n 's/^at [0-9]* [0-9]* \([0-9]*\) .*/\1/p') w2=$(echo "$many" | sed -n 's/^at [0-9]* [0-9]* \([0-9]*\) .*/\1/p')
    check "value: typed over its cell, and the field grows with it (got: $one then $many)" \
        '[ "${w1:-0}" -gt 30 ] && [ "${w2:-0}" -gt $((w1 + 60)) ] && [ "${one%% [0-9]* *}" = at ] && [ "$(echo "$one" | cut -d" " -f2,3)" = "$(echo "$many" | cut -d" " -f2,3)" ]'
    wrong="type toolong; $(turn_to refused page); key enter; wait 1"
    out=$(typed "$wrong")
    check "value: refused, it says so in red, and what was typed stays with the reason (got: $out)" 'echo "$out" | grep -q "^red|at .*|why four letters, no more and no less|typed 1 toolong|$"'
    out=$(typed "$wrong; key backspace; key backspace; key backspace; $(turn_to made WXYZ); key enter; wait 1")
    check "value: put right, it is written (got: $out; asked: $(edits))" '[ "$out" = "typed 0 tool|" ] && edits | grep -qE "^write e:w1 [^ |]* toolong\|write e:w1 [^ |]* tool\|$"'
    out=$(typed "$wrong; key escape")
    check "value: refused and left with Escape, it is let go (got: $out)" 'echo "$out" | grep -q "typed 0 toolong|$"'
    # e on a cell that can't be changed goes to the one of its KEY that can (a field's name, its value)
    out=$(typed "key escape; key right; type e; type WXYZ; $(turn_to made WXYZ); key enter; wait 1")
    check "value: from another cell of its KEY it is the same value (got: $out; asked: $(edits))" 'echo "$out" | grep -q "^typed 0 WXYZ|$" && edits | grep -q "^write e:w1 "'
    # not done, with an undo: part of it stays done, and u takes back that part; not done, without one: there is nothing to undo
    halfway() { # ITS ANSWER, WHAT THE FIRST WORD IS THEN
        on_pages "type e; type HALF; $(turn_to "$1" "$2"); key enter; state; key escape; key ctrl+c; copied; $(turn_to made page); type u; state; key ctrl+c; copied" | sed -n '/^toast /{s///p;d;}; /^[A-Za-z]*$/p' | grep . | tr '\n' '|'
    }
    none=$(halfway refused page); half=$(halfway half WXYZ)
    check "source: an edit answered as not done, with an undo, can be undone (got: $half); without one there is none (got: $none)" 'echo "$half" | grep -q "^only half of it was done.*u to undo|WXYZ|undone|page|$" && echo "$none" | grep -q "^four letters, no more and no less|page|nothing to undo|page|$"'
    # o opens the pager on the selection and closes it; q in the pager closes the pager, not the program
    out=$(on "$t/pages.map" --size 1300x860 --script "goto one; type o; state; type q; state; print; type o; type o; state; goto .; type o; state" 2>/dev/null) || true
    opened=$(echo "$out" | grep -c '^pager 3 1')
    check "source: o opens the pager and closes it, q in it closes it and the window stays (pager seen $opened times; then: $(echo "$out" | grep -x one))" '[ "$opened" = 1 ] && echo "$out" | grep -qx one && echo "$out" | grep -q "^toast nothing more to read here"'
    # the page shown is asked again whenever something changed, and the reader stays where they were
    pages page | sed 's/^n|two|\(.*\)|two$/n|two|\1|too/' | map "$t/pages-named.map"
    again=$(on_pages "page 2; key right; sh cp $t/pages-named.map $t/pages.map; refresh; state" | sed -n 's/^pager //p; s/^pager_cursor //p' | tr '\n' '|')
    asked=$(grep -c '^files	one	2' "$t/pages.map.asked") || true
    check "source: the page shown is asked again when something changed, cursor kept (got: $again; asked: $asked)" '[ "$again" = "3 2|2 1|" ] && [ "$asked" -ge 2 ]'
    rm -f "$t/pages.map.asked"
    # arguments for a source, after --: a field each of open, one with a space in it whole; and again at another grain
    room ""; : > "$t/room.map.asked"
    on "$t/room.map" --size 800x600 --script "fit; type g; type 2; fit" -- whole "missing=two words" --three > /dev/null 2>&1 || true
    given=$(sed -n 's/^open	[^	]*	[^	]*	//p' "$t/room.map.asked" | tr '\t\n' '|/')
    check "source: its arguments are fields of open, each whole, the same when it is opened again (got: $given)" '[ "$given" = "whole|missing=two words|--three/whole|missing=two words|--three/" ]'
    # rows that another program changes too: what is written is the row the cursor was on, or nothing without a word.
    # r.sh CHANGE [ROW NEW]: CHANGE (sed's) to $t/rows, a row `ID VALUE` a line, and the map of it: a node whose page they are. A
    # row's edit id has its id and its value; its key only says which line it is on, as a source's may. ROW is given NEW
    # then, as the next edit is answered, and what $t/rows.then says (sed's) comes at once after it. $t/rows.as: `tab`, a tab
    # with a panel, a row's key is its id, and the panel has its value to change, too; `hidden`, the panel shows it when asked to
    cat > "$t/r.sh" <<'X'
cd "$(dirname "$0")"
turn() { sed "$1" rows > rows.new && mv rows.new rows; }
turn "$1"
if [ -n "${2:-}" ]; then
    printf 'edit ok\n1\twrite\\te:%s:%s\\t\\t%s\twritten' "$2" "$3" "$(sed -n "s/^$2 //p" rows)" > r.map.answer
    turn "s/^$2 .*/$2 $3/"
    [ ! -f rows.then ] || turn "$(cat rows.then)"
fi
AS=$(cat rows.as) awk '
function span(line, from, to, colour, key, note, edit) { return line "\\t" from "\\t" to "\\t" colour "\\t" key "\\t" note "\\t\\t" edit "\\n" }
BEGIN { OFS = "\t"; as = ENVIRON["AS"]; print "n", ".", "", "dir", "h", 0, 0, "rows"; print "n", "a", ".", "file", "h", 1, 2, "people"
        print "a", "a", (as == "" ? "pages" OFS 1 : "tabs" OFS "rows\\t1\\t\\tpanel") }
{ id = $1; value = substr($0, length(id) + 2); cell = "e:" id ":" value
  text = text id " " value "\\n"; spans = spans span(NR, 1, length(id) + 1 + length(value), 2, as == "" ? "l" NR : id, "row " id, cell)
  if (as == "tab") print "t", "a", "value " value "\\n", span(1, 7, length(value), 2, "", "", cell), "", 1, "rows", "panel", id
  if (as == "hidden") {
      print "t", "a", "hidden\\n", "1\\t1\\t6\\t1\\t\\t\\t\\t\\t\\t\\t\\t\\tshown\\n", "", 1, "rows", "panel", id
      print "t", "a", value "\\n", "1\\t1\\t" length(value) "\\t2\\t\\tit is " value "\\n", "", 1, "rows", "panel", id, "", "shown"
  } }
END { if (as == "") print "t", "a", text, spans, "", 1; else print "t", "a", text, spans, "", 1, "rows" }' rows > r.new
mv r.new r.map
X
    : > "$t/rows.as"
    rows="sh sh $t/r.sh" tab=$(printf '\t')
    row_edit() { # CHANGE THEN: the cursor on r3, CHANGE to the rows, a refresh, then the keys; what was written, and the last word
        printf 'r1 one\nr2 two\nr3 three\nr4 four\nr5 five\n' > "$t/rows"; rm -f "$t/r.map.answer"
        sh "$t/r.sh" ""; : > "$t/r.map.asked"
        said=$(on "$t/r.map" --script "goto a; unfold; wait 1; key down; key down; $1; refresh; wait 1; $2; state" -- whole 2>/dev/null | sed -n 's/^toast //p' | tail -1) || true
        echo "$(sed -n "s/^edit${tab}write${tab}e:\([^:]*\):[^${tab}]*${tab}[^${tab}]*${tab}/\1 /p" "$t/r.map.asked" | tr '\n' ',') $said"
    }
    nine() { echo "type e; type 9; $rows '' $1 9; key enter; wait 1"; } # ROW: the one that is meant to be written
    out="$(row_edit "$rows /^r3/d" "$(nine r4)" | cut -d' ' -f1)$(row_edit "$rows /^r3/d" "type e")"
    check "edit: the row under the cursor went, and no other is written (got: $out)" '[ "$out" = " what the cursor was on has changed or gone: look, then e again" ]'
    out=$(row_edit "$rows /^r3/d" "type e; $(nine r4)")
    check "edit: e once more, and it is the row that is there now (got: $out)" 'echo "$out" | grep -q "^r4 9,"'
    out=$(row_edit "$rows /^r3/d" "key down; $(nine r5)")
    check "edit: or after a step (got: $out)" 'echo "$out" | grep -q "^r5 9,"'
    out=$(row_edit "$rows 1ir0" "$(nine r3)")
    check "edit: a row came before it: the cursor is on its row still (got: $out)" 'echo "$out" | grep -q "^r3 9,"'
    out="$(row_edit "$rows s/three/drei/" "$(nine r3)" | cut -d' ' -f1)$(row_edit "$rows s/three/drei/" "type e")"
    check "edit: its value was changed by another: said first (got: $out)" '[ "$out" = " what the cursor was on has changed or gone: look, then e again" ]'
    out=$(row_edit "wait 1" "$(nine r3); refresh; wait 1; $(nine r3)")
    check "edit: that one changed it oneself is no surprise (got: $out)" 'echo "$out" | grep -q "^r3 9,r3 9,"'
    # one's own write, and in the same moment another program takes a row above, or this one: found by what its undo names
    echo '/^r1/d' > "$t/rows.then"
    out=$(row_edit "wait 1" "$(nine r3); refresh; wait 1; $(nine r3)"); rm -f "$t/rows.then"
    check "edit: one's own write goes on being found though a row above went (got: $out)" 'echo "$out" | grep -q "^r3 9,r3 9,"'
    echo '/^r3/d' > "$t/rows.then"
    out=$(row_edit "wait 1" "$(nine r3); refresh; wait 1; $(nine r4)"); rm -f "$t/rows.then"
    check "edit: and one's own write doesn't hide that the row went (got: $out)" 'echo "$out" | grep -q "^r3 9, "'
    # a page read again and again gives back what it took (Linux says how much address space the window has; the first
    # few times it may take more: arenas that were released are kept for the next)
    if [ -r /proc/self/status ]; then
        size='sh sed -n s/VmSize://p /proc/$PPID/status'
        again=""; for n in 10 11 12 13 14 15 16 17 18 19 20 21; do again="$again $rows 's/^r5 .*/r5 a$n/'; refresh; wait 0.1;"; done
        warm=""; for n in 07 08 09; do warm="$warm $rows 's/^r5 .*/r5 a$n/'; refresh; wait 0.1;"; done
        printf 'r1 one\nr2 two\nr3 three\nr4 four\nr5 five\n' > "$t/rows"; sh "$t/r.sh" ""; : > "$t/r.map.asked"
        out=$(on "$t/r.map" --script "goto a; unfold; wait 1; $warm $size; $again $size" -- whole 2>/dev/null | grep kB | sort -u | wc -l) || true
        asked=$(grep -c "^files${tab}a${tab}1" "$t/r.map.asked") || true
        check "page: read again a dozen times, the window is no bigger (sizes seen: $out; read: $asked)" '[ "$out" -eq 1 ] && [ "$asked" -ge 15 ]'
    fi
    # the same on a tab, whose keys hold: a value that was changed is still that row's; and in the panel
    echo tab > "$t/rows.as"
    out="$(row_edit "$rows /^r3/d" "$(nine r4)" | cut -d' ' -f1)$(row_edit "$rows /^r3/d" "type e")"
    check "edit: on a tab, too, a row that went is no other (got: $out)" '[ "$out" = " what the cursor was on has changed or gone: look, then e again" ]'
    out="$(row_edit "$rows 1ir0" "$(nine r3)")$(row_edit "$rows s/three/drei/" "$(nine r3)")"
    check "edit: there a key finds it, moved or changed (got: $out)" 'echo "$out" | grep -q "^r3 9,.*r3 9,"'
    into="key enter; wait 1"
    out=$(row_edit "wait 1; $into" "$(nine r3)")
    check "edit: a value in the panel (got: $out)" 'echo "$out" | grep -q "^r3 9,"'
    out="$(row_edit "wait 1; $into; $rows /^r3/d" "wait 1; $(nine r4)" | cut -d' ' -f1)"
    check "edit: the panel goes on to another row than one was in it for: nothing is written (got: $out)" '[ -z "$out" ]'
    # what is hidden, shown in the panel when the reader asks: asked for with `shown` while the cursor is on it, and no
    # longer. A script has it from nowhere: not from the state, the copy or a picture, whose letters are stars
    echo hidden > "$t/rows.as"
    printf 'r1 s3cret-one\nr2 s3cret-two\n' > "$t/rows"; sh "$t/r.sh" ""
    hidden() { # SCRIPT: what was asked of the panel, and what the window says of it at the end
        : > "$t/r.map.asked"
        on "$t/r.map" --size 1300x860 --script "goto a; type o; wait 1; wait 1; $1; wait 1; wait 1; copied; state" -- whole > "$t/hidden.out" 2>&1 || true
        echo "$(sed -n "s/^files${tab}//p" "$t/r.map.asked" | tr '|' '\n' | awk -F"$tab" '$4 == "panel" {printf "%s|%s|%s ", $5, $6, $7}')$(sed -n 's/^panel_shown //p' "$t/hidden.out")"
    }
    out=$(hidden "key enter; key enter; wait 1; wait 1; key shift+right; key shift+right; key shift+right; key ctrl+c")
    check "shown: Enter on what is hidden asks for it (got: $out)" 'echo "$out" | grep -q "^r1|| .*r1||shown 1$"'
    check "shown: a script doesn't get it" '! grep -q s3cret "$t/hidden.out" && grep -q "^\*\*\*" "$t/hidden.out"'
    out=$(hidden "key enter; key enter; wait 1; wait 1; key escape")
    check "shown: Esc hides it again (got: $out)" 'echo "$out" | grep -q "r1||shown r1|| 0$"'
    out=$(hidden "key enter; key enter; wait 1; wait 1; key escape; key escape; key down")
    check "shown: another cell is asked about without it (got: $out)" 'echo "$out" | grep -q "r1||shown .*r2|| 0$"'
    check "shown: it is in no file of the window's" '! grep -rq s3cret "$t/config" "${XDG_STATE_HOME:-$t/state}" "${XDG_CACHE_HOME:-$t/cache}" 2>/dev/null'
    # --with PROGRAM: a source named by its own program, here; its place opens again from the list
    echo > "$t/config/lopan/settings"
    mkdir -p "$t/with space"; cp "$made" "$t/with space/a source"; : > "$t/given.map.asked"
    sel=$("$app" "$t/given.map" --with "$t/with space/a source" --size 800x600 --script "type g; type 2; goto two; print" -- whole "missing=two words" 2>/dev/null | tail -1)
    opened=$(sed -n 's/^open	[^	]*	[^	]*	//p' "$t/given.map.asked" | tr '\t\n' '|/'); rm -f "$t/given.map.asked"
    check "source: a program at a path with spaces, its arguments whole, opened again at another grain (got: $sel; $opened)" '[ "$sel" = two ] && [ "$opened" = "whole|missing=two words/whole|missing=two words/" ]'
    # the two ends say which protocol they speak before anything is opened: another one is refused in plain words
    room ""; : > "$t/room.map.asked"; version=$(printf 'ok 2\tthe old one 1.0')
    said=$(TEST_SOURCE_HELLO=$version on "$t/room.map" --size 800x600 --script "print" 2>&1 | grep -i "protocol" | head -1)
    check "source: one that speaks another protocol is refused, and nothing is opened (said: $said)" 'echo "$said" | grep -q "the old one 1.0 speaks protocol 2" && [ ! -s "$t/room.map.asked" ]'
    rm -f "$t/room.map.asked"
    # what a source says a node can be copied as is a row each in its menu, the root's too; its name in place of the
    # map's; the value as it is when the row is taken. A node of which nothing is said has the rows it had
    copies() { # THE PATH OF two: the map given, with what it can be copied as
        cat "$t/given.map"
        printf 'a|two|copy:path|%s\na|two|copy:address|b:80\na|two|copy:name|bee\na|two|copy:two|ls\\nrm x\na|two|copy:escape|ls\033[2K\na|.|copy:path|/real\n' "$1" | tr '|' '\t'
    }
    copies /real/b-1 > "$t/copies-1.map"; copies /real/b-2 > "$t/copies-2.map"; cp "$t/copies-1.map" "$t/copies.map"
    copying() { on "$t/copies.map" --size 1200x800 --script "fit; goto two; $1" 2>&1; }
    spot=$(copying state | sed -n 's/^sel_at //p'); ground=$(on "$t/copies.map" --size 1200x800 --script "goto .; fit; state" 2>/dev/null | sed -n 's/^sel_at //p')
    got=$(copying "rclick $spot; menu Copy address; copied; state; rclick $spot; menu Copy name; copied; rclick $spot; menu Copy id; copied; key escape; goto .; fit; rclick $ground; menu Copy path; copied" | grep -E "^(b:80|bee|two|/real|toast .*)$" | tr '\n' '|')
    plain=$(on "$t/given.map" --size 1200x800 --script "fit; goto two; rclick $spot; menu Copy path; copied; rclick $spot; menu Copy name; copied" 2>/dev/null | tr '\n' '|')
    # a menu opened before the map changed copies the value there is now
    now=$(copying "rclick $spot; menu Copy path; copied; rclick $spot; sh cp $t/copies-2.map $t/copies.map; refresh; menu Copy path; copied" | tr '\n' '|')
    check "source: what it says can be copied of a node is in its menu, and of the root (got: $got without: $plain)" \
        '[ "$got" = "b:80|toast copied address|bee|two|/real|" ] && [ "$plain" = "|two|" ]'
    check "source: a value that changed while the menu was open is copied as it is now (got: $now)" '[ "$now" = "/real/b-1|/real/b-2|" ]'
    refused=$(copying "rclick $spot; menu Copy two; menu Copy escape" | grep -c "no such row in the menu: Copy")
    check "source: a value to copy that is no plain line (a line's end in it, an escape) is not offered (refused: $refused of 2)" '[ "$refused" = 2 ]'
    { cat "$t/given.map"; for n in 7 3 1 6 2 5 4; do printf 'a\ttwo\tcopy:z%s\t%s\n' $n $n; done; } > "$t/copies.map"
    seventh=$(copying "rclick $spot; menu Copy z6; copied; rclick $spot; menu Copy z7" | grep -E "^6$|no such row" | sort | tr '\n' '|')
    check "source: six rows at the most, sorted by their words (got: $seventh)" 'echo "$seventh" | grep -q "^6|.*no such row in the menu: Copy z7|$"'
    # an id longer than a held node has room for (a source's are as long as it likes): the selection stays on that
    # node when the map changes and the node with it, and doesn't go to the one whose id is its first 1024 bytes
    # (the selected id is longer than `state` prints whole: its box is read from wherever it stands)
    long=d/$(printf '%01022d' 0)
    for v in 0 1 2 3 4; do
        { printf 'n|.||dir||0|0|long\nn|d|.|dir||0|0|d\nb|.|0|0|100|60|8|0|0\nb|d|4|10|90|46|6|0|0\n'
        for end in "" 1 2; do printf 'n|%s|d|file|h%s|1|1|long%s\nb|%s|%s|40|24|4|0|1|20\n' "$long$end" "$end-$v" "$end" "$long$end" $((8 + 28 * ${end:-0})); done; } | map "$t/long-$v.map"
    done
    cp "$t/long-0.map" "$t/long.map"; look() { echo "sh cp $t/long-$1.map $t/long.map; refresh; "; }
    boxes=$(on "$t/long.map" --size 1200x800 --script "goto ${long}2; state; $(look 1)$(look 2)state; goto ${long}1; state; $(look 3)state; goto ${long}; state; $(look 4)state" 2>/dev/null | grep -o 'sel_box [0-9.]*' | cut -d' ' -f2 | tr '\n' ' ')
    check "source: a node whose id is longer than 1024 bytes stays selected when the map changes (each one's box before and after: $boxes)" '[ "$boxes" = "64.00 64.00 36.00 36.00 8.00 8.00 " ]'
    # and it is said who is the older one and what to do, to whom it concerns: with a machine named, to one whose
    # lopan there is old or whose shell there prints a greeting; without one, to who writes a source
    says() { # NAME, WHAT IT ANSWERS TO hello: a source of its own, $t/says-NAME
        printf "#!/bin/sh\nTEST_SOURCE_HELLO='%s' exec '%s' \"\$@\"\n" "$2" "$made" > "$t/says-$1"; chmod +x "$t/says-$1"
    }
    says old "no what is hello?"; says empty ok; says p2 "ok 2$(printf '\t')it 1.0"; says p9 "ok 9$(printf '\t')it 1.0"
    printf '#!/bin/sh\necho "Welcome to the made-up machine!"\ncat > /dev/null\n' > "$t/says-hi"; chmod +x "$t/says-hi"
    for name in old hi p2 p9; do printf 'remote.%s env\nremote.%s.lopan %s/says-%s\n' $name $name "$t" $name; done > "$t/config/lopan/settings"
    hello_said() { "$app" "$@" --size 800x600 --script "print" 2>&1 | grep -v "^$" | head -1; }
    said="$(hello_said old:/x)|$(hello_said hi:/x)|$(hello_said p2:/x)|$(hello_said p9:/x)"
    check "source: an older lopan on another machine, a greeting there, an older and a newer protocol: each says what to do (said: $said)" \
        'echo "$said" | grep -q "lopan on old is older than this one (.*): update lopan there|.*hi printed something before lopan could speak (Welcome to the made-up machine!). A shell.s startup file there .*|.*it 1.0 (p2) speaks protocol 2, this lopan (.*) speaks 3. The older one is it 1.0 (p2): update it|.*speaks protocol 9, .*The older one is this lopan: update it"'
    said="$(hello_said /x --with "$t/says-empty")|$(hello_said /x --with "$t/says-hi")|$(hello_said /x --with "$t/says-old")"
    check "source: ok and nothing is no empty number; a program that prints what is no answer, and one from before hello, are told as to its writer (said: $said)" \
        'echo "$said" | grep -q "says-empty.* did not say which protocol it speaks; this lopan (.*) speaks 3|.*answered with something that is no answer: \"Welcome to the made-up machine!\". A source.s stdout is the connection.*|.*does not say which protocol it speaks (it answered: what is hello?)" && ! echo "$said" | grep -q "protocol ,"'
    said=$(hello_said old:/x --with "$t/says-old")
    check "source: a program of its own on another machine is not called an old lopan (said: $said)" 'echo "$said" | grep -q "says-old. does not say which protocol it speaks"'
    zh=$(printf 'language zh\n' >> "$t/config/lopan/settings"; hello_said old:/x)
    check "source: and in the language of the window (said: $zh)" 'echo "$zh" | grep -q "old 上的 lopan 版本低于本机"'
    sed -i "/^language zh$/d" "$t/config/lopan/settings"
    # what is only for code is not offered on a source's map: lopan's own layers, renaming, the editor
    room ""
    out=$(on "$t/room.map" --size 1300x860 --script "goto lid; type r; state; type e; state; rclick 650 430; menu Rename" 2>&1) || true
    check "source: no layers of lopan's, and r, e and the menu's Rename are not for it (got: $(echo "$out" | grep -E '^layers_offered|^toast|no such row' | tr '\n' '|'))" '[ "$(echo "$out" | grep -c "^layers_offered 0")" = 2 ] && [ "$(echo "$out" | grep -c "^toast this map doesn.t offer that")" = 2 ] && echo "$out" | grep -q "no such row in the menu"'
    # and what a source says that it can do is offered, that and no more: here renaming, but not removing, moving or an editor
    : > "$t/room.map.asked"
    out=$(on "$t/room.map" --size 1300x860 --script "goto lid; type m; state; key delete; state; type e; state; type r; type cap; key enter; wait 1; rclick 650 430; menu Remove" -- flags=edit-rename 2>&1) || true
    asked=$(sed -n 's/^edit	//p' "$t/room.map.asked" | tr '\t\n' '|/')
    check "source: edit-rename offers renaming alone (asked: $asked; got: $(echo "$out" | grep -E '^toast|no such row' | tr '\n' '|'))" 'echo "$asked" | grep -q "^rename|lid|[^/]*cap[^/]*/$" && [ "$(echo "$out" | grep -c "^toast this map doesn.t offer that")" = 3 ] && echo "$out" | grep -q "no such row in the menu"'
    out=$(on "$t/room.map" --size 1300x860 --script "rclick 650 430; menu Rename" -- flags=edit-rename 2>&1) || true
    check "source: and in the menu, too (got: $out)" '! echo "$out" | grep -q "no such row"'
    # one that is opened as a machine's own lopan, and says none of the words, is an older lopan: all of it is offered
    printf 'remote.own env\nremote.own.lopan %s\n' "$made" > "$t/config/lopan/settings"
    : > "$t/room.map.asked"
    out=$("$app" "own:$t/room.map" --size 1300x860 --script "goto lid; key delete; wait 1; state" 2>&1) || true
    asked=$(sed -n 's/^edit	//p' "$t/room.map.asked" | tr '\t\n' '|/')
    check "remote: a lopan that says no word for it can do it all, as before (asked: $asked)" 'echo "$asked" | grep -q "^remove|lid|"'
    rm -f "$t/room.map.asked"
    # ---- changing a map, the window's side of it: what it asks, and what it does with the answer. What an edit does to files
    # is tested above, with files. Two sheds, a hoe in each, alike to the hash
    yard() { # NAME, what the shed has, what the barn has, more
        { printf 'n|.||dir||0|0|yard\nn|shed|.|file||1|9|shed\n%bn|barn|.|file||1|9|barn\n%b%b' "$2" "$3" "${4-}"; } | map "$t/$1"
    }
    rake='n|rake|shed|fn|h1|1|3|rake\n' hoe='n|hoe|shed|fn|h2|5|7|hoe\n' barn='n|cart|barn|fn|h3|1|3|cart\nn|barn.hoe|barn|fn|h2|5|7|hoe\n'
    answers() { printf 'edit|%s|%s|%s\\n' "$1" "$2" "$3"; } # EDIT, DONE UNDO MESSAGE NOW, the map from then on: as tests/test-source.c has it
    in_yard() { : > "$t/yard.map.asked"; on "$t/yard.map" --size 1200x800 --script "$1" -- "flags=edit-move edit-rename edit-remove edit-new" 2>/dev/null; }
    yard_edits() { sed -n 's/^edit	//p' "$t/yard.map.asked" | tr '\t\n' '|/'; }
    said() { sed -n 's/^\(selected\|toast\) //p' | tr '\n' '/'; }
    # the undo goes back as the source gave it, and so does what the undo answers
    yard yard.map "$rake$hoe" "$barn" "$(answers 'remove\\trake\\th1\\t' '1\\tput back\\\\trake\\\\n\\tand its handle\\t' bare)"
    yard yard.map.bare "$hoe" "$barn" "$(answers 'put back\\trake' '1\\ttake again\\\\n\\t\\t' full)"
    yard yard.map.full "$rake$hoe" "$barn" "$(answers 'take again' '1\\tput back\\\\trake\\\\n\\t\\t' bare)"
    out=$(in_yard "goto rake; key delete; wait 1; state; type u; wait 1; state; key ctrl+y; wait 1; state" | grep '^toast' | said) || true
    check "edit, on a map: removed, undone and done again (asked: $(yard_edits); said: $out)" '[ "$(yard_edits)" = "remove|rake|h1|/put back|rake/take again/" ] && [ "$(echo "$out" | sed "s/[^a-z/]*//g")" = "removedoneanditshandleutoundo/undone/redone/" ]'
    # two picked are asked for one after the other, each on the map as the one before it left it; one u is for both, the last first
    yard yard.map "$rake$hoe" "$barn" "$(answers 'remove\\trake\\th1\\t' '1\\tback rake\\\\n\\t\\t' one)"
    yard yard.map.one "$hoe" "$barn" "$(answers 'remove\\thoe\\th2\\t' '1\\tback hoe\\\\n\\t\\t' none)"
    yard yard.map.none "" "$barn" "$(answers 'back hoe' '1\\tx\\\\n\\t\\t' one-back)"
    yard yard.map.one-back "$hoe" "$barn" "$(answers 'back rake' '1\\tx\\\\n\\t\\t' '')"
    out=$(in_yard "goto rake; pick hoe; key delete; wait 1; state; type u; wait 1; state; type u; wait 1; state" | grep '^toast' | said) || true
    check "edit, on a map: two picked are removed by one Delete, and come back by one u (asked: $(yard_edits); said: $out)" '[ "$(yard_edits)" = "remove|rake|h1|/remove|hoe|h2|/back hoe/back rake/" ] && case "$out" in "remove done"*"/undone/nothing to undo/") ;; *) false ;; esac'
    # if the second is refused the first is taken back: all of it or nothing
    yard yard.map.one "$hoe" "$barn" "$(answers 'remove\\thoe\\th2\\t' '0\\t\\tthe hoe is in use\\t' one)$(answers 'back rake' '1\\tx\\\\n\\t\\t' '')"
    out=$(in_yard "goto rake; pick hoe; key delete; wait 1; state; type u; wait 1; state" | grep '^toast' | said) || true
    check "edit, on a map: one of two refused, the other is taken back, and why is said (asked: $(yard_edits); said: $out)" '[ "$(yard_edits)" = "remove|rake|h1|/remove|hoe|h2|/back rake/" ] && [ "$out" = "the hoe is in use/nothing to undo/" ]'
    # and if that is refused as well, u has it
    yard yard.map.one "$hoe" "$barn" "$(answers 'remove\\thoe\\th2\\t' '0\\t\\tthe hoe is in use\\t' one)$(answers 'back rake' '0\\t\\tits hook is taken\\t' two)"
    yard yard.map.two "$hoe" "$barn" "$(answers 'back rake' '1\\tx\\\\n\\t\\t' '')"
    out=$(in_yard "goto rake; pick hoe; key delete; wait 1; state; type u; wait 1; state" | grep '^toast' | said) || true
    check "edit, on a map: ... or stays to be undone, if it can't be (asked: $(yard_edits); said: $out)" '[ "$(yard_edits)" = "remove|rake|h1|/remove|hoe|h2|/back rake/back rake/" ] && case "$out" in "the hoe is in use; "*"u to undo/undone/") ;; *) false ;; esac'
    # a source that ends no undo with a line's end is asked for each of them all the same, undone and done again
    yard yard.map "$rake$hoe" "$barn" "$(answers 'remove\\trake\\th1\\t' '1\\tback rake\\t\\t' one)"
    yard yard.map.one "$hoe" "$barn" "$(answers 'remove\\thoe\\th2\\t' '1\\tback hoe\\t\\t' none)"
    yard yard.map.none "" "$barn" "$(answers 'back hoe' '1\\tagain hoe\\t\\t' one-back)"
    yard yard.map.one-back "$hoe" "$barn" "$(answers 'back rake' '1\\tagain rake\\t\\t' both-back)"
    yard yard.map.both-back "$rake$hoe" "$barn" "$(answers 'again rake' '1\\tback rake\\t\\t' one-again)"
    yard yard.map.one-again "$hoe" "$barn" "$(answers 'again hoe' '1\\tback hoe\\t\\t' none)"
    out=$(in_yard "goto rake; pick hoe; key delete; wait 1; state; type u; wait 1; state; key ctrl+y; wait 1; state" | grep '^toast' | said) || true
    check "edit, on a map: undos without a newline at their end are sent one by one (asked: $(yard_edits); said: $out)" '[ "$(yard_edits)" = "remove|rake|h1|/remove|hoe|h2|/back hoe/back rake/again rake/again hoe/" ] && case "$out" in "remove done"*"/undone/redone/") ;; *) false ;; esac'
    # an edit whose answer never came may have been done: that is said, and it is nothing to undo
    yard yard.map "$rake$hoe" "$barn"; printf 'edit gone\n' > "$t/yard.map.answer"
    out=$(in_yard "goto rake; key delete; wait 1; state; key f5; wait 1; type u; wait 1; state" | grep '^toast' | said) || true
    check "edit, on a map: without an answer it may have been done, and u has nothing (asked: $(yard_edits); said: $out)" '[ "$(yard_edits)" = "remove|rake|h1|/" ] && echo "$out" | grep -q "^the connection ended before the answer came.*/nothing to undo/$"'
    # gone elsewhere since, it is the place selected that Delete takes, and not the two out of sight
    for way in "type /; type cart; key enter" "goto cart"; do
        in_yard "goto rake; pick hoe; $way; key delete; wait 1" > /dev/null || true
        check "edit, on a map: Delete takes what is selected, not what was picked before ($way; asked: $(yard_edits))" '[ "$(yard_edits)" = "remove|cart|h3|/" ]'
    done
    # what an edit made or moved is selected, by the id that the answer has for it
    yard yard.map "$rake$hoe" "$barn" "$(answers 'new\\tfile\\tbox' '1\\tx\\\\n\\t\\tbox' new)$(answers 'move\\trake\\th1\\tbarn\\tbarn.hoe' '1\\tx\\\\n\\t\\tbarn.rake' moved)"
    yard yard.map.new "$rake$hoe" "$barn" 'n|box|.|file||1|1|box\n'
    yard yard.map.moved "$hoe" "$barn" 'n|barn.rake|barn|fn|h1|9|9|rake\n'
    out=$(in_yard "goto barn; type n; type box; key enter; wait 1; state" | said) || true
    check "edit, on a map: a new one is selected (asked: $(yard_edits); said: $out)" '[ "$(yard_edits)" = "new|file|box/" ] && case "$out" in "box/new file done"*) ;; *) false ;; esac'
    stands() { in_yard "goto .; fit; wait 1; pick $1; state" | sed -n 's/^sel_at //p' | tail -1; }
    from=$(stands rake) into=$(stands barn)
    out=$(in_yard "goto .; fit; wait 1; click $from; type m; drag $from $into; wait 1; state" | said) || true
    check "edit, on a map: one moved by hand is selected where it is now (asked: $(yard_edits); said: $out)" '[ "$(yard_edits)" = "move|rake|h1|barn|barn.hoe/" ] && case "$out" in "barn.rake/move done"*) ;; *) false ;; esac'
    # a rename typed in the box is of the place it was opened on, though the map is another by then: its nodes have other
    # numbers, and there is one that is alike
    changed_yard="sh cp $t/late.map $t/yard.map.new; sh mv $t/yard.map.new $t/yard.map; refresh; wait 1"
    yard yard.map "$rake$hoe" "$barn"; yard late.map "n|new|shed|fn|h9|1|1|new\n$rake$hoe" "$barn"
    in_yard "goto barn.hoe; type r; type shut; $changed_yard; key enter; wait 1" > /dev/null || true
    check "edit, on a map: a rename typed while it changed is of what was selected, not of its double (asked: $(yard_edits))" '[ "$(yard_edits)" = "rename|barn.hoe|h2|hoeshut/" ]'
    # if that one is gone, the box typed into is closed, not turned to the other
    yard yard.map "$rake$hoe" "$barn"; yard late.map "$rake" "$barn"
    out=$(in_yard "goto hoe; type r; hold multi hoe; $changed_yard; held; key enter; wait 1" | awk '$1 == "held" && ($2 == "sel" || $2 == "multi" || $2 == "prompt_node") { printf "%s %s|", $2, $4 }') || true
    check "edit, on a map: ... and of nothing when that is gone, though its double is there (got: $out; asked: $(yard_edits))" '[ "$out" = "sel -|multi -|prompt_node -|" ] && [ -z "$(yard_edits)" ]'
    # ---- a source's own counts and places again
    # what was gone to is beside the cards, not under them: left of what the source counts, right of the selection's panel
    { cat "$t/given.map"; for n in $(seq 33); do printf 'stat\tclasses\tClass%s\t%s KB\t0.5\n' $n $n; done; } > "$t/counted.map"
    at=$(on "$t/counted.map" --size 1300x860 --script "set stats open; refresh; goto one; state" 2>/dev/null | sed -n 's/^sel_at //p; s/^stat_row //p' | tr '\n' ' ')
    sed -i.bak '/^stats /d' "$t/config/lopan/settings"
    check "source: a place gone to is between the selection's panel and the stats (its middle and a stats row: $at)" '(set -- $at; [ $# = 4 ] && [ "$1" -gt 400 ] && [ "$1" -lt "$(($3 - 150))" ])'
    # a source's map is not of files: the note of an update doesn't count any
    changing() { # SCRIPT: `change` in it is a look at a map that has changed again
        room ""; for n in 1 2 3 4; do { cat "$t/room.map"; printf 'n\tnew\t.\tfile\th%s\t1\t1\tnew\n' $n; } > "$t/room-$n.map"; done
        on "$t/room.map" --size 1300x860 --script "$(echo "$1" | awk -v t="$t" '{ while (sub(/change/, "sh cp " t "/room-" ++n ".map " t "/room.map; refresh")) ; print }')" 2>/dev/null
    }
    out=$(changing "wait 1; change; wait 1; state" | sed -n 's/^toast //p')
    check "source: the note of an update says nothing of files read (got: $out)" 'echo "$out" | grep -q "^updated in" && ! echo "$out" | grep -q "read"'
    # on a map that changes by itself, the note of an update does not wipe an answer to the reader's own key
    kept=$(changing "goto lid; change; type r; change; state; wait 4; change; state" | sed -n 's/^toast //p' | cut -c1-12 | tr '\n' '|')
    check "source: an answer stays up through an update, which is said once it has been read (got: $kept)" 'echo "$kept" | grep -q "^this map doe|updated in "'
    # a script needs no screen, though the environment names one that is not there
    out=$(SDL_VIDEODRIVER=x11 DISPLAY=:987 "$app" "$m" --script "print" 2>&1 | head -1)
    check "script: runs without a screen, whatever SDL_VIDEODRIVER says (got: $out)" '[ "$out" = . ] || [ -z "$out" ]'
    # what stands before a colon is a machine's name for ssh, one word whatever is in it: never read by the
    # shell, never an option. A stand-in for ssh writes down what it was given.
    hw=$t/hostwork
    mkdir -p "$hw/bin" "$hw/at"
    printf '#!/bin/sh\nfor a in "$@"; do printf "[%%s]" "$a"; done >> "%s/ssh.log"\nexit 1\n' "$hw" > "$hw/bin/ssh"
    chmod +x "$hw/bin/ssh"
    host_try() { rm -f "$hw/ssh.log"; (cd "$hw/at" && PATH="$hw/bin:$PATH" "$app" "$1" --script "print" > "$hw/said" 2>&1) || true; }
    nl='
'
    bad=""
    for host in 'x`touch F`' 'x$(touch F)' 'x;touch F' 'a b' "x'y" "x${nl}touch F"; do
        host_try "$host:c"
        [ "$(cat "$hw/ssh.log" 2>/dev/null)" = "[$host][lopan][serve]" ] || bad="$bad <$host>"
    done
    check "remote: a machine's name reaches ssh as one word, and the shell runs nothing in it (wrong:$bad; made: $(ls "$hw/at" | tr '\n' ' '))" '[ -z "$bad" ] && [ -z "$(ls "$hw/at")" ]'
    host_try '-oProxyCommand=touch F:c'
    check "remote: a name that starts with a dash is no machine, and ssh is not run (said: $(head -c 120 "$hw/said"))" '[ ! -e "$hw/ssh.log" ] && grep -q "starts with a dash" "$hw/said" && [ -z "$(ls "$hw/at")" ]'
    mkdir "$hw/at/box:1"
    printf 'a\n' > "$hw/at/box:1/a.txt"
    host_try 'box:1'
    check "remote: a folder here with a colon in its name is opened as the folder it is (said: $(head -c 120 "$hw/said"))" '[ ! -e "$hw/ssh.log" ] && ! grep -q "nothing answered" "$hw/said"'
    # frontends that stay: none at open, one from the first change in its language, none again once it
    # was not asked for the idle time (a project of many languages is not many programs waiting)
    fr=$t/fronts
    cp -r "$m" "$fr"
    printf '#!/bin/sh\necho $$ > "%s"\nexec "%s" serve\n' "$t/fr-pid" "$lopan" > "$t/fr-serve"; chmod +x "$t/fr-serve"
    says() { printf "$1\\t%d\\n%b" "$(printf '%b' "$2" | wc -c)" "$2"; }
    stay() { ps -A -o ppid= -o args= | awk -v p="$(cat "$t/fr-pid")" '$1 == p && / --serve$/' | wc -l | tr -d ' ' >> "$t/fr-seen"; }
    : > "$t/fr-seen"
    { says open "$fr\\t"; says refresh ""; sleep 1; stay; echo //more >> "$fr/web/lib/util.js"; says refresh all; sleep 1; stay; sleep 3; stay; } |
        LOPAN_FRONTEND_IDLE=3 "$t/fr-serve" > /dev/null 2>&1
    out=$(tr '\n' ' ' < "$t/fr-seen")
    check "frontends: none stays at open, one from a change in its language, none after the idle time (got: $out)" '[ "$out" = "0 1 0 " ]'
    # a map dragged while its source sends a new index goes on moving: the update does not let go of it
    out=$(changing "wait 1; press 300 300; move 400 300; state; change; wait 1; move 500 300; state; move 600 300; release 600 300; state" | sed -n 's/^camera //p' | cut -d' ' -f1 | tr '\n' ' ')
    check "pan: a drag of the map goes on through an update (the camera at each move: $out)" '(set -- $out; [ $# = 3 ] && [ "$2" -lt "$1" ] && [ "$3" -lt "$2" ])'
    # a source that prints a line of its own before its answer is told what is wrong, not "not a directory"
    room ""; printf 'open raw\nloading the map...\n' > "$t/room.map.answer"
    out=$(on "$t/room.map" --size 800x600 --script "print" 2>&1 | grep '^lopan:' | head -1)
    check "source: one that prints before its answer is told that stdout is the connection (got: $out)" 'echo "$out" | grep -q "loading the map" && echo "$out" | grep -q "stderr" && ! echo "$out" | grep -q "not a directory"'
    # a source that claims four billion columns for a text is held to what a box can have: the window goes on
    sed 's/^\(b	one	.*\)	1	20$/\1	4000000000	20/' "$t/given.map" > "$t/columns.map"
    took=$( { s=$(date +%s); timeout 60 "$app" "$t/columns.map" --with "$made" --size 1300x860 --script "goto one; key enter; wait 1; print" > "$t/ncol.out" 2>/dev/null; echo $(( $(date +%s) - s )); } )
    check "source: an absurd number of columns does not hang the window (took ${took}s, selected: $(tail -1 "$t/ncol.out"))" 'grep -q 4000000000 "$t/columns.map" && [ "$took" -lt 5 ] && [ "$(tail -1 "$t/ncol.out")" = one ]'
    # a change of grain: the source is told what is selected first, when it has not been yet
    : > "$t/room.map.asked"
    on "$t/room.map" --size 1300x860 --script "goto lid; type g; type 2; print" -- grains=near,far > /dev/null 2>&1 || true
    out=$(grep -E '^refresh	.*	lid	|^grain	far' "$t/room.map.asked" | cut -f1 | tr '\n' ' '); rm -f "$t/room.map.asked"
    check "grain: the view, with what is selected, reaches the source before the grain does (order: $out)" '[ "$out" = "refresh grain " ]'
    # the grain picked for a place is the one it opens at the next time; one it can't show is said, and the pick kept
    tab=$(printf "\t")
    grained() { # GRAIN: a map with a box only it has; at far what was selected at near is all of d/a and a quarter of d (lit)
        printf 'n|.||dir||0|0|cut\nn|d|.|dir||0|0|d\nn|d/a|d|file||1|2|a\nn|d/b|d|file||1|1|b\nn|d/only-%s|d|file||1|1|only\n' "$1"
        printf 'b|.|0|0|100|60|8|0|0\nb|d|4|10|90|46|6|0|0\nb|d/a|8|20|24|6|0|1|20\nb|d/b|40|20|24|4|0|1|20\nb|d/only-%s|40|40|24|4|0|1|20\n' "$1"
        [ "$1" = near ] || printf 'a|d/a|lit|1\na|d|lit|0.25\n'
    }
    here_map=$t/here.map there_map=$t/there.map; : > "$here_map.asked"
    for place in "$here_map" "$there_map"; do grained near | map "$place"; grained far | map "$place.far"; done
    opens() { echo "close; open --with=$made${tab}$1${tab}flags=lit${tab}$2"; } # MAP, its other words: opened again
    gr_run() { on "$here_map" --size 1300x860 --script "$1" -- flags=lit grains=near,far 2>/dev/null | tr '\n' '|' || true; }
    both=grains=near,far one="grains=near${tab}missing=far start it with more${tab}missing=beyond${tab}missing=near is there"
    out=$(gr_run "grains; type g; type 2; $(opens "$here_map" "$both${tab}--v"); grains; print")
    check "grain: a place opens at the one picked there last, whatever its arguments (got: $out)" '[ "$out" = "near|far||" ] && [ "$(grep -c "^open	[^	]*	far" "$here_map.asked")" = 1 ]'
    rm -f "$here_map.asked"
    out=$(gr_run "type g; type 2; $(opens "$there_map" "$both"); grains")
    check "grain: and another place as it comes (got: $out)" '[ "$out" = "near|" ]'
    out=$(gr_run "type g; type 2; $(opens "$here_map" "$one"); grains; key g; type 2; grains; $(opens "$here_map" "$both"); grains")
    check "grain: one that can't be had is told with what it needs, can't be picked, and is the one it opens at when it can be had again (got: $out)" '[ "$out" = "near|far start it with more|beyond |near|far start it with more|beyond |far|" ]'
    out=$("$app" "$m" --grain block --size 1200x900 --script "grains; close; open $m; grains; type g; type f; close; open $m; grains" 2>/dev/null | tr '\n' '|') || true
    check "grain: code too, and what the command line says goes before it, once (got: $out)" '[ "$out" = "block|def|file|" ]'
    out=$(gr_run "state; type g; type 2; state" | tr '|' '\n' | grep -E '^(feed|recent) ' | uniq | wc -l)
    check "grain: another one is no change of the map: nothing on the log, nothing for c (states that differ: $out)" '[ "$out" = 1 ]'
    # what was selected is lit in another grain: where its source says, or in code the place around it
    out=$(gr_run "goto d/only-near; type g; type 2; print; lit; refresh; lit; key escape; lit")
    check "lit: what was selected is marked where it is now, until Esc (got: $out)" '[ "$out" = "|0.25 d|1.00 d/a|0.25 d|1.00 d/a|" ]'
    out=$(gr_run "goto d/only-near; type g; type 2; type g; type 1; print; lit; type g; type 2; goto d/b; lit; type g; type 1; print")
    check "lit: selected again where it is a node, and let go for another (got: $out)" '[ "$out" = "d/only-near|d/b|" ]'
    out=$("$app" "$m" --size 1200x900 --script "goto web/main.js#main; type g; type f; print; lit; type g; type b; print; lit" 2>/dev/null | tr '\n' '|')
    check "lit: a function, at the grain of files, is its file; and itself again (got: $out)" '[ "$out" = "|1.00 web/main.js|web/main.js#main|" ]'
    # an edit and what is on the disk. A small project: other() in a.c, used in three files; e.c by itself
    ed_make() {
        rm -rf "$1"; mkdir -p "$1/d"
        printf 'int other(void) {\n    return 1;\n}\n\nint keep(void) {\n    return 2;\n}\n' > "$1/a.c"
        for f in b c d/c; do printf 'int other(void);\nint use_it(void) {\n    return other();\n}\n' > "$1/$f.c"; done
        printf 'int alone(void) {\n    return 3;\n}\n' > "$1/e.c"
    }
    ed=$t/edits
    # another program wrote the file since the map looked: the edit is refused, and their change stays
    ed_make "$ed"
    out=$("$app" "$ed" --size 1000x700 --script "goto a.c#keep; sh sh -c 'echo //theirs >> $ed/a.c'; key delete; state" 2>/dev/null | grep '^toast' || true)
    check "edit: a file changed by another program since the last look is not written over (said: $out)" 'echo "$out" | grep -q "changed by something else" && grep -q theirs "$ed/a.c" && grep -q "int keep" "$ed/a.c"'
    # a file that can't be read is not taken for empty: it is not removed (as root everything can be read: skipped)
    if [ "$(id -u)" != 0 ]; then
        ed_make "$ed"; chmod 000 "$ed/e.c"
        out=$("$lopan" edit "$ed" remove e.c '' 2>&1 | tail -1) || true
        check "edit: a file that can't be read is not removed (said: $out)" '[ -e "$ed/e.c" ] && echo "$out" | grep -q "can.t be read"'
        chmod 644 "$ed/e.c"
    fi
    # an edit over several files is all of them or none: one that can't be written, and the others are as they were
    if [ "$(id -u)" != 0 ]; then
        ed_make "$ed"; cp -r "$ed" "$t/edits-want"; chmod 444 "$ed/d/c.c"
        out=$("$lopan" edit "$ed" rename 'a.c#other' '' another 2>&1 | tail -1) || true
        chmod 644 "$ed/d/c.c"
        check "edit: a rename that can't write one of its files changes none (said: $out; differ: $(diff -rq "$ed" "$t/edits-want" | wc -l))" 'diff -rq "$ed" "$t/edits-want" > /dev/null && echo "$out" | grep -q "nothing was changed"'
    fi
    # a file or a folder may have a space in its name, as a new one may; not at its ends, and a definition never
    sp="$t/spaces"; mkdir -p "$sp/my dir"; printf 'int far_down(void);\n' > "$sp/my dir/odd name.h"
    printf '#include "my dir/odd name.h"\nint far_down(void) { return 1; }\n' > "$sp/main.c"
    was=$(cd "$sp" && find . -type f | sort | xargs -d '\n' md5sum)
    "$lopan" edit "$sp" rename "my dir/odd name.h" "" "odd  other.h" > "$t/sp-u1" 2>/dev/null || true
    "$lopan" edit "$sp" rename "my dir" "" "his own dir" > "$t/sp-u2" 2>/dev/null || true
    now=$(head -1 "$sp/main.c"; ls "$sp"/*/)
    for bad in "main.c| main.c" "main.c|main.c " "main.c|a/b" "main.c#far_down|far down"; do
        "$lopan" edit "$sp" rename "${bad%%|*}" "" "${bad#*|}" 2>&1 | grep -c "is not a name"
    done > "$t/sp-bad"
    cat "$t/sp-u2" "$t/sp-u1" | "$lopan" edit "$sp" - > /dev/null 2>&1 || true
    check "edit: a file and a folder are renamed to a name with a space (got: $(echo "$now" | tr '\n' '|'))" '[ "$now" = "#include \"his own dir/odd  other.h\"
odd  other.h" ] && [ "$was" = "$(cd "$sp" && find . -type f | sort | xargs -d "\n" md5sum)" ]'
    check "edit: a space at the end of a name, or in a definition's, is refused" '[ "$(tr -d "\n" < "$t/sp-bad")" = 1111 ]'
    # what the map doesn't show (git ignores it) stays where it was when its folder is renamed, moved or removed, and that is said
    ig="$t/ignored"
    for op in "rename web '' site" "move web '' d" "remove web"; do
        rm -rf "$ig"; mkdir -p "$ig/web" "$ig/d" "$ig/plain"; echo d > "$ig/d/d.txt"; echo p > "$ig/plain/p.txt"
        printf '.env\n' > "$ig/.gitignore"; echo secret > "$ig/web/.env"; echo a > "$ig/web/a.txt"
        (cd "$ig" && git init -q . && git add -A)
        eval "\"$lopan\" edit \"$ig\" $op" > /dev/null 2> "$t/ig-said"
        "$lopan" edit "$ig" remove plain > /dev/null 2> "$t/ig-plain"
        check "edit: a folder that keeps what the map doesn't show: $op (said: $(cat "$t/ig-said"))" 'grep -qx "what the map doesn.t show stays in web" "$t/ig-said" && [ "$(cat "$ig/web/.env")" = secret ] && [ ! -e "$ig/web/a.txt" ] && [ ! -s "$t/ig-plain" ] && [ ! -e "$ig/plain" ]'
    done
    # one that stays only because the folder it is in can't be written holds nothing: that is another thing to say
    if [ "$(id -u)" != 0 ]; then
        rm -rf "$ig"; mkdir -p "$ig/q/web/in"; echo a > "$ig/q/web/in/a.txt"; echo b > "$ig/q/web/b.txt"; chmod 555 "$ig/q"
        "$lopan" edit "$ig" remove q/web > /dev/null 2> "$t/ig-said" || true
        chmod 755 "$ig/q"
        check "edit: an empty folder that can't be removed is said to be that (said: $(cat "$t/ig-said"))" '[ "$(cat "$t/ig-said")" = "the empty folder q/web could not be removed" ] && [ -z "$(ls "$ig/q/web")" ]'
    fi
    # a script stays one: its mode goes with it through a move, a rename, and a removal and its undo
    ed_make "$ed"; printf '#!/bin/sh\necho hi\n' > "$ed/tool.sh"; chmod 755 "$ed/tool.sh"
    mode_of() { stat -c %a "$1" 2>/dev/null || stat -f %Lp "$1" 2>/dev/null || echo gone; }
    "$lopan" edit "$ed" move tool.sh '' d > "$t/ed-u1"
    moved=$(mode_of "$ed/d/tool.sh")
    "$lopan" edit "$ed" - < "$t/ed-u1" > /dev/null
    back=$(mode_of "$ed/tool.sh")
    "$lopan" edit "$ed" rename tool.sh '' tool2.sh > /dev/null
    renamed=$(mode_of "$ed/tool2.sh")
    "$lopan" edit "$ed" remove tool2.sh '' > "$t/ed-u2"
    "$lopan" edit "$ed" - < "$t/ed-u2" > /dev/null
    again=$(mode_of "$ed/tool2.sh")
    check "edit: an executable keeps its mode (moved $moved, undone $back, renamed $renamed, removed and undone $again)" '[ "$moved$back$renamed$again" = 755755755755 ]'
    # changed by something else since the edit, it stays as that left it: the undo of an edit in a file is not about its mode
    printf '#!/bin/sh\ngreet() { echo hi; }\ngreet\n' > "$ed/greet.sh"; chmod 644 "$ed/greet.sh"
    "$lopan" edit "$ed" rename "greet.sh#greet" "" hello > "$t/ed-u5" 2> /dev/null
    chmod 700 "$ed/greet.sh"
    "$lopan" edit "$ed" - < "$t/ed-u5" > "$t/ed-u6"
    undone=$(mode_of "$ed/greet.sh") text=$(sed -n 2p "$ed/greet.sh"); chmod 750 "$ed/greet.sh"
    "$lopan" edit "$ed" - < "$t/ed-u6" > /dev/null
    check "edit: an undo leaves a mode set since as it is (undone $undone, done again $(mode_of "$ed/greet.sh"))" '[ "$undone $(mode_of "$ed/greet.sh")" = "700 750" ] && [ "$text" = "greet() { echo hi; }" ] && grep -q "^hello() " "$ed/greet.sh"'
    printf 'put\tgreet.sh\techo\\n\t711\n' | "$lopan" edit "$ed" - > "$t/ed-u7"
    "$lopan" edit "$ed" - < "$t/ed-u7" > /dev/null
    check "edit: an edit that sets a mode is undone with it (got: $(mode_of "$ed/greet.sh"))" '[ "$(mode_of "$ed/greet.sh")" = 750 ]'
    rm "$ed/greet.sh"
    # and so does a folder: what only its owner may enter is not opened to all by a rename, nor by an undo
    mkdir -p "$ed/priv/deep"; echo 'int k(void) { return 1; }' > "$ed/priv/deep/k.c"; echo a > "$ed/priv/a.txt"; chmod 700 "$ed/priv"; chmod 750 "$ed/priv/deep"
    modes() { echo "$(mode_of "$ed/$1") $(mode_of "$ed/$1/deep")"; }
    said=
    for op in "remove priv" "rename priv '' privX" "move priv '' d" "remove priv/deep/k.c"; do
        eval "\"$lopan\" edit \"$ed\" $op" > "$t/ed-u3"
        at=priv; [ -d "$ed/privX" ] && at=privX; [ -d "$ed/d/priv" ] && at=d/priv
        done_=$(modes $at)
        "$lopan" edit "$ed" - < "$t/ed-u3" > "$t/ed-redo"
        undone=$(modes priv)
        "$lopan" edit "$ed" - < "$t/ed-redo" > "$t/ed-u4"
        "$lopan" edit "$ed" - < "$t/ed-u4" > /dev/null
        said="$said${op%% *}: $done_, $undone, $(modes priv); "
    done
    want="remove: gone gone, 700 750, 700 750; rename: 700 750, 700 750, 700 750; move: 700 750, 700 750, 700 750; remove: 700 gone, 700 750, 700 750; "
    check "edit: a folder keeps its mode (done, undone, done and undone again: $said)" '[ "$said" = "$want" ]'
    # closed to others by somebody after a rename or a move, it stays closed when that is undone; and after the undo, when it is done again
    said=
    for op in "rename open.txt '' other.txt" "move open.txt '' d" "rename shop '' shut"; do
        case "$op" in *shut) was=shop at=shut close=700 ;; *d) was=open.txt at=d/open.txt close=600 ;; *) was=open.txt at=other.txt close=600 ;; esac
        for first in done undone; do
            rm -rf "$ed/open.txt" "$ed/other.txt" "$ed/d/open.txt" "$ed/shop" "$ed/shut"
            mkdir -p "$ed/shop/deep"; echo o > "$ed/open.txt"; echo s > "$ed/shop/deep/s.txt"
            chmod 644 "$ed/open.txt" "$ed/shop/deep/s.txt"; chmod 755 "$ed/shop" "$ed/shop/deep"
            eval "\"$lopan\" edit \"$ed\" $op" > "$t/ed-u9"
            [ $first = undone ] || chmod $close "$ed/$at"
            "$lopan" edit "$ed" - < "$t/ed-u9" > "$t/ed-redo"
            [ $first = done ] || chmod $close "$ed/$was"
            [ $first = done ] || "$lopan" edit "$ed" - < "$t/ed-redo" > /dev/null
            [ $first = done ] && said="$said$(mode_of "$ed/$was") " || said="$said$(mode_of "$ed/$at"), "
        done
    done
    check "edit: closed to others since, it isn't opened by an undo, nor by doing it again (a file renamed, moved, a folder: $said)" '[ "$said" = "600 600, 600 600, 700 700, " ]'
    # (a folder that went with its last file has nothing of the one that was there for the file already)
    mkdir "$ed/one" "$ed/shutin"; echo 1 > "$ed/one/1.txt"; echo 2 > "$ed/shutin/2.txt"; chmod 755 "$ed/one"; chmod 700 "$ed/shutin"
    "$lopan" edit "$ed" move one/1.txt '' shutin > "$t/ed-u9"
    "$lopan" edit "$ed" - < "$t/ed-u9" > /dev/null
    check "edit: a folder that comes back with its file has its own mode (got: $(mode_of "$ed/one"))" '[ "$(mode_of "$ed/one") $(mode_of "$ed/shutin")" = "755 700" ]'
    rm -rf "$ed/open.txt" "$ed/other.txt" "$ed/d/open.txt" "$ed/shop" "$ed/shut" "$ed/one" "$ed/shutin"
    # with what else a folder's mode says: only the owner of a file removes it (1000), new files are of its group (2000)
    if chmod 2770 "$ed/priv" 2>/dev/null && [ "$(mode_of "$ed/priv")" = 2770 ]; then
        chmod 1777 "$ed/priv/deep"
        "$lopan" edit "$ed" remove priv > "$t/ed-u8"
        "$lopan" edit "$ed" - < "$t/ed-u8" > /dev/null
        said="$(modes priv)"
        "$lopan" edit "$ed" rename priv '' privZ > "$t/ed-u8"
        said="$said, $(modes privZ)"
        "$lopan" edit "$ed" - < "$t/ed-u8" > /dev/null
        check "edit: a folder keeps its sticky and its group bit (undone, renamed, undone: $said, $(modes priv))" '[ "$said, $(modes priv)" = "2770 1777, 2770 1777, 2770 1777" ]'
        chmod 0700 "$ed/priv"; chmod g-s "$ed/priv"; chmod 0750 "$ed/priv/deep"
    fi
    # ... where the group's bit can't be set, as in a Mac's folder of another group: all else of its mode stays (tests/mac/like.c)
    # (nix lets nobody set it while it builds: there is nothing to try there)
    if [ -n "${like:-}" ] && chmod 3770 "$ed/priv" 2> /dev/null; then
        chmod 1750 "$ed/priv/deep"
        OTHER_GROUP=1 as_mac "$lopan" edit "$ed" remove priv > "$t/ed-u8"
        OTHER_GROUP=1 as_mac "$lopan" edit "$ed" - < "$t/ed-u8" > /dev/null
        check "edit: a folder that can't have its group's bit back has the rest (got: $(modes priv))" '[ "$(modes priv)" = "1770 1750" ]'
        chmod 0700 "$ed/priv"; chmod 0750 "$ed/priv/deep"
    fi
    # (a system may leave out of them what this user may not set: macOS the group's bit, in a folder of another group)
    printf 'mkdir\tsly\t7755\n' | "$lopan" edit "$ed" - > /dev/null
    check "edit: a folder's mode in an undo has no more than those (got: $(mode_of "$ed/sly"))" 'case "$(mode_of "$ed/sly")" in 3755|2755|1755|755) true ;; *) false ;; esac'
    rmdir "$ed/sly"
    # one that may not be written can't be emptied: the rename above it is refused, and leaves nothing of the new folder
    chmod 555 "$ed/priv/deep"
    tree=$(cd "$ed" && find . | sort)
    if [ "$(id -u)" != 0 ]; then
        "$lopan" edit "$ed" rename priv '' privY > /dev/null 2> "$t/ed-why" || true
        check "edit: a rename refused over a folder that can't be written leaves nothing behind ($(cat "$t/ed-why"))" '[ "$tree" = "$(cd "$ed" && find . | sort)" ] && grep -q "nothing was changed" "$t/ed-why" && [ "$(mode_of "$ed/priv/deep")" = 555 ]'
    fi
    chmod 750 "$ed/priv/deep"
    # nor does one whose first file, or a later one, can't be written in its new place (more than a file may hold here)
    nd="$t/no-dirs"; mkdir -p "$nd/b/in" "$nd/d"; echo d > "$nd/d/d.txt"; echo a > "$nd/b/in/a.txt"
    head -c 400000 /dev/zero | tr '\0' x > "$nd/b/in/big.txt"; cp "$nd/b/in/big.txt" "$nd/b/0.txt"
    was=$(cd "$nd" && find . | sort); left=
    for op in "rename b '' zz" "move b '' d" "rename b/in '' zz"; do
        (trap '' XFSZ; ulimit -f 60; eval "\"$lopan\" edit \"$nd\" $op") > /dev/null 2> "$t/nd-why" || true
        [ "$was" = "$(cd "$nd" && find . | sort)" ] && grep -q "nothing was changed" "$t/nd-why" || left="$left$op; "
    done
    check "edit: refused in the new place, no new folder stays (left by: $left)" '[ -z "$left" ]'
    printf 'put\tsly.sh\techo\\n\t4755\n' | "$lopan" edit "$ed" - > /dev/null
    check "edit: a mode in an undo is its nine bits, no more (got: $(mode_of "$ed/sly.sh"))" '[ "$(mode_of "$ed/sly.sh")" = 755 ]'
    # an undo is held against what its edit left: another program wrote the file since, and u is refused,
    # their line stays, and the undo is still there to try (twice the same word)
    ed_make "$ed"
    out=$("$app" "$ed" --size 1000x700 --script "goto a.c#keep; key delete; sh sh -c 'echo //theirs >> $ed/a.c'; refresh; type u; state; type u; state" 2>/dev/null | grep -c '^toast a.c was changed by something else since' || true)
    check "undo: not done over what another program wrote since, and it stays to be tried again (refused $out times; theirs: $(grep -c theirs "$ed/a.c"))" '[ "$out" = 2 ] && grep -q theirs "$ed/a.c" && ! grep -q "int keep" "$ed/a.c"'
    # an undo over four files, one of them changed since: none is put back
    ed_make "$ed"
    "$app" "$ed" --size 1000x700 --script "goto a.c#other; type r; type new; key enter; wait 1; sh sh -c 'echo //theirs >> $ed/c.c'; refresh; type u; wait 1" > /dev/null 2>&1 || true
    check "undo: of a rename over four files, with one changed since, is none of it (files still renamed: $(grep -l othernew "$ed"/*.c "$ed"/d/*.c | wc -l))" '[ "$(grep -l othernew "$ed"/*.c "$ed"/d/*.c | wc -l)" = 4 ] && grep -q theirs "$ed/c.c"'
    # and an undo with nothing in its way is done, and redone
    ed_make "$ed"; cp -r "$ed" "$t/edits-was"
    "$app" "$ed" --size 1000x700 --script "goto a.c#other; type r; type new; key enter; wait 1; type u; wait 1" > /dev/null 2>&1 || true
    check "undo: of a rename over four files puts every byte back" 'diff -rq "$ed" "$t/edits-was" > /dev/null'
    # two edits through lopan serve with no refresh between: the second is not refused for the first one's change
    ed_make "$ed"
    ask() { printf '%s\t%d\n%s' "$1" "${#2}" "$2"; }
    { ask hello 3; ask open "$ed	def"; ask refresh ""; ask index-delta ""; ask edit "remove	a.c#keep	"; ask edit "remove	a.c#other	"; ask quit ""; } | "$lopan" serve > /dev/null 2>&1 || true
    check "serve: two edits one after the other are both done (functions left in a.c: $(grep -c "^int " "$ed/a.c"))" '! grep -q "^int " "$ed/a.c"'
    # a frontend that stays there ends when nobody asks for anything: a window that is paused doesn't
    if [ -r /proc/self/status ]; then
        ed_make "$ed"
        mkfifo "$t/serve-in"
        LOPAN_FRONTEND_IDLE=1 "$lopan" serve < "$t/serve-in" > /dev/null 2>&1 &
        server=$!
        exec 8> "$t/serve-in"
        fronts() { cat /proc/[0-9]*/status 2>/dev/null | awk -v p="$server" '/^PPid:/ && $2 == p { n++ } END { print n + 0 }'; }
        until_fronts() { for i in $(seq 1 50); do [ "$(fronts)" = "$1" ] && break; sleep 0.1; done; fronts; }
        { ask hello 3; ask open "$ed	def"; ask refresh ""; } >&8
        sleep 0.5
        echo '//more' >> "$ed/a.c"
        ask refresh all >&8
        out="$(until_fronts 1) $(until_fronts 0)"
        echo '//more' >> "$ed/a.c"
        ask refresh all >&8
        out="$out $(until_fronts 1)"
        exec 8>&-
        wait "$server" || out="$out and it failed"
        check "serve: a frontend stays from a change, ends when nothing is asked, and starts again (got: $out)" '[ "$out" = "1 0 1" ]'
    fi
    # the pointer rests on the end of a line that is cut; then the project changes: the cut line under the
    # pointer was a node of the map before, and is let go (it used to be read by its old number, and could crash)
    { printf 'n\t.\t\tdir\t\t0\t0\tcut\nn\tz\t.\tfile\t\t1\t3\tz\na\tz\tcols\t620\nt\tz\tbefore it\\n'; for n in $(seq 1 60); do printf 'long line '; done; printf '\\nafter it\\n\t\t\n'; } > "$t/cut-2.map"
    { cat "$t/cut-2.map"; for n in $(seq 1 300); do printf 'n\ta%s\t.\tfile\t\t1\t1\ta%s\n' "$n" "$n"; done; } > "$t/cut.map"
    at=$(on "$t/cut.map" --size 1300x860 --script "goto z; zoom 3; wait 1; state" 2>/dev/null | awk '/^sel_box/ { w = $4 } /^code/ { printf "%d %d", $2 + (2 + w - 4 - 6) * $4 - 1100, $3 + 1.5 * $5 }')
    out=$(on "$t/cut.map" --size 1300x860 --script "goto z; zoom 3; wait 1; mdrag 1250 780 150 780; wait 1; move $at; wait 1; state; sh mv $t/cut-2.map $t/cut.map; refresh; state" 2>/dev/null | sed -n 's/^hover_cut //p' | tr '\n' ' ')
    check "hover: a cut line under the pointer is let go when the map changes (its line, before and after: $out; pointer at $at)" 'set -- $out; [ "$1" -gt 0 ] && [ "$2" = 0 ]'
    # ---- what the view holds of an index, across a new one (src/view_kept.c) ----
    # Every entry of its table is made to hold something, then the project changes in one of six ways, and
    # each entry must be at the same thing still, or hold nothing: never a number of the index before.
    hd=$t/held
    held_files() { # WHAT: m.c as it is after that change (f5 is what is held)
        mkdir -p "$hd"
        awk -v what="$1" 'BEGIN {
            if (what == "above") printf "int came_above(void) {\n    return -1;\n}\n\n"
            if (what == "namesake" || what == "both") printf "int f5(void) {\n    return 55;\n}\n\n"
            for (i = 0; i < 10; i++) {
                if (i == 5 && what == "gone") continue
                body = i
                if (i == 5 && (what == "edited" || what == "both")) body = "500 + 5"
                printf "int f%d(void) {\n    return %s;\n}\n\n", i, body
            }
        }' > "$hd/m.c.$1"
        printf 'int elsewhere(void) {\n    return %s;\n}\n' "$([ "$1" = other ] && echo 2 || echo 1)" > "$hd/other.c.$1"
    }
    for what in start above gone edited namesake both other; do held_files "$what"; done
    held_try() { # WHAT; how the box at the top or the menu is opened, or the button pressed; what else is held
        rm -rf "$hd/p"; mkdir -p "$hd/p"
        cp "$hd/m.c.start" "$hd/p/m.c"; cp "$hd/other.c.start" "$hd/p/other.c"
        "$app" "$hd/p" --size 1000x700 --script "goto m.c#f5; $2; hold multi m.c#f6; hold multi m.c#f5; hold way m.c#f4; hold way m.c#f5; $3 hold drop m.c#f5; hold tsel_node m.c#f5; hold hover m.c#f5; hold hover_cut m.c#f5; hold hover_diff_node m.c#f5; hold hover_ref 1; hold hover_diff 1; hold flash_ref 1; hold use_at 1; sh cp $hd/m.c.$1 $hd/p/m.c; sh cp $hd/other.c.$1 $hd/p/other.c; refresh; wait 1; held" 2>/dev/null | grep '^held '
    }
    was=$(held_try start "type r" "" | awk '$2 == "sel" { print $6 }') # the hash of f5 as it was
    at=$("$app" "$hd/p" --size 1000x700 --script "goto m.c#f5; state" 2>/dev/null | sed -n 's/^sel_at //p')
    held_bad=""
    for what in above other gone edited namesake both; do
        # three states that can't be at once: a name being typed for it, its menu open, the button down on it
        for open in prompt menu press; do
            case $open in
                prompt) got=$(held_try "$what" "type r" "hold moving m.c#f5;") ;;
                menu) got=$(held_try "$what" "rclick $at" "hold moving m.c#f5;") ;;
                press) got=$(held_try "$what" "press $at" "") ;;
            esac
            # what each entry must be after this change: at f5 as it was (same), at the node its id names (id), or nothing (-)
            bad=$(echo "$got" | awk -v what="$what" -v was="$was" -v open="$open" '
                function want(name) {
                    let_go = (name ~ /^(moving|drop|hover|hover_cut|hover_diff_node)$/)
                    writes = (name ~ /^(prompt_node|menu_node)$/)
                    if (let_go) return "-"
                    if (name == "prompt_node" && open != "prompt") return "-"
                    if (name == "menu_node" && open != "menu") return "-"
                    if (name == "down_node" && open != "press") return "-"
                    if (what == "gone") return "-"
                    if (what == "above" || what == "other" || what == "namesake") return "same"
                    if (name == "tsel_node") return "-"         # its text changed
                    if (what == "both" && writes) return "-"    # which f5 is not sure, and it is about to be written to
                    return "id"
                }
                $3 == "place" { if ($4 != "-") print $2 " is a place of the old index: " $4; next }
                $3 == "count" || $3 == "asked" { next }
                {
                    w = want($2)
                    if ($0 ~ /OUT-OF-THE-INDEX/) { print $2 " is at a number past the end of the index"; next }
                    if (w == "-") { if ($4 != "-") print $2 " should hold nothing after `" what "`, holds " $4 " at " $5; next }
                    if ($4 == "-") { print $2 " should still be held after `" what "`, holds nothing"; next }
                    # the last node of the entry is f5 (a list has another before it)
                    id = $(NF - 1); hash = $NF
                    if (w == "same" && hash != was) print $2 " is at " id ", which is not f5 as it was, after `" what "`"
                    if (w == "id" && id != "m.c#f5" && id != "m.c#f5~2") print $2 " is at " id " after `" what "`"
                }')
            [ -n "$bad" ] && held_bad="$held_bad [$what, $open: $bad]"
        done
    done
    check "held: each thing the view holds is at the same thing after the project changed, or holds nothing (wrong:$held_bad)" '[ -z "$held_bad" ]'
    # the table is the whole of it: every NodeRef in the View is in it, no node is kept as a bare number,
    # and it has the entries it had (one taken out is a test failing here)
    refs=$(awk '/^struct View \{/ { in_view = 1 } in_view && /^    NodeRef / { gsub(/\[[0-9]*\]/, ""); gsub(/[;,]/, " "); for (i = 2; i <= NF; i++) { if ($i ~ /^\/\*/) break; print $i } } in_view && /^\};/ { exit }' "$here/../src/view.c" | sort | tr '\n' ' ')
    tabled=$(on "$views" --size 1000x700 --script "held" 2>/dev/null | awk '$1 == "held" && ($3 == "node" || $3 == "nodes") { print $2 }' | sort | tr '\n' ' ')
    bare=$(awk '/^struct View \{/ { in_view = 1 } in_view && /^    u32 [^;]*(_node|\<sel\>|\<hover\>|\<moving\>|\<drop\>)/ { print } in_view && /^\};/ { exit }' "$here/../src/view.c")
    names=$(on "$views" --size 1000x700 --script "held" 2>/dev/null | awk '$1 == "held" { print $2 }' | tr '\n' ' ')
    check "held: every node the View keeps is in the table (kept: $refs; in the table: $tabled), and none is a bare number ($bare)" '[ "$refs" = "$tabled" ] && [ -z "$bare" ]'
    check "held: the table has all its entries (got: $names)" '[ "$names" = "sel multi way down_node prompt_node menu_node moving drop tsel_node hover hover_cut hover_diff_node hover_ref hover_diff flash_ref use_at hot_count link_count arrow_count turn_count spot_count pick_count block_count head_spots touched_count wanted_count lit_count hit_count asked_id_len " ]'
    # a place asked for by its id, which the map does not have: kept through indexes without it, and
    # selected and gone to by the index that has it
    rows_of() { printf 'n\t.\t\tdir\t\t0\t0\trows\n'; for n in "$@"; do printf 'n\t%s\t.\tfile\t\t1\t1\t%s\n' "$n" "$n"; done; }
    rows_of f1 f2 f5 f7 > "$t/asked.map"; rows_of f1 f2 f5 f7 other > "$t/asked-2.map"; rows_of above f1 f2 f5 f7 other > "$t/asked-3.map"
    out=$(on "$t/asked.map" --size 1000x700 --script "goto f5; hold asked_id_len above; sh mv $t/asked-2.map $t/asked.map; refresh; wait 1; held; print; sh mv $t/asked-3.map $t/asked.map; refresh; wait 1; held; print" 2>/dev/null | awk '$1 == "held" && $2 == "asked_id_len" { printf "asked %s|", $4 } /^(f[0-9]|above)$/ { printf "%s|", $0 }')
    check "held: a place asked for by id waits for the index that has it, and is then selected (got: $out)" '[ "$out" = "asked above|f5|asked -|above|" ]'
    # a search being typed stays a search when the map changes: its list is made again, and Enter goes there
    rows_of f1 f2 f5 f7 > "$t/asked.map"; rows_of above f1 f2 f5 f7 > "$t/asked-2.map"
    out=$(on "$t/asked.map" --size 1000x700 --script "search f7; sh mv $t/asked-2.map $t/asked.map; refresh; wait 1; state; key enter; print" 2>/dev/null | grep -E '^search_none|^f[0-9]$' | tr '\n' '|')
    check "search: typed while the map changed, it still finds, and Enter goes there (got: $out)" '[ "$out" = "f7|" ]'
    # a letter the monospace font lacks is taken from another of lopan's own fonts: Hebrew in code is drawn as it
    # is in a title, not as U+FFFD. Told by pictures of two maps alike but for four letters: Hebrew in the
    # one, U+FFFD in the other; once in a name (a title), once in a text. Where the titles are alike
    # the fonts here have no Hebrew at all, and there is nothing to show
    he=$t/hebrew; mkdir -p "$he"
    letters=$(printf '\327\251\327\234\327\225\327\235'); missing=$(printf '\357\277\275\357\277\275\357\277\275\357\277\275')
    for d in a b; do
        [ $d = a ] && word=$letters || word=$missing
        printf 'n|.||dir||0|0|name\nn|x|.|file||1|1|%s\n' "$word" | map "$he/name-$d.map"
        printf 'n|.||dir||0|0|code\nn|x|.|file||1|2|x\na|x|cols|20\nt|x|first line\\nsays "%s"\\n||\n' "$word" | map "$he/code-$d.map"
        on "$he/name-$d.map" --size 900x600 --script "fit; shot $he/name-$d.bmp" > /dev/null 2>&1 || true
        on "$he/code-$d.map" --size 900x600 --script "goto x; zoom 3; wait 1; shot $he/code-$d.bmp" > /dev/null 2>&1 || true
    done
    titles=$(cmp -l "$he/name-a.bmp" "$he/name-b.bmp" 2>/dev/null | wc -l)
    code=$(cmp -l "$he/code-a.bmp" "$he/code-b.bmp" 2>/dev/null | wc -l)
    check "fonts: Hebrew in code is drawn where a title can draw it, not as the sign for a missing letter (bytes of the pictures that differ: titles $titles, code $code)" '[ "$titles" -lt 200 ] || [ "$code" -gt 200 ]'
    # a name's width is its columns, not its bytes: a Chinese letter is three bytes and two columns. A click on
    # the name goes to what it names; a click on what follows it does not (it did, as far as the bytes went)
    map "$t/cjk.map" <<'X'
n|.||dir||0|0|cjk
n|split|.|file||1|1|拆分
n|plain|.|file||1|1|plain
n|one|.|file||1|2|one
n|two|.|file||1|2|two
e|call|one|split|1|name
e|call|two|plain|1|name
r|call|one|2|12|拆分|split
r|call|two|2|12|plain|plain
t|one|def caller():\n    return 拆分("你好")\n||
t|two|def other():\n    return plain("ab")\n||
X
    name_click() { # ID COLUMN: where a click on that column of the second line of its text leads
        set -- "$1" "$2" $(on "$t/cjk.map" --size 1200x800 --script "goto $1; zoom 3; state" 2>/dev/null | sed -n 's/^code //p')
        on "$t/cjk.map" --size 1200x800 --script "goto $1; zoom 3; click $(echo "$3 $5 $2" | awk '{ printf "%d", $1 + ($3 + 0.5) * $2 }') $(echo "$4 $6" | awk '{ printf "%d", $1 + 1.5 * $2 }'); print" 2>/dev/null | tail -1
    }
    got="$(name_click 'one' 11)|$(name_click 'one' 13)|$(name_click 'one' 15)|$(name_click 'one' 16)|$(name_click 'two' 11)|$(name_click 'two' 16)"
    check "names: a name of two-column letters is clicked on its own columns, and what follows it is not it (got: $got)" '[ "$got" = "split|split|||plain|" ]'
    # a file that is as it was keeps its text through a new index (it is taken over, not made again from
    # nothing): with a question out at that moment, as the pager's is, every box stood empty until it came
    { printf 'n\t.\t\tdir\t\t0\t0\ttexts\nn\ta\t.\tfile\ta1\t1\t2\ta\nn\tb\t.\tfile\tb1\t1\t2\tb\n'; printf 't\ta\tone\\ntwo\\n\t\t\nt\tb\tone\\ntwo\\n\t\t\n'; } > "$t/texts.map"
    sed '/^t	b/s/two/more/; s/	b1	/	b2	/' "$t/texts.map" > "$t/texts-2.map"; sed '/^t	a/s/two/more/; s/	a1	/	a2	/' "$t/texts-2.map" > "$t/texts-3.map"
    out=$(on "$t/texts.map" --size 1000x700 --script "fit; wait 1; state; sh mv $t/texts-2.map $t/texts.map; refresh; state; wait 1; sh mv $t/texts-3.map $t/texts.map; refresh; state" 2>/dev/null | sed -n 's/^texts_carried //p' | tr '\n' '|')
    check "texts: of two files in sight, the one that did not change keeps its text through each new index, and the one that did stands as it was until its new text is there (unchanged and old: $out)" '[ "$out" = "0 0|1 1|1 1|" ]'
    # what a delta names is said of that index alone: not of the next one, nor of a whole one that comes after it (the
    # source tells of changes since a version the window never had, so it asks for all)
    sed 's/	a2	/	a3	/' "$t/texts.map" > "$t/texts-2.map"; { cat "$t/texts-2.map"; printf 'n\tc\t.\tfile\tc1\t1\t1\tc\n'; } > "$t/texts-3.map"
    printf 'index-delta ok\ndelta 900 901\n' > "$t/stray"
    out=$(on "$t/texts.map" --size 1000x700 --script "fit; wait 1; state; sh mv $t/texts-2.map $t/texts.map; refresh; state; wait 1; sh cp $t/stray $t/texts.map.answer; sh mv $t/texts-3.map $t/texts.map; refresh; state" 2>/dev/null | sed -n 's/^texts_carried //p' | tr '\n' '|')
    check "texts: what a delta named is asked for again once, not after the whole index that comes next (unchanged and old: $out)" '[ "$out" = "0 0|1 1|2 0|" ]'
    # a node that a delta names is asked for again also when its hash is empty, or the same as before; the other one isn't
    got=""
    for hash in "" b1; do
        { printf 'n\t.\t\tdir\t\t0\t0\ttexts\nn\ta\t.\tfile\t\t1\t2\ta\nn\tb\t.\tfile\t%s\t1\t2\tb\n' "$hash"; printf 't\ta\tone\\ntwo\\n\t\t\nt\tb\tone\\ntwo\\n\t\t\n'; } > "$t/texts.map"
        sed '/^t	b/s/two/more/' "$t/texts.map" > "$t/texts-2.map"; : > "$t/texts.map.asked"
        on "$t/texts.map" --size 1000x700 --script "fit; wait 1; sh mv $t/texts-2.map $t/texts.map; refresh; wait 1; state" > /dev/null 2>&1 || true
        got="$got$(sed -n 's/^files.//p' "$t/texts.map.asked" | tr -d '\t' | tr '\n' ' ')/ "
    done
    rm -f "$t/texts.map.asked"
    check "texts: one that changed is asked for again without a hash, or with the same (asked: $got)" '[ "$got" = "a|b| b| / a|b| b| / " ]'
    # so also when it changed out of sight, and other things changed before it is seen again
    { printf 'n\t.\t\tdir\t\t0\t0\ttexts\n'; for id in a b; do printf 'n\t%s\t.\tfile\tsame\t1\t2\t%s\nt\t%s\tone\\ntwo\\n\t\t\n' $id $id $id; done; } > "$t/texts.map"
    sed '/^t	b/s/two/more/' "$t/texts.map" > "$t/texts-2.map"; sed '/^t	a/s/two/more/' "$t/texts-2.map" > "$t/texts-3.map"; : > "$t/texts.map.asked"
    on "$t/texts.map" --size 1000x700 --script "fit; wait 1; goto a; zoom 40; wait 1; sh mv $t/texts-2.map $t/texts.map; refresh; wait 1; sh echo unseen >> $t/texts.map.asked; sh mv $t/texts-3.map $t/texts.map; refresh; wait 1; sh echo again >> $t/texts.map.asked; fit; wait 1; state" > /dev/null 2>&1 || true
    got=$(sed -n 's/^files.//p; /^unseen$/p; /^again$/p' "$t/texts.map.asked" | tr -d '\t' | tr '\n' ' '); rm -f "$t/texts.map.asked"
    check "texts: one that changed out of sight is asked for when it is seen again, also after another change (asked: $got)" '[ "$got" = "a|b| unseen a| again b| " ]'
    # every link of a map at once: a source asks for it by type (all-links:TYPE on the root), the reader
    # turns it off and on (L), a type turned off in the panel is off there too, and it follows the grain
    calls='e|call|lid|box/jug|1|name\n' uses='e|use|box/jug|lid|1|name\n' asks='a|.|all-links:call|1\n'
    links_of() { on "$t/room.map" --size 1300x860 --script "$@" 2>/dev/null | sed -n 's/^all_links //p; s/^toast //p' | tr '\n' '|'; }
    room "$calls$uses$asks"; out=$(links_of "wait 1; state; type L; state; type L; state")
    check "all links: a source asks for one type, and the reader has the last word (got: $out)" '[ "$out" = "1|only the links of the selection|1|every link of the map|" ]'
    room "$calls${uses}a|.|all-links:*|1\n"; out=$(links_of "wait 1; state")
    check "all links: every type at once, each way its own line (got: $out)" '[ "$out" = "2|" ]'
    room ""; out=$(links_of "wait 1; state; type L; state")
    check "all links: not on a map that does not ask, and none to turn on where there are no links (got: $out)" '[ "$out" = "this map has no links|" ]'
    room "$calls$uses$asks"; mv "$t/room.map" "$t/room.map.far"; room "$calls$uses"
    out=$(links_of "wait 1; state; type g; type 2; wait 1; state; type L; type g; type 1; wait 1; state; type g; type 2; wait 1; state" -- grains=near,far); rm -f "$t/room.map.far"
    check "all links: on at the grain that asks, off at the other, and on again though the reader had turned it off (got: $out)" '[ "$out" = "1|detail: far|detail: near|1|detail: far|" ]'
    # a source that asks now and then (a live map crossing its limit) is followed, until the reader presses L:
    # from then their choice holds
    room "$calls$uses"; cp "$t/room.map" "$t/room-0.map"; room "$calls$uses$asks"; cp "$t/room.map" "$t/room-1.map"
    now0="sh cp $t/room-0.map $t/room.map; refresh; wait 1; state" now1="sh cp $t/room-1.map $t/room.map; refresh; wait 1; state"
    out=$(on "$t/room.map" --size 1300x860 --script "wait 1; state; $now0; $now1; type L; state; $now0; $now1" 2>/dev/null | awk '/^layers_offered/ { if (seen) printf "%s ", on ? "on" : "off"; seen = 1; on = 0 } /^all_links/ { on = 1 } END { printf "%s", on ? "on" : "off" }')
    check "all links: the source's wish is followed until the reader presses L, then theirs holds (got: $out)" '[ "$out" = "on off on off off off" ]'
    # a type of line the map has had keeps its row when the map has none of it for a while (grey), and
    # its place: the rows under it don't jump
    room "$calls"; cp "$t/room.map" "$t/room-0.map"; room "$calls$uses"; cp "$t/room.map" "$t/room-1.map"
    out=$(on "$t/room.map" --size 1300x860 --script "wait 1; state; $now0; $now1" 2>/dev/null | sed -n 's/^line_types //p' | tr '\n' '|')
    check "lines: a type's row stays when the map has none of it now, and comes back in its place (got: $out)" '[ "$out" = "call use|call use-|call use|" ]'
    # on a map of code it is the reader's alone: off, then all of them
    out=$("$app" "$m" --size 1200x800 --script "wait 1; state; type L; state" 2>/dev/null | grep -c '^all_links [1-9]' || true)
    check "all links: on a map of code, off until asked (states with lines: $out)" '[ "$out" = 1 ]'
    # a value typed for a cell is that cell's, whatever happens to the page meanwhile: a row that comes
    # before it, the cell gone, its value changed by another, the selection moved. Written there or nowhere.
    cell_try() { # WHAT THE ROW BECOMES, or a script step in its place: what is said, and what was asked
        pages page "$1" | map "$t/pages-then.map"
        step=${2:-"sh cp $t/pages-then.map $t/pages.map; refresh; wait 1; refresh"}
        on_pages "type e; type WX; $step; state; $(turn_to made WXYZ); type YZ; key enter; state" | sed -n 's/^toast //p' | tr '\n' '|'
        edits
    }
    out=$(cell_try before)
    check "pager: a row comes before the cell while its value is typed: it is still that cell's (got: $out)" 'echo "$out" | grep -q "write e:w1 [^ |]* WXYZ" && ! echo "$out" | grep -q "e:w0"'
    out=$(cell_try gone)
    check "pager: the cell can no longer be changed: nothing is sent, and it is said (got: $out)" 'echo "$out" | grep -q "not written" && [ -z "$(edits)" ]'
    out=$(cell_try other)
    check "pager: its value was changed by another meanwhile: nothing is sent (got: $out)" 'echo "$out" | grep -q "not written" && [ -z "$(edits)" ]'
    out=$(cell_try "" "goto two")
    check "pager: the selection moved while the value was typed: nothing is sent to the page that is shown now (got: $out)" 'echo "$out" | grep -q "not written" && [ -z "$(edits)" ]'
    rm -f "$t/pages.map.asked" "$t/pages.map.answer"
    # a source gives the words of a kind layer their places and colours (layer-colour:NAME:WORD on the root)
    plan='a|.|layer:plan|kind\na|.|layer-ran:plan|2\na|.|layer-colour:plan:create|1 green\na|.|layer-colour:plan:change|2 amber\na|.|layer-colour:plan:replace|3 magenta\na|.|layer-colour:plan:destroy|4 red\na|.|layer-colour:plan:read|5 blue\na|.|layer-colour:plan:other|6 cyan\n'
    kinds_of() { # WHAT THE MAP HAS, and then
        room "$plan$1$2"; mv "$t/room.map" "$t/room-then.map"; room "$plan$1"
        on "$t/room.map" --size 1300x860 --script "wait 1; layer plan; wait 1; state; sh cp $t/room-then.map $t/room.map; refresh; wait 1; state" 2>/dev/null | grep '^kind' | tr '\t\n' ' |'
    }
    out=$(kinds_of 'a|lid|plan|destroy\na|box/cup|plan|mystery\n' "")
    check "kind colours: a named word has its colour, and one not named a colour no line names, the absent words' too (got: $out)" '[ "$out" = "kind destroy red|kind mystery lime|kind destroy red|kind mystery lime|" ]'
    out=$(kinds_of 'a|lid|plan|destroy\na|box/cup|plan|mystery\n' 'n|new|.|file||1|1|new\na|new|plan|create\n')
    check "kind colours: only words some node has are listed; a delta that brings the first of a word brings its row, in its place (got: $out)" '[ "$out" = "kind destroy red|kind mystery lime|kind create green|kind destroy red|kind mystery lime|" ]'
    out=$(kinds_of 'a|.|layer-colour:plan:destroy|9 blue\na|.|layer-colour:plan:create|pink\na|lid|plan|change\na|box/cup|plan|create\n' 'n|new|.|file||1|1|new\na|new|plan|destroy\n')
    check "kind colours: the order is by place, not the alphabet; a word named twice keeps the lower place, a colour not known is not a line (got: $out)" '[ "$out" = "kind create green|kind change amber|kind create green|kind change amber|kind destroy red|" ]'
    room ""; out=$(on "$t/room.map" --size 1300x860 --script "wait 1; state" 2>/dev/null | grep -c '^kind' || true)
    check "kind colours: a source without such lines is as before (got: $out)" '[ "$out" = 0 ]'
    # a trail on a source that keeps only what is looked at: an earlier step dropped from the index stays a
    # step (said gone), going back to it selects what is left of where it was, and it is itself again when it is back
    room ""; cp "$t/room.map" "$t/room-1.map"; grep -v '	box/cup	' "$t/room.map" > "$t/room-0.map"
    out=$(on "$t/room.map" --size 1300x860 --script "goto box/cup; step box/jug; $now0; key backspace; state; $now1" 2>/dev/null | grep -E '^trail|^selected' | grep -v '^trail_word' | tr '\n' '|')
    check "trail: a step the source dropped stays, and comes back with its place (got: $out)" '[ "$out" = "selected box/jug|trail 2 at 2|trail_step 1 box/cup > gone|trail_step 2 box/jug >|selected box|trail 2 at 1|trail_step 1 box/cup > gone|trail_step 2 box/jug >|selected box/cup|trail 2 at 1|trail_step 1 box/cup >|trail_step 2 box/jug >|" ]'
    # a source that places every box and leaves one out: its layout is given up, and it is told which node
    { cat "$t/given.map"; printf 'n\tnobox\t.\tfile\t\t1\t1\tnobox\n'; } > "$t/left-out.map"
    out=$(on "$t/left-out.map" --size 1300x860 --script "refresh; state; refresh" 2>&1) || true
    check "source: a node without a box is named, on the map and where the command was typed, once (got: $(echo "$out" | grep -c 'nobox has'))" '[ "$(echo "$out" | grep -c "^lopan: the source places every box (layout-given), but nobox has none")" = 1 ] && echo "$out" | grep -q "^toast the source.s layout is not used: nobox has no box"'
    # a search that finds nothing says so
    none=$(on "$t/room.map" --size 1300x860 --script "search zzzz; state; search li; state" 2>/dev/null | grep -c '^search_none')
    check "app: a search with no match says so, and only then (seen $none times)" '[ "$none" = 1 ]'
    said=$("$app" /x --with "$t/no-such-source" --size 800x600 --script "print" 2>&1 | grep -i "not found" | head -1)
    check "source: a program that is not there is said so (said: $said)" 'echo "$said" | grep -q "no-such-source. was not found"'
    said=$("$app" /x --with cat --size 800x600 --script "print" 2>&1 | grep -i "not a source" | head -1)
    check "source: a program that is no source is said so (said: $said)" '[ -n "$said" ]'
    # paused, a source that builds what is in sight is still told the view: zooming in still finds what is there
    { cat "$t/given.map"; printf 'n|seen|.|file||1|1|seen\nb|seen|4|16|24|4|0|1|20\n' | tr '|' '\t'; } > "$t/given.map.paused"
    cp "$t/given.map" "$t/given-1.map"; sed 's/^b	two	32	/b	two	33	/' "$t/given.map.paused" > "$t/given-2.map"; printf 'node\tseen\tshown\n' >> "$t/given.map.paused"; : > "$t/given.map.asked"
    out=$(on "$t/given.map" --size 1200x800 --script "key space; sh cp $t/given-2.map $t/given.map; fit; refresh; goto seen; print; goto two; state; key space; refresh; goto two; state" -- flags=in-sight 2>/dev/null) || true
    boxes=$(echo "$out" | grep '^sel_box' | cut -d' ' -f2 | tr '\n' ' ')
    check "app: paused, an in-sight source still shows what the view opens, and nothing moves until it goes on (got: $(echo "$out" | grep -x seen); two at: $boxes)" 'echo "$out" | grep -qx seen && [ "$boxes" = "32.00 33.00 " ] && grep -q "^refresh	[a-z ]*paused" "$t/given.map.asked" && ! grep "^refresh" "$t/given.map.asked" | tail -1 | grep -q paused'
    mv "$t/given-1.map" "$t/given.map"; rm -f "$t/given.map.paused"
    room 'e|call|lid|out/of/sight|1|name\n'; cut=$(on "$t/room.map" --size 1200x800 --script "fit; refresh" 2>&1 > /dev/null) || true
    err=$(on "$t/room.map" --size 1200x800 --script "fit; refresh" -- flags=in-sight 2>&1 > /dev/null) || true
    check "source: an in-sight one's edge to what is out of sight is no warning (got: $err; of another: $cut)" '! echo "$err" | grep -q "edges name nodes" && echo "$cut" | grep -q "edges name nodes"'
    : > "$t/given.map.asked"; on "$t/given.map" --size 1200x800 --script "key space; refresh; key space; refresh" > /dev/null 2>&1 || true
    check "app: a source that sends the whole map is not told of a pause" 'grep -q "^refresh" "$t/given.map.asked" && ! grep -q "^refresh.*paused" "$t/given.map.asked"'
    rm -f "$t/given.map.asked" "$t/config/lopan/settings"
    # an agent's steps make one line in the log, and a click opens it
    agent_bin=$(dirname "$lopan")/lopan-agent
    if [ -x "$agent_bin" ]; then
        steps=""
        for f in web/main.js web/lib/util.js; do
            printf '{"hook_event_name":"PostToolUse","cwd":"%s","tool_name":"Read","tool_input":{"file_path":"%s/%s"}}' "$ui" "$ui" "$f" > "$t/ev-$(basename $f)"
            steps="$steps sh $agent_bin hook --from claude < $t/ev-$(basename $f);"
        done
        printf '{"hook_event_name":"PostToolUse","cwd":"%s","tool_name":"Bash","tool_input":{"command":"make test"}}' "$ui" > "$t/ev-run"
        steps="$steps sh $agent_bin hook --from claude < $t/ev-run;"
        out=$("$app" "$ui" --size 1200x800 --script "type f; $steps refresh; state" 2>/dev/null) || true
        check "app: an agent's steps join one line of the log (got: $(st "$out" last))" '[ "$(st "$out" last)" = "act 3 0" ]'
        row=$(st "$out" feed_row)
        out=$("$app" "$ui" --size 1200x800 --script "type f; $steps refresh; click $row; state" 2>/dev/null) || true
        check "app: a click opens it, step by step (got: $(st "$out" last))" '[ "$(st "$out" last)" = "act 3 1" ]'
    fi
    # the selection's panel folded is as tall as its lines, and the log above it has the rest; open, each has its share
    # (heights as the state gives them: log, where the panel begins, panel)
    sides() { echo "$(st "$1" feed_h) $(st "$1" info_box)"; }
    for size in 1200x800 1200x420; do
        folded=$(sides "$(on "$views" --size $size --script "type f; goto mid; state" 2>/dev/null)") || true
        check "app: folded, the selection's panel is as tall as its lines, the log has the rest ($size: $folded)" 'echo "$folded $size" | awk "{ split(\$4, s, \"x\"); exit !(\$3 > 60 && \$3 < 150 && \$2 - (58 + \$1) == 10 && \$2 + \$3 == s[2] - 12) }"'
    done
    printf 'info open\n' > "$t/config/lopan/settings"
    open=$(sides "$(on "$views" --size 1200x800 --script "type f; goto mid; state" 2>/dev/null)") || true
    check "app: open, each has its share ($open)" 'echo "$open" | awk "{ exit !(\$1 > 300 && \$1 < 350 && \$3 > 350) }"'
    # the gap between the two, both open, sets their split, and is kept
    out=$(on "$views" --size 1200x800 --script "type f; goto mid; state" 2>/dev/null) || true
    set -- $(st "$out" split_at)
    if [ -n "${2:-}" ]; then
        out=$(on "$views" --size 1200x800 --script "type f; goto mid; drag $1 $2 $1 $(($2 + 80)); state" 2>/dev/null) || true
        check "app: dragging the gap changes the split (got: $(st "$out" split))" '[ "$(st "$out" split)" != "0.45" ]'
        check "app: and the split is kept" 'grep -q "^split 0\." "$t/config/lopan/settings"'
        rm -f "$t/config/lopan/settings"
    else fail "app: the gap between the panels is there to drag"; fi
    # the log's scroll bar, dragged to its top, shows the oldest
    { sed '1s/views$/talks/' "$views"; for k in $(seq 1 20); do printf 'say\t\tline %s\n' "$k"; done; } > "$t/talks.map"
    out=$(on "$t/talks.map" --size 1200x800 --script "type f; refresh; state" 2>/dev/null) || true
    set -- $(st "$out" feed_bar)
    if [ -n "${3:-}" ]; then
        out=$(on "$t/talks.map" --size 1200x800 --script "type f; refresh; drag $1 $(($3 - 4)) $1 $2; state" 2>/dev/null) || true
        check "app: the log's scroll bar drags back to older lines (got: $(st "$out" feed_up))" '[ "$(st "$out" feed_up)" -gt 0 ]'
    else fail "app: a long log has a scroll bar"; fi
    # the selection's panel, too long for its room, scrolls by the wheel
    out=$(on "$views" --size 1200x420 --script "type f; goto hub; state; wheel 100 400 -5; state" 2>/dev/null) || true
    if [ "$(st "$out" info_over)" -gt 0 ] 2>/dev/null; then
        check "app: the wheel scrolls the selection's panel" '[ "$(echo "$out" | awk "\$1==\"info_scroll\"" | tail -1 | cut -d" " -f2)" -gt 0 ]'
    fi
    # the corner button puts every panel away, and that is kept
    out=$(on "$views" --size 1200x800 --script "goto mid; state" 2>/dev/null) || true
    b=$(st "$out" panels_button)
    out=$(on "$views" --size 1200x800 --script "goto mid; click $b; state" 2>/dev/null) || true
    check "app: the corner button hides the panels" '[ "$(st "$out" panels_hidden)" = 1 ]'
    check "app: and that is kept" 'grep -q "^panels hidden$" "$t/config/lopan/settings"'
    rm -f "$t/config/lopan/settings"
    # a left drag pans, on code too; with `left select`, a left drag on code picks text, and Ctrl+C copies it
    out=$(on "$views" --size 1200x800 --script "goto mid; wait 2; state" 2>/dev/null) || true
    set -- $(st "$out" code)
    if [ -n "${4:-}" ]; then
        fx=$(awk -v x=$1 -v c=$3 'BEGIN{printf "%d", x + c * 0.6}'); fy=$(awk -v y=$2 -v l=$4 'BEGIN{printf "%d", y + l * 0.5}')
        tx=$(awk -v x=$1 -v c=$3 'BEGIN{printf "%d", x + c * 8.4}'); ty=$(awk -v y=$2 -v l=$4 'BEGIN{printf "%d", y + l * 1.5}')
        printf 'left select\n' > "$t/config/lopan/settings"
        out=$(on "$views" --size 1200x800 --script "goto mid; wait 2; drag $fx $fy $tx $ty; key ctrl+c; state" 2>/dev/null) || true
        check "app: with left select, a left drag on code picks text over two lines (got: $(st "$out" text_sel))" '[ -n "$(st "$out" text_sel)" ] && [ "$(st "$out" text_sel | cut -d" " -f1 | cut -d: -f1)" -lt "$(st "$out" text_sel | cut -d" " -f2 | cut -d: -f1)" ]'
        check "app: and Ctrl+C says it copied" 'echo "$out" | grep -q "copied 2 lines"'
        rm -f "$t/config/lopan/settings"
        out=$(on "$views" --size 1200x800 --script "goto mid; wait 2; state; drag $fx $fy $tx $ty; state" 2>/dev/null) || true
        check "app: by default, the same drag pans and picks nothing" '! echo "$out" | grep -q "^text_sel" && [ "$(echo "$out" | grep "^camera" | sed -n 1p)" != "$(echo "$out" | grep "^camera" | sed -n 2p)" ]'
        rm -f "$t/config/lopan/settings"
    else fail "app: a function up close says where its code is"; fi
    # the 3D view: the button beside the corner one tilts the map; blocks stand up; up close it lies flat
    glide=""; for k in $(seq 1 30); do glide="$glide wait 0.05;"; done
    out=$(on "$views" --size 1200x800 --script "fit; state" 2>/dev/null) || true
    tb=$(st "$out" tilt_button)
    out=$(on "$views" --size 1200x800 --script "fit; click $tb; $glide state" 2>/dev/null) || true
    check "app: 3D: the button tilts the map (got: $(st "$out" tilt))" '[ "$(st "$out" tilt)" = "1.00" ]'
    check "app: 3D: and that is kept" 'grep -q "^view 3d$" "$t/config/lopan/settings"'
    check "app: 3D: places stand up as blocks" '[ "$(st "$out" blocks)" -gt 0 ]'
    set -- $(st "$out" block); want=${1:-none}
    out=$(on "$views" --size 1200x800 --script "fit; $glide click ${2:-0} ${3:-0}; wait 0.05; state" 2>/dev/null) || true
    check "app: 3D: a click on a block's top picks it (got: $(st "$out" selected), wanted $want)" '[ "$(st "$out" selected)" = "$want" ]'
    # and so is its near wall: seen, it is what is clicked, not the box that is hidden behind it
    out=$(on "$views" --size 1200x800 --script "fit; layer level; $glide state" 2>/dev/null) || true
    set -- $(st "$out" block); want=${1:-none}; wall=$(st "$out" block_wall)
    out=$(on "$views" --size 1200x800 --script "fit; layer level; $glide click ${wall:-0 0}; wait 0.05; state" 2>/dev/null) || true
    check "app: 3D: a click on its wall picks it, too (got: $(st "$out" selected), wanted $want)" '[ "$(st "$out" selected)" = "$want" ]'
    out=$(on "$views" --size 1200x800 --script "goto mid; $glide state" 2>/dev/null) || true
    check "app: 3D: up close, the map lies flat to read (got: $(st "$out" tilt))" '[ "$(st "$out" tilt)" = "0.00" ]'
    rm -f "$t/config/lopan/settings"
    # ---- what the reader does, and what it does to the map ----
    vw=$t/long.map
    in_view() { on "$vw" --size 1000x700 --script "$1" 2>/dev/null || true; }
    # a text too long to be read whole opens at its beginning, and the wheel reads on in it, over its columns
    # (code: where its first line is, x and y, then how wide a letter is and how high a line)
    { sed '1s/views$/long/' "$views"; printf 'n\tlong\t.\tfile\t\t1\t400\tlong\na\tlong\tcols\t23\nt\tlong\t'; for k in $(seq 1 400); do printf 'line %s of a long text\\n' "$k"; done; printf '\t\t\n'; } > "$vw"
    sed 's/return x;/return x + 1;/' "$vw" > "$t/long-2.map"
    # (where the text is on the whole map, how many columns it has, how far apart and how many lines high)
    set -- $(in_view "goto long; fit; state" | awk '$1 == "code" { print $2, $3, $5 } $1 == "text_columns" { print $2, $3, $4 }' | tr '\n' ' ')
    text_at() { # COLUMN LINE OF THE COLUMN'S SHARE (0 to 1): a point on it, on the whole map
        echo "$long" | awk -v c="$1" -v part="$2" '{ print int($1 + (c + 0.4) * $5), int($2 + part * $6 * $3) }'
    }
    long="$1 $2 $3 $4 $5 $6"
    cols=$4
    at=$(text_at 0 0.02)
    code() { in_view "fit; dclick $at; wait 1; $1 wait 1; state" | awk '$1 == "code" { print $2, $3, $5 }' | tail -1; }
    set -- $(code "")
    x=${1:-0} y=${2:-0} lh=${3:-0}
    # wide and not long: it is all in sight, so it stands in the middle and not at the top
    map "$t/wide.map" <<'X'
n|.||dir||0|0|wide
n|wide|.|file||1|2|wide
t|wide|a line that is as wide as this one and then some more of it, up to a hundred letters or so, no less\nand a second\n||
X
    echo 'scale 1.25' > "$t/wide-set"
    middle=$(LOPAN_SETTINGS="$t/wide-set" "$app" "$t/wide.map" --with "$made" --size 900x800 --script "goto wide; wait 1; state" 2>/dev/null | sed -n 's/^sel_at [0-9-]* //p') || true
    check "app: a wide text of two lines stands in the middle (at $middle of 800)" '[ "${middle:-0}" -gt 350 ] && [ "$middle" -lt 450 ]'
    check "app: a long text opens at its beginning, to be read (got: $*)" '[ "$y" -gt 0 ] && [ "$y" -lt 120 ] && [ "$x" -gt 0 ] && [ "$x" -lt 500 ] && [ "${lh%.*}" -ge 12 ]'
    set -- $(code "wheel 600 400 -2;"); a=${1:-0} b=${2:-0} c=${3:-0}
    check "app: the wheel reads on in it, the size the same (got: $a $b $c)" '[ "$a $c" = "$x $lh" ] && [ "$b" -lt "$y" ]'
    set -- $(code "wheel 600 400 -2; wheel 600 400 9;"); a=${1:-0} b=${2:-0} c=${3:-0}
    check "app: ... and back, no further than its beginning (got: $a $b $c)" '[ "$a $b $c" = "$x $y $lh" ]'
    # it stops at the foot, however far one run of turns goes; a new turn, of more than one notch, goes on in the next
    # column, and then stops at that one's foot; so it is upwards, too
    set -- $(code "wheel 600 400 -999;"); foot="${1:-0} ${2:-0}"
    set -- $(code "wheels 600 400 -3 90;"); a="${1:-0} ${2:-0}"
    check "app: ... it stops at a column's foot, and running over it goes nowhere (got: $a, the foot $foot)" '[ "$a" = "$foot" ] && [ "$a" != "$x $y" ]'
    set -- $(code "wheels 600 400 -3 90; wheel 600 400 -1;"); a="${1:-0} ${2:-0}"
    check "app: ... nor does a single notch after a pause (got: $a)" '[ "$a" = "$foot" ]'
    set -- $(code "wheels 600 400 -3 90; wheels 600 400 -1 2;"); a=${1:-0} b=${2:-0} c=${3:-0}
    check "app: ... a new turn goes from the foot to the head of the next (got: $a $b $c)" '[ "$a" -lt "$x" ] && [ "$b $c" = "$y $lh" ]'
    set -- $(code "wheels 600 400 -3 90; wheel 600 400 -1; wheel 600 400 -1;"); a=${1:-0} b=${2:-0} c=${3:-0}
    check "app: ... and so does a second notch, however slowly (got: $a $b $c)" '[ "$a" -lt "$x" ] && [ "$b $c" = "$y $lh" ]'
    second=$a
    set -- $(code "wheels 600 400 -3 90; wheels 600 400 -3 90;"); a=${1:-0} b=${2:-0}
    check "app: ... and stops at the foot of that one (got: $a $b)" '[ "$a" = "$second" ] && [ "$b" -lt "$y" ]'
    set -- $(code "wheels 600 400 -3 90; wheels 600 400 -1 2; wheels 600 400 0.5 2;"); a=${1:-0} b=${2:-0}
    check "app: ... a small turn upwards at the head stays there (got: $a $b)" '[ "$a $b" = "$second $y" ]'
    set -- $(code "wheels 600 400 -3 90; wheels 600 400 -1 2; wheels 600 400 0.5 9;"); a="${1:-0} ${2:-0}"
    check "app: ... and more of it goes back to the foot of the first, and up from there (got: $a, the foot $foot)" '[ "${a% *}" = "${foot% *}" ] && [ "${a#* }" -gt "${foot#* }" ]'
    set -- $(code "wheel 600 400 -2; cwheel 600 400 -1;"); a=${1:-0} b=${2:-0} c=${3:-0}
    check "app: ... Ctrl and the wheel zoom there (got: $a $b $c)" '[ "${c%.*}" -lt "${lh%.*}" ]'
    set -- $(code "drag 600 400 560 380; wheel 600 400 -1;"); a=${1:-0} b=${2:-0} c=${3:-0}
    check "app: ... and so does the wheel alone once the map was dragged (got: $a $b $c)" '[ "${c%.*}" -lt "${lh%.*}" ]'
    set -- $(code "wheel 600 400 -2; sh mv $t/long-2.map $vw; refresh; wait 1; wheel 600 400 -2;"); a=${1:-0} b=${2:-0} c=${3:-0}
    check "app: ... a text changed elsewhere doesn't end it (got: $a $b $c)" '[ "$a $c" = "$x $lh" ]'
    # the column clicked on is the one gone to, the line clicked on in sight: how many columns off to the left the
    # text's first one is, and how high the line clicked on stands
    went() { # COLUMN PART [SCRIPT]
        in_view "fit; dclick $(text_at "$1" "$2"); wait 1; ${3:-} wait 1; state" |
            awk -v x="$x" -v part="$2" '$1 == "code" { a = $2; top = $3; lh = $5 }
                $1 == "text_columns" { printf "%d %d %d", (x - a) / $3 + 0.5, top + part * $4 * lh, top }'
    }
    set -- $(went 1 0.02); col=$1 line=$2 top=$3
    check "app: a double click on the second column of a long text goes to it, at its head (of $cols, got: $*)" '[ "$cols" -ge 3 ] && [ "$col $top" = "1 $y" ]'
    set -- $(went $((cols - 1)) 0.02); col=$1 line=$2 top=$3
    check "app: ... on the last, to the last (got: $*)" '[ "$col $top" = "$((cols - 1)) $y" ]'
    set -- $(went 1 0.6); col=$1 line=$2 top=$3
    check "app: ... low in a column, the line clicked on is in sight (got: $*)" '[ "$col" = 1 ] && [ "$line" -gt 60 ] && [ "$line" -lt 640 ] && [ "$top" -lt 0 ]'
    set -- $(went 1 0.6 "wheel 600 400 -999; wheel 600 400 -2;"); col=$1 line=$2 top=$3
    check "app: ... and the wheel reads on from there, into the next (got: $*)" '[ "$col $top" = "2 $y" ]'
    out=$(in_view "goto long; fit; zoom 0.36; state" | awk '$1 == "sel_at" { x = $2; y = $3 } $1 == "text_columns" { w = $3 } END { print x, y, w }')
    set -- $(in_view "fit; zoom 0.36; dclick ${out% *}; wait 1; state" | awk '$1 == "code" { print $2, $3 }'); a=$1 b=$2
    check "app: ... where its columns are too narrow to be aimed at (${out##* } wide), its beginning (got: $a $b)" '[ "$a $b" = "$x $y" ]'
    set -- $(in_view "goto long; wait 1; state" | awk '$1 == "code" { print $2, $3 }'); a=$1 b=$2
    check "app: ... by search it opens at its beginning, as ever (got: $*)" '[ "$a $b" = "$x $y" ]'
    # a pin's note: written, there the next time, and gone on with (a script keeps it only in a folder .lopan of the map's own)
    vw=$views
    in_view "print" > /dev/null
    mkdir "$(echo "$XDG_STATE_HOME"/lopan/remote/views-*)/.lopan"
    pins=$(echo "$XDG_STATE_HOME"/lopan/remote/views-*)/.lopan/pins
    at=$(st "$(in_view "goto mid; state")" sel_at)
    in_view "goto top; type s; goto mid; rclick $at; menu Pin with a note; type why it matters; key enter" > /dev/null
    noted=$(tr '\t\n' '=|' < "$pins")
    check "app: a pin is kept with its note, and one without has none (got: $noted)" '[ "$noted" = "top=|mid=why it matters|" ]'
    in_view "goto mid; rclick $at; menu Edit note; type , still; key enter" > /dev/null
    noted=$(tr '\t\n' '=|' < "$pins")
    check "app: the next time its note is there to go on with (got: $noted)" '[ "$noted" = "top=|mid=why it matters, still|" ]'
    rm -f "$pins"
    # another window on the project keeps pins of its own meanwhile (here: a line added to the file, one taken out): each
    # keeps what the other did, and a note, a pin more and a pin less are done to what is there
    printf 'top\told\nhub\t\n' > "$pins"
    theirs="printf 'top\\told\\nfar1\\ttheirs\\n' > $pins"
    printf '%s\n' "$theirs" > "$t/theirs.sh"
    out=$(in_view "sh sh $t/theirs.sh; goto mid; type s; pins")
    kept=$(tr '\t\n' '=|' < "$pins")
    check "app: a pin is added to what another window kept (got: $kept, shown here: $out)" '[ "$kept" = "top=old|far1=theirs|mid=|" ] && [ "$out" = 3 ]'
    in_view "sh sh $t/theirs.sh; goto top; type s" > /dev/null
    kept=$(tr '\t\n' '=|' < "$pins")
    check "app: and one taken away here is, with theirs left (got: $kept)" '[ "$kept" = "far1=theirs|" ]'
    # more of them than one window holds: a pin less here is one less, and not all that it doesn't show
    { printf 'top\t\n'; for k in $(seq 1 80); do printf 'far%d\t\n' "$k"; done; } > "$pins"
    in_view "goto top; type s" > /dev/null
    check "app: pins beyond what a window holds stay in the file (kept: $(wc -l < "$pins") of 81)" '[ "$(wc -l < "$pins")" = 80 ]'
    rm -f "$pins"
    # back and forward: the selection, and the map with it
    out=$(in_view "goto mid; state; goto far60; state; type [; wait 1; state; type ]; wait 1; state")
    seen=$(echo "$out" | awk '$1 == "selected" { s = $2 } $1 == "camera" { print s "@" $2 "," $3 }' | tr '\n' ' ')
    set -- $seen
    [ $# = 4 ] && [ "$1" != "$2" ] && [ "$3 $4" = "$1 $2" ] && there=yes || there=no
    check "app: back and forward take the map there too, not the selection alone (got: $seen)" '[ $there = yes ]'
    # a line of the selection, clicked: its far end is selected
    mid=$(st "$(in_view "goto top; state")" link_mid)
    went=$(in_view "goto top; click ${mid:-0 0}; print")
    check "app: a click on a line of the selection goes to its far end (got: $went)" '[ "$went" = "mid" ]'
    # the selection's panel, too long for its room: a click at the end of its bar's track scrolls it to the end
    printf 'info open\n' > "$t/config/lopan/settings"
    in_low() { on "$vw" --size 1000x420 --script "goto hub; $1 state" 2>/dev/null || true; }
    out=$(in_low "")
    set -- $(st "$out" info_bar)
    over=$(st "$out" info_over)
    if [ -n "${3:-}" ]; then
        out=$(in_low "click $1 $(($3 - 2));")
        check "app: a click at the end of a panel's bar scrolls it there (got: $(st "$out" info_scroll) of $over)" '[ "$(st "$out" info_scroll)" = "$over" ]'
        out=$(in_low "drag $1 $(($2 + 2)) $1 $(($2 + 3));")
        check "app: and a bar taken at its own top stays where it was (got: $(st "$out" info_scroll))" '[ "$(st "$out" info_scroll)" -le $((over / 4)) ]'
    else fail "app: a long panel has a bar (over by: $over)"; fi
    # every block is clicked, however many there are: the nearest of 3,000
    { printf 'n|.||dir||0|0|many\n'; for k in $(seq 1 3000); do printf 'n|f%s|.|file||1|1|f%s\na|f%s|cols|1\n' "$k" "$k" "$k"; done; } | map "$t/many.map"
    printf 'view 3d\n' > "$t/config/lopan/settings"
    glide=""; for k in $(seq 1 30); do glide="$glide wait 0.05;"; done
    out=$(on "$t/many.map" --size 1200x800 --script "fit; $glide state" 2>/dev/null) || true
    set -- $(st "$out" block); want=${1:-none}
    out=$(on "$t/many.map" --size 1200x800 --script "fit; $glide state; click ${2:-0} ${3:-0}; wait 0.05; state" 2>/dev/null) || true
    check "app: 3D: the nearest of $(st "$out" blocks) blocks is clicked, too (got: $(st "$out" selected), wanted $want)" '[ "$(st "$out" blocks | head -1)" -ge 3000 ] && [ "$(echo "$out" | sed -n "s/^selected //p" | tail -1)" = "$want" ]'
    # tilted, what is under the pointer stays under it as the map is dragged
    printf 'view 3d\n' > "$t/config/lopan/settings"
    glide=""; for k in $(seq 1 30); do glide="$glide wait 0.05;"; done
    out=$(in_view "fit; $glide state")
    set -- $(st "$out" block) # (selected, or the nearest would be another where it is dragged to)
    from="${2:-0} ${3:-0}"; to="$((${2:-0} + 90)) $((${3:-0} - 60))"
    now=$(st "$(in_view "fit; $glide click $from; wait 0.05; mdrag $from $to; state")" block)
    set -- ${now:-none 0 0} $to
    check "app: 3D: a drag keeps what is under the pointer under it (now: $2 $3, wanted: $4 $5)" '[ $(('"$2 - $4"')) -ge -4 ] && [ $(('"$2 - $4"')) -le 4 ] && [ $(('"$3 - $5"')) -ge -4 ] && [ $(('"$3 - $5"')) -le 4 ]'
    rm -f "$t/config/lopan/settings"
    # a message to an agent's session, written in the window, and its answer
    if command -v python3 >/dev/null 2>&1; then
        said=$(python3 -I "$here/chat-window.py" "$agent" "$lopan" "$app" 2>&1) && rc=0 || rc=$?
        check "app: what is written under the log reaches the session, and its answer comes back ($(echo "$said" | grep -v '^ok'))" '[ "$rc" = 0 ]'
    fi
    # an agent's steps past what one line of the log has room for: the oldest go, and each that is left still leads to its own place
    long=$(printf 'x%.0s' $(seq 1 190))
    for k in 1 2 3 4 5 6; do printf 'act\t%s\tagent\tfar%d\t%d %s\n' "$(date +%s)" "$k" "$k" "$long"; done > "$t/steps"
    printf 'for f in "%s"/lopan/inbox/views-*; do cat "%s" >> "$f"; done\n' "$XDG_STATE_HOME" "$t/steps" > "$t/steps.sh"
    out=$(in_view "type f; sh sh $t/steps.sh; refresh; wait 1; state")
    set -- $(st "$out" feed_row)
    clicks=""; for dy in $(seq 12 4 120); do clicks="$clicks click ${1:-0} $((${2:-0} + dy)); print;"; done
    led=$(in_view "type f; sh sh $t/steps.sh; refresh; wait 1; click ${1:-0} ${2:-0}; $clicks" | grep -v '^$' | uniq | tr '\n' ' ')
    check "app: steps of an agent that ran out of room: the oldest go, the others lead to their own places (got: $led)" '[ "$led" = "far3 far4 far5 far6 " ]'
    # a project closed while a name is searched for: the next one is not opened in the middle of that search
    out=$(in_view "type /; type far; close; open $m; goto web/main.js; type s; pins")
    check "app: a search goes with the project it was in: the next one has its keys (pins: $out)" '[ "$out" = 1 ]'
    # the pager's own keys, and where they go once the map is clicked
    in_pages() { on_pages "wait 1; $1 state"; }
    was=$(in_pages ""); out=$(in_pages "key end; wait 1;")
    check "source: End is the pager's while it has the keys: its cursor goes, the map stays (cursor: $(st "$was" pager_cursor), then $(st "$out" pager_cursor); map: $(st "$was" camera), then $(st "$out" camera))" '[ "$(st "$out" pager_cursor)" != "$(st "$was" pager_cursor)" ] && [ "$(st "$out" camera)" = "$(st "$was" camera)" ]'
    set -- $(st "$was" pager_at)
    out=$(in_pages "click $((${1:-0} - 20)) ${2:-0};")
    check "source: a click on the map takes the keys from the pager (had them: $(st "$was" pager_focused), then: $(st "$out" pager_focused))" '[ "$(st "$was" pager_focused)" = 1 ] && [ "$(st "$out" pager_focused)" = 0 ]'
    rm -f "$t/config/lopan/settings"
    # the middle button pans, even when it starts over a panel
    out=$(on "$views" --size 1200x800 --script "goto mid; wait 2; state; mdrag 150 600 450 300; state" 2>/dev/null) || true
    check "app: a middle drag pans the map, from over a panel too" '[ "$(echo "$out" | grep "^camera" | sed -n 1p)" != "$(echo "$out" | grep "^camera" | sed -n 2p)" ]'
    # a long file set in columns, at the grain of files: an arrow at the end
    # of each column goes to the top of the next; at other grains, none
    lc=$t/columns
    mkdir -p "$lc"
    python3 -c 'print("\n".join("int v%d = %d;" % (i, i) for i in range(3000)))' > "$lc/long.c"
    go="goto long.c; wait 2; wheel 600 800 -999; wait 2"
    out=$("$app" "$lc" --grain file --size 1200x900 --script "$go; state" 2>/dev/null) || true
    set -- $(echo "$out" | grep "^turn up" | sed -n 2p)
    if [ -n "${5:-}" ]; then
        line=$3
        out=$("$app" "$lc" --grain file --size 1200x900 --script "$go; click $4 $5; wait 2; state" 2>/dev/null) || true
        # the column it went to: its top (with the arrow back) in sight, clear of the panel on the left
        check "app: the arrow at a column's end goes to the top of the next" 'echo "$out" | awk -v l=$((line - 1)) "\$1==\"turn\" && \$2==\"down\" && \$3==l && \$4 > 384 && \$4 < 1200 && \$5 < 200 {f=1} END {exit !f}"'
        out=$("$app" "$lc" --grain file --size 1200x900 --script "$go; state; click $4 $5; wait 2; wheel 600 500 -1; wait 1; state" 2>/dev/null) || true
        check "app: ... and the wheel reads on from there" '[ "$(echo "$out" | awk "\$1 == \"code\" { print \$5 }" | uniq | wc -l)" = 1 ]'
    else fail "app: a long file in columns has arrows between them"; fi
    out=$("$app" "$lc" --size 1200x900 --script "$go; state" 2>/dev/null) || true
    check "app: no arrows between columns at the grain of definitions" '! echo "$out" | grep -q "^turn "'
    # lines longer than their box: cut with the rest on a card, or wrapped
    ll=$t/longlines
    mkdir -p "$ll"
    python3 -c 'print("int sum(int x) {\n    return " + " + ".join("value_%d" % i for i in range(40)) + ";\n}")' > "$ll/long.c"
    "$lopan" scan "$ll" > "$t/ll.idx"
    check "long lines: a piece says how many rows its lines wrap onto" 'has "$t/ll.idx" "^a\tlong.c#sum\twraps\t[1-9]"'
    out=$("$app" "$ll" --size 1300x500 --script "goto long.c#sum; state" 2>/dev/null) || true
    check "long lines: shown whole by default" '[ "$(st "$out" lines)" = 2 ]'
    printf 'lines wrap\n' > "$t/config/lopan/settings"
    out=$("$app" "$ll" --size 1300x500 --script "goto long.c#sum; state; print" 2>/dev/null) || true
    check "long lines: wrapped, as the setting says, and the map still works (got: $(echo "$out" | tail -1))" '[ "$(st "$out" lines)" = 1 ] && [ "$(echo "$out" | tail -1)" = "long.c#sum" ]'
    rm -f "$t/config/lopan/settings"
    # a long step of a function is one column: as tall as all its rows, those its long lines wrap onto too
    python3 -c '
long = lambda n: " + ".join("value_%d" % i for i in range(n))
for name, n, lines in (("wrap", 12, 121), ("full", 40, 221)):
    print("int %s(int x) {\n    int y = 0;\n    if (x) {" % name)
    for i in range(lines):
        print("        y += %s;" % (long(n) if i % 2 else "x"))
    print("    }\n    return y;\n}")' > "$ll/steps.c"
    "$lopan" scan --grain block "$ll" > "$t/steps.idx"
    for how in whole wrap full; do
        printf 'lines %s\n' "$how" > "$t/config/lopan/settings"
        [ "$how" = whole ] && rm -f "$t/config/lopan/settings"
        "$lopan" layout "$t/steps.idx" > "$t/steps.boxes"
        awk -F'\t' -v how=$how '
            $1 == "n" && $6 > 0 { rows[$2] = $7 - $6 + 1 }
            $1 == "a" && $3 == (how == "wrap" ? "wraps" : "wraps_full") { wraps[$2] = $4 }
            $1 == "b" && $8 == 1 && /if_statement/ { seen++; need = (rows[$2] + wraps[$2]) * 2 + 2; if ($6 < need) print how ": " $2 " " $6 " of " need }
            END { if (seen < 2) print how ": " seen + 0 " steps seen" }' "$t/steps.idx" "$t/steps.boxes"
    done > "$t/steps.short"
    rm -f "$t/config/lopan/settings" "$ll/steps.c"
    check "long lines: a step's box holds the rows they wrap onto ($(tr '\n' ';' < "$t/steps.short"))" '[ ! -s "$t/steps.short" ]'
    # what is not committed shows as a diff
    if command -v git > /dev/null; then
        dg=$t/diffy
        cp -r "$m" "$dg" && rm -rf "$dg/.lopan"
        (cd "$dg" && git init -q && git add -A && git -c user.name=t -c user.email=t@t commit -qm one) > /dev/null 2>&1
        sed -i 's/  return Math.min(hi, Math.max(lo, v));/  const r = Math.max(lo, v);\n  return Math.min(hi, r);/' "$dg/web/lib/util.js"
        out=$("$app" "$dg" --size 1200x800 --script "goto web/lib/util.js#clamp; state" 2>/dev/null) || true
        check "app: a change not committed is marked in the code (got: $(st "$out" hunks) hunks)" '[ "$(st "$out" hunks)" -ge 1 ] && [ "$(st "$out" old)" -gt 0 ]'
    fi
fi

# groups: the parts of a long file, found from what calls what
gp=$t/grp
mkdir -p "$gp/.lopan"
{
    for c in a b; do
        echo "int ${c}4(int v) { return v + 1; }"
        echo "int ${c}3(int v) { return ${c}4(v) + ${c}4(v); }"
        echo "int ${c}2(int v) { return ${c}3(v) + ${c}4(v); }"
        echo "int ${c}1(int v) { return ${c}2(v) + ${c}3(v); }"
    done
} > "$gp/two.c"
printf 'int lone(void) { return 0; }\n' > "$gp/lone.c"
for k in 1 2 3 4; do echo "int alone$k(void) { return $k; }" >> "$gp/two.c"; done
"$lopan" group "$gp" --min 6 --print > "$t/groups"
check "group: what is tied to nothing is in no group" '! grep -q "alone" "$t/groups"'
check "group: two clusters of functions are two groups" '[ "$(cut -f4 "$t/groups" | grep -v "^$" | sort -u | grep -c .)" = 2 ]'
check "group: each function is in the group of its cluster" '[ "$(grep -P "^a\ttwo.c#a1\t" "$t/groups" | cut -f4)" = "$(grep -P "^a\ttwo.c#a4\t" "$t/groups" | cut -f4)" ] && [ "$(grep -P "^a\ttwo.c#a1\t" "$t/groups" | cut -f4)" != "$(grep -P "^a\ttwo.c#b1\t" "$t/groups" | cut -f4)" ]'
"$lopan" scan "$gp" > "$t/gp.idx"
"$lopan" cat "$t/gp.idx" "$t/groups" > "$t/gp2.idx"
check "group: a group is a node between the file and its functions" 'has "$t/gp2.idx" "^n\ttwo.c#@group:[ab][1-4]\ttwo.c\tgroup\t" && has "$t/gp2.idx" "^n\ttwo.c#a1\ttwo.c#@group:"'
"$lopan" cat "$t/gp2.idx" > "$t/gp3.idx"
check "group: reading a grouped index again changes nothing" 'cmp -s "$t/gp2.idx" "$t/gp3.idx"'
"$lopan" layout "$t/gp2.idx" > "$t/gp2.lay"
check "group: a group has a box" 'has "$t/gp2.lay" "^b\ttwo.c#@group:"'
"$lopan" group "$gp" --min 6 2> /dev/null
check "group: kept with the project" '[ -s "$gp/.lopan/groups" ]'
(cd "$t" && "$lopan" export "$gp" -o gp.html 2> /dev/null) || true
"$lopan" label "$gp" --with "sh $t/labeller.sh" 2> /dev/null
check "group: a labeller is asked to name a group" 'has "$gp/.lopan/labels" "^l\ttwo.c#@group:[ab][1-4]\t[0-9a-f]{32}\tabout two.c#@group:"'
check "group: the exported page has the groups" 'grep -q "@group:" "$t/gp.html"'
gid=$(grep -P "^n\ttwo.c#@group:" "$t/gp2.idx" | head -1 | cut -f2)
check "group: a group itself cannot be removed from the code" '! "$lopan" edit "$gp" remove "$gid" > /dev/null 2>&1'
# G with nothing on the map to group (its files away for a moment) takes no groups along; with groups on it, it does
if [ -x "$(dirname "$lopan")/lopan-app" ]; then
    cp -r "$gp" "$t/grp-kept"
    out=$("$(dirname "$lopan")/lopan-app" "$t/grp-kept" --script "sh mv $t/grp-kept/two.c $t/two-away.c; refresh; type G; state" 2>&1 | sed -n 's/^toast //p') || true
    check "group: G where nothing can be grouped keeps those of the project (got: $out)" 'echo "$out" | grep -q "nothing here is big enough" && cmp -s "$gp/.lopan/groups" "$t/grp-kept/.lopan/groups"'
    mv "$t/two-away.c" "$t/grp-kept/two.c"
    "$(dirname "$lopan")/lopan-app" "$t/grp-kept" --script "type G" > /dev/null 2>&1 || true
    check "group: G where there are some takes them away" '[ ! -e "$t/grp-kept/.lopan/groups" ]'
fi
"$lopan" group "$gp" --clear 2> /dev/null
check "group: --clear takes them away" '[ ! -e "$gp/.lopan/groups" ]'

# a folder that holds several projects, each a repository of its own
if command -v git > /dev/null 2>&1; then
    mp=$t/multi
    for r in one two; do
        mkdir -p "$mp/$r/src"
        (
            cd "$mp/$r"
            git init -q . && git config user.name t && git config user.email t@t
            printf 'int helper(int v) { return v + 1; }\n' > src/helper.c
            printf 'int helper(int v);\nint run_%s(void) { return helper(1); }\n' "$r" > src/main.c
            echo 'out/' > .gitignore && mkdir out && echo junk > out/built.txt
            git add -A && git commit -qm one
            echo '/* a */' >> src/main.c && echo '/* a */' >> src/helper.c && git commit -qam two
            echo '/* b */' >> src/main.c && echo '/* b */' >> src/helper.c && git commit -qam three
        ) > /dev/null 2>&1
    done
    # a directory inside a repository is a project too
    "$lopan" scan "$mp/one/src" > "$t/sub.idx"
    check "inside a repository: changed together, named from the directory" 'has "$t/sub.idx" "^e\tcochange\thelper.c\tmain.c\t"'
    echo '/* later */' >> "$mp/one/src/main.c"
    "$lopan" scan "$mp/one/src" > "$t/sub.idx"
    check "inside a repository: what is not committed" 'has "$t/sub.idx" "^a\tmain.c[^\t]*\tchanged\t"'
    (cd "$mp/one" && git checkout -q src/main.c)
    printf 'loose notes\n' > "$mp/notes.txt"
    echo '/* not committed */' >> "$mp/two/src/helper.c"
    "$lopan" scan "$mp" > "$t/multi.idx"
    i=$t/multi.idx
    check "many projects: each calls its own helper" 'has $i "^e\tcall\tone/src/main.c#run_one\tone/src/helper.c#helper\t" && has $i "^e\tcall\ttwo/src/main.c#run_two\ttwo/src/helper.c#helper\t"'
    check "many projects: and not the other one's"   '! has $i "\tone/src/main.c#run_one\ttwo/" && ! has $i "\ttwo/src/main.c#run_two\tone/"'
    check "many projects: what each repository ignores stays out" '! grep -q "built.txt" $i'
    check "many projects: a file outside any repository is there" 'has $i "^n\tnotes.txt\t"'
    check "many projects: changed together, per repository" 'has $i "^e\tcochange\tone/src/helper.c\tone/src/main.c\t"'
    check "many projects: not committed, per repository" 'has $i "^a\ttwo/src/helper.c[^\t]*\tchanged\t" && ! has $i "^a\tone/[^\t]*\tchanged\t"'
fi

# lopan sources: each program is asked hello alone, and nothing is opened; one that hangs is ended
so=$t/sources; mkdir -p "$so/state/lopan" "$so/none"
made=$t/test-source; [ -x "$made" ] || ${CC:-cc} -std=c11 -O1 -o "$made" "$here/test-source.c"
hello_of() { # NAME ANSWER: a source that says that to hello; what it is asked is kept
    printf "#!/bin/sh\ntee -a '%s' | TEST_SOURCE_HELLO='%s' '%s' \"\$@\"\n" "$so/asked" "$2" "$made" > "$so/is-$1"
}
for n in 2 3 4; do hello_of $n "ok $n$(printf '\t')the made-up 1.0"; done
hello_of no "no what is hello?"
printf '#!/bin/sh\necho "Welcome to the made-up machine!"\ncat > /dev/null\n' > "$so/is-greeting"
printf '#!/bin/sh\nprintf "ok\\t9\\n3"\nexec sleep 61\n' > "$so/is-half"
printf '#!/bin/sh\nexit 0\n' > "$so/is-nothing"
chmod +x "$so"/is-*
fits() { # PROGRAM...: what is said of each, in one line; and the exit code
    { "$lopan" sources "$@" && echo "exit 0" || echo "exit $?"; } | sed 's/   *[^ ]*$//; s/   */ /g' | tr '\n' '|'
}
out=$(fits "$so/is-3")
check "sources: one that fits (got: $out)" '[ "$out" = "the made-up 1.0 protocol 3 ok|exit 0|" ]'
out=$(fits "$so/is-2" "$so/is-4" "$so/is-no" "$so/is-greeting" "$so/is-nothing" "$so/is-missing")
check "sources: what is older, newer, no source and not there is told apart (got: $out)" \
    '[ "$out" = "the made-up 1.0 protocol 2 too old: update it|the made-up 1.0 protocol 4 newer than this lopan: update lopan|is-no protocol ? too old: update it|is-greeting protocol ? not a source for lopan|is-nothing protocol ? not a source for lopan|is-missing protocol ? could not be run: is it installed?|exit 1|" ]'
out=$(fits "$so/is-half")
check "sources: one that stops half way through its answer is not waited for (got: $out)" 'echo "$out" | grep -q "no answer in 5 seconds"'
# what a program answers is not lopan's to trust: a size no answer has, and signs a terminal would obey (C0, and C1 in two bytes)
printf '#!/bin/sh\nprintf "ok\\t999999999\\nabc"\ncat > /dev/null\n' > "$so/is-huge"
printf '#!/bin/sh\nread x; w=$(printf "3\\tevil\\302\\2332J\\033[2Jx"); printf "ok\\t%%s\\n%%s" "$(printf %%s "$w" | wc -c)" "$w"\ncat > /dev/null\n' > "$so/is-evil"
chmod +x "$so/is-huge" "$so/is-evil"
out=$("$lopan" sources "$so/is-huge" "$so/is-evil" 2>&1) || true
check "sources: a program that claims an answer of a gigabyte is no source, and the next is asked (got: $(echo "$out" | tr '\n' '|' | tr -d '\033'))" 'echo "$out" | sed -n 1p | grep -q "not a source" && echo "$out" | sed -n 2p | grep -q "^evil.*protocol 3 *ok"'
check "sources: no name of one moves the terminal" '[ -z "$(printf %s "$out" | tr -d "\n" | LC_ALL=C tr -d "\040-\176")" ]'
check "sources: nothing was opened, only hello asked" '[ -s "$so/asked" ] && ! grep -qE "^(open|refresh|index-delta|files|grain|edit|find)" "$so/asked"'
printf '/some/dir\nbox:/there\n--with=%s/is-2\t/x\n--with=%s/is-3\t/x\t-v\n--with=%s/is-2\t/y\n--with=far\tbox:/x\n' "$so" "$so" "$so" > "$so/state/lopan/recent"
printf 'theme dark\nsource.four %s/is-4\nsource.three %s/is-3\n' "$so" "$so" > "$so/settings"
out=$(XDG_STATE_HOME="$so/state" LOPAN_SETTINGS="$so/settings" fits)
check "sources: with no name, those opened before and those in the settings, each once (got: $out)" \
    '[ "$(echo "$out" | sed "s/[^|]*protocol \([0-9]\)[^|]*/\1/g")" = "2|3|4|exit 1|" ]'
out=$(XDG_STATE_HOME="$so/none" LOPAN_SETTINGS=/dev/null "$lopan" sources)
check "sources: with none it says how one is opened" 'echo "$out" | grep -q "no sources yet"'

check "--version says the version, between releases with the commit" '[ "$("$lopan" --version)" = "lopan $(sh "$here/../tools/version.sh") (protocol 3)" ]'
# the number alone at its tag and in an archive, though that lies in a repository; else with the commit
vt=$t/version; mkdir -p "$vt/tools"; cp "$here/../tools/version.sh" "$vt/tools/"; echo 1.2.3 > "$vt/VERSION"
said() { env -u LOPAN_VERSION sh "$vt/tools/version.sh"; }
gitv() { git -C "$vt" -c user.name=t -c user.email=t@t -c commit.gpgsign=false -c tag.gpgsign=false "$@" > /dev/null 2>&1; }
check "version: an archive says the number (got: $(said))" '[ "$(said)" = 1.2.3 ]'
if command -v git > /dev/null 2>&1; then
    git -C "$t" init -q outer 2> /dev/null; mkdir -p "$t/outer/in/tools"
    cp "$vt/VERSION" "$t/outer/in/"; cp "$vt/tools/version.sh" "$t/outer/in/tools/"
    out=$(env -u LOPAN_VERSION sh "$t/outer/in/tools/version.sh")
    check "version: an archive unpacked in some repository, too (got: $out)" '[ "$out" = 1.2.3 ]'
    gitv init; gitv add VERSION tools; gitv commit -m one
    check "version: a commit without the tag is said (got: $(said))" '[ "$(said)" = "1.2.3+$(git -C "$vt" rev-parse --short=7 HEAD)" ]'
    gitv tag v1.2; check "version: another tag is not its own" 'said | grep -q "^1\.2\.3+"'
    gitv tag -a v1.2.3 -m v1.2.3
    check "version: at its tag the number alone (got: $(said))" '[ "$(said)" = 1.2.3 ]'
    gitv commit --allow-empty -m two
    check "version: after it with the commit again" 'said | grep -q "^1\.2\.3+"'
fi
check "a file in another format is refused" '! "$lopan" cat "$p/src/main.c" > /dev/null 2>&1'

# how names are matched: the same cases in every language
sh "$here/matching.sh" "$lopan" || fails=$((fails + 1))

# one project opened here, served, and as on another machine: the same map, texts and edits
sh "$here/both-ways.sh" "$lopan" || fails=$((fails + 1))

# a project somebody was given is looked at, and none of its commands runs
sh "$here/given.sh" "$lopan" || fails=$((fails + 1))
# a signal in the middle of an edit leaves no half of it
said=$(python3 "$here/edit-ends.py" "$lopan" "$t/edit-ends" 2>&1) || true
check "edit: a signal that ends lopan waits until what was begun is written ($said)" '[ -z "$said" ]'

# what lets a release out, with a made-up GitHub
sh "$here/release.sh" || fails=$((fails + 1))

suite_ended=1
[ "$fails" = 0 ] && echo "all passed" || { echo "$fails failed"; exit 1; }
