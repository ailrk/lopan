cc     := env_var_or_default("CC", "clang")
# the version, in one place: VERSION; between releases with the commit
version := `sh tools/version.sh`
warn   := "-std=c11 -Wall -Wextra -Wshadow -Wno-unused-function -Isrc -Idist -DLOPAN_VERSION=\\\"" + version + "\\\" " + osdef

# what differs between systems: the OS layer, what a program's file ends
# in, and what is linked (macOS: FSEvents to watch files; Windows: none of
# libm or libdl, which are part of its C library)
os_src := if os() == "windows" { "src/os_windows.c" } else { "src/os_posix.c" }
exe    := if os() == "windows" { ".exe" } else { "" }
oslibs := if os() == "macos" { "-framework CoreServices" } else { "" }
# (a program with a window: Windows opens no console for it)
window := if os() == "windows" { "-mwindows" } else { "" }
libs   := if os() == "windows" { "" } else { "-lm " + oslibs }
dl     := if os() == "linux" { "-ldl" } else { "" }
# how SDL3 and tree-sitter are found: a release build links them in, with
# LOPAN_PKG_CONFIG="pkg-config --static" (.github/workflows/archives.yml)
pkgconf := env_var_or_default("LOPAN_PKG_CONFIG", "pkg-config")
# MinGW's printf, which knows %zu and %lld whatever the C library underneath
osdef  := if os() == "windows" { "-D__USE_MINGW_ANSI_STDIO=1" } else { "" }

base   := "src/base_cbelt.c src/base_string.c src/base_hash.c src/base_intern.c src/base_sort.c " + os_src
# what lopan and lopan-code have in common, then each one's own
common := base + " src/lopan_index.c src/lopan_wire.c src/lopan_table.c src/lopan_settings.c"
code   := "code/lopan_project.c code/lopan_edit.c code/code_layer.c"
core   := common + " src/lopan_remote.c \
           src/lopan_group.c \
           src/lopan_layer.c \
           src/lopan_inbox.c \
           src/lopan_session.c \
           src/lopan_desk.c \
           src/lopan_ask.c \
           src/lopan_i18n.c \
           src/lopan_layout.c \
           src/lopan_label.c \
           src/lopan_page.c \
           src/lopan_trail.c \
           src/lopan_html.c"
srcs   := core + " src/main.c"
gui    := "src/gfx.c src/gfx_sdl.c src/view.c src/app_sdl.c"
ts     := "src/base_cbelt.c src/base_string.c src/base_sort.c " + os_src + " plugins/ts/lopan_ts.c"

# on Windows the recipes run in sh too (MSYS2, or Git for Windows)
set windows-shell := ["sh", "-cu"]

# list recipes
default:
    @just --list

# the viewer page, and the window's icon, as C arrays, compiled into the binaries
viewer:
    mkdir -p dist
    {{cc}} -O1 tools/embed.c -o dist/embed
    ./dist/embed src/viewer.html viewer_html > dist/viewer_html.h
    ./dist/embed src/icon.bmp icon_bmp > dist/icon_bmp.h

# the pictures of the web page and the README, taken again after a change to how lopan looks (web/shots.sh says what it needs)
shots *names: build
    web/shots.sh {{names}}

# The icon as it is used, made again from its drawing (src/icon.png, 64x64): after the drawing changes. Its pixels
# are never smoothed: every size is the drawing by a whole factor (128 for the window, 256 for a desktop's list,
# docs/img/logo.png for the README, web/logo.png for the page). Made smaller it is a blur, so for small places there
# is a drawing of its own (src/icon-32.png, 32x32), used as it is.
# Needs magick, which the build doesn't: the bitmap is kept in the repository.
icon:
    magick src/icon.png -filter point -resize 128x128 -define bmp:format=bmp4 BMP:src/icon.bmp
    magick src/icon.png -filter point -resize 256x256 PNG32:src/icon-256.png
    cp src/icon-256.png web/logo.png
    cp src/icon-32.png web/logo-32.png
    magick src/icon.png -filter point -resize 128x128 docs/img/logo.png

# tree-sitter grammars -> dist/lang/*.so. In the dev shell they are in
# $LOPAN_GRAMMARS; outside it nix builds them, and without nix they are
# built from their sources (tools/grammars.sh: git and a C compiler)
grammars:
    #!/bin/sh
    set -eu
    mkdir -p dist/lang
    g=${LOPAN_GRAMMARS:-}
    if [ -z "$g" ] && command -v nix >/dev/null 2>&1; then g=$(nix build .#grammars --no-link --print-out-paths); fi
    if [ -z "$g" ]; then CC={{cc}} sh tools/grammars.sh; exit 0; fi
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
        ln -sf "$f/DejaVuSansMono-Bold.ttf" dist/lang/fonts/mono-bold.ttf
    fi

# the tree-sitter frontend -> dist/lopan-ts
plugins flags="-O2 -g": lang
    {{cc}} {{warn}} {{flags}} {{ts}} $({{pkgconf}} --cflags --libs tree-sitter) {{dl}} {{oslibs}} -o dist/lopan-ts{{exe}}

# the window -> dist/lopan-app (SDL3)
app flags="-O2 -g": viewer
    {{cc}} {{warn}} {{flags}} {{core}} {{gui}} $({{pkgconf}} --cflags --libs sdl3) {{libs}} {{window}} -o dist/lopan-app{{exe}}

# the program that reads a folder of code -> dist/lopan-code
code flags="-O2 -g":
    mkdir -p dist
    {{cc}} {{warn}} {{flags}} -Icode {{common}} {{code}} code/main.c {{libs}} -o dist/lopan-code{{exe}}

# a window that reads a folder of code itself, by a call, as the page in a browser does: for tests -> dist/lopan-one
one flags="-O2 -g": viewer
    {{cc}} {{warn}} {{flags}} -Icode {{core}} {{gui}} {{code}} code/in_here.c $({{pkgconf}} --cflags --libs sdl3) {{libs}} -o dist/lopan-one{{exe}}

# everything: the programs, their languages, and the web app (web/, which is
# also the project's page on GitHub Pages). Needs emcc, as in `nix develop`
all: build lang web

# optimized build -> dist/lopan, dist/lopan-code, dist/lopan-ts, dist/lopan-app
build: viewer plugins code app agent
    {{cc}} {{warn}} -O2 -g {{srcs}} {{libs}} -o dist/lopan{{exe}}

# lopan-agent: lopan for coding agents, MCP and hooks (agents/, docs/agents.md). Without agents/, nothing
agent flags="-O2 -g": viewer
    if [ -d agents ]; then {{cc}} {{warn}} {{flags}} {{core}} agents/lopan_agent.c {{libs}} -o dist/lopan-agent{{exe}}; fi

# -O0 + AddressSanitizer/UBSan, for chasing bugs
debug: viewer (plugins "-g -O0 -Wno-cpp -fsanitize=address,undefined -fno-omit-frame-pointer") (code "-g -O0 -Wno-cpp -fsanitize=address,undefined -fno-omit-frame-pointer") (app "-g -O0 -Wno-cpp -fsanitize=address,undefined -fno-omit-frame-pointer") (agent "-g -O0 -Wno-cpp -fsanitize=address,undefined -fno-omit-frame-pointer") (one "-g -O0 -Wno-cpp -fsanitize=address,undefined -fno-omit-frame-pointer")
    {{cc}} {{warn}} -g -O0 -Wno-cpp -fsanitize=address,undefined -fno-omit-frame-pointer {{srcs}} {{libs}} -o dist/lopan{{exe}}

# portable optimized build (what `nix build` uses)
dist out="dist/lopan": viewer (plugins "-O2") (code "-O2") (app "-O2") (agent "-O2")
    mkdir -p "$(dirname {{out}})"
    {{cc}} {{warn}} -O2 {{srcs}} {{libs}} -o {{out}}{{exe}}

# the unit tests (tests/unit.c), with the sanitizers
unit: viewer
    {{cc}} {{warn}} -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer {{core}} tests/unit.c {{libs}} -o dist/unit{{exe}}
    {{cc}} -std=c11 -O1 tests/test-source.c -o dist/test-source{{exe}}
    ./dist/unit

# the unit tests of lopan-code (code/tests/unit.c), with the sanitizers
code-unit:
    mkdir -p dist
    {{cc}} {{warn}} -Icode -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer {{common}} {{code}} code/tests/unit.c {{libs}} -o dist/code-unit{{exe}}
    ./dist/code-unit

# unit tests, then end to end and the properties on the sanitizer build
# (lopan-ts fuzzed with AddressSanitizer on), then end to end on the
# optimized one, on a disk like a Mac's where there can be one, then lopan's whole output against what it was (tests/golden.sh)
test: unit code-unit debug
    sh tests/run.sh dist/lopan
    sh code/tests/run.sh dist/lopan-code
    just ask-map
    just props-run "-g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer"
    just build
    sh tests/mac/disk.sh sh tests/run.sh dist/lopan
    just test-alone
    sh tests/mac/disk.sh sh code/tests/run.sh dist/lopan-code
    sh tests/golden.sh dist/lopan
    sh code/tests/golden.sh dist/lopan-code
    just editor-opens
    just waits

# lopan by itself, with no lopan-code beside it: what needs none holds all the same (tests/without-code.txt)
test-alone:
    rm -rf dist/alone && mkdir dist/alone
    cp dist/lopan{{exe}} dist/lopan-app{{exe}} dist/lopan-agent{{exe}} dist/lopan-ts{{exe}} dist/test-source{{exe}} dist/alone/
    cp -RL dist/lang dist/alone/lang
    sh tests/run.sh dist/alone/lopan

# how a program waits for another's words, on any system (tests/waits.c)
waits: viewer
    {{cc}} {{warn}} -O1 -g {{core}} tests/waits.c {{libs}} -o dist/waits{{exe}}
    ./dist/waits{{exe}}

# an agent asks for a map that a window shows, is allowed it and reads: tests/ask-map.sh, on what is built
ask-map:
    sh tests/ask-map.sh dist/lopan-app{{exe}} dist/lopan-agent{{exe}} dist/test-source{{exe}}

# the editor opened, read and written with, on any system: tests/editor-opens.sh, with tests/test-source.c
editor-opens:
    {{cc}} {{warn}} -O1 -g tests/test-source.c -o dist/test-source{{exe}}
    sh tests/editor-opens.sh dist/lopan-app{{exe}} dist/test-source{{exe}}

# does it compile and link for macOS? On Linux, with nix; no Mac and nothing of Apple's (tests/mac/)
mac-check:
    nix build .#mac-check --no-link -L

# properties checked on many random inputs (tests/props.c, code/tests/props.c and, of both together, tests/ways.c); a failure says how to replay it.
# PROP_SCALE=20 just props: a deeper search, as CI does weekly
props: viewer plugins build (props-run "-O1 -g")

# the properties built with these flags, against the lopan-ts already in dist/
props-run flags: viewer
    {{cc}} {{warn}} {{flags}} {{core}} tests/props.c {{libs}} -o dist/props{{exe}}
    ./dist/props
    {{cc}} {{warn}} -Icode {{flags}} {{common}} {{code}} code/tests/props.c {{libs}} -o dist/code-props{{exe}}
    ./dist/code-props
    {{cc}} {{warn}} -Icode {{flags}} {{core}} {{code}} tests/ways.c {{libs}} -o dist/ways{{exe}}
    ./dist/ways

# the C code formatted as .clang-format says (directories with DisableFormat are left alone)
fmt:
    git ls-files '*.c' '*.h' | xargs clang-format -i

# what CI checks: nothing that fmt would change
fmt-check:
    git ls-files '*.c' '*.h' | xargs clang-format --dry-run -Werror

# after a change meant to change lopan's output: the golden files written again (read the diff first)
golden: build
    sh code/tests/golden.sh dist/lopan-code update
    cp code/tests/golden/expected/scan-def.idx tests/golden/expected/
    sh tests/golden.sh dist/lopan update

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
    mkdir -p web/lopan && cp -r dist/wasm/lopan.js dist/wasm/lopan.wasm dist/wasm/lopan.data dist/wasm/lopan.version dist/wasm/frontends dist/wasm/grammars web/lopan/
    just web-sources > web/lopan/built-from

# the browser build of this tree in a Chromium without a screen: layers after a zoom, and what the page holds (tests/web.mjs)
web-test: web
    node tests/web.mjs

# what the browser build is made of, as one number: `just serve` holds it against the one the build was made from
web-sources:
    @find src third_party wasm plugins lang VERSION -type f | LC_ALL=C sort | xargs cat | sha256sum | cut -c1-16

# The web site on http://localhost:8000, as this tree has it: the browser build is made again first if it is
# of other sources (it needs emcc: taken from `nix develop` if it is not at hand). Only this machine can read
# it; `just serve 8000 0.0.0.0` for the network.
serve port="8000" host="127.0.0.1":
    #!/bin/sh
    set -e
    now=$(just web-sources)
    if [ -z "$now" ] || [ "$(cat web/lopan/built-from 2>/dev/null)" != "$now" ]; then
        echo "the browser build is not of this tree: building it first (just web)"
        if command -v emcc > /dev/null; then just web; else nix develop -c just web; fi
    fi
    echo "lopan's page, of this tree: http://{{host}}:{{port}}"
    python3 -m http.server {{port}} --bind {{host}} --directory web

clean:
    rm -rf dist compile_commands.json
