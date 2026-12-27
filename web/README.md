# The web app

lopan in the browser. Paste a GitHub repository (or open a folder) and get
its map, drawn by lopan itself: the desktop program compiled to WebAssembly
(`../wasm/`), with the same map, shortcuts, menu, layers, pins and search.

This page is also lopan's home page: under the box where you start a map,
the docs walk through what lopan does, with screenshots in `img/`. `web/shots.sh` takes
them all again, light and dark, after a change to how lopan looks. On every push to
master, `.github/workflows/pages.yml` builds `.#web` and publishes it on
GitHub Pages (the repository's Pages source has to be "GitHub Actions").
`logo.png` is lopan's icon, made by `just icon` from its drawing,
`src/icon.png`; `logo-32.png` is a drawing of its own for small places
(the page's foot, a browser's tab).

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

- Each language is downloaded only when a project uses it.
- A map holds 6,000 files, and 40 MB of text. Of more, those without text are left out first; the page
  says how many are missing.
- No git, so nothing based on history (churn, age, owner, coupling).
- Settings and pins are lost when the page closes.
- Edits only change the copy in the browser.
