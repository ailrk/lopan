#!/bin/sh
# types.sh INCLUDE...: cbelt's checker (https://github.com/ailrk/cbelt) over the files that have their types in a .cbelt
# file: so far those that lopan and lopan-code have in common. It is cbelt from the PATH, or CBELT_LINT, or fetched with nix;
# where there is none (it runs on Linux) nothing is checked, and that is said.
set -eu
cd "$(dirname "$0")/.."
files="src/base_hash.c src/base_intern.c src/base_sort.c src/base_string.c src/os_posix.c
src/lopan_index.c src/lopan_settings.c src/lopan_table.c src/lopan_wire.c"

lint=${CBELT_LINT:-cbelt}
if ! command -v "$lint" >/dev/null 2>&1; then
    if [ "$(uname -s)" != Linux ] || ! command -v nix >/dev/null 2>&1; then
        echo "types: not checked, there is no cbelt here"
        exit 0
    fi
    lint=$(nix build --no-link --print-out-paths github:ailrk/cbelt/v0.2.1)/bin/cbelt
fi
said=$(mktemp)
trap 'rm -f "$said"' EXIT
# shellcheck disable=SC2086 # a list of files
if ! "$lint" lint $files -- -std=c11 -D_GNU_SOURCE '-DLOPAN_VERSION="x"' "$@" >"$said" 2>&1; then
    cat "$said"
    exit 1
fi
# a file that doesn't include cbelt.h itself isn't looked at, and that is no success
if grep 'not looked at' "$said"; then
    exit 1
fi
grep '^cbelt:' "$said" | sed 's/.*unsafe:/types: nothing found; unsafe:/'
