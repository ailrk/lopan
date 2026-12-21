# The web app

lopan in the browser. Paste a GitHub repository (or open a folder) and get
its map, drawn by lopan itself: the desktop program compiled to WebAssembly
(`../wasm/`), with the same map, shortcuts, menu, layers, pins and search.

It's a static site. The page fetches the files, writes them into lopan's
in-memory file system and starts lopan on that directory, just as the
desktop program opens one on disk. Opening another project reloads the
page.

```sh
just web             # lopan for the web, into web/lopan/ (needs emcc: nix develop has it)
just serve           # http://localhost:8000
nix build .#web      # the whole site, ready to publish, in result/
nix run .#serve      # the same, served
```

`src/source.js` (where files come from: GitHub, a folder, drag and drop)
is shared with code-lens.

## Limits

- Twelve languages: C, C++, JavaScript, TypeScript, Python, Go, Rust,
  Java, Haskell, Ruby, Lua and shell. Adding one is a word in
  `$WASM_GRAMMARS`, but each one makes the download bigger.
- No git, so nothing based on history (churn, age, owner, coupling).
- Settings and pins are lost when the page closes.
- Edits only change the copy in the browser.
