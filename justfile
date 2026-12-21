cc     := env_var_or_default("CC", "clang")
# the version, in one place: VERSION
version := `cat VERSION`
warn   := "-std=c11 -Wall -Wextra -Wshadow -Wno-unused-function -Isrc -Idist -DLOPAN_VERSION=\\\"" + version + "\\\""
srcs   := "src/base/base_arena.c \
           src/base/base_string.c \
           src/base/base_hash.c \
           src/base/base_intern.c \
           src/os/os_linux.c \
           src/lopan/lopan_index.c \
           src/lopan/lopan_project.c \
           src/lopan/lopan_edit.c \
           src/lopan/lopan_group.c \
           src/lopan/lopan_layer.c \
           src/lopan/lopan_settings.c \
           src/lopan/lopan_inbox.c \
           src/lopan/lopan_i18n.c \
           src/lopan/lopan_layout.c \
           src/lopan/lopan_label.c \
           src/lopan/lopan_html.c \
           src/main.c"
libs   := "-lm"
core   := "src/base/base_arena.c \
           src/base/base_string.c \
           src/base/base_hash.c \
           src/base/base_intern.c \
           src/os/os_linux.c \
           src/lopan/lopan_index.c \
           src/lopan/lopan_project.c \
           src/lopan/lopan_edit.c \
           src/lopan/lopan_group.c \
           src/lopan/lopan_layer.c \
           src/lopan/lopan_settings.c \
           src/lopan/lopan_inbox.c \
           src/lopan/lopan_i18n.c \
           src/lopan/lopan_layout.c \
           src/lopan/lopan_label.c \
           src/lopan/lopan_html.c"
gui    := "src/gfx/gfx.c src/gfx/gfx_sdl.c src/view/view.c src/app/app_sdl.c"
ts     := "src/base/base_arena.c src/base/base_string.c src/os/os_linux.c plugins/ts/lopan_ts.c"

# list recipes
default:
    @just --list

# the viewer page, and the window's icon, as C arrays, compiled into the binaries
viewer:
    mkdir -p dist
    {{cc}} -O1 tools/embed.c -o dist/embed
    ./dist/embed src/lopan/viewer.html viewer_html > dist/viewer_html.h
    ./dist/embed src/app/icon.bmp icon_bmp > dist/icon_bmp.h

# the window's icon (src/app/icon.bmp) made again from the logo (site/logo.png, 256x256): after the logo changes.
# Needs magick, which the build doesn't: the bitmap is kept in the repository.
icon:
    magick site/logo.png -filter point -resize 128x128 -define bmp:format=bmp4 BMP:src/app/icon.bmp

# tree-sitter grammars -> dist/lang/*.so. In the dev shell they are in
# $LOPAN_GRAMMARS; outside it nix builds them.
grammars:
    #!/bin/sh
    set -eu
    mkdir -p dist/lang
    g=${LOPAN_GRAMMARS:-}
    [ -n "$g" ] || g=$(nix build .#grammars --no-link --print-out-paths)
    for so in "$g"/*.so; do ln -sf "$so" dist/lang/; done

# the language directory: queries and the frontends table next to the grammars
# (and the fonts of the window, when $LOPAN_FONTS says where DejaVu is)
lang: grammars
    #!/bin/sh
    set -eu
    cp lang/*.scm lang/frontends lang/layers dist/lang/
    mkdir -p dist/lang/i18n && cp lang/i18n/*.txt lang/i18n/order dist/lang/i18n/
    f=${LOPAN_FONTS:-}
    if [ -n "$f" ]; then
        mkdir -p dist/lang/fonts
        ln -sf "$f/DejaVuSans.ttf" dist/lang/fonts/sans.ttf
        ln -sf "$f/DejaVuSans-Bold.ttf" dist/lang/fonts/bold.ttf
        ln -sf "$f/DejaVuSansMono.ttf" dist/lang/fonts/mono.ttf
    fi

# the tree-sitter frontend -> dist/lopan-ts
plugins flags="-O2 -g": lang
    {{cc}} {{warn}} {{flags}} {{ts}} $(pkg-config --cflags --libs tree-sitter) -ldl -o dist/lopan-ts

# the window -> dist/lopan-app (SDL3)
app flags="-O2 -g": viewer
    {{cc}} {{warn}} {{flags}} {{core}} {{gui}} $(pkg-config --cflags --libs sdl3) {{libs}} -o dist/lopan-app

# everything: the programs, their languages, the web app and the home page
# with the web app under app/ (dist/site, what GitHub Pages serves). Needs
# emcc, as in `nix develop`
all: build lang site

# optimized build -> dist/lopan, dist/lopan-ts, dist/lopan-app
build: viewer plugins app agent
    {{cc}} {{warn}} -O2 -g {{srcs}} {{libs}} -o dist/lopan

# lopan-agent: lopan for coding agents, MCP and hooks (agents/, docs/agents.md). Without agents/, nothing
agent flags="-O2 -g": viewer
    if [ -d agents ]; then {{cc}} {{warn}} {{flags}} {{core}} agents/lopan_agent.c {{libs}} -o dist/lopan-agent; fi

# -O0 + AddressSanitizer/UBSan, for chasing bugs
debug: viewer (plugins "-g -O0 -Wno-cpp -fsanitize=address,undefined -fno-omit-frame-pointer") (app "-g -O0 -Wno-cpp -fsanitize=address,undefined -fno-omit-frame-pointer") (agent "-g -O0 -Wno-cpp -fsanitize=address,undefined -fno-omit-frame-pointer")
    {{cc}} {{warn}} -g -O0 -Wno-cpp -fsanitize=address,undefined -fno-omit-frame-pointer {{srcs}} {{libs}} -o dist/lopan

# portable optimized build (what `nix build` uses)
dist out="dist/lopan": viewer (plugins "-O2") (app "-O2") (agent "-O2")
    mkdir -p "$(dirname {{out}})"
    {{cc}} {{warn}} -O2 {{srcs}} {{libs}} -o {{out}}

# the unit tests (tests/unit.c), with the sanitizers
unit: viewer
    {{cc}} {{warn}} -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer {{core}} tests/unit.c {{libs}} -o dist/unit
    ./dist/unit

# unit tests, then end to end on the sanitizer build, then on the optimized one
test: unit debug
    sh tests/run.sh dist/lopan
    just build
    sh tests/run.sh dist/lopan

# open the map of a project in a window
run dir=".": build
    ./dist/lopan {{dir}}

# a project as a page: just map ~/repo/gyt  ->  dist/<name>.html
map dir: build
    ./dist/lopan export {{dir}} -o dist/$(basename {{dir}}).html

# lopan in WebAssembly, as one page that opens DIR (wasm/README.md); needs emcc
wasm dir="src":
    wasm/build.sh {{dir}}

# the web site (web/): lopan in WebAssembly, put where the page finds it
web:
    wasm/build.sh --bare
    mkdir -p web/lopan && cp dist/wasm/lopan.js dist/wasm/lopan.wasm dist/wasm/lopan.data dist/wasm/lopan.version web/lopan/

# the web site on http://localhost:8000
serve port="8000":
    python3 -m http.server {{port}} --directory web

# the home page (site/), with the web app (web/, built first) under app/, in
# dist/site. `nix build .#site` makes the same, as GitHub Pages publishes it
site: web
    rm -rf dist/site && mkdir -p dist/site && cp -r site/. dist/site/ && rm -f dist/site/README.md
    cp -r web dist/site/app && rm -f dist/site/app/README.md

# the home page on http://localhost:8001
serve-site port="8001": site
    python3 -m http.server {{port}} --directory dist/site

clean:
    rm -rf dist compile_commands.json
