#!/bin/sh
# release-check.sh FILES SUMS VERSION COMMIT: are the archives in FILES what a release may put out? Those of the three
# systems and no other, of this version and commit, with the checksums they had when they were made. Then the checksums
# go beside them. (.github/workflows/release.yml)
set -eu
files=$1 sums=$2 version=$3 commit=$4
no() {
    echo "::error::not released: $1" >&2
    exit 1
}
made=$(cat "$sums/COMMIT")
[ "$made" = "$commit" ] || no "the archives are of $made, the tag is on $commit"
want=$(printf 'lopan-%s-%s\n' "$version" linux-x86_64.tar.gz "$version" macos-arm64.tar.gz "$version" windows-x86_64.zip)
have=$(cd "$files" && LC_ALL=C ls)
[ "$have" = "$want" ] || no "the archives should be: $want; there are: $have"
listed=$(awk '{ print $2 }' "$sums/SHA256SUMS" | LC_ALL=C sort)
[ "$listed" = "$want" ] || no "the checksums are of other files: $listed"
(cd "$files" && sha256sum -c -) < "$sums/SHA256SUMS" || no "an archive is not as it was made"
cp "$sums/SHA256SUMS" "$files/"
