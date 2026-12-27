#!/bin/sh
# shots.sh [NAME...]: the pictures of the web page (web/img), light and dark, taken by lopan itself; all, or those named.
#
#   GYT=DIR web/shots.sh        after `just build`
#
# GYT is a checkout of github.com/ailrk/gyt, a small C project: the places shown below are in it. It and lopan's own
# source are taken at fixed commits, so that a picture changes only when lopan does.
#
# The picture `with` is of a program that draws its own map, and is taken only if these say which:
#   WITH_PROGRAM   the program        WITH_PLACE    what it shows
#   WITH_SCRIPT    what to do in the window before the picture (the commands: src/app_script.c)
# The picture `editor` is of the editor on such a map: EDITOR_PLACE and EDITOR_SCRIPT, with the same WITH_PROGRAM.
#
# Needs git, ImageMagick (magick), and a checkout of lopan with its tags (LOPAN_AT). No window is opened, and nothing of yours is read or written.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
app=${LOPAN_APP:-$here/dist/lopan-app}
lopan=${LOPAN:-$here/dist/lopan}
out=${OUT:-$here/web/img}
GYT_AT=6aca700
LOPAN_AT=v0.7.0

t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
export XDG_STATE_HOME="$t/state" XDG_CACHE_HOME="$t/cache" XDG_CONFIG_HOME="$t/config"
unset LOPAN_SETTINGS LOPAN_HOME                             # they would lead to your own, and a theme is set below
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1    # nor your git's settings and hooks
mkdir -p "$out"

copy() { # REPO COMMIT NAME: a copy of its own, with its history
    [ -d "$t/$3" ] && return
    git clone -q --shared "$1" "$t/$3"
    git -C "$t/$3" -c advice.detachedHead=false checkout -q "$2"
}

look="sh sleep 1; refresh; wait 1" # what changed is taken in
rest="wait 2"                      # moves and fades end

take() { # NAME PLACE SCRIPT [ARG...]: the script, then a picture, in each theme
    name=$1 place=$2 script=$3
    shift 3
    for theme in light dark; do
        rm -rf "$t/state" "$t/config"
        "$app" "$place" "$@" --size 1400x860 --script "set theme $theme; $look; $script; $rest; shot $t/$name.png" ||
            { echo "$name, $theme: not taken" >&2; exit 1; }
        [ $theme = light ] && end= || end=-dark
        magick "$t/$name.png" -define webp:method=6 -quality 82 "$out/$name$end.webp"
    done
    echo "$name"
}

wanted() { [ -z "$names" ] || case " $names " in *" $1 "*) ;; *) return 1 ;; esac; }
names=$*

need_gyt() { copy "${GYT:?a checkout of github.com/ailrk/gyt}" $GYT_AT gyt; }
need_lopan() { copy "$here" $LOPAN_AT lopan; }

if wanted overview; then need_gyt; take overview "$t/gyt" "fit"; fi
if wanted focus; then need_gyt; take focus "$t/gyt" "goto src/base/base_arena.c#ScratchGet"; fi
if wanted file; then need_gyt; take file "$t/gyt" "goto src/gyt/gyt_store.c"; fi
if wanted uses; then need_gyt; take uses "$t/gyt" "goto src/base/base_arena.c#ScratchGet; $rest; type j; $rest; type j"; fi
if wanted way; then need_gyt; take way "$t/gyt" "goto src/gyt/gyt_remote.c#Cmd_Pull; pick src/gyt/gyt_pack.c#Pack_Put; $rest; type w; $rest; zoom 0.95"; fi
if wanted trail; then
    need_gyt
    take trail "$t/gyt" "goto src/gyt/gyt_remote.c#Cmd_Pull; $rest; step src/gyt/gyt_merge.c#Cmd_Merge; $rest; step src/gyt/gyt_stage.c#Cmd_Commit; $rest; step src/gyt/gyt_index.c#Index_Save; $rest; type T; type w; $rest; zoom 0.85"
fi
if wanted all; then need_gyt; take all "$t/gyt" "fit; type L; wait 6"; fi
if wanted level; then need_gyt; take level "$t/gyt" "fit; layer level"; fi
if wanted 3d; then need_lopan; take 3d "$t/lopan/src" "layer level; set view 3d; goto view.c; $rest; zoom 0.62"; fi
if wanted interface; then need_lopan; take interface "$t/lopan/src" "goto gfx.c" --grain interface; fi
if wanted diff; then
    need_gyt
    [ -d "$t/edited/gyt" ] || { mkdir "$t/edited" && cp -r "$t/gyt" "$t/edited/gyt"; }
    file="$t/edited/gyt/src/gyt/gyt_pack.c"
    sed 's/^\( *\)st\.bytes   += list\[i\]\.pack\.data\.size + list\[i\]\.idx\.data\.size;/\1st.bytes     += list[i].pack.data.size;\
\1st.idx_bytes += list[i].idx.data.size;/' "$file" > "$t/changed.c"
    if cmp -s "$file" "$t/changed.c"; then
        echo "diff: the line to change is not in gyt_pack.c" >&2
        exit 1
    fi
    cp "$t/changed.c" "$file"
    take diff "$t/edited/gyt" "goto src/gyt/gyt_pack.c#Pack_Stats; $rest; move 503 474"
fi
if wanted follow; then
    need_gyt
    cat > "$t/say.sh" <<'X'
#!/bin/sh
# DIR LOPAN: a question, an agent at work, its answer, a test's result
"$2" tell "$1" --from you --prompt "why is gc slow on big repos?"
in=$(ls "$XDG_STATE_HOME"/lopan/inbox/*)
printf 'act\t%s\tclaude\tsrc/gyt/gyt_pack.c\treading gyt_pack.c\n' "$(date +%s)" >> "$in"
"$2" tell "$1" --from claude --at src/gyt/gyt_gc.c \
    '**gc_full** walks every pack twice: once in `reachable`, once to repack. Keeping the first walk would halve it.'
"$2" tell "$1" --from tests "prop_test: 412 passed"
X
    take follow "$t/gyt" "type f; sh sh $t/say.sh $t/gyt $lopan; $look; goto src/gyt/gyt_gc.c; $rest"
fi
if wanted with; then
    if [ -n "${WITH_PROGRAM:-}" ] && [ -n "${WITH_PLACE:-}" ]; then
        take with "$WITH_PLACE" "${WITH_SCRIPT:-fit}" --with "$(realpath "$WITH_PROGRAM")"
    else
        echo "with: left as it is, WITH_PROGRAM and WITH_PLACE are not set" >&2
    fi
fi
if wanted editor; then
    if [ -n "${WITH_PROGRAM:-}" ] && [ -n "${EDITOR_PLACE:-}" ] && [ -n "${EDITOR_SCRIPT:-}" ]; then
        take editor "$EDITOR_PLACE" "$EDITOR_SCRIPT" --with "$(realpath "$WITH_PROGRAM")"
    else
        echo "editor: left as it is, WITH_PROGRAM, EDITOR_PLACE and EDITOR_SCRIPT are not set" >&2
    fi
fi
