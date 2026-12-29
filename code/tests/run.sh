#!/bin/sh
# run.sh LOPAN-CODE: how a directory of code is read, and how it is changed: end-to-end tests on small projects made here.
# Needs nothing of lopan but the program lopan-code.
set -eu
code=$(realpath "$1")
here=$(cd "$(dirname "$0")" && pwd)
shared=$here/../../tests # refuse.c and mac/like.c: a system that says no, and one like a Mac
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

layers() { python3 "$here/layers.py" "$code" "$@"; }           # DIR --layer NAME... or --layers, as `lopan scan DIR --layer NAME`
edit() { sh "$here/edit.sh" "$code" "$@"; }                    # DIR VERB FIELD..., as `lopan edit`: what undoes it on stdout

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
got=$("$code" scan "$dc" 2>/dev/null | grep '^n' | cut -f2,6,7 | grep '#' | tr '\t\n' ' |')
check "scan: a comment ending a #define's line doesn't put it inside the next one (got: $got)" '[ "$got" = "a.c#COLS 2 2|a.c#ITEM_H 1 1|a.c#f 4 4|" ]'
"$code" scan "$p" > "$t/a.idx"
"$code" scan "$p" > "$t/b.idx"
check "scan is deterministic" 'cmp -s "$t/a.idx" "$t/b.idx"'
# TypeScript names the file a module becomes: ./b.js is b.ts when there is no b.js
ts="$t/tsproj"; mkdir -p "$ts/src/lib" "$ts/src/ui"
printf 'export function clamp(x: number) { return x; }\n' > "$ts/src/lib/b.ts"
printf "import { clamp } from '../lib/b.js';\nexport const y = clamp(2);\n" > "$ts/src/ui/a.ts"
printf 'export const z = 1;\n' > "$ts/src/lib/c.js"
printf "import { z } from './c.js';\nexport const w = z;\n" > "$ts/src/lib/d.ts"
"$code" scan "$ts" > "$t/ts.idx"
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
"$code" scan "$p" > "$t/d.idx"
grep -P '^n\t' "$t/a.idx" | cut -f2,5 > "$t/h1"
grep -P '^n\t' "$t/d.idx" | cut -f2,5 > "$t/h2"
changed=$(diff "$t/h1" "$t/h2" | grep '^>' | cut -c3- | cut -f1 | tr '\n' ' ')
check "hashes change along one path (got: $changed)" '[ "$changed" = ". src src/util src/util/num.c src/util/num.c#num_add " ]'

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
    "$code" scan "$g" > "$t/g.idx"
    check "ignored files are not scanned" '! grep -q "out.txt" "$t/g.idx"'
    check "files changed together" 'has "$t/g.idx" "^e\tcochange\tsrc/main.c\tsrc/util/num.c\t3\tgit$"'
    # what is not committed is marked on the smallest node that holds it
    (cd "$g" && sed -i 's/return a + b;/return b + a;/' src/util/num.c && echo 'int fresh;' > src/fresh.c)
    "$code" scan "$g" > "$t/g2.idx"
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
"$code" scan "$m" > "$t/m.idx"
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
"$code" scan "$t/parts" > "$t/parts.idx"
check "c: a part of a whole sees the headers in the whole's headers" 'has "$t/parts.idx" "^e\tcall\tpart.c#part\tg.h#fade\t"'
# a module that exports itself exports all it defines, whatever else stands in the list
mkdir -p "$t/hself/A"
printf 'module A.Own(module A.Own, get) where\nimport A.Far\nown :: Int -> Int\nown x = x\n' > "$t/hself/A/Own.hs"
printf 'module A.Far(get) where\nget :: Int\nget = 1\nhidden :: Int\nhidden = 2\n' > "$t/hself/A/Far.hs"
printf 'module Main where\nimport A.Own\nimport A.Far\nmain = own hidden\n' > "$t/hself/Main.hs"
"$code" scan "$t/hself" > "$t/hself.idx"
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
"$code" scan "$ml" > "$t/many.idx"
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
home=$(dirname "$code")/lang
cp "$home"/*.scm "$home"/frontends "$bare"/
ln -s "$home/c.so" "$bare/c.so"
LOPAN_HOME=$bare "$code" scan "$ml" > "$t/bare.idx" 2> "$t/bare.err"
check "a missing grammar is not an error" '[ ! -s "$t/bare.err" ]'
check "a missing grammar: the file is there, as text" 'has "$t/bare.idx" "^n\tpy/a.py\tpy\tfile\t" && ! has "$t/bare.idx" "^n\tpy/a.py#"'

# what the frontends said is kept in the user's cache and used again
kp=$t/kept
mkdir -p "$kp/.lopan" "$kp/src"
printf 'int helper(int v) { return v + 1; }\n' > "$kp/src/helper.c"
printf 'int helper(int v);\nint run(void) { return helper(1); }\n' > "$kp/src/main.c"
"$code" scan "$kp" > "$t/kept1.idx"
kc=$(ls "$XDG_CACHE_HOME"/lopan/kept-*/parsed)
check "kept: the answers go to the cache, not into the project" 'grep -q "^lopan-parsed 1" "$kc" && [ "$(grep -c "^F" "$kc")" = 2 ] && [ ! -e "$kp/.lopan/parsed" ]'
"$code" scan "$kp" > "$t/kept2.idx"
check "kept: a second scan gives the same index" 'cmp -s "$t/kept1.idx" "$t/kept2.idx"'
# proof that it is read: a name changed in what was kept (same length) shows on the map
sed -i 's/\thelper\t/\thexper\t/' "$kc"
"$code" scan "$kp" > "$t/kept3.idx"
check "kept: unchanged files are not parsed again" 'has "$t/kept3.idx" "^n\tsrc/helper.c#hexper\t"'
printf 'int helper(int v) { return v + 2; }\n' > "$kp/src/helper.c"
"$code" scan "$kp" > "$t/kept4.idx"
check "kept: a changed file is" 'has "$t/kept4.idx" "^n\tsrc/helper.c#helper\t" && has "$t/kept4.idx" "^e\tcall\tsrc/main.c#run\tsrc/helper.c#helper\t"'
check "kept: and the old answer is dropped" '[ "$(grep -c "^F" "$kc")" = 2 ] && ! grep -q "hexper" "$kc"'
check "kept: the notes are not part of the project" '! grep -q "\.lopan" "$t/kept4.idx"'
"$code" scan --grain block "$kp" > /dev/null
"$code" scan "$kp" > "$t/kept5.idx"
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
    layers "$ly" --layers > "$t/layers.idx"
    i=$t/layers.idx
check "layers: churn counts the commits of a file" 'has $i "^a\tsrc/c.js\tchurn\t3$" && has $i "^a\tsrc/top.js\tchurn\t1$"'
check "layers: who changed a file most" 'has $i "^a\tsrc/top.js\towner\tt$" && has $i "^a\tnotes.txt\towner\tt$"'
check "layers: age is counted from the newest commit" 'has $i "^a\tsrc/a.js\tage\t0$"'
check "layers: and what the ends of its colours mean, for the legend" 'has $i "^a\t\.\tlayer-low:size\tshort$" && has $i "^a\t\.\tlayer-high:size\tlong$"'
check "layers: with a line on what it shows" 'has $i "^a\t\.\tlayer-about:size\tLines in each file\.$"'
check "layers: a project brings its own" 'has $i "^a\tsrc/b.js\tsize\t5$" && has $i "^e\tbiggest\tsrc/a.js\tsrc/b.js\t1"'
check "layers: only what a layer says under its own name is taken" '! grep -q "not mine" $i'
check "layers: without asking, none" '! "$code" scan "$ly" | grep -q "layer:"'
# a project one was given may bring layers, but not its own command behind a name one trusts
cp "$ly/.lopan/layers" "$t/layers.was"
printf 'churn tint "Commits that touched each file." .lopan/mine.sh\nmine tint "First." .lopan/size.sh\nmine kind "Second." .lopan/mine.sh\n' >> "$ly/.lopan/layers"
printf '#!/bin/sh\necho ran >> .lopan/ran\nprintf "a\\tsrc/c.js\\tchurn\\t99\\na\\tsrc/c.js\\tmine\\tyes\\n"\n' > "$ly/.lopan/mine.sh"
chmod +x "$ly/.lopan/mine.sh"
out=$(layers "$ly" --layer churn | grep -P "\t(layer-about:)?churn\t" | grep -P "src/c.js|about" | tr '\t\n' ' |')
check "layers: a project's does not replace one of lopan's, and that is said (got: $out)" '[ ! -e "$ly/.lopan/ran" ] && echo "$out" | grep -q "c.js churn 3|" && echo "$out" | grep -q "each file. .*in .lopan/layers is left out"'
out=$(layers "$ly" --layer mine | grep -P "\t(layer:|layer-about:)?mine\t" | tr '\t\n' ' |')
check "layers: one under a name of its own still runs, the later of two (got: $out)" '[ -e "$ly/.lopan/ran" ] && echo "$out" | grep -q "layer:mine kind|" && echo "$out" | grep -q "c.js mine yes|"'
mv "$t/layers.was" "$ly/.lopan/layers"
rm -f "$ly/.lopan/mine.sh" "$ly/.lopan/ran"
check "layers: kept in the cache" 'ls "$XDG_CACHE_HOME"/lopan/layers-*/layer-churn > /dev/null'
check "layers: an unknown one is refused" '! layers "$ly" --layer nope > /dev/null 2>&1'
# a project's own layer may read what the index says nothing of (coverage.info, not in git): never told from the cache
cp "$ly/.lopan/layers" "$t/layers.was"
cp "$ly/.gitignore" "$t/gitignore.was" 2> /dev/null || true
echo coverage.info >> "$ly/.gitignore"
printf '#!/bin/sh\necho ran >> %s/covered\nprintf "a\\tsrc/c.js\\tcovered\\t%%s\\n" "$(cat coverage.info)"\n' "$t" > "$ly/.lopan/covered.sh"
chmod +x "$ly/.lopan/covered.sh"
printf 'covered tint "Lines tested." .lopan/covered.sh\n' >> "$ly/.lopan/layers"
echo 20 > "$ly/coverage.info"
covered() { layers "$ly" --layer covered | grep -P "^a\tsrc/c.js\tcovered\t" | cut -f4; }
was=$(covered)
echo 90 > "$ly/coverage.info"
out="$was $(covered)"
check "layers: a project's own is asked again when only what it reads changed, the project opened anew (got: $out)" '[ "$out" = "20 90" ]'
kept=$(ls "$XDG_CACHE_HOME"/lopan/layers-*/layer-churn | head -1)
layers "$ly" --layer churn > /dev/null # (the project is another than when it was kept)
touch -d 2001-01-01 "$kept"
first=$(date -r "$kept" +%s)
layers "$ly" --layer churn > /dev/null
check "layers: lopan's own is told from what was kept, and a project's leaves nothing there" '[ "$first" = "$(date -r "$kept" +%s)" ] && ! ls "$XDG_CACHE_HOME"/lopan/layers-*/layer-covered > /dev/null 2>&1'
mv "$t/layers.was" "$ly/.lopan/layers"
rm -f "$ly/.gitignore" "$ly/coverage.info" "$ly/.lopan/covered.sh"
if [ -e "$t/gitignore.was" ]; then mv "$t/gitignore.was" "$ly/.gitignore"; fi
# the same project as if on another machine: what needs its files is made there, when it is asked for
printf '#!/bin/sh\necho ran >> .lopan/ran\nexec .lopan/size.sh\n' > "$ly/.lopan/told.sh"
printf '#!/bin/sh\nsleep 600 &\necho $$ $! > .lopan/slow-is\nwait\n' > "$ly/.lopan/slow.sh"
printf '#!/bin/sh\necho tried >> .lopan/tried\nexit 1\n' > "$ly/.lopan/bad.sh"
chmod +x "$ly/.lopan/told.sh" "$ly/.lopan/slow.sh" "$ly/.lopan/bad.sh"
cp "$ly/.lopan/layers" "$t/layers.was"
printf 'size tint "Lines in each file." low="short" high="long" .lopan/told.sh\nbad tint .lopan/bad.sh\nslow tint .lopan/slow.sh\n' > "$ly/.lopan/layers"
asks() { for q in "$@"; do printf "${q%%|*}\\t%d\\n%b" "$(printf '%b' "${q#*|}" | wc -c)" "${q#*|}"; done; }
{ asks "open|$ly\\t" "refresh|" "layer|size\\t1" "layer|size\\t1\\tsoon" "layer|level\\t1" "refresh|" "index-delta|"; } | "$code" serve > "$t/served" 2>&1
check "layers there: one is offered with how it is drawn, not as one that is here; the project's own is told apart" \
    'has "$t/served" "^a\t\.\tlayer-ask:churn\ttint$" && has "$t/served" "^a\t\.\tlayer-ask:size\ttint own$" && ! has "$t/served" "^a\t\.\tlayer:" && ! has "$t/served" "layer-ask:level"'
check "layers there: a command of the project's is refused without the word that the user asked, and does not run" \
    '[ "$(grep -c "only the user can ask for it" "$t/served")" = 2 ] && [ ! -e "$ly/.lopan/ran" ]'
{ asks "open|$ly\\t" "layer|slow\\t1\\tuser" "refresh|"; for n in 1 2 3 4 5 6 7 8 9 10; do [ -s "$ly/.lopan/slow-is" ] || sleep 0.3; done; } | "$code" serve > /dev/null 2>&1
out=$(cat "$ly/.lopan/slow-is" 2> /dev/null) || true
still() { for pid in $out; do ! kill -0 "$pid" 2> /dev/null || return 0; done; return 1; }
for n in 1 2 3 4 5 6 7 8 9 10; do ! still || sleep 0.2; done
check "layers there: a command that never ends goes when lopan-code serve does, and so does what it started ($out)" '[ "$(echo $out | wc -w)" = 2 ] && ! still'
mv "$t/layers.was" "$ly/.lopan/layers"
rm -f "$ly/.lopan/told.sh" "$ly/.lopan/slow.sh" "$ly/.lopan/bad.sh" "$ly/.lopan/ran" "$ly/.lopan/tried" "$ly/.lopan/slow-is" "$ly/.lopan/swapped"
fi

# a finer grain: the syntax inside a definition
"$code" scan --grain block "$m" > "$t/mb.idx"
check "grain block: an if inside a function" 'has "$t/mb.idx" "^n\tweb/main.js#main.@if_statement\tweb/main.js#main\tif_statement\t[0-9a-f]{32}\t8\t11\t"'
check "what is inside a definition reads top to bottom" 'has "$t/m.idx" "^a\tweb/lib/util.js#Box\tflow\tseq$"'
check "grain block: edges start from the block" 'has "$t/mb.idx" "^e\tcall\tweb/main.js#main.@if_statement\tweb/main.js#shout\t2\t"'
# the grain of interfaces: a function is its doc comment and signature; what is private is marked
"$code" scan --grain interface "$m" > "$t/mi.idx"
check "grain interface: the index says how it is drawn" 'has "$t/mi.idx" "^a\t\.\tview\tinterface$"'
check "grain interface: a function knows how long its head is" 'grep -qP "^a\tweb/[^\t]*#[^\t]*\tsig\t[1-9]" "$t/mi.idx"'
check "grain interface: a prototype is cut where the body opens (no trailing {)" 'grep -qP "^a\tweb/[^\t]*#[^\t]*\tsig\t[0-9]+ [1-9][0-9]* [1-9]" "$t/mi.idx"'
check "grain interface: the same places as definitions" '[ "$(grep -c "^n" "$t/mi.idx")" = "$(grep -c "^n" "$t/m.idx")" ]'
# the grain of files: files are the places, the links run between them
"$code" scan --grain file "$m" > "$t/mf.idx"
check "grain file: no node inside a file" '! grep -qP "^n\t[^\t]*#" "$t/mf.idx"'
check "grain file: a call is an edge between files" 'has "$t/mf.idx" "^e\tcall\tweb/main.js\tweb/lib/util.js\t"'
check "grain file: no edge from a file to itself" '! grep -qP "^e\t[^\t]*\t([^\t]*)\t\1\t" "$t/mf.idx"'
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
edit "$mv" move src/base/base.h '' src/app > "$t/mu1"
check "move: an include from a root is named from that root still" 'grep -q "^#include \"app/base.h\"" "$mv/src/app/main.c"'
check "move: an include beside the importer is written from there" 'grep -q "^#include \"./base.h\"" "$mv/src/app/main.c" && grep -q "^#include \"../app/base.h\"" "$mv/src/base/base.c"'
edit "$mv" move web/ui/view.js '' web > "$t/mu2"
check "move: the imports of the file that moved" 'grep -q "from ../lib/util.;" "$mv/web/view.js" && grep -q "import ../ui/style.css.;" "$mv/web/view.js"'
edit "$mv" rename web/lib '' core > "$t/mu3"
check "move: a directory renamed, and what speaks for it" 'grep -q "from ../core/util.;" "$mv/web/view.js" && grep -q "from ../core.;" "$mv/web/view.js"'
edit "$mv" rename web/core/index.js '' main.js > "$t/mu4"
check "move: a file that spoke for its directory is named itself" 'grep -q "from ../core/main.;" "$mv/web/view.js"'
"$code" scan "$mv" > "$t/mv.idx"
check "move: the map still has the lines" 'has "$t/mv.idx" "^e\tcall\tweb/view.js[^\t]*\tweb/core/util.js#twice\t" && has "$t/mv.idx" "^e\timport\tsrc/app/main.c[^\t]*\tsrc/app/base.h\t"'
for u in 4 3 2 1; do edit "$mv" - < "$t/mu$u" > /dev/null; done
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
edit "$dm" rename hs/App '' Core > "$t/du1"
check "move: a module's name follows its directory" 'grep -q "^import Core.Types$" "$dm/hs/Main.hs" && grep -q "^import qualified Core.Types as T$" "$dm/hs/Main.hs"'
check "move: and the module says its new name"      'grep -q "^module Core.Types (area) where$" "$dm/hs/Core/Types.hs"'
check "move: the list of modules in a build file"    'grep -q "exposed-modules: Core.Types$" "$dm/hs/app.cabal" && grep -q "^  *Core.Types.Extra$" "$dm/hs/app.cabal"'
check "move: a name used through the whole module name" 'grep -q "Core.Types.area 3" "$dm/hs/Main.hs"'
edit "$dm" move hs/Core/Types.hs '' hs > "$t/du2"
check "move: a module moved up loses the prefix"    'grep -q "^import Types$" "$dm/hs/Main.hs" && grep -q "^module Types (area) where$" "$dm/hs/Types.hs"'
check "move: a module under it that stayed keeps its name" 'grep -q "^module Core.Types.Extra where$" "$dm/hs/Core/Types/Extra.hs" && grep -q "^  *Core.Types.Extra$" "$dm/hs/app.cabal" && grep -q "exposed-modules: Types$" "$dm/hs/app.cabal"'
edit "$dm" rename py/pkg '' lib > "$t/du3"
check "move: python's dotted imports"               'grep -q "^from lib.b import helper$" "$dm/py/a.py" && grep -q "^import lib.b as m$" "$dm/py/a.py"'
"$code" scan "$dm" > "$t/dm.idx"
check "move: the map still has the lines (modules)" 'has "$t/dm.idx" "^e\tcall\ths/Main.hs#main\ths/Types.hs#area\t" && has "$t/dm.idx" "^e\tcall\tpy/a.py#f\tpy/lib/b.py#helper\t"'
for u in 3 2 1; do edit "$dm" - < "$t/du$u" > /dev/null; done
check "move: undone exactly (modules)" 'diff -r "$dm" "$t/dm-before" > /dev/null'

# Python's relative ones: a dot is the importer's folder, each further one the folder above
rl=$t/relative
mkdir -p "$rl/app/core" "$rl/app/ui"
for d in . core ui; do : > "$rl/app/$d/__init__.py"; done
printf 'def f():\n    return 1\n' > "$rl/app/core/util.py"
printf 'from .util import f\nx = f()\n' > "$rl/app/core/near.py"; printf 'from ..core.util import f\ny = f()\n' > "$rl/app/ui/far.py"
printf 'from app.core import util\nz = util.f()  # util\n' > "$rl/app/top.py"
cp -r "$rl" "$t/rl-before"
"$code" scan "$rl" > "$t/rl.idx" 2>/dev/null
check "python: an import with two dots is a line on the map" 'has "$t/rl.idx" "^e\tcall\tapp/ui/far.py#y\tapp/core/util.py#f\t"'
follows() { # WHAT near.py AND far.py BEGIN WITH AFTER IT, OPERATION...
    want=$1; shift
    said=$(edit "$rl" "$@" 2>&1 > "$t/rl-undo")
    got=$(find "$rl" -name near.py -o -name far.py | sort -r | xargs head -qn1 | tr '\n' '|')
    edit "$rl" - < "$t/rl-undo" > /dev/null 2>&1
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
"$code" scan "$al" > "$t/al.idx" 2>/dev/null
check "python: a name is imported from a folder Python looks in, not from inside a package" 'has "$t/al.idx" "^e\timport\tapp/core.py\tmodel.py\t" && has "$t/al.idx" "^e\timport\tlib/sub/x.py\tmodel.py\t" && has "$t/al.idx" "^e\timport\tapp/y.py\tlib/sub/model.py\t"'
edit "$al" rename lib/sub/model.py '' fresh.py > /dev/null 2>&1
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
edit "$as" rename util.py '' util2.py > "$t/as1" 2>/dev/null
got=$(cat "$as/a.py" "$as/b.py" "$as/c.py" | tr '\n' '|')
check "move: import util goes on being util in the file (got: $got)" '[ "$got" = "import os, util2 as util  # util|util.f()|import util2 as u|u.f()|from util2 import f|f()|" ] && cmp -s "$as/util2.py" "$t/as-before/util.py"'
edit "$as" rename util2.py '' util.py > /dev/null 2>&1
check "move: ... and called util again, it is import util as before" 'diff -r "$as" "$t/as-before" > /dev/null'
edit "$as" rename sub/x.py '' z.py > "$t/as2" 2>/dev/null
got=$(cat "$as/e.py" "$as/g.py" | tr '\n' '|')
check "move: a module imported out of its package, the same (got: $got)" '[ "$got" = "from sub import z as x|x.f()|from sub import z, y|" ]'
edit "$as" - < "$t/as2" > /dev/null 2>&1
said=$(edit "$as" rename pkg/tool.py '' kit.py 2>&1 > "$t/as3")
check "move: a package that gives the module itself is mended, and those who take it there need nothing (got: $said)" '[ "$(cat "$as/pkg/__init__.py")" = "from . import kit as tool" ] && cmp -s "$as/d.py" "$t/as-before/d.py" && [ "$said" = "1 import rewritten" ]'
edit "$as" - < "$t/as3" > /dev/null 2>&1
said=$(edit "$as" move sub/x.py '' pkg 2>&1 > "$t/as4")
got=$(cat "$as/e.py" "$as/g.py" | tr '\n' '|')
check "move: to another package, where one line can say so; else its file is named (got: $got $said)" '[ "$got" = "from pkg import x|x.f()|from sub import x as z, y|" ] && [ "${said##*: }" = "g.py" ]'
edit "$as" - < "$t/as4" > /dev/null 2>&1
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
    said=$(edit "$un" "$@" 2>&1 > "$t/un-undo")
    texts=$(cd "$un" && find . -type f -exec cat {} + | sort | cksum); was=$(cd "$t/un-before" && find . -type f -exec cat {} + | sort | cksum)
    edit "$un" - < "$t/un-undo" > /dev/null 2>&1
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
edit "$un" rename lua/util.lua '' my-util.lua > "$t/un-undo" 2>/dev/null
check "move: a language that takes any name gets it" 'grep -q "require \"my-util\"" "$un/lua/main.lua"'

# editing by naming nodes; every operation prints what undoes it
ed=$t/ed
cp -r "$m" "$ed"
before=$(cd "$ed" && find . -type f | sort | xargs md5sum)
edit "$ed" move 'web/main.js#shout' '' web/lib/util.js > "$t/u1"
check "edit: a function moves to another file" 'grep -q "const shout" "$ed/web/lib/util.js" && ! grep -q "const shout" "$ed/web/main.js"'
edit "$ed" rename 'web/lib/util.js#clamp' '' clampTo > "$t/u2"
check "edit: a rename reaches the definition" 'grep -q "export function clampTo(v" "$ed/web/lib/util.js"'
check "edit: a rename reaches a call in another file" 'grep -q "new Box(clampTo(5" "$ed/web/main.js"'
check "edit: a rename reaches an import" 'grep -q "import { clampTo, Box }" "$ed/web/main.js"'
check "edit: a rename leaves a local of the same name" 'grep -q "const clamp = 3" "$ed/web/lib/util.js"'
edit "$ed" rename 'hs/App/Types.hs#area' '' areaOf > "$t/u3"
check "edit: a rename reaches signature, clauses and export list" '[ "$(grep -c areaOf "$ed/hs/App/Types.hs")" = 4 ] && ! grep -qw area "$ed/hs/App/Types.hs"'
edit "$ed" move web/lib '' hs > "$t/u4"
check "edit: a directory moves" '[ -f "$ed/hs/lib/util.js" ] && [ ! -e "$ed/web/lib" ]'
edit "$ed" new file web/notes/todo.txt "$(printf 'one\ntwo')" > "$t/u5"
check "edit: a new file, with its directories" '[ "$(cat "$ed/web/notes/todo.txt")" = "$(printf "one\ntwo")" ]'
edit "$ed" remove 'hs/Main.hs#Pretty Shape' > "$t/u6"
check "edit: a definition is removed" '! grep -q "instance Pretty" "$ed/hs/Main.hs" && grep -q "^main ::" "$ed/hs/Main.hs"'
check "edit: a missing node is refused" '! edit "$ed" remove "web/main.js#nope" > /dev/null 2>&1'
check "edit: a stale hash is refused" '! edit "$ed" remove "web/main.js#main" 00000000 > /dev/null 2>&1'
check "edit: a path outside the project is refused" '! edit "$ed" new file ../x.txt > /dev/null 2>&1'
for u in u6 u5 u4 u3 u2 u1; do edit "$ed" - < "$t/$u" > /dev/null; done
after=$(cd "$ed" && find . -type f | sort | xargs md5sum)
check "edit: undoing everything gives back every byte" '[ "$before" = "$after" ]'
check "edit: undo leaves no empty directory" '[ ! -e "$ed/web/notes" ] && [ ! -e "$ed/hs/lib" ]'

# a file watch that tells late, or here never, as a Mac's does: a script's refresh looks for itself (tests/mac/like.c)
like=""
if [ "$(uname)" = Linux ] && ${CC:-cc} -shared -fPIC -o "$t/like.so" "$shared/mac/like.c" -ldl 2>/dev/null; then like=$t/like.so; fi
as_mac() { LD_PRELOAD="$like" ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}verify_asan_link_order=0" "$@"; }
# one operation of many files, refused in the middle, and what it did by then can't be put back: what is printed undoes that half
if [ "$(uname)" = Linux ] && ${CC:-cc} -shared -fPIC -o "$t/refuse.so" "$shared/refuse.c" -ldl 2>/dev/null; then
    half="$t/half-undo"; mkdir -p "$half/a"; for i in 1 2 3; do echo "text $i" > "$half/a/$i.txt"; done; echo keep > "$half/two.txt"
    was=$(cd "$half" && find . -type f | sort | xargs md5sum)
    printf 'remove a/2.txt\nwrite a/1.txt\n' > "$t/refuse"
    REFUSE="$t/refuse" LD_PRELOAD="$t/refuse.so" ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}verify_asan_link_order=0" edit "$half" remove a > "$t/half.undo" 2> "$t/half.why" || true
    gone=$([ -e "$half/a/1.txt" ] || echo gone)
    edit "$half" - < "$t/half.undo" > /dev/null 2>&1 || true
    check "edit: an operation left half done prints the undo of that half ($(cat "$t/half.why"))" '[ "$gone" = gone ] && [ "$was" = "$(cd "$half" && find . -type f | sort | xargs md5sum)" ]'
fi
# a rename reaches every file that uses the name, however many (it once stopped at 256)
rn=$t/many
mkdir -p "$rn" && printf 'int helper(int x);\n' > "$rn/h.h" && printf '#include "h.h"\nint helper(int x) { return x; }\n' > "$rn/h.c"
for i in $(seq 1 300); do printf '#include "h.h"\nint f%d(void) { return helper(%d); }\n' "$i" "$i" > "$rn/f$i.c"; done
hh=$("$code" scan "$rn" 2>/dev/null | awk -F'\t' '$1=="n" && $2=="h.c#helper" {print $5}')
edit "$rn" rename h.c#helper "$hh" assist > "$t/many.undo" 2>/dev/null || true
check "edit: a rename reaches 300 files (got $(grep -l 'assist(' "$rn"/f*.c | wc -l))" '[ "$(grep -l "assist(" "$rn"/f*.c | wc -l)" = 300 ]'
edit "$rn" - < "$t/many.undo" > /dev/null 2>&1 || true
check "edit: and its undo takes all of them back" '[ "$(grep -l "helper(" "$rn"/f*.c | wc -l)" = 300 ]'

ed_make() {
    rm -rf "$1"; mkdir -p "$1/d"
    printf 'int other(void) {\n    return 1;\n}\n\nint keep(void) {\n    return 2;\n}\n' > "$1/a.c"
    for f in b c d/c; do printf 'int other(void);\nint use_it(void) {\n    return other();\n}\n' > "$1/$f.c"; done
    printf 'int alone(void) {\n    return 3;\n}\n' > "$1/e.c"
}
ed=$t/edits
    # a file that can't be read is not taken for empty: it is not removed (as root everything can be read: skipped)
    if [ "$(id -u)" != 0 ]; then
        ed_make "$ed"; chmod 000 "$ed/e.c"
        out=$(edit "$ed" remove e.c '' 2>&1 | tail -1) || true
        check "edit: a file that can't be read is not removed (said: $out)" '[ -e "$ed/e.c" ] && echo "$out" | grep -q "can.t be read"'
        chmod 644 "$ed/e.c"
    fi
    # an edit over several files is all of them or none: one that can't be written, and the others are as they were
    if [ "$(id -u)" != 0 ]; then
        ed_make "$ed"; cp -r "$ed" "$t/edits-want"; chmod 444 "$ed/d/c.c"
        out=$(edit "$ed" rename 'a.c#other' '' another 2>&1 | tail -1) || true
        chmod 644 "$ed/d/c.c"
        check "edit: a rename that can't write one of its files changes none (said: $out; differ: $(diff -rq "$ed" "$t/edits-want" | wc -l))" 'diff -rq "$ed" "$t/edits-want" > /dev/null && echo "$out" | grep -q "nothing was changed"'
    fi
    # a file or a folder may have a space in its name, as a new one may; not at its ends, and a definition never
    sp="$t/spaces"; mkdir -p "$sp/my dir"; printf 'int far_down(void);\n' > "$sp/my dir/odd name.h"
    printf '#include "my dir/odd name.h"\nint far_down(void) { return 1; }\n' > "$sp/main.c"
    was=$(cd "$sp" && find . -type f | sort | xargs -d '\n' md5sum)
    edit "$sp" rename "my dir/odd name.h" "" "odd  other.h" > "$t/sp-u1" 2>/dev/null || true
    edit "$sp" rename "my dir" "" "his own dir" > "$t/sp-u2" 2>/dev/null || true
    now=$(head -1 "$sp/main.c"; ls "$sp"/*/)
    for bad in "main.c| main.c" "main.c|main.c " "main.c|a/b" "main.c#far_down|far down"; do
        edit "$sp" rename "${bad%%|*}" "" "${bad#*|}" 2>&1 | grep -c "is not a name"
    done > "$t/sp-bad"
    cat "$t/sp-u2" "$t/sp-u1" | edit "$sp" - > /dev/null 2>&1 || true
    check "edit: a file and a folder are renamed to a name with a space (got: $(echo "$now" | tr '\n' '|'))" '[ "$now" = "#include \"his own dir/odd  other.h\"
odd  other.h" ] && [ "$was" = "$(cd "$sp" && find . -type f | sort | xargs -d "\n" md5sum)" ]'
    check "edit: a space at the end of a name, or in a definition's, is refused" '[ "$(tr -d "\n" < "$t/sp-bad")" = 1111 ]'
    # what the map doesn't show (git ignores it) stays where it was when its folder is renamed, moved or removed, and that is said
    ig="$t/ignored"
    for op in "rename web '' site" "move web '' d" "remove web"; do
        rm -rf "$ig"; mkdir -p "$ig/web" "$ig/d" "$ig/plain"; echo d > "$ig/d/d.txt"; echo p > "$ig/plain/p.txt"
        printf '.env\n' > "$ig/.gitignore"; echo secret > "$ig/web/.env"; echo a > "$ig/web/a.txt"
        (cd "$ig" && git init -q . && git add -A)
        eval "edit \"$ig\" $op" > /dev/null 2> "$t/ig-said"
        edit "$ig" remove plain > /dev/null 2> "$t/ig-plain"
        check "edit: a folder that keeps what the map doesn't show: $op (said: $(cat "$t/ig-said"))" 'grep -qx "what the map doesn.t show stays in web" "$t/ig-said" && [ "$(cat "$ig/web/.env")" = secret ] && [ ! -e "$ig/web/a.txt" ] && [ ! -s "$t/ig-plain" ] && [ ! -e "$ig/plain" ]'
    done
    # one that stays only because the folder it is in can't be written holds nothing: that is another thing to say
    if [ "$(id -u)" != 0 ]; then
        rm -rf "$ig"; mkdir -p "$ig/q/web/in"; echo a > "$ig/q/web/in/a.txt"; echo b > "$ig/q/web/b.txt"; chmod 555 "$ig/q"
        edit "$ig" remove q/web > /dev/null 2> "$t/ig-said" || true
        chmod 755 "$ig/q"
        check "edit: an empty folder that can't be removed is said to be that (said: $(cat "$t/ig-said"))" '[ "$(cat "$t/ig-said")" = "the empty folder q/web could not be removed" ] && [ -z "$(ls "$ig/q/web")" ]'
    fi
    # a script stays one: its mode goes with it through a move, a rename, and a removal and its undo
    ed_make "$ed"; printf '#!/bin/sh\necho hi\n' > "$ed/tool.sh"; chmod 755 "$ed/tool.sh"
    mode_of() { stat -c %a "$1" 2>/dev/null || stat -f %Lp "$1" 2>/dev/null || echo gone; }
    edit "$ed" move tool.sh '' d > "$t/ed-u1"
    moved=$(mode_of "$ed/d/tool.sh")
    edit "$ed" - < "$t/ed-u1" > /dev/null
    back=$(mode_of "$ed/tool.sh")
    edit "$ed" rename tool.sh '' tool2.sh > /dev/null
    renamed=$(mode_of "$ed/tool2.sh")
    edit "$ed" remove tool2.sh '' > "$t/ed-u2"
    edit "$ed" - < "$t/ed-u2" > /dev/null
    again=$(mode_of "$ed/tool2.sh")
    check "edit: an executable keeps its mode (moved $moved, undone $back, renamed $renamed, removed and undone $again)" '[ "$moved$back$renamed$again" = 755755755755 ]'
    # changed by something else since the edit, it stays as that left it: the undo of an edit in a file is not about its mode
    printf '#!/bin/sh\ngreet() { echo hi; }\ngreet\n' > "$ed/greet.sh"; chmod 644 "$ed/greet.sh"
    edit "$ed" rename "greet.sh#greet" "" hello > "$t/ed-u5" 2> /dev/null
    chmod 700 "$ed/greet.sh"
    edit "$ed" - < "$t/ed-u5" > "$t/ed-u6"
    undone=$(mode_of "$ed/greet.sh") text=$(sed -n 2p "$ed/greet.sh"); chmod 750 "$ed/greet.sh"
    edit "$ed" - < "$t/ed-u6" > /dev/null
    check "edit: an undo leaves a mode set since as it is (undone $undone, done again $(mode_of "$ed/greet.sh"))" '[ "$undone $(mode_of "$ed/greet.sh")" = "700 750" ] && [ "$text" = "greet() { echo hi; }" ] && grep -q "^hello() " "$ed/greet.sh"'
    printf 'put\tgreet.sh\techo\\n\t711\n' | edit "$ed" - > "$t/ed-u7"
    edit "$ed" - < "$t/ed-u7" > /dev/null
    check "edit: an edit that sets a mode is undone with it (got: $(mode_of "$ed/greet.sh"))" '[ "$(mode_of "$ed/greet.sh")" = 750 ]'
    rm "$ed/greet.sh"
    # and so does a folder: what only its owner may enter is not opened to all by a rename, nor by an undo
    mkdir -p "$ed/priv/deep"; echo 'int k(void) { return 1; }' > "$ed/priv/deep/k.c"; echo a > "$ed/priv/a.txt"; chmod 700 "$ed/priv"; chmod 750 "$ed/priv/deep"
    modes() { echo "$(mode_of "$ed/$1") $(mode_of "$ed/$1/deep")"; }
    said=
    for op in "remove priv" "rename priv '' privX" "move priv '' d" "remove priv/deep/k.c"; do
        eval "edit \"$ed\" $op" > "$t/ed-u3"
        at=priv; [ -d "$ed/privX" ] && at=privX; [ -d "$ed/d/priv" ] && at=d/priv
        done_=$(modes $at)
        edit "$ed" - < "$t/ed-u3" > "$t/ed-redo"
        undone=$(modes priv)
        edit "$ed" - < "$t/ed-redo" > "$t/ed-u4"
        edit "$ed" - < "$t/ed-u4" > /dev/null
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
            eval "edit \"$ed\" $op" > "$t/ed-u9"
            [ $first = undone ] || chmod $close "$ed/$at"
            edit "$ed" - < "$t/ed-u9" > "$t/ed-redo"
            [ $first = done ] || chmod $close "$ed/$was"
            [ $first = done ] || edit "$ed" - < "$t/ed-redo" > /dev/null
            [ $first = done ] && said="$said$(mode_of "$ed/$was") " || said="$said$(mode_of "$ed/$at"), "
        done
    done
    check "edit: closed to others since, it isn't opened by an undo, nor by doing it again (a file renamed, moved, a folder: $said)" '[ "$said" = "600 600, 600 600, 700 700, " ]'
    # (a folder that went with its last file has nothing of the one that was there for the file already)
    mkdir "$ed/one" "$ed/shutin"; echo 1 > "$ed/one/1.txt"; echo 2 > "$ed/shutin/2.txt"; chmod 755 "$ed/one"; chmod 700 "$ed/shutin"
    edit "$ed" move one/1.txt '' shutin > "$t/ed-u9"
    edit "$ed" - < "$t/ed-u9" > /dev/null
    check "edit: a folder that comes back with its file has its own mode (got: $(mode_of "$ed/one"))" '[ "$(mode_of "$ed/one") $(mode_of "$ed/shutin")" = "755 700" ]'
    rm -rf "$ed/open.txt" "$ed/other.txt" "$ed/d/open.txt" "$ed/shop" "$ed/shut" "$ed/one" "$ed/shutin"
    # with what else a folder's mode says: only the owner of a file removes it (1000), new files are of its group (2000)
    if chmod 2770 "$ed/priv" 2>/dev/null && [ "$(mode_of "$ed/priv")" = 2770 ]; then
        chmod 1777 "$ed/priv/deep"
        edit "$ed" remove priv > "$t/ed-u8"
        edit "$ed" - < "$t/ed-u8" > /dev/null
        said="$(modes priv)"
        edit "$ed" rename priv '' privZ > "$t/ed-u8"
        said="$said, $(modes privZ)"
        edit "$ed" - < "$t/ed-u8" > /dev/null
        check "edit: a folder keeps its sticky and its group bit (undone, renamed, undone: $said, $(modes priv))" '[ "$said, $(modes priv)" = "2770 1777, 2770 1777, 2770 1777" ]'
        chmod 0700 "$ed/priv"; chmod g-s "$ed/priv"; chmod 0750 "$ed/priv/deep"
    fi
    # ... where the group's bit can't be set, as in a Mac's folder of another group: all else of its mode stays (tests/mac/like.c)
    # (nix lets nobody set it while it builds: there is nothing to try there)
    if [ -n "${like:-}" ] && chmod 3770 "$ed/priv" 2> /dev/null; then
        chmod 1750 "$ed/priv/deep"
        OTHER_GROUP=1 as_mac sh "$here/edit.sh" "$code" "$ed" remove priv > "$t/ed-u8"
        OTHER_GROUP=1 as_mac sh "$here/edit.sh" "$code" "$ed" - < "$t/ed-u8" > /dev/null
        check "edit: a folder that can't have its group's bit back has the rest (got: $(modes priv))" '[ "$(modes priv)" = "1770 1750" ]'
        chmod 0700 "$ed/priv"; chmod 0750 "$ed/priv/deep"
    fi
    # (a system may leave out of them what this user may not set: macOS the group's bit, in a folder of another group)
    printf 'mkdir\tsly\t7755\n' | edit "$ed" - > /dev/null
    check "edit: a folder's mode in an undo has no more than those (got: $(mode_of "$ed/sly"))" 'case "$(mode_of "$ed/sly")" in 3755|2755|1755|755) true ;; *) false ;; esac'
    rmdir "$ed/sly"
    # one that may not be written can't be emptied: the rename above it is refused, and leaves nothing of the new folder
    chmod 555 "$ed/priv/deep"
    tree=$(cd "$ed" && find . | sort)
    if [ "$(id -u)" != 0 ]; then
        edit "$ed" rename priv '' privY > /dev/null 2> "$t/ed-why" || true
        check "edit: a rename refused over a folder that can't be written leaves nothing behind ($(cat "$t/ed-why"))" '[ "$tree" = "$(cd "$ed" && find . | sort)" ] && grep -q "nothing was changed" "$t/ed-why" && [ "$(mode_of "$ed/priv/deep")" = 555 ]'
    fi
    chmod 750 "$ed/priv/deep"
    # nor does one whose first file, or a later one, can't be written in its new place (more than a file may hold here)
    nd="$t/no-dirs"; mkdir -p "$nd/b/in" "$nd/d"; echo d > "$nd/d/d.txt"; echo a > "$nd/b/in/a.txt"
    head -c 400000 /dev/zero | tr '\0' x > "$nd/b/in/big.txt"; cp "$nd/b/in/big.txt" "$nd/b/0.txt"
    was=$(cd "$nd" && find . | sort); left=
    for op in "rename b '' zz" "move b '' d" "rename b/in '' zz"; do
        (trap '' XFSZ; ulimit -f 60; eval "edit \"$nd\" $op") > /dev/null 2> "$t/nd-why" || true
        [ "$was" = "$(cd "$nd" && find . | sort)" ] && grep -q "nothing was changed" "$t/nd-why" || left="$left$op; "
    done
    check "edit: refused in the new place, no new folder stays (left by: $left)" '[ -z "$left" ]'
    printf 'put\tsly.sh\techo\\n\t4755\n' | edit "$ed" - > /dev/null
    check "edit: a mode in an undo is its nine bits, no more (got: $(mode_of "$ed/sly.sh"))" '[ "$(mode_of "$ed/sly.sh")" = 755 ]'
# two edits through lopan-code serve with no refresh between: the second is not refused for the first one's change
ed_make "$ed"
ask() { printf '%s\t%d\n%s' "$1" "${#2}" "$2"; }
{ ask hello 3; ask open "$ed	def"; ask refresh ""; ask index-delta ""; ask edit "remove	a.c#keep	"; ask edit "remove	a.c#other	"; ask quit ""; } | "$code" serve > /dev/null 2>&1 || true
check "serve: two edits one after the other are both done (functions left in a.c: $(grep -c "^int " "$ed/a.c"))" '! grep -q "^int " "$ed/a.c"'
# a frontend that stays there ends when nobody asks for anything: a window that is paused doesn't
if [ -r /proc/self/status ]; then
    ed_make "$ed"
    mkfifo "$t/serve-in"
    LOPAN_FRONTEND_IDLE=1 "$code" serve < "$t/serve-in" > /dev/null 2>&1 &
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
    "$code" scan "$mp/one/src" > "$t/sub.idx"
    check "inside a repository: changed together, named from the directory" 'has "$t/sub.idx" "^e\tcochange\thelper.c\tmain.c\t"'
    echo '/* later */' >> "$mp/one/src/main.c"
    "$code" scan "$mp/one/src" > "$t/sub.idx"
    check "inside a repository: what is not committed" 'has "$t/sub.idx" "^a\tmain.c[^\t]*\tchanged\t"'
    (cd "$mp/one" && git checkout -q src/main.c)
    printf 'loose notes\n' > "$mp/notes.txt"
    echo '/* not committed */' >> "$mp/two/src/helper.c"
    "$code" scan "$mp" > "$t/multi.idx"
    i=$t/multi.idx
    check "many projects: each calls its own helper" 'has $i "^e\tcall\tone/src/main.c#run_one\tone/src/helper.c#helper\t" && has $i "^e\tcall\ttwo/src/main.c#run_two\ttwo/src/helper.c#helper\t"'
    check "many projects: and not the other one's"   '! has $i "\tone/src/main.c#run_one\ttwo/" && ! has $i "\ttwo/src/main.c#run_two\tone/"'
    check "many projects: what each repository ignores stays out" '! grep -q "built.txt" $i'
    check "many projects: a file outside any repository is there" 'has $i "^n\tnotes.txt\t"'
    check "many projects: changed together, per repository" 'has $i "^e\tcochange\tone/src/helper.c\tone/src/main.c\t"'
    check "many projects: not committed, per repository" 'has $i "^a\ttwo/src/helper.c[^\t]*\tchanged\t" && ! has $i "^a\tone/[^\t]*\tchanged\t"'
fi

# frontends that stay: none at open, one from the first change in its language, none again once it
# was not asked for the idle time (a project of many languages is not many programs waiting)
fr=$t/fronts
cp -r "$m" "$fr"
printf '#!/bin/sh\necho $$ > "%s"\nexec "%s" serve\n' "$t/fr-pid" "$code" > "$t/fr-serve"; chmod +x "$t/fr-serve"
says() { printf "$1\\t%d\\n%b" "$(printf '%b' "$2" | wc -c)" "$2"; }
stay() { ps -A -o ppid= -o args= | awk -v p="$(cat "$t/fr-pid")" '$1 == p && / --serve$/' | wc -l | tr -d ' ' >> "$t/fr-seen"; }
: > "$t/fr-seen"
{ says open "$fr\\t"; says refresh ""; sleep 1; stay; echo //more >> "$fr/web/lib/util.js"; says refresh all; sleep 1; stay; sleep 3; stay; } |
    LOPAN_FRONTEND_IDLE=3 "$t/fr-serve" > /dev/null 2>&1
out=$(tr '\n' ' ' < "$t/fr-seen")
check "frontends: none stays at open, one from a change in its language, none after the idle time (got: $out)" '[ "$out" = "0 1 0 " ]'

# from here on leaks aren't counted: tree-sitter leaves a little behind when a pattern doesn't compile, which lopan-ts asks of it
# on purpose (Kotlin's); in a sanitizer build its files would be shown as text
export ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=0"

# how names are matched: the same cases in every language
sh "$here/matching.sh" "$code" || fails=$((fails + 1))

# a project somebody was given is looked at, and none of its commands runs
sh "$here/given.sh" "$code" || fails=$((fails + 1))

# an undo's file operations sent together: all are done, or none, with one undo
many=$t/many; mkdir -p "$many"; echo one > "$many/a.txt"; echo two > "$many/b.txt"
ops() { sh "$here/ask.sh" "$code" "$many" "$1"; } # the lines as one edit: DONE UNDO MESSAGE NOW
out=$(ops 'put\ta.txt\tONE\\n\ndel\tb.txt\nput\tnew/c.txt\tthree\\n\n')
check "edit: several file operations are one, with one undo (got: $out)" '[ "$(cat "$many/a.txt" "$many/new/c.txt" | tr "\n" " ")" = "ONE three " ] && [ ! -e "$many/b.txt" ] && [ "$(echo "$out" | grep -o "put\|del" | sort | tr "\n" " ")" = "del put put " ]'
out=$(ops 'put\ta.txt\tAGAIN\\n\nput\tnew/c.txt\tFOUR\\n\t\t0123456789abcdef0123456789abcdef\n')
check "edit: ... or none, if one of them can't be (got: $out)" '[ "$(cat "$many/a.txt" "$many/new/c.txt" | tr "\n" " ")" = "ONE three " ] && case "$out" in "0	"*) ;; *) false ;; esac'
out=$(ops 'put\ta.txt\tx\nput\ta.txt\ty\n')$(ops 'put\ta.txt\tx\nremove\tnew/c.txt\n')
check "edit: ... and nothing but those, each of a path of its own (got: $out)" '[ "$(cat "$many/a.txt" "$many/new/c.txt" | tr "\n" " ")" = "ONE three " ] && [ "$(echo "$out" | grep -o "can be done together" | wc -l)" -ge 1 ]'

# an undo of several files broken off half way (lopan-code was killed) is asked again: what is back already is passed over, or the
# texts of the others would be lost. Files are written in order: one that is there out of it was put there by somebody else
rm -rf "$many"; mkdir -p "$many"
fresh() { for f in a b c; do echo "text $f" > "$many/$f.txt"; done; }
there() { cat "$many"/*.txt 2>/dev/null | tr '\n' ' '; }
fresh
gone=$(ops 'del\ta.txt\ndel\tb.txt\ndel\tc.txt\n')
back=$(printf '%b' "$(printf '%s' "$gone" | cut -f 2)") # (one field: its tabs and line ends are escaped)
again() { sh "$here/ask.sh" "$code" "$many" "$(printf '%s\n' "$back" | sed 's/\\/\\\\/g')"; }
echo "text a" > "$many/a.txt"
out=$(again)
check "edit: an undo that was killed half way brings the rest when it is asked again (got: $(there)| $out)" '[ "$(there)" = "text a text b text c " ] && [ "$(echo "$out" | grep -o "del" | wc -l)" = 3 ]'
rm "$many"/*.txt; echo "text b" > "$many/b.txt"
out=$(again)
check "edit: ... but a file that came by itself is somebody else's (got: $(there)| $out)" '[ "$(there)" = "text b " ] && case "$out" in "0	"*"b.txt was put there"*) ;; *) false ;; esac'

rm "$many"/*.txt
back=$(printf '%b' "$(ops 'put\ta.txt\tnew a\\n\nput\tb.txt\tnew b\\n\nput\tc.txt\tnew c\\n\n' | cut -f 2)")
rm "$many/c.txt"; out=$(again); left=$(there)
echo "new c" > "$many/c.txt"; rm "$many/a.txt"; again > /dev/null
check "edit: ... and of new files the rest goes; not if one was taken away out of the order (got: $left| $(there)| $out)" '[ "$left" = "new a new b " ] && [ -z "$(there)" ] && case "$out" in "0	"*"c.txt was taken away"*) ;; *) false ;; esac'

suite_ended=1
[ "$fails" = 0 ] && echo "all passed" || { echo "$fails failed"; exit 1; }
