#!/bin/sh
# lopan-code.sh DIR: the sources of lopan-code in DIR, at the commit that flake.lock names (the one place that says which).
# If they are there at that commit, nothing is done. For work on both: LOPAN_CODE=../lopan-code just build, and nothing is fetched.
set -eu
dir=$1
root=$(cd "$(dirname "$0")/.." && pwd)
if [ -n "${LOPAN_CODE:-}" ]; then
    [ -f "$dir/justfile" ] || { echo "LOPAN_CODE: there is no lopan-code in $dir"; exit 1; }
    exit 0
fi
# (nix writes the file one field a line, a node's fields between its name and a brace at the same depth)
# shellcheck disable=SC2046 # three words
set -- $(tr -d '\r' < "$root/flake.lock" | awk -F'"' '
    /^    "lopan-code": \{/ { on = 1 }
    on && /^    \}/ { exit }
    on && /"locked": \{/ { locked = 1 }
    on && /^      \}/ { locked = 0 }
    locked && ($2 == "owner" || $2 == "repo" || $2 == "rev") { is[$2] = $4 }
    END { print is["owner"], is["repo"], is["rev"] }')
[ $# = 3 ] || { echo "flake.lock names no commit of lopan-code"; exit 1; }
# git sets GIT_DIR and the like in its hooks, and heeds them before -C: the checkout below would be made in the repository around
# shellcheck disable=SC2046 # names of variables
unset $(git rev-parse --local-env-vars)
if [ -d "$dir/.git" ] && [ "$(git -C "$dir" rev-parse HEAD 2> /dev/null)" = "$3" ]; then exit 0; fi
echo "lopan-code $3"
mkdir -p "$dir"
git -C "$dir" init -q
git -C "$dir" fetch -q --depth 1 "https://github.com/$1/$2" "$3"
git -C "$dir" checkout -qf FETCH_HEAD
