# How lopan works

1. Frontends, a plugin for each language, read the files and report definitions, mentions and imports.
2. From these lopan makes the index: one tree of nodes, with typed edges between them ([format.md](format.md)).
3. If you want labels, a labeller writes a sentence for each file and directory.
4. The layout gives every node a box, inside its parent's.
5. The window draws the map, or lopan writes it as an HTML page.

- **The index** is a small text format. A node is a directory, a file, a
  definition, or the text between definitions. Its id is built from names,
  and its hash changes only when its content does. Edges (`call`, `use`,
  `import`, and `cochange` from git history, which the layer `coupling` draws) connect the smallest nodes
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
  ([docs/labels.md](labels.md)). The built-in one uses each file's
  opening comment; `tools/label-claude.sh` asks an LLM.
- **Groups** split a long file or a flat directory into parts.
  `lopan group DIR` finds them from the edges between children: things
  that call and use each other end up in the same box. Groups are
  attributes in the same format, so other tools can write them too.

## What an interface shows

`--grain interface` cuts each function where its body opens: the doc comment
and the signature stay (no `{`, `=`, `:=`, `do` or trailing `:`), and a line
says how much is left out. A type given apart from its equations, as in
Haskell or Agda, is the signature. Private is what the language says is:
`static`, unexported, `_name`, `defp`. Each group is in source order. Types
stay whole, and the code between definitions is hidden.

## Its stages

Each stage can be run on its own, and any of them replaced:

```sh
dist/lopan scan ~/repo/some-project > map.idx
dist/lopan layout map.idx > map.lay
dist/lopan html --root ~/repo/some-project map.idx map.lay > map.html
```

## Code

```
src/         all of lopan's C, one folder; the prefix says the part:
  base_*       types, SHA-256 (from gyt), sorting, and what strings have
               beyond cbelt's (arenas and strings are in third_party/cbelt)
  os_*         everything that talks to the operating system: os_posix.c
               (Linux, macOS), os_windows.c, and os_shared.c for both
  lopan_*      the core: index, project, layout, labels, the HTML page.
               libc only. lopan.h gives an overview
  project_*    the parts lopan_project.c includes: frontends, git, the
               index, a project on another machine (remote)
  gfx*         what the view needs from a screen (gfx.h), with SDL3 behind it
  view*        the map on screen: camera, drawing, selection, search. No SDL.
               view.c is the module; view_*.c are its parts (map, layers,
               panels, lists, menu, editing, and the editor: the window
               that reads and changes what is selected), included by it
  app_*        the window: lopan-app
  main.c       the `lopan` command
plugins/ts/  lopan-ts, the tree-sitter frontend
lang/        per-language query files, the frontend table, translations
third_party/ cbelt (arenas and strings), stb_truetype.h (glyph rendering)
tools/       label-claude.sh, a labeller; embed.c turns viewer.html into a C array at build time;
             grammars.sh builds the grammars from source (lang/grammars) without nix
tests/       run.sh: end-to-end tests on small generated projects; unit.c: unit tests
tests/mac/   what Linux can find of macOS. build.sh compiles and links everything for it (just mac-check);
             disk.sh COMMAND runs a command on a disk like a Mac's, where `A` and `a` are one file and a
             name that isn't UTF-8 is refused: `just test` runs the tests there the second time.
             like.c is preloaded into lopan: a file watch that tells late, a folder of another group
agents/      lopan-agent: MCP tools and hooks for coding agents (optional; docs/agents.md)
wasm/        lopan compiled to WebAssembly: the same sources, plus what a browser lacks
web/         the web app: paste a repository, lopan (from wasm/) draws its map
```

The window doesn't read a project itself. For a folder of this machine it
starts the `lopan` beside it as `lopan serve` and asks it what it would ask
of one on another machine ([remote.md](remote.md)), so there is one way to a
project. In a browser, which starts no program, the same questions are
answered in the same program, by a call (Proj_OpenHere); the commands and
lopan-agent do that, too. `tests/both-ways.sh` holds all the ways against
each other, and `LOPAN_ASKS` picks one by hand (open_folder in app_work.c).

Three programs come out of the build. `lopan` needs only libc. `lopan-ts`
needs tree-sitter and the grammars. `lopan-app` needs SDL3 and two fonts
(`$LOPAN_FONT_SANS`, `$LOPAN_FONT_MONO`, else `fonts/` next to lopan,
else whatever fontconfig finds, else the system's own).
