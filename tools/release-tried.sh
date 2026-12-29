#!/bin/sh
# release-tried.sh COMMIT: has the release of COMMIT been rehearsed, and did that go well (.github/workflows/release-try.yml)?
# Fails, and says why, if not.
set -eu
commit=$1
no() {
    echo "::error::not released: $1" >&2
    exit 1
}
# (a run is known by its name, as GitHub gives it master's commit. Those for ci's other runs are skipped)
run=$(gh api -X GET "repos/$GITHUB_REPOSITORY/actions/workflows/release-try.yml/runs" -F per_page=100 \
    --jq ".workflow_runs[] | select(.display_title == \"release-try $commit\" and .conclusion != \"skipped\") | \"\(.status) \(.conclusion)\"") ||
    no "GitHub could not be asked for the rehearsal"
run=$(echo "$run" | head -n 1) # the newest
case "$run" in
"completed success") ;;
"") no "there was no rehearsal of $commit. It starts when its run of ci-systems has ended well" ;;
completed*) no "the rehearsal of $commit ended with: ${run#* }" ;;
*) no "the rehearsal of $commit is not over. Start this job again when it is" ;;
esac
