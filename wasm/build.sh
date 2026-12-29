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
# languages. What reads the code is lopan-code's: its sources are where
# $LOPAN_CODE says, else in dist/lopan-code-src (tools/lopan-code.sh). It is
# compiled with our copy of what the two share, as both are one program here.
#
# Each grammar is a module of its own (grammars/NAME.so, a side module),
# not linked in: the page fetches the ones a project needs and lopan-ts
# opens them with dlopen, as it opens NAME.so on a desktop. A language
# costs nothing to a project that has none of it.
set -eu
cd "$(dirname "$0")/.."
bare=0; demo=src
lopan_code=${LOPAN_CODE:-$PWD/dist/lopan-code-src}
sh tools/lopan-code.sh "$lopan_code"
case "${1:-}" in --bare) bare=1 ;; "") ;; *) demo=$1 ;; esac
out=dist/wasm
stage=$out/stage
obj=$out/obj
grammars=${WASM_GRAMMARS:-"c cpp javascript typescript tsx haskell python go java kotlin c_sharp rust ruby lua zig ocaml ocaml_interface scheme commonlisp lean rocq nasm gas php scala swift bash elixir clojure agda nix wat wast sml"}
fonts=${LOPAN_FONTS:-/usr/share/fonts/TTF}
src_of() { nix build "nixpkgs#$1" --no-link --print-out-paths; }
grammar_src() {     # a grammar's sources: $GRAMMAR_SRC_<name>, else nix
    v=$(printenv "GRAMMAR_SRC_$(echo "$1" | tr - _)" || true)
    if [ -n "$v" ]; then echo "$v"; else src_of "tree-sitter-grammars.tree-sitter-$1.src"; fi
}
ts=${TREE_SITTER_SRC:-$(src_of tree-sitter.src)}
export EM_CACHE=${EM_CACHE:-$PWD/dist/wasm/emcache}
mkdir -p "$EM_CACHE" "$obj"

# each grammar a side module of its own: its parser (and scanner), compiled
# where its own headers are, exporting tree_sitter_NAME
mkdir -p "$out/grammars"
for g in $grammars; do
    case $g in
        typescript)      pkg=typescript sub=typescript/src ;;
        tsx)             pkg=typescript sub=tsx/src ;;
        ocaml)           pkg=ocaml sub=grammars/ocaml/src ;;
        ocaml_interface) pkg=ocaml sub=grammars/interface/src ;;
        php)             pkg=php sub=php/src ;;
        wat)             pkg=wat sub=wat/src ;;
        wast)            pkg=wat sub=wast/src ;;
        *)               pkg=$(echo "$g" | tr _ -) sub=src ;;
    esac
    dir="$(grammar_src "$pkg")/$sub"
    so="$out/grammars/$g.so"
    [ -f "$so" ] && [ "$so" -nt wasm/build.sh ] && continue
    srcs="$dir/parser.c"; exports="_tree_sitter_$g"
    if [ -f "$dir/scanner.c" ]; then
        srcs="$srcs $dir/scanner.c"
        # the language's table points at its scanner: those must be found in it too
        for f in create destroy scan serialize deserialize; do exports="$exports,_tree_sitter_${g}_external_scanner_$f"; done
    fi
    emcc -Os -w -I"$dir" -sSIDE_MODULE=2 -sEXPORTED_FUNCTIONS="$exports" $srcs -o "$so"
done
[ -f "$obj/tree_sitter_pic.o" ] || emcc -O2 -w -fPIC -I"$ts/lib/include" -I"$ts/lib/src" -c "$ts/lib/src/lib.c" -o "$obj/tree_sitter_pic.o"

# what the grammars ask of the module that opens them (malloc, iswspace,
# ...): kept and exported by it, though nothing of its own uses them
asked=$(python3 wasm/imports.py "$out"/grammars/*.so | grep -v '^tree_sitter_' | sed 's/^/_/' | paste -sd, -)
echo "the grammars ask the module for: $asked"

# what the page finds on its disk: the language files, the fonts, and (not bare) the project
rm -rf "$stage"; mkdir -p "$stage/lang/fonts"
for g in $grammars; do [ -f "$lopan_code/lang/$g.scm" ] && cp "$lopan_code/lang/$g.scm" "$stage/lang/"; done
cp "$lopan_code/lang/frontends" "$stage/lang/"
mkdir -p "$stage/lang/i18n" && cp lang/i18n/*.txt lang/i18n/order "$stage/lang/i18n/"
grep -v '^coupling ' lang/layers > "$stage/lang/layers" # git is not in a browser: nor are lopan-code's own layers
# The fonts, cut down to what code is written in (Latin, Greek, Cyrillic,
# punctuation, arrows, maths, box drawing...): half the download. Without
# hinting, which the renderer (stb_truetype) does not use, nor any layout
# feature but kerning. Chinese, Japanese and Korean come from the fallback
# font the page fetches for those readers. Without pyftsubset: whole.
font() {
    if command -v pyftsubset >/dev/null 2>&1; then
        pyftsubset "$fonts/$1" --output-file="$2" --no-hinting --layout-features=kern \
            --unicodes=U+0000-04FF,U+1E00-1EFF,U+2000-2BFF,U+FB00-FB06,U+FFFD
    else
        cp "$fonts/$1" "$2"
    fi
}
font DejaVuSans.ttf "$stage/lang/fonts/sans.ttf"
font DejaVuSans-Bold.ttf "$stage/lang/fonts/bold.ttf"
font DejaVuSansMono.ttf "$stage/lang/fonts/mono.ttf"
font DejaVuSansMono-Bold.ttf "$stage/lang/fonts/mono-bold.ttf"

# dist/viewer_html.h, which the export page is made from
mkdir -p dist; ${CC:-cc} -O1 tools/embed.c -o dist/embed; ./dist/embed src/viewer.html viewer_html > dist/viewer_html.h
core="src/base_string.c src/base_hash.c src/base_intern.c src/base_sort.c src/lopan_index.c src/lopan_wire.c src/lopan_table.c src/lopan_settings.c src/lopan_remote.c
      src/lopan_group.c src/lopan_layer.c src/lopan_inbox.c src/lopan_session.c src/lopan_desk.c src/lopan_ask.c src/lopan_i18n.c src/lopan_layout.c src/lopan_label.c src/lopan_page.c src/lopan_trail.c
      src/lopan_html.c src/gfx.c src/gfx_sdl.c src/view.c"
# what reads the code is asked by a call: a browser starts no program
code="$(sh tools/lopan-code-files.sh "$lopan_code") $lopan_code/src/in_here.c"
web="wasm/arena_wasm.c wasm/os_wasm.c $lopan_code/wasm/ts_wasm.c wasm/app_wasm.c"
common="-O2 -std=gnu11 -w -Isrc -I$lopan_code/src -Idist -DLOPAN_VERSION=\"$(sh tools/version.sh)\" -I$stage -I$ts/lib/include --use-port=sdl3
        -sASYNCIFY -sASYNCIFY_STACK_SIZE=65536 -sALLOW_MEMORY_GROWTH -sINITIAL_MEMORY=64MB -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=8MB
        -sEXIT_RUNTIME=0 -sENVIRONMENT=web --preload-file $stage/lang@/lang
        -sMAIN_MODULE=2 -sEXPORTED_FUNCTIONS=_main${asked:+,$asked}"
if [ $bare = 1 ]; then
    # the page fills /project and calls main itself
    emcc $common $core $code $web $obj/tree_sitter_pic.o \
        -sINVOKE_RUN=0 -sFORCE_FILESYSTEM -sEXPORTED_RUNTIME_METHODS=FS,callMain,ENV -o "$out/lopan.js"
    # which build this is: the page asks for the files under it, so a browser
    # never puts a cached lopan.js together with a newer lopan.wasm
    # which grammar reads which files, for the page to fetch them before lopan starts
    cp "$lopan_code/lang/frontends" "$out/frontends"
    cat "$out"/lopan.js "$out"/lopan.wasm "$out"/lopan.data "$out"/frontends "$out"/grammars/*.so | sha256sum | cut -c1-12 > "$out/lopan.version"
    ls -la "$out"/lopan.js "$out"/lopan.wasm "$out"/lopan.data | awk '{print $5, $9}'
    du -ch "$out"/grammars/*.so | tail -1 | sed 's/total/grammars (each fetched only when a project needs it)/'
else
    mkdir -p "$stage/project"; cp -r "$demo"/. "$stage/project/"
    emcc $common $core $code $web $obj/tree_sitter_pic.o \
        --preload-file "$stage/project@/project" --preload-file "$out/grammars@/lang" --use-preload-plugins --shell-file wasm/shell.html -o "$out/index.html"
    ls -la "$out"/index.html "$out"/index.js "$out"/index.wasm "$out"/index.data | awk '{print $5, $9}'
fi
