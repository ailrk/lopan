# lopan

<img src="docs/img/initial-3.png" align="left" width="87" height="88" alt="lopan's logo: a bagua plate with a sinan, the spoon-shaped first compass">lopan draws your code base as a map you can pan and zoom. Zoomed out you
see the whole project; as you zoom in, directories open into files, files
into functions, and functions into their code. Click something and lines
show what it depends on and what depends on it. When a file changes on
disk, the map updates in place.

| the whole project | one function selected |
|---|---|
| ![a project from far away](docs/img/overview.png) | ![a function and its connections](docs/img/focus.png) |

Blue lines end at the exact line that uses the selection, and that line
is marked in the code. Press `j` and `k` to step through every use in the
project. Hover a name to see its definition:

![use 2 of 161: the line that calls ScratchGet, marked, with its definition on a card](docs/img/uses.png)

What you haven't committed shows in the code as a diff: new and changed
lines in green, a red line where lines were taken out. Hover the margin
beside them to see the old lines against the new:

![Pack_Stats with uncommitted changes in green, and a card with the old lines in red against the new in green](docs/img/diff.webp)

Select two places and press `w` to see how one reaches the other. Here,
`main` ends up calling `Pack_Stats` through a table of commands:

![the chain of calls between two functions](docs/img/way.png)

## Install

Download the archive for your system from the
[newest release](https://github.com/ailrk/lopan/releases/latest), unpack
it, and run `lopan` from the folder. Everything it needs is in that folder: the
programs, and `lang/` with the grammars and translations. Keep them
together; to run `lopan` from anywhere, link it into your `PATH`.

This page describes the newest source; a release can be a little behind
it. [CHANGELOG.md](CHANGELOG.md) says what each version has.

| system | archive | notes |
| --- | --- | --- |
| Linux x86_64 | `lopan-VERSION-linux-x86_64.tar.gz` | glibc 2.35 or later (Ubuntu 22.04, Debian 12, Fedora 36 and since); X11 or Wayland |
| macOS, Apple silicon | `lopan-VERSION-macos-arm64.tar.gz` | not signed: see below |
| Windows x86_64 | `lopan-VERSION-windows-x86_64.zip` | run `lopan.exe` or `lopan-app.exe` |

```sh
tar xzf lopan-*-linux-x86_64.tar.gz
ln -s "$PWD"/lopan-*-linux-x86_64/lopan ~/.local/bin/lopan
lopan ~/repo/some-project
```

macOS stops programs that aren't signed. Clear the mark on the folder
once, then it runs as usual:

```sh
xattr -dr com.apple.quarantine lopan-*-macos-arm64
```

`SHA256SUMS` on the release page lists each archive's checksum. For
projects on another machine, the lopan there has to speak the same
protocol as this one; the changelog says which versions do. Two that
don't refuse to talk, and say so.

## Build from source

```sh
nix develop            # or: direnv allow
just build             # -> dist/lopan, dist/lopan-app, dist/lopan-ts
just test
just all               # everything: the programs and the web app

dist/lopan ~/repo/some-project        # open the map in a window
dist/lopan                            # no directory: pick one, or a recent one
dist/lopan me@box:/home/me/app        # a project on another machine, through ssh
dist/lopan export ~/repo/some-project # write map.html, a standalone snapshot
                                      # you can open in a browser or send around
```

### macOS and Windows

lopan builds on Linux, macOS and Windows. On macOS, `nix develop` works
as above (Apple silicon). Without nix, on either system:

```sh
# macOS: brew install just sdl3 tree-sitter pkg-config
# Windows: MSYS2, in its CLANG64 shell:
#   pacman -S git just mingw-w64-clang-x86_64-{clang,pkgconf,sdl3,tree-sitter}
just build             # grammars are fetched and built from source (tools/grammars.sh)
dist/lopan ~/repo/some-project
```

The window finds the system's fonts (Arial and Menlo on macOS, Segoe UI
and Consolas on Windows). On Windows, `SDL3.dll` must be next to
`lopan-app.exe` or in `PATH`; MSYS2's shell has it there. Layers that
call git need git in `PATH`. These two builds have not had much use yet:
please report what breaks.

To try the Windows build from Linux, cross-built by nix and run with Wine:

```sh
nix build .#windows                   # result/: the programs, grammars, fonts and DLLs
wine result/lopan-app.exe ~/repo/some-project
```

There is also a browser version: the same program compiled to
WebAssembly, behind a page where you paste a GitHub repository
([web/](web/README.md)).

```sh
just web && just serve                # http://localhost:8000
nix build .#web                       # the site, ready to deploy, in result/
nix run .#serve                       # build and serve it
```

### Projects on another machine

`lopan NAME:path` opens a project that lives elsewhere: over ssh or tssh,
in a container, in WSL. lopan runs there too (`lopan serve`) and does the
work next to the files; the window here asks for the map and the files
you open, and sends your edits. Nothing else is needed there: no port,
no daemon, no mounted file system. Each remote is a name in the settings
file:

```
remote.box         ssh me@box
remote.box.lopan   /home/me/.nix-profile/bin/lopan   # where lopan is there
remote.dev         docker exec -i devbox
```

A name with no settings is an ssh host, as with scp.

The other end doesn't have to be lopan. Any program that speaks the same
protocol can put its own map in the window, named by its own name:

```sh
lopan PLACE --with PROGRAM               # PROGRAM shows PLACE, here
lopan PLACE --with PROGRAM -- ARG...     # with arguments of its own
```

lopan and the program first check that they speak the same protocol, and
say so plainly when they don't. See [docs/remote.md](docs/remote.md).

### In the window

| | |
|---|---|
| drag, wheel | pan, zoom. The middle button pans from anywhere, over panels too, without picking anything |
| drag on code | pans, like anywhere on the map. To pick text out of the code instead (and copy it with `Ctrl+C`, Cmd+C on a Mac), set `left` to `select` in the settings (`,`) |
| the cube button (bottom right) | the map at a slant, in 3D: places stand up as blocks, as tall as the active tint layer says (level, steps, churn, age…), and the selection's lines arch from block to block. Zoomed in to read, the map lies flat again. Remembered |
| click | select: lines go to what it depends on (warm colours) and to what uses it (cool colours). Once you're zoomed in far enough to read code, the exact names are marked too: inside the selection, each name it depends on; in the code that uses it, the line that uses it, which is where the blue line ends. Places off screen get an arrow at the edge of the window, which you can click. The panel lists the lines of code under each place it names; click one to go to it |
| click a line | follow it: the other end is selected, and the step stays on the map, numbered, with the line you took (a trail). A blue one lands on the line that uses what you came from. Keep clicking to trace a long chain; the steps are listed at the top, each a click away |
| Backspace | one step back on the trail. `w` shows all of it, `Esc` ends it |
| `L` | every link of the map at once, faint, under the selection's own; again, only the selection's. Also a row of the lines panel |
| `T` | the trail alone: the other links of the place are hidden. Again, or "only" at the end of the list of steps, brings them back |
| `j` · `k` | the next or previous place in the project that uses the selection, line by line |
| click a blue name in the code | jump to its definition, as a step of the trail |
| hover the bar beside changed lines | what was there in the last commit (red) and what is there now (green). Lines not yet committed are tinted green, with a bar in the margin; a thin red line marks where lines were taken out |
| hover a blue name | a card with its definition, plus the comment above it; every mention of it in view lights up. A faint dotted line under a name means the match is a guess: other definitions share that name |
| double-click | zoom to it |
| `/` | search |
| `Backspace` | back (Shift+Backspace: forward) |
| `0` | zoom out to the whole map |
| `c` | next changed place: since the map opened, or else since the last commit |
| `f` | follow mode: the map jumps to each change as it is saved, and a log of changes runs under the search box (newest at the bottom; click an entry to go there) |
| `Space` | pause: the map stays as it is so you can read it, with no changes, messages or following until you press it again. What came meanwhile arrives then |
| `e` | open the selection in your editor |
| `m`, then drag | move something: a function into another file, a file into another directory. Drop it where it already was and only the map changes |
| Shift+click | select several places; they move and get removed together |
| `r` · `Delete` · `n` | rename the selection (everywhere it is used) · remove it · new file next to it |
| `u` | undo |
| `a` | show everything the selection reaches and everything that reaches it, following lines as far as they go. Useful for asking what a change could break. Press again for direct links only |
| right click | a context menu: go to, open in editor, path from the selection, everything it reaches, copy location (`file:line`), name, text or id, rename, move, new file, remove. It also shows what the active layers say about the place. On empty map: search, detail level, redo the layout, export, settings |
| the button on the minimap | its size: small, big, hidden (remembered) |
| the button in the bottom-right corner, or `\` | hide every panel and show the map alone; again to bring them back (remembered) |
| `,` then `lines` | long lines: shown whole (the default: the box as wide as the longest line, up to 300 columns; longer lines, like minified JSON, wrap at 300), cut at 100 (a `›` at the edge; hover there for the whole line), or wrapped at 100 |
| on a touch screen | drag to pan, and flick to let it glide; pinch to zoom; tap to select; tap with two fingers to zoom out; hold a finger still for the menu |
| the ▾ on the selection's panel | fold its lists down to one line of counts (remembered). When the lists don't fit, the wheel scrolls them, or drag the bar on the right (or click its track to jump). "… N more" unfolds the rest of a list |
| the ▴ on the follow log | fold it up to its title (remembered). While following, the log and the selection's panel keep fixed heights and scroll inside (the wheel, or drag the bar on the right); drag the gap between them to change the split (remembered). A folded one leaves the other the whole height |
| click an agent's grey line in the log | open it: every step it took (reading, searching, running), each a click from its place |
| `,` | settings: theme, detail level, editor, interface scale, where the cache and state live |
| `s`, `p` | pin the selection (again to unpin); list all pins. A pin can carry a note (right click, "Pin with a note"). Pins show at every zoom level and on the minimap, and are saved with the project |
| `h` | history: the places you looked at, as a list |
| `[` `]` | back and forward through history |
| `w` | with two places selected (click one, Shift+click the other): the call path from one to the other |
| `g` | detail level: files (each whole, links between files), interfaces (each function as its doc comment and signature), definitions, or blocks inside them |
| `G` | group: split long files and big flat directories into parts, based on what connects to what (again to remove the groups) |
| `l` | label files and directories with the labeller |
| `x` | write the map as an HTML page (`map.html` in the project) |
| `t` | light / dark |
| `?` | all shortcuts |

Names that a quarter of all files mention (`u32`, a logging function) are
left out of "depends on" unless you tick *common names*. They connect to
everything, so they tell you little about any one place.

Anything that differs from the last git commit gets a bar on its left
edge. The bar shows on the function itself and, when you zoom out, on the
files and directories that contain it, so you can see where edits landed
even if the map wasn't open at the time.

A folder that isn't a git repository but contains several is fine. Each
inner repository is asked for its own files, history and uncommitted
changes, and names are matched to the nearest definition, so lines stay
inside their own project.

The map watches the project. When a file changes, only that file is read
again; the changed parts glow for a few seconds and nothing else moves.
When idle it uses no CPU: the OS reports file changes (inotify on Linux,
FSEvents on macOS, ReadDirectoryChangesW on Windows)
instead of lopan polling, and nothing is redrawn unless something changed.

`e` runs `$LOPAN_EDITOR`, a command containing `{file}` and `{line}`
(`code -g {file}:{line}`, `kitty nvim +{line} {file}`). Without it, lopan
tries `$TERMINAL -e $EDITOR`, then the system's opener (`xdg-open`,
`open` on macOS, Explorer on Windows).

Moving, renaming and removing change the files on disk through a small set
of operations that any program can send ([docs/edit.md](docs/edit.md)).
Every operation can be undone exactly. When a file or directory moves, the
imports that point to it are updated: `#include "../base/x.h"`,
`import './lib/util'` and `import App.Types` are rewritten wherever they
appear, and a Haskell module gets its new name.

### Messages from other programs

Any program can post a message to whoever has the map open:
`lopan tell DIR --from tests "3 failed" --at src/pack.c:120`. In follow
mode, messages show up in the timeline of changes like a chat, with a
little markdown (bold, code, lists). A message about a place takes you
there when clicked, and `--focus` asks the map to jump there (a setting
controls whether agents may move your map). This is how a coding agent can
narrate its work.

With `lopan-agent` (in `agents/`, optional), an agent such as Claude Code
or GitHub Copilot can also query the map over MCP ("what calls this?",
"where is that defined?"). Hooks put your prompts and its replies in the
timeline, with one quiet line of what it is reading, searching and running
in between; a click opens it step by step, each step a click from its place. While the map is open, the agent is
asked to say what it found or changed, and to point at code on your map
when it explains it. See [docs/agents.md](docs/agents.md) and
[docs/inbox.md](docs/inbox.md).

### Layers

The panel at the top right also lists layers: extra information drawn on
the same map. Seven ship with lopan:

- `churn`: how often each file changes, as a tint
- `age`: strongest where something changed recently
- `owner`: who changed each file most, one colour per person
- `level`: where a file sits between foundations (blue) and entry points (red)
- `steps`: the same idea, counted across the whole project
- `cycle`: files that depend on each other in a loop, one colour per loop
- `coupling`: lines between files that change together even though no code connects them

A layer is a command that reads the index and prints a value per node, or
lines between nodes. One is shown at a time, with a legend explaining its
colours. Zoomed in on code, the colour moves to the code's border, so the
code keeps its own background. A project can add its own (coverage, code owners, a profiler
run) with one line in `.lopan/layers`. See [docs/layers.md](docs/layers.md).

![level: foundations in blue, entry points in red](docs/img/layers.png)

### 3D view

The cube button in the bottom-right corner tilts the map. Each place that
isn't opened stands up as a block, as tall as the active layer says: with
`level` on, entry points are tall and foundations low; with `churn`, the
files that change most. The selection's lines arch over the map from the
top of one block to the top of another, and can be hovered and clicked as
usual. Click a block to select it; drag, the middle button and the wheel
work as on the flat map. Open a file and its definitions stand up too, at
their own heights among the ones beside them.

It is for looking over a project. Zoom in far enough to read code and the
map lies flat again; zoom out and it tilts back. The choice is remembered.

![the 3D view: blocks as tall as their level; view.c opened, its definitions at their own heights, and its lines arching to what it uses](docs/img/3d.webp)

### Programming languages

lopan reads these through tree-sitter: C, C++, JavaScript, TypeScript,
Haskell, Python, Go, Java, Kotlin, Scala, C#, Swift, Rust, Zig, Ruby, PHP,
Lua, Elixir, shell, Nix, OCaml, Standard ML, Scheme and Racket, Common Lisp,
Clojure, Lean, Rocq (Coq), Agda, WebAssembly text (`.wat`, `.wast`), and
assembly (NASM and GNU syntax). Files in other
languages still appear on the map, as plain text.

Supporting a language takes a grammar and one query file of 40 to 100
lines. [docs/frontends.md](docs/frontends.md) explains how to add one, or
how to write a frontend that doesn't use tree-sitter at all. Quality
depends on that query file: C, JavaScript, TypeScript and Haskell have
been used on real projects; the rest have only been tried on small
examples.

`--grain block` splits each definition into its blocks (an `if`, a loop,
a `where` binding). `--grain interface` keeps the definitions but shows each function as its
head alone: the doc comment above it and its prototype (the signature,
cut where the body opens: no `{`, `=`, `:=`, `do` or trailing `:`; a type given
apart from its equations, as in Haskell or Agda, is the prototype), then a line
saying how much of the body is left out. In each file, what other files
can use comes first, with a blue bar down its side; then, after a gap,
what is private to it (`static`, unexported, `_name`, `defp`…), pale.
Each group is in source order, in columns like a page. Types stay whole,
and the code between definitions is hidden. It is for reading a project's
interfaces and how they connect, without the bodies.

![gfx.c as interfaces: public functions with a bar, private ones pale, each with its doc comment and signature](docs/img/interface.webp)

`--grain file` goes the other way: each file is one
box with its whole text, and the lines run between files, for browsing a
project file by file. A long file is set in columns; the teal arrow at the
end of a column takes you to the top of the next, and the one at the top
of a column back to the end of the one before.

### Interface languages

The window is available in English, 简体中文, Español, Français, 日本語
and Deutsch. Pick one with the `language` setting (`,`), or leave it empty
to follow the system (or the browser, on the web). Chinese, Japanese and
Korean text uses a system font natively, and the web page downloads one
when needed. Each language is a single text file;
[lang/i18n/README.md](lang/i18n/README.md) explains how to add one.

## How it works

```
files on disk
   |  frontends (plugins, one per language): definitions, mentions, imports
   v
index: one tree of nodes, typed edges between them         docs/format.md
   |  labels (optional, a plugin): one sentence per file and directory
   |  layout: a box for every node, children inside their parent
   v
the window  /  an HTML page
```

- **The index** is a small text format. A node is a directory, a file, a
  definition, or the text between definitions. Its id is built from names,
  and its hash changes only when its content does. Edges (`call`, `use`,
  `import`, and `cochange` from git history) connect the smallest nodes
  they apply to; the relation between two files or directories is the sum
  of the edges between their contents.
- **The core doesn't know any language.** A frontend reports what it finds
  in one file. The core assigns ids and hashes, resolves imports to files
  by path, and matches mentions to definitions by name, within one
  language and only where the file's imports say the name could come
  from. Private definitions stay in their file, names defined inside a
  function stay in it, and included text counts as part of the file that
  includes it. Edges found this way are marked as such (`name` in their
  last field): no compiler was involved. When several definitions share a
  name and the nearest was taken, the mention is marked a guess.
  `tests/matching.sh` holds every language to the same cases: an import,
  a local name, a parameter, a private definition, a name defined twice.
- **Layout.** A piece of code is as big as its text. A container is laid
  out from its children alone: the one the others depend on most goes in
  the middle, the rest next to what they connect to. The previous layout
  is kept: existing boxes stay put, a box that grew pushes its neighbours
  aside by exactly that much, and only new things get placed.
- **Labels** are short sentences stored by content hash, so only changed
  files get relabelled. `lopan label DIR` runs a labeller: any command
  that reads jobs and answers with `l` records
  ([docs/labels.md](docs/labels.md)). The built-in one uses each file's
  opening comment; `tools/label-claude.sh` asks an LLM.
- **Groups** split a long file or a flat directory into parts.
  `lopan group DIR` finds them from the edges between children: things
  that call and use each other end up in the same box. Groups are
  attributes in the same format, so other tools can write them too.

Layouts, labels and groups are saved between runs. If the project has a
`.lopan/` directory they go there (commit it and everyone sees the same
map); otherwise they go in your state directory (`~/.local/state/lopan/`,
or `$XDG_STATE_HOME`).

Anything that can be rebuilt is cache and goes in your cache directory
(`$XDG_CACHE_HOME`, else `~/.cache/lopan/`; `~/Library/Caches` on macOS),
never into the project. That includes what the frontends found in each
file, keyed by the hash of its text, so reopening a project only parses
what changed. It's safe to delete.

Both locations can be changed in the settings, along with the theme, the
editor and a few other things (the `,` key in the window, or
`~/.config/lopan/settings`, one `key value` per line, read by every lopan
program).

Each stage can be run on its own, and any of them replaced:

```sh
dist/lopan scan ~/repo/gyt > gyt.idx
dist/lopan layout gyt.idx > gyt.lay
dist/lopan html --root ~/repo/gyt gyt.idx gyt.lay > gyt.html
```

## Code

```
src/         all of lopan's C, one folder; the prefix says the part:
  base_*       types, arenas, strings, SHA-256 (from gyt), sorting
  os_*         everything that talks to the operating system: os_posix.c
               (Linux, macOS), os_windows.c, and os_shared.c for both
  lopan_*      the core: index, project, layout, labels, the HTML page.
               libc only. lopan.h gives an overview
  project_*    the parts lopan_project.c includes: frontends, git, the
               index, a project on another machine (remote)
  gfx*         what the view needs from a screen (gfx.h), with SDL3 behind it
  view*        the map on screen: camera, drawing, selection, search. No SDL.
               view.c is the module; view_*.c are its parts (map, layers,
               panels, lists, menu, editing), included by it
  app_*        the window: lopan-app
  main.c       the `lopan` command
plugins/ts/  lopan-ts, the tree-sitter frontend
lang/        per-language query files, the frontend table, translations
third_party/ stb_truetype.h (glyph rendering)
tools/       label-claude.sh, a labeller; embed.c turns viewer.html into a C array at build time;
             grammars.sh builds the grammars from source (lang/grammars) without nix
tests/       run.sh: end-to-end tests on small generated projects; unit.c: unit tests
agents/      lopan-agent: MCP tools and hooks for coding agents (optional; docs/agents.md)
wasm/        lopan compiled to WebAssembly: the same sources, plus what a browser lacks
web/         the web app: paste a repository, lopan (from wasm/) draws its map
```

Three programs come out of the build. `lopan` needs only libc. `lopan-ts`
needs tree-sitter and the grammars. `lopan-app` needs SDL3 and two fonts
(`$LOPAN_FONT_SANS`, `$LOPAN_FONT_MONO`, else `fonts/` next to lopan,
else whatever fontconfig finds, else the system's own).

## Known limitations

- Edges are matched by name, not by a compiler. Where several definitions
  share a name, the nearest is taken and marked as a guess (a faint
  dotted line under it). A local variable that shadows a global in a way
  the query file doesn't describe produces a wrong edge. A name that
  reaches a file in a way the frontend doesn't report (a build system's
  include path, a TypeScript path alias) produces no edge at all.
- A renamed definition keeps its place if its size didn't change, and a
  renamed file keeps its label. Anything beyond that (a function moved and
  edited at the same time) counts as a new node.
- An area that has been edited for a long time gets loose, because boxes
  keep their places and nothing is compacted. `lopan layout --fresh`
  packs everything again.
- Groups are found from edges alone and named after one of their members.
  That tells you which functions belong together, not what the group is
  for. Writing better `group` attributes (docs/format.md) is a job for a
  labeller.
- Moving a definition moves its text and nothing else. You have to add the
  imports it needs in its new file yourself.
