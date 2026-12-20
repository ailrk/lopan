#!/bin/sh
# lopan for the web: the sources as they are, compiled to WebAssembly with
# the three files in this directory standing in for what a browser lacks.
#
#   web/build.sh [DEMO_DIR]      -> dist/web/ (index.html, lopan.js, lopan.wasm, lopan.data)
#
# Needs emcc (nix shell nixpkgs#emscripten), and the tree-sitter and
# grammar sources ($TREE_SITTER_SRC, $GRAMMAR_C_SRC; nix fetches them if
# unset). DEMO_DIR is the project the page opens (default: this one's src).
set -eu
cd "$(dirname "$0")/.."
demo=${1:-src}
out=dist/web
stage=$out/stage
ts=${TREE_SITTER_SRC:-$(nix build nixpkgs#tree-sitter.src --no-link --print-out-paths)}
gc=${GRAMMAR_C_SRC:-$(nix build nixpkgs#tree-sitter-grammars.tree-sitter-c.src --no-link --print-out-paths)}
fonts=${LOPAN_FONTS:-/usr/share/fonts/TTF}

# what the page finds on its disk: the language files, fonts, the project
rm -rf "$stage"; mkdir -p "$stage/lang/fonts" "$stage/project"
cp lang/c.scm "$stage/lang/"
grep -E '^(#|$|h |c )' lang/frontends > "$stage/lang/frontends" || true
grep -vE 'churn|age|owner|coupling' lang/layers > "$stage/lang/layers"
cp "$fonts/DejaVuSans.ttf" "$stage/lang/fonts/sans.ttf"
cp "$fonts/DejaVuSans-Bold.ttf" "$stage/lang/fonts/bold.ttf"
cp "$fonts/DejaVuSansMono.ttf" "$stage/lang/fonts/mono.ttf"
cp -r "$demo"/. "$stage/project/"

just viewer > /dev/null       # dist/viewer_html.h, which the export page is made from
export EM_CACHE=${EM_CACHE:-$PWD/dist/web/emcache}
mkdir -p "$EM_CACHE"

core="src/base/base_string.c src/base/base_hash.c src/lopan/lopan_index.c src/lopan/lopan_project.c src/lopan/lopan_edit.c
      src/lopan/lopan_group.c src/lopan/lopan_layer.c src/lopan/lopan_settings.c src/lopan/lopan_layout.c src/lopan/lopan_label.c
      src/lopan/lopan_html.c src/gfx/gfx.c src/gfx/gfx_sdl.c src/view/view.c"
web="web/arena_web.c web/os_web.c web/ts_web.c web/app_web.c"
grammars="$gc/src/parser.c"

emcc -O2 -std=gnu11 -Isrc -Idist -I"$ts/lib/include" -I"$ts/lib/src" -I"$gc/src" -w \
    $core $web "$ts/lib/src/lib.c" $grammars \
    --use-port=sdl3 -sASYNCIFY -sASYNCIFY_STACK_SIZE=65536 \
    -sALLOW_MEMORY_GROWTH -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=8MB \
    -sEXIT_RUNTIME=0 -sENVIRONMENT=web \
    --preload-file "$stage/lang@/lang" --preload-file "$stage/project@/project" \
    --shell-file web/shell.html -o "$out/index.html"
ls -la "$out"/index.html "$out"/index.js "$out"/index.wasm "$out"/index.data | awk '{print $5, $9}'
