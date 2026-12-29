# Frontends: how lopan learns a language

lopan's core knows files, directories and the index format. It does not
know any programming language. What is inside a file comes from a
*frontend*: a separate program, run by lopan, that reads source files and
reports what it finds.

1. lopan lists and hashes the files, and sends the paths of those that changed to the frontend on stdin.
2. The frontend prints the definitions, mentions and imports it finds.
3. lopan makes ids, hashes and nodes of them, matches names to definitions, and writes the edges.

This split is deliberate. A frontend reports only what it can see in a
single file. Everything that needs the whole project (ids, hashes, matching a
mention to a definition, finding the file an import names) is done once,
in the core, the same way for every language.

## The frontends table

`frontends`, in lopan's language directory, maps file extensions to
programs:

```
# extension  command
c     reach=project lopan-ts c
hs    lopan-ts haskell
ts    names=javascript lopan-ts typescript
py    my-python-frontend --fast
```

Words before the command (`serve`, `names=X`, `reach=project`) say how
lopan treats the frontend; they're explained below and in the table
itself.

The language directory is `$LOPAN_HOME`, else `lang/` next to the `lopan`
program, else `../share/lopan` from it. A command without a slash is
looked for next to `lopan` first, then in `PATH`.

## The protocol

lopan starts the command once per batch of changed files, with the project
as working directory, and writes the paths to its stdin, one per line. When
the user asked for a finer grain it appends `--grain block` to the
command; a frontend may ignore that. (At the grain of files lopan asks for
definitions as usual: it needs them to know what names mean, and only
shows the files.)

The frontend answers on stdout, in the same line format as the index (tab
separated fields, `\\ \t \n \r` escaped), starting with the line
`lopan-front`, tab, `1`:

```
f  <path>                               the records below are about this file
d  <kind>  <line0>  <line1>  <name>  <flags>     a definition
a  <line>  <name>                       another name for the definition on that line
r  <type>  <line>  <col>  <name>  [<flags>  [<after>]]    a mention of a name
i  <line>  <target>  [<flags>  [<alias>]]                an import
m  <module>                             the module or package this file says it is
p  <class>  <line>  <col>  <len>        how to colour a piece of a line
```

Lines are 1-based and inclusive; `col` is the 1-based byte column where
the name starts.

- **`d`** `kind` is free (`fn`, `struct`, `class`...). Definitions nest by
  their lines: one inside another's lines is its child. `flags` is a string
  of letters: `a` the name is only a title and cannot be mentioned from
  elsewhere (an instance, a test case); `p` private to its file; `s` it is
  one step of its parent, which is then drawn top to bottom in source
  order; `m` it is a member of something (a method); `e` something outside
  the code may call it (the language, a library, a test runner), so that nothing
  names it doesn't mean that it is unused.
- **`a`** lets a mention of an enumerator, a constructor or a field lead to
  the definition that contains it.
- **`r`** `type` is free; the built-in frontends say `call` and `use`.
  Report mentions generously: the core drops the ones that match nothing.
  `flags` may hold `m`: the name is written after a dot (`x.name`), and
  is matched only to a definition flagged `m`, never to a plain function
  that happens to share the name. `after` is what it is written after
  when that is a plain name (`x`, a module's name): if this file imports
  something under that name, the mention is looked for in that file and
  nowhere else.
- **`i`** `target` is a path-like string: `./lib/util`, `base/arena.h`,
  `Data/Map` (for the module `Data.Map`). `flags`: `x` the file passes
  that import on, so whoever imports this file also sees what is in the
  target (`export * from './x'`, a Haskell module that exports `module
  X`); `q` its names are seen only through the alias (`import qualified`,
  `import * as U`); `t` its text becomes part of this file (`#include`,
  a sourced script), so the two see each other's file-private names.
  `alias` is the name the import has in this file.
- **`m`** a module path, written like an import target (`app/util` for
  `package app.util`, `App/U` for `defmodule App.U`). An import that
  matches no file by its path is looked for among these, and then without
  its last part (`import app.util.twice` imports from `app/util`).

- **`p`** is optional and only for viewers: `len` bytes from `col` on that
  line are a `comment`, `string`, `number`, `keyword` or `type`. A node
  that covers several lines is one record per line.

If a frontend fails or prints something unexpected, lopan warns and moves
on; its files still appear on the map as plain text.

When many files are waiting (a first scan), lopan starts the command
several times at once and deals the files out, so a frontend should not
keep state between files.

### Staying running

Some frontends are slow to start (a large grammar to load). One that can
keep running is marked with `serve` before its command:

```
hs    serve lopan-ts haskell
```

A project that is kept open (a window, `lopan serve`, lopan-agent) then
starts it with `--serve` added at the first change of a file in its
language, and for small updates sends batches on its stdin: the paths,
then an empty line. The frontend answers each batch with its records (the
header line once, at the start) and then a line that is a single dot, and
waits for the next. If it dies, lopan goes back to starting it per batch.

It is not kept for ever: one that was not asked for five minutes is
ended, and started again at the next change. The first reading of a
project always runs the frontend and lets it end, so opening a project of
thirty languages leaves no program waiting.

## What the core does with an answer

- **Nodes.** Each definition becomes a node. Two definitions on exactly
  the same lines are one node with two names. Neighbours with the same
  name and kind and only blank lines between them (a Haskell signature and
  its clauses) are one node. Lines of a file or of a definition that no
  child covers become `text` nodes, so every line belongs to a leaf.
- **Languages are kept apart.** A mention is matched only to definitions
  in files of the same language: a Haskell `render` and a JavaScript
  `render` are different names. The language of a file is the last word
  of its frontend's command; `names=javascript` before the command lets
  several frontends share one (TypeScript and JavaScript do).
- **Mentions** are matched by name, in this order: a definition in the
  same file that is in scope (in the definition around the mention, or
  around that one, up to the top of the file); a definition at the top of
  a file this one imports; the only public top-level definition of that
  name within reach; the only one within reach in the same directory.
  Within reach means: in a file this one imports, or in one such a file
  passes on (the `x` flag). A frontend marked
  `reach=project` in the table lifts that to any file of the language: C
  needs it, because a header does not import the file that defines what
  it declares. No match, or
  more than one, and the mention is dropped. A definition nested inside
  another is never matched from outside it, except a member (`m`) by a
  mention written after a dot. An edge found this way says `name` in its
  `how` field: a name matched, no compiler was asked. When it was picked
  out of several of that name by nearness, the mention is marked a guess
  (`g`, docs/format.md).
- **Private** definitions (`p`) are seen only from their own file, and from
  text that is part of it (`t` imports, both ways). With `u.mli` beside
  `u.ml`, what `u.ml` defines at its top and `u.mli` does not name is
  private.
- **What an import gives**: the definitions at the top of the file, and
  those directly inside a namespace that is at its top (`defmodule App.U
  do ... end`).
- **Local names**: an enumerator, a constructor or a constant (`a`) inside
  a function's body is that function's own and is never matched.
- **Name.member.** When the name before the dot is written like a type
  or a module (it starts with a capital: `Util.twice`, `Enum.map`,
  `Math.max`), only a member of something called that can be meant, in
  this file or another; `App.Util` answers to `Util`. If the project has
  no such thing, the mention is dropped.
- **Imports.** `./x` and `../x` are looked up from the importing file's
  directory. Anything else is tried there first, then as the end of any
  file's path. A target without an extension also matches `x.<any>` and
  `x/index.<any>`.

## lopan-ts: any language with a tree-sitter grammar

`lopan-ts LANG` is the frontend that ships with lopan. It doesn't know any
language either; each language is two files in the language directory.

- `LANG.so`: the tree-sitter grammar, built as a shared library.
- `LANG.scm`: a tree-sitter query whose capture names tell lopan-ts what
  the syntax nodes mean.

| capture | meaning |
|---|---|
| `@def.KIND` | this node is a definition of that kind |
| `@name` | in the same pattern: its name |
| `@label` | in the same pattern: a title to show; several are joined by spaces. The definition gets the `a` flag |
| `@private` | the definition at exactly this node is private to its file |
| `@public` | the definition at (or inside) this node is seen from other files: `export`, `pub`. A file that marks any keeps its other top-level definitions private |
| `@public.name` | a name the file exports (an export list, `provide`); the same rule |
| `@module.name` | the module or package this file says it is: the `m` record |
| `@member` | the definition at exactly this node is a member of something (a method): what `x.name` can mean |
| `@entry` | the definition at exactly this node is called from outside the code, or may be: by the language itself (`__init__` in Python), at the program's start (`constructor` in C), by a library (a method of a class made from another), by a test runner. The definition gets the `e` flag |
| `@open` | the definition at exactly this node runs on to the line before the next definition: a label and the code under it, a lemma and its proof |
| `@skip` | the definition at exactly this node is not one (a forward declaration); a mention at this node is not one either (a call of the core library's `map`) |
| `@alias` | another name for the definition around this node |
| `@ref.TYPE` | a mention; the node's text is the name |
| `@ref.TYPE.member` | the same, written after a dot (`x.name`): the `m` flag above |
| `@object` | in a pattern with a `@ref`: what the name is written after (`x` of `x.name`, `M` of `M.name`) |
| `@qualified` | the import on this node's lines gives its names only through its alias |
| `@scan.TYPE` | unparsed text (a C macro body): every identifier in it is a mention |
| `@import.path` | an import target; quotes are stripped |
| `@import.text` | the same, for text that becomes part of the file (`#include`): the `t` flag |
| `@import.module` | the same, with dots turned into slashes |
| `@import.alias` | in a pattern with one of those: the name the import is given in this file |
| `@export.path`, `@export.module` | an import that is passed on to whoever imports this file |
| `@export.name` | the module, or the alias of one, that this file passes on. If it is the one the file says it is (`@module.name`), all it defines is seen from other files |
| `@doc` | a comment; one directly above a definition becomes part of it |
| `@paint.CLASS` | how to colour this node: `comment`, `string`, `number`, `keyword`, `type` |
| `@local` | a name bound here (a parameter, a local variable): mentions of it inside the enclosing `@scope`, or else the enclosing definition, are dropped |
| `@scope` | where such names end |
| `@_anything` | only for predicates |

The predicates `#eq?`, `#any-of?`, `#match?` and their `#not-` forms work.
When several patterns capture the same node, the one written first wins,
so put the specific patterns above the general ones.

Grammars change between versions: a node is renamed, a field appears. A
pattern the loaded grammar does not know is left out and the rest still
work, so one query file can serve several versions of a grammar by
carrying both spellings. `LOPAN_DEBUG=1` lists the patterns that were
skipped.

A `@name` loses a colon at its end (a label is named without it). A
pattern that is only a string, like `"if" @paint.keyword`, is a pattern of
its own, so a keyword one grammar version lacks costs only itself.

### Adding a language

1. Get its grammar as `LANG.so` (in this repository: add the name to
   `languages` in `flake.nix`; nixpkgs has a few hundred).
2. Write `lang/LANG.scm`. Start from the closest existing one; `lopan-ts
   LANG --tree FILE` shows the node names to match.
3. Add its extensions to `lang/frontends`, with the words that fit how the
   language finds names: nothing when using a thing means importing its
   file (Python, Lua), `reach=directory` when a directory is a package
   (Java, OCaml), `reach=project` when names are global or the frontend
   cannot follow the imports (C, Go, Rust).
4. `echo some/file | lopan-ts LANG` shows what it finds.
5. Add the language to `code/tests/matching.sh`: the same small project every
   language has (an import, a name local to a function, a parameter, a
   private definition, a name defined twice) and the same checks. A check
   that fails says which rule the language still needs.

### Grain

`--grain block` adds, inside each definition, the syntax nodes that own
whole lines and span more than one: an `if` with its body, a loop, a
`where` binding, a `case` alternative. They are nodes like any other, named by their syntax kind, and
flagged `s` so their parent keeps source order on the map.

Finer than a line is not offered: the map is laid out in whole lines. The
position of every mention is in the index (`r` records), which is what
navigation needs from the identifier level.
