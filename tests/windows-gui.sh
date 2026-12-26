#!/bin/sh
# tests/windows-gui.sh DIR: of the Windows programs in DIR, the one with a window is marked as such (Windows opens a
# console for any other), and those for the terminal are not. Reads the .exe, runs nothing.
set -eu
# the subsystem, in the file's own header: 2 a program with windows, 3 one for the console
subsystem() {
    at=$(od -An -tu4 -j60 -N4 "$1" | tr -d ' ')
    od -An -tu2 -j$((at + 92)) -N2 "$1" | tr -d ' '
}
bad=0
for want in lopan-app:2 lopan:3 lopan-agent:3 lopan-ts:3; do
    exe=$1/${want%:*}.exe
    got=$(subsystem "$exe")
    [ "$got" = "${want#*:}" ] || { echo "FAIL $exe: subsystem $got, not ${want#*:}"; bad=1; }
done
[ $bad = 0 ] && echo "windows: only lopan-app.exe is a program with a window"
exit $bad
