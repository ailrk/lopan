#!/bin/sh
# rows-source.sh: a source of one node, whose page is the file ROWS, a row `ID VALUE` a line. A row can be changed:
# its edit id has the row's id and the value as it was shown; its key only says which line it is on, as a source's
# may. What is written is noted in ROWS.wrote, a line `ID VALUE`. For tests/run.sh.
tab=$(printf '\t')

answer() { # STATUS BODY
    printf '%s\t%s\n%s' "$1" "$(printf '%s' "$2" | wc -c | tr -d ' ')" "$2"
}

page() {
    text="" spans="" line=1
    while read -r id value; do
        long=$((${#id} + 1 + ${#value}))
        text="$text$id $value\\n"
        spans="$spans$line\\t1\\t$long\\t2\\tl$line\\trow $id\\t\\te:$id:$value\\n"
        line=$((line + 1))
    done < "$ROWS"
    printf 't\ta\t%s\t%s\t\t1\n.' "$text" "$spans"
}

while IFS= read -r head; do
    word=${head%%"$tab"*}
    size=${head#*"$tab"}
    body=$(dd bs=1 count="${size:-0}" 2> /dev/null)
    case "$word" in
        hello) answer ok "3${tab}rows" ;;
        open) answer ok "/x${tab}rows" ;;
        refresh) answer ok "1${tab}0${tab}0" ;;
        index-delta) answer ok "full 1
lopan${tab}1
n${tab}.${tab}${tab}dir${tab}h${tab}0${tab}0${tab}rows
n${tab}a${tab}.${tab}file${tab}h${tab}1${tab}2${tab}people
a${tab}a${tab}pages${tab}1
" ;;
        files)
            all=$(page)
            answer ok "${all%.}" ;;
        edit) # write EDIT HASH TEXT
            id=$(printf '%s' "$body" | cut -f2 | cut -d: -f2)
            old=$(printf '%s' "$body" | cut -f2 | cut -d: -f3)
            new=$(printf '%s' "$body" | cut -f4)
            echo "$id $new" >> "$ROWS.wrote"
            sed "s/^$id .*/$id $new/" "$ROWS" > "$ROWS.new" && mv "$ROWS.new" "$ROWS"
            [ -f "$ROWS.then" ] && sh "$ROWS.then" # another program, at once after it
            answer ok "1${tab}write\\te:$id:$new\\t\\t$old${tab}written" ;;
        quit) exit 0 ;;
        *) answer no "not known" ;;
    esac
done
