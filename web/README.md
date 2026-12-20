# The web site

lopan in the browser. Paste a GitHub repository (or open a folder) and get
its map, drawn by lopan itself: the desktop program compiled to WebAssembly
(`../wasm/`), with the same map, keys, menu, layers, pins and search.

It is a static site: this page fetches the files, writes them into lopan's
in-memory file system and starts lopan on that directory, as the program
would open one on disk. Another project is another page load.

```sh
just web             # lopan for the web, into web/lopan/ (needs emcc: nix develop has it)
just serve           # http://localhost:8000
nix build .#web      # the whole site, ready to publish, in result/
nix run .#serve      # the same, served
```

`src/source.js` (where files come from: GitHub, a folder, a drop) is the
one code-lens has.

## Limits

- Thirteen languages are read: C, C++, JavaScript, TypeScript, Python, Go,
  Rust, Java, Haskell, Ruby, Lua, shell. More is a word in
  `$WASM_GRAMMARS`; each adds to the download.
- No git, so nothing that comes from history (churn, age, owner, coupling).
- Settings and pins last as long as the page.
- Editing changes only the copy in the browser.
