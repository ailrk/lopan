# lopan

A map of a code base. One page you pan and zoom like a street map: the
whole project from far away, directories and files as you approach,
functions, then the code itself.

It is written in C (C11, written as C99), with no dependencies beyond libc.

## Try it

```sh
nix develop            # or: direnv allow
just build             # -> dist/lopan
just test

dist/lopan map ~/repo/some-project -o map.html
xdg-open map.html
```

On the page: drag to pan, wheel to zoom, `/` to search. Click a place to
see what it depends on (orange) and what uses it (blue); far-away ends are
drawn as one line to their region. Double-click to go to a place, `0` for
the whole map. The address bar names the selected place, so a link to
`map.html#src/main.c#main` opens there.

## How it works

```
scan  ->  (label)  ->  layout  ->  html
```

Every stage reads and writes one small text format
([docs/format.md](docs/format.md)): a tree of nodes, typed edges between
nodes, and what later stages add to them.

- **scan** reads a project. Any project gives directories, files, a hash per
  node and, from git, which files change together. C files also give their
  functions, types, tables and macros, and the calls, uses and includes
  between them (matched by name, not by a compiler: see the limits in
  `src/lopan/lopan_c.c`).
- **layout** gives every node a box. A piece of code is as big as its text.
  A container is laid out from its children only: the one the others depend
  on most goes in the middle, the rest are placed around it next to what
  they are connected to. Edges between functions count between their files
  and between their directories, so every level is laid out the same way.
- **html** writes the page: boxes, edges and source text in one file.
- **label** is done outside: `lopan jobs` lists the files and directories
  that have no label for their current content, and `tools/label.sh` asks
  an LLM for them. Labels are keyed by content hash, so after a change only
  what changed is asked again.

`lopan map` runs scan, layout and html in one go. The stages can be run one
at a time, and any of them replaced:

```sh
dist/lopan scan ~/repo/gyt > gyt.idx
tools/label.sh dist/lopan gyt.idx gyt.labels          # optional; uses the `claude` command
dist/lopan layout gyt.idx > gyt.lay
dist/lopan html --root ~/repo/gyt gyt.idx gyt.lay gyt.labels > gyt.html
```

A frontend for another language is any program that prints `n` and `e`
records for its files.

## Code

```
src/base/    types, arenas, strings, SHA-256 (from gyt)
src/os/      everything that touches the operating system
src/lopan/   the index, the frontends, layout, the page; lopan.h has the map
src/main.c   commands
tools/       label.sh; embed.c turns viewer.html into a C array at build time
tests/       run.sh: end to end, on a small project it writes
```

## Not there yet

- The layout is computed from scratch each time. It is deterministic, and a
  change inside one container moves nothing in other containers, but a
  container that grows pushes its neighbours. Keeping the previous layout
  and moving as little as possible is the next step for a map you can
  remember.
- A node that is renamed or moved gets a new id, and loses its label.
- The LLM only names regions; it does not yet split a flat directory or a
  long file into groups.
- Only C has a language frontend, and it works from names.
- The page is a canvas in a browser, not a native viewer.
