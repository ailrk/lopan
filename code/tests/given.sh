#!/bin/sh
# given.sh LOPAN-CODE: a project somebody was given is looked at, and none of its commands runs. git runs what a repository's own
# configuration names (.git/config comes along with an archive or a shared folder): one project here names all of
# them, another is a clone that would fetch what is missing. Called by run.sh.
set -eu
code=$(realpath "$1")
near=$(dirname "$code")
command -v git > /dev/null 2>&1 || { echo "SKIP  given: there is no git"; exit 0; }
t=$(cd "$(mktemp -d)" && pwd -P)
trap 'rm -rf "$t"' EXIT
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config" SDL_VIDEODRIVER="${LOPAN_TEST_VIDEO:-dummy}"
export GIT_CONFIG_GLOBAL="$t/global" GIT_CONFIG_NOSYSTEM=1
unset CLAUDE_CODE_SESSION_ID CLAUDE_PID COPILOT_AGENT_SESSION_ID
fails=0
check() { if eval "$2"; then echo "ok    given: $1"; else echo "FAIL  given: $1"; fails=$((fails + 1)); fi; }
here=$(cd "$(dirname "$0")" && pwd)
layers() { python3 "$here/layers.py" "$code" "$@"; }
ran() { sort -u "$t/ran" 2> /dev/null | tr '\n' ' '; }

# NAME WHAT: a command that says that it ran, and then does WHAT
command_of() { printf '#!/bin/sh\necho "%s" >> "%s/ran"\n%s\n' "$1" "$t" "$2" > "$t/$1"; chmod +x "$t/$1"; }
command_of fsmonitor 'printf "/\0"'
command_of in-submodule 'printf "/\0"'
command_of textconv 'cat "$1"'
command_of clean cat
command_of process 'exit 1'
command_of odd-clean cat
command_of lfs-extension cat
command_of named-hook cat
for name in external driver gpg fetch hook; do command_of $name 'exit 1'; done
# the user's own filters: one of theirs, and one that runs what the repository's configuration says, as git-lfs does
printf '#!/bin/sh\necho mine >> "%s/theirs"\ntr a-z A-Z\n' "$t" > "$t/mine"
printf '#!/bin/sh\nx=$(git config lfs.extension.x.clean) && exec "$x"\ncat\n' > "$t/lfs"
chmod +x "$t/mine" "$t/lfs"
git config --global user.name t; git config --global user.email t@example.com; git config --global init.defaultBranch main
git config --global protocol.file.allow always
git config --global filter.mine.clean "$t/mine"; git config --global filter.lfs.clean "$t/lfs"

# ---- one that names all there is ----
p=$t/p
git init -q "$t/sub"; echo 'int s(void) { return 1; }' > "$t/sub/s.c"; git -C "$t/sub" add .; git -C "$t/sub" commit -qm s
git init -q "$p"
git -C "$p" submodule --quiet add "$t/sub" sub 2> /dev/null
printf '*.js filter=evil diff=evil\n*.txt filter=mine\n*.big filter=lfs\n' > "$p/.gitattributes"
printf 'export function one() {\n    return 1;\n}\n' > "$p/a.js"
printf 'int plain(void) {\n    return 1;\n}\n' > "$p/c.c"
echo 'as it was' > "$p/same.txt"; echo 'as it was' > "$p/other.txt"; echo big > "$p/x.big"
git -C "$p" add .
for n in 1 2 3; do echo "$n" > "$p/n"; echo "$n" > "$p/m"; git -C "$p" add n m; git -C "$p" commit -qm "$n"; done
sed 's/return 1/return 2/' "$p/a.js" > "$t/x"; cp "$t/x" "$p/a.js"
sed 's/return 1/return 2/' "$p/c.c" > "$t/x"; cp "$t/x" "$p/c.c"
echo 'and now' > "$p/other.txt"; echo bigger > "$p/x.big"; touch -t 202001010000 "$p/same.txt"
echo 'int s(void) { return 2; }' > "$p/sub/s.c"
mkdir "$t/hooks"; for h in post-index-change reference-transaction post-checkout pre-auto-gc; do cp "$t/hook" "$t/hooks/$h"; done
# (its last commit has a signature, which git may be told to have checked)
{
    git -C "$p" cat-file commit HEAD | sed '/^$/,$d'
    printf 'gpgsig -----BEGIN PGP SIGNATURE-----\n \n AAAA\n -----END PGP SIGNATURE-----\n\nsigned\n'
} > "$t/commit"
git -C "$p" reset -q --soft "$(git -C "$p" hash-object -t commit -w "$t/commit")"
# the files get another time than git knows, as in an unpacked archive: it then writes its index, and a hook may run
minute=10
older() { minute=$((minute + 1)); touch -t 2020010101$minute "$p/a.js" "$p/c.c" "$p/x.big" "$p/n"; rm -f "$t/ran"; }
set_in() { git -C "$1" config "$2" "$3"; }

# ---- each by itself: git runs it, lopan doesn't ----
each() { # NAME, WHAT GIT DOES, WHERE, SETTING
    if [ "$1" = hook ]; then value=$t/hooks; else value=$t/$1; fi
    set_in "$3" "$4" "$value"
    older
    # shellcheck disable=SC2086 # words
    git -C "$p" $2 > /dev/null 2>&1 || true
    by_git=$(ran) want="$1 "
    older
    layers "$p" --layer churn > "$t/idx" 2> "$t/err" || true
    check "$4 (git: $by_git; lopan: $(ran))" '[ "$by_git" = "$want" ] && [ ! -e "$t/ran" ] && grep -q "^a	n	churn	3" "$t/idx"'
    git -C "$3" config --unset "$4"
}
each fsmonitor status "$p" core.fsmonitor
each hook status "$p" core.hooksPath
each textconv diff "$p" diff.evil.textconv
each driver diff "$p" diff.evil.command
each external diff "$p" diff.external
each clean diff "$p" filter.evil.clean
each process diff "$p" filter.evil.process
each lfs-extension diff "$p" lfs.extension.x.clean
each in-submodule diff "$p/sub" core.fsmonitor
set_in "$p" log.showSignature true
each gpg log "$p" gpg.program

# ---- hooks that the configuration names (git 2.54 and later) ----
named() { # WHAT
    older
    git -C "$p" diff HEAD > /dev/null 2>&1 || true
    by_git=$(ran)
    [ -n "$by_git" ] || { echo "SKIP  given: this git runs no hook that is $1"; return 0; }
    older
    layers "$p" --layer churn > "$t/idx" 2> "$t/err" || true
    check "a hook that is $1 (git: $by_git; lopan: $(ran))" '[ ! -e "$t/ran" ] && grep -q "^a	c.c.*	changed	" "$t/idx"'
}
set_in "$p" hook.x.command "$t/named-hook"
set_in "$p" hook.x.event post-index-change
named "named in the configuration"
set_in "$p" hook.x.enabled true
set_in "$p" hook.post-index-change.enabled true
named "switched on there, too"
set_in "$p" hook.post-index-change.command "$t/named-hook"
named "beside one with the event's name"
git -C "$p" config --remove-section hook.post-index-change

# ---- and all at once ----
set_in "$p" core.hooksPath "$t/hooks"
set_in "$p" diff.evil.textconv "$t/textconv"
set_in "$p" diff.evil.command "$t/driver"
set_in "$p" diff.external "$t/external"
set_in "$p" diff.submodule diff
set_in "$p" gpg.program "$t/gpg"
set_in "$p" lfs.extension.x.clean "$t/lfs-extension"
set_in "$p/sub" core.fsmonitor "$t/in-submodule"
# (some through another file, which the configuration takes in)
printf '[filter "evil"]\n\tclean = %s\n\tprocess = %s\n\trequired = true\n' "$t/clean" "$t/process" > "$p/.git/more"
set_in "$p" include.path more
set_in "$p" core.fsmonitor "$t/fsmonitor"
older; rm -f "$t/theirs"

layers "$p" --layer churn --layer age --layer owner > "$t/idx" 2> "$t/err" || true
check "lopan scan and the layers that read git run nothing of the project's (ran: $(ran))" '[ ! -e "$t/ran" ]'
marked() { grep "^a	$1.*	changed	" "$t/idx" | wc -l | tr -d ' '; }
check "and git is asked all the same: what is not committed is marked, and what the log says is there" \
    '[ "$(marked c.c)" -ge 1 ] && grep -q "^a	n	churn	3" "$t/idx"'
check "a filter of the user's own is used: a file that is as it was is not marked, another is (it ran: $(sort -u "$t/theirs" 2>/dev/null))" \
    '[ -s "$t/theirs" ] && [ "$(marked same.txt)" = 0 ] && [ "$(marked other.txt)" -ge 1 ]'
check "of a file that only the project's filter could compare nothing is said" '[ "$(marked a.js)$(marked x.big)" = 00 ]'
if [ -x "$near/lopan-app" ]; then
    older
    "$near/lopan-app" "$p" --script "wait 1; goto a.js; print; type o; wait 1; goto c.c#plain; type o; refresh; wait 1; state" > /dev/null 2>&1 || true
    check "nor does the window (ran: $(ran))" '[ ! -e "$t/ran" ]'
fi
if [ -x "$near/lopan-agent" ]; then
    older
    echo '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"inside","arguments":{"by":"churn"}}}' |
        "$near/lopan-agent" mcp "$p" > "$t/agent" 2> /dev/null || true
    check "nor an agent's first question (ran: $(ran))" '[ ! -e "$t/ran" ] && grep -q churn "$t/agent"'
fi

# ---- a filter whose name can't be said on git's command line: nothing is compared at all ----
o=$t/odd
git init -q "$o"
echo '*.py filter=a=b' > "$o/.gitattributes"; echo 'x = 1' > "$o/b.py"
git -C "$o" add .; git -C "$o" commit -qm 1
printf '[filter "a=b"]\n\tclean = %s\n' "$t/odd-clean" >> "$o/.git/config"
echo 'x = 2' > "$o/b.py"; rm -f "$t/ran"
git -C "$o" diff > /dev/null 2>&1 || true
check "(git by itself runs it: $(ran))" '[ -e "$t/ran" ]'
rm -f "$t/ran"
"$code" scan "$o" > "$t/idx" 2> "$t/err" || true
check "a filter with = in its name runs neither (ran: $(ran))" '[ ! -e "$t/ran" ] && grep -q "^n	b.py	" "$t/idx"'

# ---- a clone without its past's folders: git would fetch them, by the command its address names ----
git -C "$p" config --unset core.hooksPath
git init -q "$t/whole"
mkdir "$t/whole/d"
for n in 1 2 3; do echo "$n" > "$t/whole/d/n"; echo "$n" > "$t/whole/d/m"; git -C "$t/whole" add .; git -C "$t/whole" commit -qm "$n"; done
git -C "$t/whole" config uploadpack.allowFilter true
if git clone -q --filter=tree:0 "file://$t/whole" "$t/part" 2> /dev/null; then
    set_in "$t/part" remote.origin.url "ext::$t/fetch"
    set_in "$t/part" protocol.ext.allow always
    rm -f "$t/ran"
    layers "$t/part" --layer churn > "$t/idx" 2> "$t/err" || true
    check "a clone that lacks something fetches nothing (ran: $(ran))" '[ ! -e "$t/ran" ] && grep -q "^n	d/n	" "$t/idx"'
fi
exit $fails
