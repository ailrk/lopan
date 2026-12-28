#!/bin/sh
# full-source.sh [find] serve: a source (docs/remote.md) of two files, one.txt and two.txt, that says its index whole every time
# (`full`), though nothing changed. From the second one on it sends two.txt's text along.
tab=$(printf '\t')
times=0
finds=""
[ "$1" = find ] && finds="${tab}find" # and that it can be asked for what is not on the map
say() { # WORD BODY
    printf '%s\t%s\n%s' "$1" "$(printf '%s' "$2" | wc -c | tr -d ' ')" "$2"
}
text() { # NAME COLOUR
    printf 't\t%s.txt\t%s, line 1\\n%s, line 2\\n\t1\\t1\\t3\\t%s\\n\t' "$1" "$1" "$1" "$2"
}
nl='
'
while IFS="$tab" read -r word size; do
    body=""
    [ "${size:-0}" -gt 0 ] && body=$(dd bs=1 count="$size" 2> /dev/null)
    case "$word" in
        hello) say ok "3${tab}full" ;;
        open) say ok "/x${tab}full$finds" ;;
        refresh) say ok "1${tab}0${tab}0" ;;
        index-delta)
            times=$((times + 1))
            index="full $times${nl}lopan${tab}1${nl}n${tab}.${tab}${tab}dir${tab}h${tab}0${tab}0${tab}x"
            for name in one two; do
                index="$index${nl}n${tab}$name.txt${tab}.${tab}file${tab}h$name${tab}1${tab}2${tab}$name.txt"
            done
            [ "$times" -gt 1 ] && index="$index${nl}$(text two 2)"
            say ok "$index$nl" ;;
        files)
            answer=""
            case "$body" in *one.txt*) answer="$answer$(text one 1)$nl" ;; esac
            case "$body" in *two.txt*) answer="$answer$(text two 2)$nl" ;; esac
            say ok "$answer" ;;
        quit) exit 0 ;;
        *) say no "?" ;;
    esac
done
