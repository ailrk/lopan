# The web app

lopan in the browser. Paste a GitHub repository (or open a folder) and get
its map, drawn by lopan itself: the desktop program compiled to WebAssembly
(`../wasm/`), with the same map, shortcuts, menu, layers, pins and search.

This page is also lopan's home page: under the box where you start a map,
the docs walk through what lopan does, with screenshots (`img/`, of gyt,
taken with the desktop app's script mode at 1400x860). On every push to
master, `.github/workflows/pages.yml` builds `.#web` and publishes it on
GitHub Pages (the repository's Pages source has to be "GitHub Actions").
`logo.png` is the logo everywhere: here, the README, the desktop icon
(`just icon` makes the window's from it).

It's a static site. The page fetches the files, writes them into lopan's
in-memory file system and starts lopan on that directory, just as the
desktop program opens one on disk. Opening another project reloads the
page.

```sh
just web             # lopan for the web, into web/lopan/ (needs emcc: nix develop has it)
just serve           # http://localhost:8000
nix build .#web      # the whole site, ready to publish, in result/ (what Pages serves)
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
