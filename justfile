cc     := env_var_or_default("CC", "clang")
warn   := "-std=c11 -Wall -Wextra -Wshadow -Wno-unused-function -Isrc -Idist"
srcs   := "src/base/base_arena.c \
           src/base/base_string.c \
           src/base/base_hash.c \
           src/os/os_linux.c \
           src/lopan/lopan_index.c \
           src/lopan/lopan_project.c \
           src/lopan/lopan_layout.c \
           src/lopan/lopan_label.c \
           src/lopan/lopan_html.c \
           src/main.c"
libs   := "-lm"
ts     := "src/base/base_arena.c src/base/base_string.c src/os/os_linux.c plugins/ts/lopan_ts.c"

# list recipes
default:
    @just --list

# the viewer page as a C array, compiled into the binary
viewer:
    mkdir -p dist
    {{cc}} -O1 tools/embed.c -o dist/embed
    ./dist/embed src/lopan/viewer.html viewer_html > dist/viewer_html.h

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
lang: grammars
    cp lang/*.scm lang/frontends dist/lang/

# the tree-sitter frontend -> dist/lopan-ts
plugins flags="-O2 -g": lang
    {{cc}} {{warn}} {{flags}} {{ts}} $(pkg-config --cflags --libs tree-sitter) -ldl -o dist/lopan-ts

# optimized build -> dist/lopan
build: viewer plugins
    {{cc}} {{warn}} -O2 -g {{srcs}} {{libs}} -o dist/lopan

# -O0 + AddressSanitizer/UBSan, for chasing bugs
debug: viewer (plugins "-g -O0 -fsanitize=address,undefined -fno-omit-frame-pointer")
    {{cc}} {{warn}} -g -O0 -fsanitize=address,undefined -fno-omit-frame-pointer {{srcs}} {{libs}} -o dist/lopan

# portable optimized build (what `nix build` uses)
dist out="dist/lopan": viewer (plugins "-O2")
    mkdir -p "$(dirname {{out}})"
    {{cc}} {{warn}} -O2 {{srcs}} {{libs}} -o {{out}}

# tests on the sanitizer build, then on the optimized one
test: debug
    sh tests/run.sh dist/lopan
    just build
    sh tests/run.sh dist/lopan

# map a project: just map ~/repo/gyt  ->  dist/<name>.html
map dir: build
    ./dist/lopan map {{dir}} -o dist/$(basename {{dir}}).html

clean:
    rm -rf dist compile_commands.json
