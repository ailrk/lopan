#!/bin/sh
# lopan-code-files.sh DIR: the files that read a folder of code, of the lopan-code in DIR, for a program that has them in it
# (dist/lopan-one, the web page, tests/ways.c). Its justfile says which they are.
set -eu
for f in $(just --justfile "$1/justfile" --working-directory "$1" --evaluate code); do echo "$1/$f"; done
