# site/

lopan's home page: one static HTML page, a stylesheet and screenshots. No
build step and no JavaScript.

```sh
just site          # dist/site: this page, with the web app (web/) under app/
just serve-site    # http://localhost:8001
```

The "Try it in your browser" button links to `app/`. `just site` copies the
web app there if `just web` has been run; if the app is hosted somewhere
else, change that link in `index.html`.

The screenshots in `img/` are of gyt (`~/repo/gyt`), taken
with the app's script mode at 1400x860, for example:

```sh
dist/lopan ~/repo/gyt --size 1400x860 \
  --script "goto src/base/base_arena.c#ScratchGet; shot focus.png"
magick focus.png -quality 88 site/img/focus.webp
```
