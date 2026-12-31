# lopan

<img src="docs/img/logo.png" align="left" width="64" height="64" alt="lopan's logo: a luopan, the Chinese compass, with a spoon for a needle">A map you can pan and zoom.

A program tells lopan what there is, and lopan draws it: boxes that hold
boxes, and lines between what depends on what.

Source code comes with it. Point lopan at a project and you see the whole of
it; as you zoom in, directories open into files, files into functions, and
functions into their code.

| the whole project | one function selected |
|---|---|
| ![a project from far away](web/img/overview.webp) | ![a function and its connections](web/img/focus.webp) |

Everything else it shows is listed on [its web page](https://ailrk.github.io/lopan/#supports).

## What you can do with a map

Click something and lines show what it depends on and what depends on it.
Blue lines end at the exact line that uses the selection, and `j` and `k`
step through every use. Hover a name to see its definition:

![use 2 of 161: the line that calls ScratchGet, marked, with its definition on a card](web/img/uses.webp)

What is new or changed lights up where it is. In code, what you haven't
committed shows as a diff:

![Pack_Stats with uncommitted changes in green, and a card with the old lines in red against the new in green](web/img/diff.webp)

Select two places and press `w` to see how one reaches the other:

![the path from Cmd_Pull to Pack_Put, each step numbered and named](web/img/way.webp)

`/` searches, `o` opens what more there is to read of a box in an editor beside the map,
[layers](#layers) colour it, a [coding agent](docs/agents.md) can ask it and
talk on it, and over ssh it shows [another machine](#projects-on-another-machine).

## Install

Download the archive for your system from the
[newest release](https://github.com/ailrk/lopan/releases/latest), unpack
it, and run `lopan` from the folder. The folder holds the programs, and
`lang/` with the grammars and translations. Keep them together: `lopan` needs
the ones beside it. To run `lopan` from anywhere, link it into your `PATH`, and
`lopan-agent` too if you work with a coding agent. On Linux the window uses
your system's fonts, found with fontconfig; a desktop system has both.

This page describes the newest source. What isn't in the download yet
stands in [CHANGELOG.md](CHANGELOG.md), under "Unreleased".

| system | archive | notes |
| --- | --- | --- |
| Linux x86_64 | `lopan-VERSION-linux-x86_64.tar.gz` | glibc 2.35 or later (Ubuntu 22.04, Debian 12, Fedora 36 and since); X11 or Wayland |
| macOS, Apple silicon | `lopan-VERSION-macos-arm64.tar.gz` | not signed: see below |
| Windows x86_64 | `lopan-VERSION-windows-x86_64.zip` | double-click `lopan-app.exe`, or run `lopan.exe` in a terminal |

```sh
tar xzf lopan-*-linux-x86_64.tar.gz
mkdir -p ~/.local/bin
ln -s "$PWD"/lopan-*-linux-x86_64/lopan ~/.local/bin/lopan
ln -s "$PWD"/lopan-*-linux-x86_64/lopan-agent ~/.local/bin/lopan-agent
lopan ~/repo/some-project
```

If your shell doesn't find `lopan`, `~/.local/bin` isn't in your `PATH`.

macOS stops programs that aren't signed. Clear the mark on the folder
once, then it runs as usual:

```sh
xattr -dr com.apple.quarantine lopan-*-macos-arm64
```

`SHA256SUMS` on the release page lists each archive's checksum. For
projects on another machine, the lopan there has to speak the same
protocol as this one: `lopan --version` says which. Two that don't match
refuse to talk, and say so.

## Using lopan

| | |
|---|---|
| drag, wheel | pan, zoom |
| click | select, and show what it depends on (orange) and what uses it (blue) |
| click a line | go to its other end. Each step stays on the map, as a trail |
| `Backspace` | a step back on the trail |
| double-click | zoom to it |
| right click | menu |
| `/` | search |
| `j` `k` | next and previous use of the selection |
| `a` | follow the lines all the way |
| `L` | every link of the map at once |
| Shift+click, then `w` | the path between two places |
| `0` | the whole map |
| `[` `]` | back and forward through the places you looked at |
| `c` | next changed place |
| `i` | write to a Claude Code session ([docs/agents.md](docs/agents.md#writing-to-a-session-from-the-map)) |
| `f` | follow changes as files are saved |
| `Space` | pause |
| `g` | detail level: files, interfaces, definitions or blocks |
| `e` | open in your editor |
| `o` | read more about a box, on a map that another program draws |
| `m`, then drag | move code or files |
| `r` `n` `Delete` | rename, new file, remove |
| `u` | undo |
| `,` | settings |
| `?` | all shortcuts |
| `Ctrl+Q` | quit |

[docs/keys.md](docs/keys.md) has the rest: the mouse, touch screens, pins, history
and the panels.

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
When nothing changes, it uses no CPU.

`e` runs `$LOPAN_EDITOR`, a command containing `{file}` and `{line}`
(`code -g {file}:{line}`, `kitty nvim +{line} {file}`). Without it, lopan
tries `$TERMINAL -e $EDITOR`, then the system's opener (`xdg-open`,
`open` on macOS, Explorer on Windows).

Moving, renaming and removing change the files on disk through a small set
of operations that any program can send ([docs/edit.md](docs/edit.md)).
Every operation can be undone exactly. When a file or directory moves, the
imports that point to it are updated: `#include "../base/x.h"`,
`import './lib/util'` and `import App.Types` are rewritten wherever they
appear, and a Haskell module gets its new name. Types aren't known: renaming
a method may take along a call of another type's method with the same name,
so build afterwards.

### Detail levels

Press `g` to choose how fine the map is, or start with `--grain`. The one you
pick with `g` is the one the project opens at the next time:

- `file`: each file is one box with its whole text, and lines run between
  files. A long file is set in columns; the arrow at the end of a column
  takes you to the top of the next.
- `interface`: each function as its doc comment and signature, without the
  body. In each file, what other files can use comes first, marked with a
  blue bar; private functions follow, faded. Types are shown whole. It is
  a quick way to read a project's interfaces.
- `def`: functions, types and other definitions. This is the default.
- `block`: the blocks inside each definition too: an `if`, a loop, a
  `where` binding.

![gfx.c as interfaces: public functions with a bar, private ones pale, each with its doc comment and signature](web/img/interface.webp)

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

![level: foundations in blue, entry points in red](web/img/level.webp)

### The ring

The first button by the minimap shows the same map as a ring: directories
innermost, their files around them, and outside, as bars, what is in each
file. Every link crosses the middle, and what you select has its links in
colour. It shows no code, only what holds what: a whole project at one look.
Double-click something to go to it on the map; `[` goes back to the ring.

### 3D view

The cube button by the minimap tilts the map. Each place that
isn't opened stands up as a block, as tall as the active layer says: with
`level` on, entry points are tall and foundations low; with `churn`, the
files that change most. Open a file and its definitions stand up too.

It is for looking over a project. Zoom in far enough to read code and the
map lies flat again; zoom out and it tilts back.

![the 3D view: blocks as tall as their level; view.c opened, its definitions at their own heights, and its lines arching to what it uses](web/img/3d.webp)

### Several maps in one window

`Ctrl+T` opens one more map, in a tab of its own: another project, a program's heap, a cluster. Each keeps its place, its
search, its editor and its history. The chat and the settings belong to the window. A map you don't see goes on as if you did: its program
runs, changes come in, agents are answered. `Ctrl+Tab` goes to the next, `Ctrl+W` closes one.

Two can be seen side by side: drag a tab down over the map and let go of it on the left or the right half, or right-click it. A green line
shows which of the two your keys go to; a click on the other changes that. The chat stands on the left one and is about the one you work on.

What you choose on one of the two is lit on the other, in violet, if both know what it is: choose a function in the code, and the heap of the
running program shows what it allocated; choose a block there, and the code shows the line it came from. What is there only by way of
something nearer is paler. For a map behind, a box's menu has "Show in ...". The two programs don't know of each other: each says which
file and lines its boxes stand for ([docs/remote.md](docs/remote.md)). The setting `links` turns it off.

A program built somewhere else, as a package or by a CI, knows its files by other paths. lopan finds out which folder there is the one here if
enough files fit; else it asks at the foot of the map, and a click says yes. It remembers that for this program and this folder.

### Projects on another machine

`lopan NAME:path` opens a project that lives elsewhere: over ssh or tssh,
in a container, in WSL. lopan runs there too (`lopan serve`) and does the
work next to the files; the window here asks for the map and the files
you open, and sends your edits. If you copy lopan there by hand, copy its
whole folder: what reads the code, and what speaks with coding agents,
lies beside it. Each remote is a name in
the settings file:

```
remote.box         ssh me@box
remote.box.lopan   /home/me/.nix-profile/bin/lopan   # where lopan is there
remote.dev         docker exec -i devbox
```

Coding agents that run on that machine stand in the window, too, and you can
write to them ([docs/agents.md](docs/agents.md#writing-to-a-session-from-the-map)).

A name with no settings is an ssh host, as with scp.

### Maps that other programs draw

Any program that speaks lopan's protocol can put its own map in the window,
under its own name:

```sh
lopan PLACE --with PROGRAM               # PROGRAM shows PLACE
lopan PLACE --with PROGRAM -- ARG...     # with arguments of its own
lopan sources                            # the programs you have used, and whether each fits this lopan
```

If the two don't speak the same protocol, lopan says so and opens nothing.
[docs/remote.md](docs/remote.md) describes how to write such a program.

Select a box on such a map and press `o` to read what the program has to say
about it. That opens in an editor beside the map: a tab for each topic (a
log, its events), a search (`/`), and a panel with more about the line you
are on. Where the program allows it, `e` changes a value and `u` undoes it.

![a map of a program's memory; in the editor beside it, the bytes of the selected box, coloured by the fields they belong to, and below them the fields with their values](web/img/editor.webp)

### Messages from other programs

Any program can post a message to whoever has the map open:
`lopan tell DIR --from tests "3 failed" --at src/pack.c:120`. In follow
mode, messages show up in the timeline of changes like a chat, with a
little markdown (bold, code, lists). A message about a place takes you
there when clicked, and `--focus` asks the map to jump there (a setting
controls whether agents may move your map). This is how a coding agent can
narrate its work.

`lopan-agent`, beside `lopan` in the folder, brings these messages to the window. With it, an agent such as Claude Code
or GitHub Copilot can also query the map over MCP ("what calls this?",
"where is that defined?"). Hooks put your prompts and its replies in the
timeline, with one quiet line of what it is reading, searching and running
in between; a click opens it step by step, each step a click from its place. While the map is open, the agent is
asked to say what it found or changed, and to point at code on your map
when it explains it. See [docs/agents.md](docs/agents.md) and
[docs/inbox.md](docs/inbox.md).

### Programming languages

lopan reads these through tree-sitter: C, C++, JavaScript, TypeScript,
Haskell, Python, Go, Java, Kotlin, Scala, C#, Swift, Rust, Zig, Ruby, PHP,
Lua, Elixir, shell, Nix, OCaml, Standard ML, Scheme and Racket, Common Lisp,
Clojure, Lean, Rocq (Coq), Agda, WebAssembly text (`.wat`, `.wast`), and
assembly (NASM and GNU syntax). Files in other
languages still appear on the map, as plain text.

Supporting a language takes a grammar and one query file of 40 to 100
lines. That part of lopan is [lopan-code]; its docs/frontends.md explains how to add one, or
how to write a frontend that doesn't use tree-sitter at all. Quality
depends on that query file: C, JavaScript, TypeScript and Haskell have
been used on real projects; the rest have only been tried on small
examples.

### Interface languages

The window is available in English, 简体中文, Español, Français, 日本語
and Deutsch. Pick one with the `language` setting (`,`), or leave it empty
to follow the system (or the browser, on the web). Chinese, Japanese and
Korean text uses a system font natively, and the web page downloads one
when needed. Each language is a single text file;
[lang/i18n/README.md](lang/i18n/README.md) explains how to add one.

### What is saved, and where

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

## Build from source

```sh
nix develop            # needs flakes turned on; or: direnv allow
just build             # -> dist/lopan, dist/lopan-app, dist/lopan-agent, dist/lopan-code, dist/lopan-ts
just test
just all               # everything: the programs and the web app
nix flake check        # the tests, as CI runs them; `nix build` runs none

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
just build             # grammars are fetched and built from source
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

## More

- [docs/keys.md](docs/keys.md): every key and what the mouse does
- [docs/agents.md](docs/agents.md): coding agents and the map
- [docs/internals.md](docs/internals.md): how lopan works, its stages and its code
- docs/frontends.md in [lopan-code]: adding a programming language
- [docs/remote.md](docs/remote.md): writing a program that draws its own map

[lopan-code]: https://github.com/ailrk/lopan-code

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
- With the same project open in two windows, both keep their pins, but not the
  boxes you moved by hand: the window that saves last replaces what the other
  moved.
- Hebrew and Arabic are drawn from left to right, so they read backwards, and
  Arabic letters aren't joined.
