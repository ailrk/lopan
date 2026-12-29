#!/bin/sh
# release-ready.sh: `run=NUMBER`, the run of the branch ci-systems whose archives a release of $GITHUB_SHA can take;
# nothing if that commit never had one, and they are to be built. Fails, and says why, if there was one and it can't be
# taken: to build them again quietly would put out other files than those that were tried. (.github/workflows/release.yml)
set -eu
api=repos/$GITHUB_REPOSITORY/actions
say() { echo "::$1::$2" >&2; }
no() {
    say error "not released: $1"
    exit 1
}
run=$(gh api -X GET "$api/workflows/ci.yml/runs" -f branch=ci-systems -f event=push -f head_sha="$GITHUB_SHA" -F per_page=1 \
    --jq '.workflow_runs[] | "\(.id) \(.status) \(.conclusion)"') || no "GitHub could not be asked for the run of ci-systems"
if [ -z "$run" ]; then
    say notice "ci-systems had no run of $GITHUB_SHA: the archives are built here"
    exit 0
fi
# shellcheck disable=SC2086 # three words
set -- $run
where="run $1 of ci-systems ($GITHUB_SERVER_URL/$GITHUB_REPOSITORY/actions/runs/$1)"
[ "$2" = completed ] || no "$where is not over. Start this job again when it is"
[ "$3" = success ] || no "$where ended with: $3"
files=$(gh api "$api/runs/$1/artifacts?per_page=100" --jq '.artifacts[] | select(.expired | not) | .name') ||
    no "GitHub could not be asked for the files of $where"
for name in linux-x86_64 macos-arm64 windows-x86_64 sums; do
    echo "$files" | grep -qx "$name" ||
        no "$where has no file $name any more: GitHub keeps them for 90 days. Start that run again, all of it, then this job"
done
say notice "taken from $where"
echo "run=$1"
