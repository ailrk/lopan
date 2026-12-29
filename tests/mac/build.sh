#!/bin/sh
# build.sh OUT: lopan compiled and linked for macOS on Linux, by zig's C compiler, with every warning an error.
# `nix build .#mac-check` runs it. Nothing of Apple's is needed: zig brings the C library's headers and names, and
# CoreServices.framework here is written by hand, with the few names src/os_posix.c uses.
#   SDL3_DEV, SDL3_LIB   SDL3's headers, and its library (for the names in it)
#   TREE_SITTER_SRC      tree-sitter's sources
#   LOPAN_VERSION        as for the build
#
# It sees what does not compile there, or names nothing that is there. It does not run anything, so it sees nothing
# of how the system behaves: FSEvents, Metal and OpenGL, fonts, signing, a slow machine. The disk there is tried
# by itself, with disk.sh. If a type in the CoreServices header is wrong, only a Mac tells.
set -eu
out=$1
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"

# the names SDL3 has, as Apple's linker reads them (one starts with _ there)
sdl=$out/SDL3.framework
mkdir -p "$sdl"
{
    printf -- "--- !tapi-tbd\ntbd-version:     4\ntargets:         [ arm64-macos ]\ninstall-name:    '@rpath/SDL3'\n"
    printf 'exports:\n  - targets:         [ arm64-macos ]\n    symbols:         [ '
    nm -D --defined-only "$SDL3_LIB" | awk '{ sub(/@.*/, "", $3); printf "%s_%s", n++ ? ", " : "", $3 }'
    printf ' ]\n...\n'
} > "$sdl/SDL3.tbd"

warn="-std=c11 -Wall -Wextra -Wshadow -Wno-unused-function -Werror -Isrc -Idist -O2"
core=$(just --evaluate core)
gui=$(just --evaluate gui)
common=$(just --evaluate common)
code=$(just --evaluate code)
own_ts=$(just --evaluate ts)
ts=$TREE_SITTER_SRC/lib
mac() { # OUT FILES...
    program=$1
    shift
    # shellcheck disable=SC2086 # lists of words
    zig cc -target aarch64-macos.15.0 $warn -DLOPAN_VERSION="\"$LOPAN_VERSION\"" -F "$here" "$@" \
        -framework CoreServices -o "$out/$program"
    echo "macOS: $program compiles and links"
}
# shellcheck disable=SC2086
{
    mac lopan $core src/main.c
    mac lopan-code -Icode $common $code code/main.c
    mac lopan-agent $core agents/lopan_agent.c
    mac lopan-app $core $gui -isystem "$SDL3_DEV/include" -F "$out" -framework SDL3
    # (tree-sitter's own file first, without our warnings: it is not ours)
    zig cc -target aarch64-macos.15.0 -O2 -w -I"$ts/include" -I"$ts/src" -c "$ts/src/lib.c" -o "$out/tree-sitter.o"
    mac lopan-ts $own_ts -isystem "$ts/include" "$out/tree-sitter.o"
    # the tests' own programs: their warnings are for who builds them, a mistake is one here, too
    mac unit $core tests/unit.c -w
    mac props $core tests/props.c -w
    mac code-unit -Icode $common $code code/tests/unit.c -w
    mac code-props -Icode $common $code code/tests/props.c -w
    mac ways -Icode $core $code tests/ways.c -w
    mac waits $core tests/waits.c -w
    mac test-source tests/test-source.c -w
}
