#!/bin/sh
# tools/grammars.sh [NAME...]: the tree-sitter grammars built from their
# sources into dist/lang/NAME.so, for a build without nix (macOS, Windows).
# lang/grammars says where each comes from; the sources are kept in the
# user's cache. Needs git and a C compiler ($CC, else cc). All of them when
# no NAME is given; one that fails to build is left out (its files are
# then shown as text).
set -u
cc=${CC:-cc}
cache=${XDG_CACHE_HOME:-${LOCALAPPDATA:-$HOME/.cache}}/lopan/grammar-src
mkdir -p dist/lang "$cache"
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) pic="" ;;
    *) pic="-fPIC" ;;
esac
# git sets GIT_DIR and the like in its hooks, and heeds them before -C: the checkout below would be made in the repository around
# shellcheck disable=SC2046 # names of variables
unset $(git rev-parse --local-env-vars)
want=" $* "
built=0 failed=""
cr=$(printf '\r')
while read -r name url rev dir; do
    dir=${dir%"$cr"} # a checkout with Windows line endings
    case "$name" in ''|\#*) continue ;; esac
    [ "$want" = "  " ] || case "$want" in *" $name "*) ;; *) continue ;; esac
    repo="$cache/$(basename "$url")-$rev"
    if [ ! -f "$repo/$dir/parser.c" ]; then
        rm -rf "$repo" && mkdir -p "$repo" &&
        git -C "$repo" init -q &&
        git -C "$repo" fetch -q --depth 1 "$url" "$rev" &&
        git -C "$repo" checkout -q FETCH_HEAD || { failed="$failed $name"; continue; }
    fi
    src="$repo/$dir"
    files="$src/parser.c"
    [ -f "$src/scanner.c" ] && files="$files $src/scanner.c"
    echo "grammar $name"
    if $cc -shared $pic -O2 -w -I"$src" $files -o "dist/lang/$name.so"; then built=$((built + 1)); else failed="$failed $name"; fi
done < lang/grammars
echo "$built grammars in dist/lang${failed:+; not built:$failed}"
