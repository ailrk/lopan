# lopan in WebAssembly

The same program, compiled to WebAssembly. Nothing outside this directory
changes for it: the sources compile as they are, and four files here
replace what a web page doesn't have.

| file | what it replaces |
|---|---|
| `os_wasm.c` | `os_posix.c`: no processes, so running `lopan-ts` calls it in-process (stdin and stdout are files for the call); anything else, git included, is "not found" |
| `arena_wasm.c` | the arenas reserve far more address space than a page has: each is cut to a size a page can afford |
| lopan-code's `wasm/ts_wasm.c` | `lopan-ts` as a function; it opens its grammars with `dlopen` as on a desktop |
| `app_wasm.c` | the window: yields to the browser after each frame, and has no folder dialog; the page talks to it through the inbox (`Module.lopanTell`) and hears of the selection (`lopan-select`) and of every place on the map (`lopan-places`), see its head |

```sh
nix shell nixpkgs#emscripten -c wasm/build.sh [DIR]   # a page that opens DIR -> dist/wasm/index.*
nix shell nixpkgs#emscripten -c wasm/build.sh --bare  # the module alone -> dist/wasm/lopan.*
cd dist/wasm && python3 -m http.server                  # open http://localhost:8000 (?log shows what it says)
```

`--bare` is for a page that supplies the files itself: it fills
`/work/NAME` in the module's file system and calls `main` with that
directory. That's what the web app in `../web/` does (`just web`).

Each grammar is a module of its own, `grammars/NAME.so` (an Emscripten
side module), not linked in: the page looks at the project's files, fetches
the grammars of the languages it has (lopan-code's `lang/frontends` says which), and
lopan-ts opens `/lang/NAME.so` with `dlopen`, as on a desktop. The module
itself is about 2.4 MB (600 KB compressed); a grammar is from 25 KB to a
few MB (5 to 500 KB compressed), and a project fetches only its own.
`$WASM_GRAMMARS` chooses which are built (default: all the desktop's).
`wasm/imports.py` lists what the grammars take from the module (`malloc`,
`iswspace`, ...), which the module then keeps and exports.

## Status

The page opens one project chosen at build time (with `--bare`: whatever
the page passes in). The window fills the page and resizes with it.

Working: the map, layout, selection and its lines, search, the menu, the
minimap, settings, pins, history, and the layers that need only the
code (`level`, `steps`, `cycle`). Checked on gyt and on linux/net (1,900
files, 63,000 places).

Missing:

- git, so no churn, age, owner, coupling, changed-together or uncommitted markers;
- keeping settings and pins between visits (they live in memory);
- edits only change the in-memory copy; "open in editor" does nothing.
