# lopan in WebAssembly

The same program, compiled to WebAssembly. Nothing outside this directory is
changed for it: the sources are compiled as they are, and four files here
stand in for what a page does not have.

| file | what it stands in for |
|---|---|
| `os_wasm.c` | `os_linux.c`: no processes, so running `lopan-ts` calls it in-process (stdin and stdout are files for the call); anything else, git included, is "not found" |
| `arena_wasm.c` | the arenas reserve far more address space than a page has: each is cut to a size a page can afford |
| `ts_wasm.c` | `lopan-ts` as a function, with its grammars linked in instead of loaded with `dlopen` |
| `app_wasm.c` | the window: gives the page its turn after each frame, and has no folder dialog |

```sh
nix shell nixpkgs#emscripten -c wasm/build.sh [DIR]   # a page that opens DIR -> dist/wasm/index.*
nix shell nixpkgs#emscripten -c wasm/build.sh --bare  # the module alone -> dist/wasm/lopan.*
cd dist/wasm && python3 -m http.server                  # open http://localhost:8000 (?log shows what it says)
```

`--bare` is for a page that brings the files itself: it fills `/work/NAME`
in the module's file system and calls `main` with that directory. That is
what the site in `../web/` does (`just web`). `$WASM_GRAMMARS` chooses the languages
(default: c cpp javascript typescript tsx python go rust java haskell ruby
lua bash; about 15 MB of wasm, less than a third of that compressed).

## What it is so far

The page opens one project given at build time (`--bare`: whatever the
page hands it). The window fills the page and follows it when resized.

Works: the map, layout, selection and its lines, search, the menu, the
small map, settings, pins, history, and the layers that need only the
code (`level`, `steps`, `cycle`). Checked on gyt and on linux/net (1,900
files, 63,000 places).

Not there:

- languages beyond the thirteen above (a word in `$WASM_GRAMMARS` each);
- git, so no churn, age, owner, coupling, changed together, not committed;
- keeping settings and pins between visits (they live in memory);
- editing writes to the in-memory copy only; "open in the editor" does nothing.
