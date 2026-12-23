#!/bin/sh
# remote-window.sh APP: the other half of the remote protocol (docs/remote.md):
# what the window asks of a source, question by question. The source is
# tests/fake-source.sh, one way after another (each of its flags); the window
# runs a fixed script against it, and each question it asked is printed,
# with the first of what came with it. tests/golden.sh keeps the result
# (remote-window.txt) and compares it: a round trip more, or one asked of a
# source that said it needs no such question, shows as a change.
set -eu
LC_ALL=C
export LC_ALL
app=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config"
mkdir -p "$t/config/lopan"

# one way: a name, the fake's settings (FAKE_...=1), the window's script
way() {
    name=$1 env=$2 script=$3
    printf 'remote.%s env %s FAKE_LOG=%s/asked\nremote.%s.lopan sh %s/fake-source.sh\n' \
        "$name" "$env" "$t" "$name" "$here" > "$t/config/lopan/settings"
    rm -f "$t/asked"
    "$app" "$name:/x" --size 1200x800 --script "$script" > /dev/null 2>&1 || true
    printf '== %s (%s): %s\n' "$name" "$env" "$script"
    if [ -f "$t/asked" ]; then cat "$t/asked"; else echo "(nothing asked)"; fi
    printf '\n'
}

look="fit; refresh; goto d/v.txt; refresh"
way plain "FAKE_NONE=1" "fit; refresh; goto d/b.txt; zoom 8; wait 1"
way relative "FAKE_RELATIVE=1" "fit; refresh"
way view "FAKE_VIEW=1" "$look"
way says "FAKE_SAY=1" "refresh; refresh"
way view-says "FAKE_VIEW=1 FAKE_SAY=1" "$look"
way one-look "FAKE_VIEW=1 FAKE_SAY=1 FAKE_ONE=1" "$look"
way delta "FAKE_VIEW=1 FAKE_DELTA=1" "$look"
way shown "FAKE_VIEW=1 FAKE_DELTA=1 FAKE_SHOWN=1" "$look"
way push "FAKE_VIEW=1 FAKE_DELTA=1 FAKE_SHOWN=1 FAKE_PUSH=1" "fit; refresh; goto d/v.txt; wait 1; zoom 8; wait 1"
way no-push "FAKE_VIEW=1 FAKE_DELTA=1 FAKE_SHOWN=1" "fit; refresh; goto d/v.txt; wait 1; zoom 8; wait 1"
way file "FAKE_FILE=1" "fit; refresh; goto d/b.txt; zoom 8; wait 1"
way grains "FAKE_GRAINS=1" "goto d/at-alpha.txt; type g; type 2; goto d/at-beta.txt"
