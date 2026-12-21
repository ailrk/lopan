# site/

lopan's home page: one static HTML page, a stylesheet and screenshots. No
build step; the only script makes a screenshot open full size when clicked.

```sh
just site          # dist/site: this page, with the web app (web/) built and put under app/
just serve-site    # http://localhost:8001
just all           # everything, the site included
nix build .#site   # the same site, as GitHub Pages publishes it
```

The "Try it in your browser" button links to `app/`, where the web app is.
On every push to master, `.github/workflows/pages.yml` builds `.#site` and
publishes it on GitHub Pages. In the repository's settings, under Pages, the
source has to be "GitHub Actions".

The screenshots in `img/` are of gyt (`~/repo/gyt`), taken
with the app's script mode at 1400x860, for example:

```sh
dist/lopan ~/repo/gyt --size 1400x860 \
  --script "wait 5; goto src/base/base_arena.c#ScratchGet; shot focus.png"
magick focus.png -quality 88 site/img/focus.webp
```

`uses.webp` is the same selection after two presses of `j`, with the
pointer on the marked name: `type j; type j; move 712 430; shot uses.png`.
The `wait 5` lets the note about missing grammars fade first.
