# lopan in WebAssembly

The same program, compiled to WebAssembly. Nothing outside this directory
changes for it: the sources compile as they are, and four files here
replace what a web page doesn't have.

| file | what it replaces |
|---|---|
| `os_wasm.c` | `os_linux.c`: no processes, so running `lopan-ts` calls it in-process (stdin and stdout are files for the call); anything else, git included, is "not found" |
| `arena_wasm.c` | the arenas reserve far more address space than a page has: each is cut to a size a page can afford |
| `ts_wasm.c` | `lopan-ts` as a function, with its grammars linked in instead of loaded with `dlopen` |
| `app_wasm.c` | the window: yields to the browser after each frame, and has no folder dialog |

```sh
nix shell nixpkgs#emscripten -c wasm/build.sh [DIR]   # a page that opens DIR -> dist/wasm/index.*
nix shell nixpkgs#emscripten -c wasm/build.sh --bare  # the module alone -> dist/wasm/lopan.*
cd dist/wasm && python3 -m http.server                  # open http://localhost:8000 (?log shows what it says)
```

`--bare` is for a page that supplies the files itself: it fills
`/work/NAME` in the module's file system and calls `main` with that
directory. That's what the web app in `../web/` does (`just web`). `$WASM_GRAMMARS` chooses the languages
(default: c cpp javascript typescript tsx python go rust java haskell ruby
lua bash; about 15 MB of wasm, less than a third of that compressed).

## Status

The page opens one project chosen at build time (with `--bare`: whatever
the page passes in). The window fills the page and resizes with it.

Working: the map, layout, selection and its lines, search, the menu, the
minimap, settings, pins, history, and the layers that need only the
code (`level`, `steps`, `cycle`). Checked on gyt and on linux/net (1,900
files, 63,000 places).

Missing:

- languages beyond the thirteen above (a word in `$WASM_GRAMMARS` each);
- git, so no churn, age, owner, coupling, changed-together or uncommitted markers;
- keeping settings and pins between visits (they live in memory);
- edits only change the in-memory copy; "open in editor" does nothing.
