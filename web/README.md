# lopan in a browser

The same program, packaged for the web. Nothing outside this directory is
changed for it: the sources are compiled as they are, and four files here
stand in for what a page does not have.

| file | what it stands in for |
|---|---|
| `os_web.c` | `os_linux.c`: no processes, so running `lopan-ts` calls it in-process (stdin and stdout are files for the call); anything else, git included, is "not found" |
| `arena_web.c` | the arenas reserve far more address space than a page has: each is cut to a size a page can afford |
| `ts_web.c` | `lopan-ts` as a function, with its grammars linked in instead of loaded with `dlopen` |
| `app_web.c` | the window: gives the page its turn after each frame, and has no folder dialog |

```sh
nix shell nixpkgs#emscripten -c web/build.sh [DIR]   # -> dist/web/, DIR is the project the page shows
cd dist/web && python3 -m http.server                  # open http://localhost:8000 (?log shows what it says)
```

## What it is so far

A first try. The page opens one project bundled into it at build time,
and reads C only.

Works: the map, layout, selection and its lines, search, the menu, the
small map, settings, pins, history, and the layers that need only the
code (`level`, `steps`, `cycle`). Checked on gyt and on linux/net (1,900
files, 63,000 places).

Not there:

- other languages (each grammar needs adding to `ts_web.c` and the build);
- git, so no churn, age, owner, coupling, changed together, not committed;
- choosing a project in the page (from GitHub, or a dropped folder);
- keeping settings and pins between visits (they live in memory);
- editing writes to the in-memory copy only; "open in the editor" does nothing.
