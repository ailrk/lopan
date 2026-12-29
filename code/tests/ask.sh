#!/bin/sh
# ask.sh LOPAN-CODE DIR LINES...   LINES (as printf's %b has them) as one `edit` of the project in DIR; what is answered: DONE UNDO MESSAGE NOW
set -eu
LC_ALL=C # sizes are in bytes
export LC_ALL
body=$(printf '%b.' "$3") body=${body%.}
ask() { printf '%s\t%d\n%s' "$1" "${#2}" "$2"; }
{ ask open "$2	"; ask edit "$body"; ask quit ""; } | "$1" serve | tail -n 1
