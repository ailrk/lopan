#!/bin/sh
# disk.sh COMMAND...: runs a command with its temporary files on a disk like a Mac's, on Linux and without root:
# `A` and `a` are one file there, and a name that isn't UTF-8 is refused. (A tmpfs of Linux 6.13 or newer that folds
# case, mounted for this command alone, in a namespace of its own; the command is the same user as before.)
# Exits 77 if this system can't: too old a kernel, or namespaces are not allowed.
# shellcheck disable=SC2016 # what is quoted is for the shell inside
set -eu
[ $# -gt 0 ] || { echo "disk.sh COMMAND..." >&2; exit 2; }
disk=$(mktemp -d)
trap 'rmdir "$disk"' EXIT
can='mount -t tmpfs -o casefold,strict_encoding none "$1" && mkdir "$1/t" && chattr +F "$1/t"'
if ! said=$(unshare -Urm sh -c "$can" sh "$disk" 2>&1); then
    echo "no disk like a Mac's here: $said" >&2
    exit 77
fi
code=0
unshare -Urm sh -c "$can"' && uid=$2 gid=$3 && export TMPDIR="$1/t" && shift 3 &&
    exec unshare -U --map-user="$uid" --map-group="$gid" "$@"' sh "$disk" "$(id -u)" "$(id -g)" "$@" || code=$?
exit $code
