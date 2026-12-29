#!/bin/sh
# release.sh: what decides whether a release may go out (tools/release-*.sh), and whether ci tests a commit again
# (tools/ci-tested.sh), with a made-up GitHub. Prints a line
# `ok` or `FAIL` for each case.
set -eu
fails=0
root=$(cd "$(dirname "$0")/.." && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
check() { if [ "$2" = "$3" ]; then echo "ok    release: $1"; else printf 'FAIL  release: %s\n  want: %s\n  got:  %s\n' "$1" "$2" "$3"; fails=$((fails + 1)); fi; }

# gh, as release-ready.sh asks it: $RUN is the run there is, $FILES the names of its files
mkdir "$t/bin"
cat > "$t/bin/gh" <<'X'
#!/bin/sh
[ "$RUN" != down ] || exit 1
case "$*" in
*/ci.yml/runs*head_sha=c0ffee*) [ -z "$RUN" ] || echo "$RUN" ;;
*/release-try.yml/runs*'"release-try c0ffee"'*'!= "skipped"'*) [ -z "$TRIED" ] || echo "$TRIED" ;;
*/runs/77/artifacts*) printf '%s\n' $FILES ;;
*) echo "not asked for like this: $*" >&2; exit 1 ;;
esac
X
chmod +x "$t/bin/gh"
all="linux-x86_64 macos-arm64 windows-x86_64 sums"
ready() { # RUN FILES
    out=$(RUN=$1 FILES=$2 PATH="$t/bin:$PATH" GITHUB_REPOSITORY=o/r GITHUB_SERVER_URL=https://host \
        sh "$root/tools/release-ready.sh" c0ffee 2> "$t/said") && echo "goes on:$out" || echo "stops:$out"
}
check "a good run of this commit: its files are taken" "goes on:run=77" "$(ready "77 completed success" "$all")"
check "never a run of this commit stops it" "stops:" "$(ready "" "")"
check "a run that is still going stops it" "stops:" "$(ready "77 in_progress null" "$all")"
check "a red one stops it" "stops:" "$(ready "77 completed failure" "$all")"
check "files that GitHub has thrown away stop it" "stops:" "$(ready "77 completed success" "linux-x86_64 windows-x86_64 sums")"
check "and it says which" 1 "$(grep -c "^::error::not released: .*no file macos-arm64 any more" "$t/said")"
check "no answer from GitHub stops it" "stops:" "$(ready down "")"

tried() { # THE REHEARSAL's status and conclusion
    TRIED=$1 RUN="${2:-}" PATH="$t/bin:$PATH" GITHUB_REPOSITORY=o/r sh "$root/tools/release-tried.sh" c0ffee 2> "$t/said" && echo yes || echo no
}
check "a rehearsal that went well: it may go out" yes "$(tried "completed success")"
check "a red one: no" no "$(tried "completed failure")"
check "one that is still going: no" no "$(tried "in_progress null")"
check "none: no" no "$(tried "")"
check "no answer about it: no" no "$(tried "" down)"
check "and it says that, not that there was none" 1 "$(grep -c "could not be asked for the rehearsal" "$t/said")"

files() { # a good set, made anew
    rm -rf "$t/out" "$t/sums"
    mkdir "$t/out" "$t/sums"
    for f in linux-x86_64.tar.gz macos-arm64.tar.gz windows-x86_64.zip; do echo "$f" > "$t/out/lopan-1.2.3-$f"; done
    (cd "$t/out" && sha256sum lopan-*) > "$t/sums/SHA256SUMS"
    echo c0ffee > "$t/sums/COMMIT"
}
whole() { sh "$root/tools/release-check.sh" "$t/out" "$t/sums" "${1:-1.2.3}" "${2:-c0ffee}" > "$t/said" 2>&1 && echo yes || echo no; }
files
check "three whole archives of this commit" yes "$(whole)"
check "the checksums go out with them" yes "$([ -s "$t/out/SHA256SUMS" ] && echo yes)"
files
check "of another commit: no" no "$(whole 1.2.3 beef)"
check "of another version: no" no "$(whole 1.2.4)"
echo more >> "$t/out/lopan-1.2.3-macos-arm64.tar.gz"
check "one that was changed: no" no "$(whole)"
files
rm "$t/out/lopan-1.2.3-macos-arm64.tar.gz"
check "one that is missing: no" no "$(whole)"
files
echo x > "$t/out/lopan-1.2.3-other.zip"
check "one too many: no" no "$(whole)"

# a commit another branch had green: $RUNS are its good runs, $JOBS_N the jobs of run N
cat > "$t/bin/gh" <<'X'
#!/bin/sh
case "$*" in
*/ci.yml/runs*head_sha=${GOOD:-c0ffee}*event=push*status=success*) [ "$RUNS" != down ] && printf '%s\n' $RUNS ;;
*/ci.yml/runs*head_sha=*event=push*status=success*) ;;
*/runs/[12]/jobs*) n=${4#*/runs/}; eval "printf '%b' \"\$JOBS_${n%/jobs}\"" ;;
*) echo "not asked for like this: $*" >&2; exit 1 ;;
esac
X
again() { # RUNS JOBS_1 [JOBS_2]
    RUNS=$1 JOBS_1=$2 JOBS_2=${3:-} PATH="$t/bin:$PATH" GITHUB_REPOSITORY=o/r GITHUB_SERVER_URL=https://host \
        sh "$root/tools/ci-tested.sh" "${COMMIT:-c0ffee}" format linux 2> "$t/said"
}
good='success tested\nsuccess format\nsuccess linux (x86)\nsuccess linux (arm)\nskipped macos\n'
check "tested on another branch, every job good: not again" yes "$(again 1 "$good")"
check "and it says where" "::notice::tested already, not run again: https://host/o/r/actions/runs/1" "$(cat "$t/said")"
check "never tested: it is" no "$(again "" "")"
check "a job was skipped there: it is tested" no "$(again 1 'success format\nskipped linux\n')"
check "one of a matrix was: it is tested" no "$(again 1 'success format\nsuccess linux (x86)\nskipped linux (arm)\n')"
check "a job isn't there: it is tested" no "$(again 1 'success format\nsuccess linux-two\n')"
check "the newest run skipped it, an older one is good: not again" yes "$(again "1 2" 'skipped format\nskipped linux\n' "$good")"
check "no answer from GitHub: it is tested" no "$(again down "")"

# the version, before there is a tag
if command -v git > /dev/null 2>&1; then
    mkdir -p "$t/p/tools"
    cp "$root/tools/release-version.sh" "$t/p/tools/"
    echo 1.2.3 > "$t/p/VERSION"
    git -C "$t/p" init -q
    git -C "$t/p" -c user.name=t -c user.email=t@t commit -q --allow-empty -m x
    said() { printf '%b' "$1" > "$t/p/CHANGELOG.md"; sh "$t/p/tools/release-version.sh"; }
    commit=$(git -C "$t/p" rev-parse --short=7 HEAD)
    since() { # FILE: a commit that changes it, after one that was tested
        old=$(git -C "$t/p" rev-parse HEAD)
        mkdir -p "$t/p/$(dirname "$1")"
        echo "$old" >> "$t/p/$1"
        git -C "$t/p" add "$1"
        git -C "$t/p" -c user.name=t -c user.email=t@t commit -q -m x
        (cd "$t/p" && GOOD=$old COMMIT=$(git rev-parse HEAD) && export GOOD COMMIT && again 1 "$good")
    }
    check "tested but for the changelog: not again" yes "$(since CHANGELOG.md)"
    check "but for a page of docs/: not again" yes "$(since docs/a/b.md)"
    check "but for the code: it is tested" no "$(since src/a.c)"
    check "but for words that lie with the tools: it is tested" no "$(since tools/README.md)"
    check "but for a file nobody knows: it is tested" no "$(since VERSION.txt)"
    git -C "$t/p" reset -q --hard "$commit"
    check "a release's commit: the number alone" 1.2.3 "$(said '# C\n\n## Unreleased\n\n## 1.2.3\n\n- a\n')"
    check "something unreleased: its commit, too" "1.2.3+$commit" "$(said '# C\n\n## Unreleased\n\n- b\n\n## 1.2.3\n\n- a\n')"
    check "the number not in the changelog yet: its commit, too" "1.2.3+$commit" "$(said '# C\n\n## Unreleased\n\n## 1.2.2\n\n- a\n')"
fi

# the sources of lopan-code are fetched into their folder, though a git hook that builds has said another repository in GIT_DIR
if command -v git > /dev/null; then
    mkdir -p "$t/gh/o" "$t/w/tools"
    for r in "$t/gh/o/code" "$t/w"; do
        git init -q "$r"
        echo "$r" > "$r/whose"
        git -C "$r" add whose
        git -C "$r" -c user.name=t -c user.email=t@t commit -qm one
    done
    of=$(git -C "$t/gh/o/code" rev-parse HEAD) ours=$(git -C "$t/w" rev-parse HEAD)
    printf '{\n  "nodes": {\n    "lopan-code": {\n      "locked": {\n        "owner": "o",\n        "repo": "code",\n        "rev": "%s"\n      }\n    }\n  }\n}\n' "$of" > "$t/w/flake.lock"
    cp "$root/tools/lopan-code.sh" "$t/w/tools/"
    printf '[url "file://%s/gh/"]\n\tinsteadOf = https://github.com/\n[protocol "file"]\n\tallow = always\n' "$t" > "$t/gitconfig"
    (cd "$t/w" && LOPAN_CODE='' GIT_CONFIG_GLOBAL=$t/gitconfig GIT_DIR=$t/w/.git GIT_WORK_TREE=$t/w sh tools/lopan-code.sh "$t/w/dist/src") > "$t/said" 2>&1 || cat "$t/said"
    check "lopan-code is fetched within a git hook: into its own folder" "$of $t/gh/o/code" "$(git -C "$t/w/dist/src" rev-parse HEAD) $(cat "$t/w/dist/src/whose" 2> /dev/null)"
    check "... and the repository around it stays as it is" "$ours $t/w" "$(git -C "$t/w" rev-parse HEAD) $(cat "$t/w/whose")"
fi

# on Windows just's own path has backslashes, which a shell takes out: `just build` calls it again, for lopan-code
if command -v just > /dev/null; then
    mkdir -p "$t/far\\bin" && cp -L "$(command -v just)" "$t/far\\bin/just.exe"
    (cd "$root" && "$t/far\\bin/just.exe" --dry-run code) > "$t/said" 2>&1 || true
    check "just is called again by a path that any shell takes" "\"$t/far/bin/just.exe\" --justfile" "$(grep -o '[^ ]*just[.]exe[^ ]* --justfile' "$t/said")"
fi

[ "$fails" = 0 ] && echo "release: all passed" || { echo "release: $fails failed"; exit 1; }
