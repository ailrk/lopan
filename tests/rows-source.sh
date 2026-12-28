#!/bin/sh
# rows-source.sh: a source of one node, whose page is the file ROWS, a row `ID VALUE` a line. A row can be changed:
# its edit id has the row's id and the value as it was shown; its key only says which line it is on, as a source's
# may. With ROWS_TAB=1 it is a tab with a panel, a row's key is its id, and the panel has its value to change, too.
# With ROWS_HIDDEN=1 the panel hides the value, and shows it when asked to (shown); what is asked of the panel is noted in ROWS.asked.
# What is written is noted in ROWS.wrote, a line `ID VALUE`. For tests/run.sh.
tab=$(printf '\t')

answer() { # STATUS BODY
    printf '%s\t%s\n%s' "$1" "$(printf '%s' "$2" | wc -c | tr -d ' ')" "$2"
}

page() {
    text="" spans="" line=1
    while read -r id value; do
        long=$((${#id} + 1 + ${#value}))
        text="$text$id $value\\n"
        key=l$line
        [ "${ROWS_TAB:-}" = 1 ] && key=$id
        spans="$spans$line\\t1\\t$long\\t2\\t$key\\trow $id\\t\\te:$id:$value\\n"
        line=$((line + 1))
    done < "$ROWS"
    printf 't\ta\t%s\t%s\t\t%s\n.' "$text" "$spans" "1${ROWS_TAB:+${tab}rows}"
}

panel() { # KEY N SHOWN: about that row
    text="" spans=""
    if [ "${ROWS_HIDDEN:-}" = 1 ]; then
        echo "$1|$2|$3" >> "$ROWS.asked"
        value=$(sed -n "s/^$1 //p" "$ROWS")
        [ "$3" = shown ] && printf 't\ta\t%s\\n\t1\\t1\\t%s\\t2\\t\\t%s\\n\t\t1\trows\tpanel\t%s\t%s\tshown\n.' "$value" "${#value}" "it is $value" "$1" "$2"
        [ "$3" = shown ] || printf 't\ta\thidden\\n\t1\\t1\\t6\\t1\\t\\t\\t\\t\\t\\t\\t\\t\\tshown\\n\t\t1\trows\tpanel\t%s\n.' "$1"
        return
    fi
    while read -r id value; do
        [ "$id" = "$1" ] && text="value $value\\n" spans="1\\t7\\t${#value}\\t2\\t\\t\\t\\te:$id:$value\\n"
    done < "$ROWS"
    printf 't\ta\t%s\t%s\t\t1\trows\tpanel\t%s\n.' "$text" "$spans" "$1"
}

while IFS= read -r head; do
    word=${head%%"$tab"*}
    size=${head#*"$tab"}
    body=$(dd bs=1 count="${size:-0}" 2> /dev/null)
    case "$word" in
        hello) answer ok "3${tab}rows" ;;
        open) answer ok "/x${tab}rows" ;;
        refresh) answer ok "1${tab}0${tab}0" ;;
        index-delta)
            opens="pages${tab}1"
            [ "${ROWS_TAB:-}" = 1 ] && opens="tabs${tab}rows\\t1\\t\\tpanel"
            answer ok "full 1
lopan${tab}1
n${tab}.${tab}${tab}dir${tab}h${tab}0${tab}0${tab}rows
n${tab}a${tab}.${tab}file${tab}h${tab}1${tab}2${tab}people
a${tab}a${tab}$opens
" ;;
        files)
            case "$body" in
                *"${tab}panel${tab}"*) all=$(panel "$(printf '%s' "$body" | cut -f5)" "$(printf '%s' "$body" | cut -f6)" "$(printf '%s' "$body" | cut -f7)") ;;
                *) all=$(page) ;;
            esac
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
