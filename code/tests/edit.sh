#!/bin/sh
# edit.sh LOPAN-CODE DIR VERB FIELD...   one operation on the project in DIR, asked of `lopan-code serve` as a window asks it
# edit.sh LOPAN-CODE DIR -               operations on stdin, one per line
# As `lopan edit`: prints the operations that undo it all; what there is to say goes to stderr. Stops at the first that is refused.
set -eu
LC_ALL=C # sizes are in bytes
export LC_ALL
code=$1 dir=$2
shift 2
ask() { printf '%s\t%d\n%s' "$1" "${#2}" "$2"; }
field() { printf '%s' "$1" | awk '{ gsub(/\\/, "&&"); gsub(/\t/, "\\t"); gsub(/\r/, "\\r"); printf "%s%s", (NR > 1 ? "\\n" : ""), $0 }'; }
nl='
'
if [ "$1" = - ]; then
    ops=$(cat)
else
    ops=$1
    shift
    for f in "$@"; do ops="$ops	$(field "$f")"; done
fi
undo="" failed=0
while [ -n "$ops" ]; do
    op=${ops%%"$nl"*}
    case "$ops" in *"$nl"*) ops=${ops#*"$nl"} ;; *) ops="" ;; esac
    [ -n "$op" ] || continue
    # DONE UNDO MESSAGE NOW, all on the last line: a field has no line's end of its own
    answer=$({ ask open "$(field "$dir")	"; ask edit "$op"; ask quit ""; } | "$code" serve | tail -n 1)
    rest=${answer#*	}
    back=${rest%%	*} rest=${rest#*	}
    message=${rest%%	*}
    undo="$back$undo" # the last operation's first
    [ -z "$message" ] || printf '%b\n' "$message" >&2
    case "$answer" in 1*) ;; *) failed=1; break ;; esac
done
printf '%b' "$undo"
exit $failed
