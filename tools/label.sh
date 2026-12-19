#!/bin/sh
# label.sh LOPAN INDEX LABELS
#
# Names the files, then the directories, of INDEX that have no label written
# for their current content, by asking an LLM; appends `l` records to LABELS
# (created if missing). Run it again after the code changes: only what
# changed is asked again.
#
# The model is reached through the `claude` command (Claude Code's print
# mode). To use another one, replace the ask() function: it gets the prompt
# on stdin and must print lines of "<id><TAB><label>".
#
#   LOPAN_MODEL   model name passed to claude (default: haiku)
#   LOPAN_BATCH   jobs per request (default: 40)
set -eu

[ $# -eq 3 ] || { echo "usage: label.sh LOPAN INDEX LABELS" >&2; exit 2; }
lopan=$1 idx=$2 labels=$3
model=${LOPAN_MODEL:-haiku}
batch=${LOPAN_BATCH:-40}

ask() {
    claude -p --model "$model"
}

[ -s "$labels" ] || printf 'lopan\t1\n' > "$labels"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

pass() {    # $1: the kind of node to label
    "$lopan" jobs --kind "$1" "$idx" "$labels" > "$tmp/jobs"
    [ -s "$tmp/jobs" ] || return 0
    awk -v n="$batch" -v dir="$tmp" '
        /^@job / { if (c % n == 0) f = sprintf("%s/batch.%04d", dir, c / n); c++ }
        { print > f }' "$tmp/jobs"
    for b in "$tmp"/batch.*; do
        echo "label.sh: $(grep -c '^@job ' "$b") ${1}s" >&2
        {
            cat <<'PROMPT'
You are naming the regions of a map of a code base, so that someone looking
at the map zoomed out can tell what each region is for.

Below are jobs, one per file or directory. Each starts with "@job" and the
region's id, then gives its kind, its name, the start of its text ("head")
and what it contains ("has" lines; some come with a label after a colon).

For each job write exactly one line:

    the id exactly as written after "@job", one TAB character, the label

A label says what the code there is for, in at most ten words: a plain
phrase, no final period, not starting with "This file" or the name itself,
specific enough to tell the region from its neighbours. If you cannot tell,
describe what it contains.

Write only those lines: no preamble, no code fences, no blank lines.

PROMPT
            cat "$b"
        } | ask > "$tmp/answer" || { echo "label.sh: the model call failed" >&2; exit 1; }
        # keep the answers to what was asked, with the hash they were asked for
        awk -F'\t' '
            NR == FNR { if ($0 ~ /^@job /) id = substr($0, 6); else if ($0 ~ /^hash /) h[id] = substr($0, 6); next }
            ($1 in h) && $2 != "" && !($1 in seen) { seen[$1] = 1; printf "l\t%s\t%s\t%s\n", $1, h[$1], $2 }
        ' "$b" "$tmp/answer" >> "$labels"
        rm "$b"
    done
}

pass file
pass dir
echo "label.sh: $(grep -c '^l	' "$labels") labels in $labels" >&2
