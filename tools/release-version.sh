#!/bin/sh
# release-version.sh: what the programs of a release's archives call themselves. As tools/version.sh says it, but it
# needs no tag: a release's commit is the one with nothing under "Unreleased" in CHANGELOG.md, as flake.nix has it.
# So the archives can be made and tried before the tag is there.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
version=$(cat "$root/VERSION")
if awk -v v="## $version" '
        /^## Unreleased$/ { on = 1; next }
        on && NF { found = $0 == v; exit }
        END { exit !found }' "$root/CHANGELOG.md"; then
    echo "$version"
else
    echo "$version+$(git -C "$root" rev-parse --short=7 HEAD)"
fi
