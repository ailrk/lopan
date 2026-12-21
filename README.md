# lopan

A map of a code base. You pan and zoom it like a street map: the whole
project from far away, directories and files as you approach, functions,
then the code itself. Select a place and the map shows what it depends on
and what depends on it. Change a file and the map changes with it, in
place.

| the whole project | one function selected |
|---|---|
| ![a project from far away](docs/img/overview.png) | ![a function and what it is tied to](docs/img/focus.png) |

Pick two places and `w` shows the way from one to the other: here, how
`main` comes to call `Pack_Stats`, through a table of commands.

![the chain of calls between two functions](docs/img/way.png)

## Try it

```sh
nix develop            # or: direnv allow
just build             # -> dist/lopan, dist/lopan-app, dist/lopan-ts
just test

dist/lopan ~/repo/some-project        # the map, in a window
dist/lopan                            # no directory: pick one, or a recent one
dist/lopan export ~/repo/some-project # the map as one page, map.html: a snapshot to
                                      # open in a browser or send to someone
```

In a browser: the same program compiled to WebAssembly, behind a page
where you paste a GitHub repository ([web/](web/README.md)).

```sh
just web && just serve                # http://localhost:8000
nix build .#web                       # the site, ready to publish, in result/
nix run .#serve                       # the same, served
```

### In the window

| | |
|---|---|
| drag, wheel | move, zoom |
| click | select: lines run to what it depends on (warm) and to what uses it (cool) |
| click a line | go to its other end |
| click a blue name in the code | go to its definition |
| double-click | go there |
| `/` | search |
| `Backspace` | back (with Shift: forward) |
| `0` | the whole map |
| `c` | next place that changed: since the map opened, else since the last commit |
| `f` | follow: the map goes to each change as it is written to disk, and a log of the changes runs under the search box (newest last; click one to go there) |
| `e` | open the selected place in your editor |
| `m`, then drag | move a place: a function into another file, a file into another directory. Dropped where it already is, only the map changes |
| Shift+click | pick several places: they move and are removed together |
| `r` · `Delete` · `n` | rename the selection (everywhere it is mentioned) · remove it · new file next to it |
| `u` | undo |
| `a` | all the way: the lines of the selection are followed as far as they go, so you see everything it reaches and everything that reaches it (what a change could break). Again: one step |
| right click | a menu of what can be done there: go, open in the editor, the way from the selection, all it reaches, copy where it is (`file:line`), its name, its text or its id, rename, move, new file, remove. It also shows what the layers say of the place. On the map itself: search, how fine to cut, lay out afresh, export, settings |
| the button on the small map | its size: small, big, put away (remembered) |
| `,` | settings: theme, how fine to cut, the editor, the size of the interface, where the cache and the state are kept |
| `p`, `P` | pin the selection (again: unpin); the list of pins. A pin can carry a note (right click, "Pin it with a note"). Pins show at any zoom and on the small map, and are kept with the project |
| `h` | where you have been: the places looked at, as a list to pick from |
| `[` `]` | back and forward through the places you looked at |
| `w` | with two places picked (click one, Shift+click the other): the way between them, who calls whom from one to the other |
| `g` | how fine to cut the map: definitions, the blocks inside them, or single lines |
| `G` | group: give long files and big flat directories parts, found from what is tied to what (again: take them away) |
| `l` | label files and directories with the labeller |
| `x` | write the map as a page (`map.html` in the project) |
| `t` | light / dark |
| `?` | all keys |

Names that a quarter of the files mention (`u32`, a logging function) are
left out of "depends on" unless you tick *everyday names*: they are true
of everything and say little about one place.

What differs from the last git commit has a bar down its left side, from
the single function up to whole directories when you are zoomed out, so
you can see where edits landed even if the map was not open for them.

A folder that is not a git repository but holds several is fine: each
inner repository is asked for its own files, history and uncommitted
changes, and a name is matched to the nearest definition, so every
project's lines stay inside it.

The map watches the project. When a file changes on disk, only that file
is read again; what changed glows for a few seconds, and nothing else
moves. Left alone it costs nothing: the system says when a file changes
(inotify on Linux) instead of lopan looking, and nothing is drawn unless
something changed. `e` starts `$LOPAN_EDITOR`, a command with `{file}` and `{line}` in
it (`code -g {file}:{line}`, `kitty nvim +{line} {file}`); without it,
`$TERMINAL -e $EDITOR`, else `xdg-open`.

Moving, renaming and removing change the files on disk, through a small
set of operations anything can send ([docs/edit.md](docs/edit.md)); each
one can be undone exactly. A file or directory that moves takes the
imports that name it along: `#include "../base/x.h"`, `import
'./lib/util'` and `import App.Types` are rewritten wherever they are
written, and a Haskell module is told its new name.

### Messages from other programs

Anything can tell whoever has the map open what it is doing: `lopan tell
DIR --from tests "3 failed" --at src/pack.c:120`. In follow mode the
messages join the timeline of changes, like a chat; a message about a
place goes there on a click, and `--focus` asks the map to show it (the
settings say whether an agent may move the map). That is how an agent
narrates its work. With `lopan-agent` (in `agents/`, optional) an agent
such as Claude Code or GitHub Copilot also asks the map things over MCP
(what calls this, where is that defined), and hooks bring your prompts and
its replies into the timeline; see [docs/agents.md](docs/agents.md) and
[docs/inbox.md](docs/inbox.md).

### Layers

The panel at the top right also lists layers: other things to see on the
same map. Seven come with lopan: `churn` (how often each file changes, as
a tint), `age` (strong where it changed lately), `owner` (who changed it
most, a colour each), `level` (where a file stands between foundations and entry points,
blue to red; `steps` counts it across the whole project), `cycle` (files that use each other in a ring, a
colour for each ring) and
`coupling` (lines between files that change together though nothing in
the code ties them). A layer is a
command that reads the index and prints a value per node or lines
between nodes; one is shown at a time, with a legend of what its
colours mean. A project adds its own (coverage, owners, a profile) with
one line in `.lopan/layers`. See [docs/layers.md](docs/layers.md).

![level: foundations in blue, entry points in red](docs/img/layers.png)

### Languages

Through tree-sitter: C, C++, JavaScript, TypeScript, Haskell, Python, Go,
Java, Kotlin, Scala, C#, Swift, Rust, Zig, Ruby, PHP, Lua, Elixir, shell,
Nix, OCaml, Scheme and Racket, Common Lisp, Clojure, the proof languages
Lean, Rocq (Coq) and Agda, and assembly (NASM and GNU syntax). Files in other
languages are on the map as text.

A language is a grammar and one query file of 40 to 100 lines;
[docs/frontends.md](docs/frontends.md) says how to add one, or how to
write a frontend that is not tree-sitter at all. How well a language is
read depends on that file: the ones for C, JavaScript, TypeScript and
Haskell have been used on real projects, the others on small examples.

`--grain block` cuts finer: the blocks inside each definition (an `if`, a
loop, a `where` binding) become places of their own. `--grain line` goes
down to single statements.

### In your language

The window speaks English, 简体中文, Español, Français, 日本語 and
Deutsch: the `language` setting (the `,` panel), or by itself the
system's (in the web page, the browser's). Chinese, Japanese and Korean
are drawn with a font from the system (natively) or one the page fetches.
A language is one text file; [lang/i18n/README.md](lang/i18n/README.md)
says how to add one.

## How it works

```
files on disk
   |  frontends (plugins, one per language): definitions, mentions, imports
   v
index: one tree of nodes, typed edges between nodes        docs/format.md
   |  labels (optional, a plugin): a sentence per file and directory
   |  layout: a box for every node, children inside their parent
   v
the window  /  a page
```

- **The index** is one small text format. A node is a directory, a file,
  a definition or the text between definitions; its id is made of names,
  and its hash changes only when its content does. Edges (`call`, `use`,
  `import`, `cochange` from git history) join the smallest nodes they are
  known for; the relation between two files or two directories is the sum
  of the edges between what is inside them.
- **The core knows no language.** A frontend reports what it sees in one
  file; the core gives ids and hashes, matches imports to files by path
  and mentions to definitions by name: within one language, and only
  where the file's imports say the name can come from. Edges found this
  way say so (`name` in their last field): no compiler was asked.
- **Layout.** A piece of code is as big as its text. A container is laid
  out from its children only: the one the others depend on most goes in
  the middle, the rest next to what they are connected to. The layout
  before is kept: what was there stays, what grew pushes its neighbours by
  as much, only new things are placed.
- **Labels** are sentences keyed by content hash, so only what changed is
  asked again. `lopan label DIR` runs a labeller, which is any command
  that reads jobs and answers with `l` records
  ([docs/labels.md](docs/labels.md)): the one built in uses each file's
  opening comment, `tools/label-claude.sh` asks an LLM.

- **Groups** give a long file or a flat directory parts. `lopan group DIR`
  finds them from the edges between the children: what calls and uses
  each other ends up in one box. They are attributes in the same format,
  so anything else can write them too.

The layout, the labels and the groups of a project are kept between runs: in
`.lopan/` inside it if you make that directory (commit it, and everyone
sees the same map), else in the user's state directory
(`~/.local/state/lopan/`, or `$XDG_STATE_HOME`).

What can be made again is a cache and goes to the user's cache directory
(`$XDG_CACHE_HOME`, else `~/.cache/lopan/`; `~/Library/Caches` on macOS),
never into the project: what the frontends said about each file, by the
hash of its text, so opening a project again parses only what changed.
Delete it at will.

Both places can be set, with the theme, the editor and a few more, in
the settings (the `,` key in the window; the file is
`~/.config/lopan/settings`, `key value` a line, read by every lopan
program).

The stages can be run one at a time, and any of them replaced:

```sh
dist/lopan scan ~/repo/gyt > gyt.idx
dist/lopan layout gyt.idx > gyt.lay
dist/lopan html --root ~/repo/gyt gyt.idx gyt.lay > gyt.html
```

## Code

```
src/base/    types, arenas, strings, SHA-256 (from gyt)
src/os/      everything that touches the operating system
src/lopan/   the core: index, project, layout, labels, the page. libc only.
             lopan_project.c includes its parts: project_frontends.c,
             project_git.c, project_index.c
             lopan.h has the map of it
src/main.c   the `lopan` command
src/gfx/     what the view needs from a screen (gfx.h), and SDL3 behind it
src/view/    the map on screen: camera, drawing, selection, search. No SDL.
             view.c is the module; view_*.c are its parts (map, layers, panels,
             lists, menu, editing), included by it
src/app/     the window: lopan-app
plugins/ts/  lopan-ts, the tree-sitter frontend
lang/        per language: a query file; and the table of frontends
third_party/ stb_truetype.h (glyphs)
tools/       label-claude.sh, a labeller; embed.c turns viewer.html into a C array at build time
tests/       run.sh: end to end, on small projects it writes; unit.c: the parts alone
agents/      lopan-agent: MCP tools and hooks for coding agents (optional; docs/agents.md)
wasm/        lopan compiled to WebAssembly: the sources as they are, with what a browser lacks
web/         the web site: paste a repository, lopan (from wasm/) draws its map
```

Three programs come out. `lopan` needs only libc. `lopan-ts` needs
tree-sitter and the grammars. `lopan-app` needs SDL3 and two font files
(`$LOPAN_FONT_SANS`, `$LOPAN_FONT_MONO`, else `fonts/` in lopan's
directory, else what fontconfig offers).

## Not there yet

- Edges are matched by name. A local variable that shadows a global one
  in a way the query file does not describe gives a wrong edge; a name
  that reaches a file by a road the frontend does not report (a build
  system's include path, a TypeScript path alias) gives none.
- A definition that is renamed keeps its place when its size did not
  change, and a renamed file keeps its label; anything more than that (a
  function moved and edited at once) is a new node.
- A region that has been edited for a long time grows loose, because
  places are kept and nothing is compacted. `lopan layout --fresh` packs
  again.
- Groups are found from the edges alone and named after one of their
  members. That shows which functions hang together; it does not say what
  the part is for. Writing better `group` attributes (docs/format.md) is
  a job for a labeller.
- Moving a definition moves its text and nothing else: the imports it
  needs in its new file are yours to add.
