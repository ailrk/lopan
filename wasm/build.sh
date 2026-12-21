#!/bin/sh
# lopan compiled to WebAssembly: the sources as they are, with the files in
# this directory standing in for what a browser lacks.
#
#   wasm/build.sh [DIR]     a page that opens DIR      -> dist/wasm/index.{html,js,wasm,data}
#   wasm/build.sh --bare    the module alone, for a page that brings its own
#                           files (the site in web/)   -> dist/wasm/lopan.{js,wasm,data}
#
# Needs emcc (nix shell nixpkgs#emscripten). The sources of tree-sitter and
# of the grammars come from nix, or from $TREE_SITTER_SRC and
# $GRAMMAR_SRC_<name> (a nix build passes them). $WASM_GRAMMARS chooses the
# languages.
set -eu
cd "$(dirname "$0")/.."
bare=0; demo=src
case "${1:-}" in --bare) bare=1 ;; "") ;; *) demo=$1 ;; esac
out=dist/wasm
stage=$out/stage
obj=$out/obj
grammars=${WASM_GRAMMARS:-"c cpp javascript typescript tsx python go rust java haskell ruby lua bash"}
fonts=${LOPAN_FONTS:-/usr/share/fonts/TTF}
src_of() { nix build "nixpkgs#$1" --no-link --print-out-paths; }
grammar_src() {     # a grammar's sources: $GRAMMAR_SRC_<name>, else nix
    v=$(printenv "GRAMMAR_SRC_$(echo "$1" | tr - _)" || true)
    if [ -n "$v" ]; then echo "$v"; else src_of "tree-sitter-grammars.tree-sitter-$1.src"; fi
}
ts=${TREE_SITTER_SRC:-$(src_of tree-sitter.src)}
export EM_CACHE=${EM_CACHE:-$PWD/dist/wasm/emcache}
mkdir -p "$EM_CACHE" "$obj"

# each grammar once: its parser (and scanner) compiled where its own headers are
objs=""; list=""
for g in $grammars; do
    case $g in
        typescript) pkg=typescript sub=typescript/src ;;
        tsx)        pkg=typescript sub=tsx/src ;;
        *)          pkg=$(echo "$g" | tr _ -) sub=src ;;
    esac
    dir="$(grammar_src "$pkg")/$sub"
    for f in parser scanner; do
        [ -f "$dir/$f.c" ] || continue
        o="$obj/$g-$f.o"
        [ -f "$o" ] || emcc -Os -w -I"$dir" -c "$dir/$f.c" -o "$o"
        objs="$objs $o"
    done
    list="$list X($g)"
done
[ -f "$obj/tree_sitter.o" ] || emcc -O2 -w -I"$ts/lib/include" -I"$ts/lib/src" -c "$ts/lib/src/lib.c" -o "$obj/tree_sitter.o"

# what the page finds on its disk: the language files, the fonts, and (not bare) the project
rm -rf "$stage"; mkdir -p "$stage/lang/fonts"
echo "#define GRAMMARS(X)$list" > "$stage/grammars.h"
for g in $grammars; do [ -f "lang/$g.scm" ] && cp "lang/$g.scm" "$stage/lang/"; done
cp lang/frontends "$stage/lang/"
mkdir -p "$stage/lang/i18n" && cp lang/i18n/*.txt lang/i18n/order "$stage/lang/i18n/"
grep -vE '^(churn|age|owner|coupling) ' lang/layers > "$stage/lang/layers"     # git is not in a browser
cp "$fonts/DejaVuSans.ttf" "$stage/lang/fonts/sans.ttf"
cp "$fonts/DejaVuSans-Bold.ttf" "$stage/lang/fonts/bold.ttf"
cp "$fonts/DejaVuSansMono.ttf" "$stage/lang/fonts/mono.ttf"

# dist/viewer_html.h, which the export page is made from
mkdir -p dist; ${CC:-cc} -O1 tools/embed.c -o dist/embed; ./dist/embed src/lopan/viewer.html viewer_html > dist/viewer_html.h
core="src/base/base_string.c src/base/base_hash.c src/base/base_intern.c src/lopan/lopan_index.c src/lopan/lopan_project.c src/lopan/lopan_edit.c
      src/lopan/lopan_group.c src/lopan/lopan_layer.c src/lopan/lopan_settings.c src/lopan/lopan_inbox.c src/lopan/lopan_i18n.c src/lopan/lopan_layout.c src/lopan/lopan_label.c
      src/lopan/lopan_html.c src/gfx/gfx.c src/gfx/gfx_sdl.c src/view/view.c"
web="wasm/arena_wasm.c wasm/os_wasm.c wasm/ts_wasm.c wasm/app_wasm.c"
common="-O2 -std=gnu11 -w -Isrc -Idist -DLOPAN_VERSION=\"$(cat VERSION)\" -I$stage -I$ts/lib/include --use-port=sdl3
        -sASYNCIFY -sASYNCIFY_STACK_SIZE=65536 -sALLOW_MEMORY_GROWTH -sINITIAL_MEMORY=64MB -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=8MB
        -sEXIT_RUNTIME=0 -sENVIRONMENT=web --preload-file $stage/lang@/lang"
if [ $bare = 1 ]; then
    # the page fills /project and calls main itself
    emcc $common $core $web $obj/tree_sitter.o $objs \
        -sINVOKE_RUN=0 -sFORCE_FILESYSTEM -sEXPORTED_RUNTIME_METHODS=FS,callMain,ENV -o "$out/lopan.js"
    # which build this is: the page asks for the files under it, so a browser
    # never puts a cached lopan.js together with a newer lopan.wasm
    cat "$out"/lopan.js "$out"/lopan.wasm "$out"/lopan.data | sha256sum | cut -c1-12 > "$out/lopan.version"
    ls -la "$out"/lopan.js "$out"/lopan.wasm "$out"/lopan.data | awk '{print $5, $9}'
else
    mkdir -p "$stage/project"; cp -r "$demo"/. "$stage/project/"
    emcc $common $core $web $obj/tree_sitter.o $objs \
        --preload-file "$stage/project@/project" --shell-file wasm/shell.html -o "$out/index.html"
    ls -la "$out"/index.html "$out"/index.js "$out"/index.wasm "$out"/index.data | awk '{print $5, $9}'
fi
