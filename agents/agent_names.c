/*
 * What a place means that an agent names: a node id, path:line or a path, as everywhere; or a plain name, as people write it, and
 * then every definition that has it; or a module.
 *
 * Part of lopan_agent.c: included there, and not compiled by itself.
 */

#define NAMES_MOST 64 /* so many definitions of one name are taken together */

typedef struct {
    u32 at[NAMES_MOST];
    u32 count;
    b32 files; /* they are files or directories: asked is which files, not which functions */
} Names;

/* `Data.Map` names src/Data/Map.hs: a path without its ending, by points */
internal b32 is_module(String8 id, String8 text) {
    usize dot = Str8FindByteRev(id, '.');
    String8 path = dot == STR8_NOT_FOUND ? id : Str8Prefix(id, dot);
    if (path.size < text.size || (path.size > text.size && path.str[path.size - text.size - 1] != '/'))
        return b_false;
    for (usize i = 0; i < text.size; i++) {
        u8 a = text.str[i], b = path.str[path.size - text.size + i];
        if (a != b && !(a == '.' && b == '/'))
            return b_false;
    }
    return b_true;
}

/* what a text means: a place as Idx_Place takes it, or every definition of that name, or a module */
internal Names names_of(Index *ix, String8 text) {
    Names n = { 0 };
    text = Str8Trim(text);
    if (Str8Match(Str8Suffix(text, 2), Str8Lit("()")))
        text = Str8Prefix(text, text.size - 2);
    u32 at = Idx_Place(ix, text);
    if (at != NODE_NONE)
        n.at[n.count++] = at;
    for (u32 way = 0; way < 2 && !n.count && text.size; way++)
        for (u32 i = 0; i < ix->node_count && n.count < NAMES_MOST; i++) {
            Node *nd = &ix->nodes[i];
            b32 is = way ? nd->kind_id == Kind_File && is_module(nd->id, text)
                         : !is_between(nd) && Str8Match(nd->name, text);
            if (is)
                n.at[n.count++] = i;
        }
    for (u32 i = 0; i < n.count; i++)
        n.files |= ix->nodes[n.at[i]].kind_id == Kind_File || ix->nodes[n.at[i]].kind_id == Kind_Dir;
    return n;
}

/* the same, given as the argument `key`; none: said in o, with what is called alike */
internal Names names_named(Index *ix, String8 text, char const *key, Out *o) {
    Names n = { 0 };
    if (!text.size) {
        OutF(o, "`%s` is missing: a name (main), a node id (src/a.c#main), path:line, or a path.", key);
        return n;
    }
    n = names_of(ix, text);
    if (n.count)
        return n;
    OutF(o, "Nothing here is called %.*s.", Str8Expand(text));
    u32 said = 0;
    for (u32 i = 0; i < ix->node_count && said < 6; i++)
        if (!is_between(&ix->nodes[i]) && match_score(text, ix->nodes[i].name) >= 30)
            OutF(o, "%s%.*s", said++ ? ", " : " There is: ", Str8Expand(ix->nodes[i].id));
    OutStr(o, Str8Lit("\n"));
    return n;
}

internal Names names_arg(Index *ix, JVal *args, char const *key, Out *o) {
    b32 place = Str8Match(Str8C(key), Str8Lit("place"));
    return names_named(ix, Str8Trim(place ? main_field(args, "place", "name") : j_str(args, key)), key, o);
}

/* several of one name: which, as they are taken together */
internal void out_names(Index *ix, Arena *arena, Names const *n, Out *o) {
    if (n->count < 2)
        return;
    OutF(o, "%.*s is defined %u%s times, taken together: ", Str8Expand(ix->nodes[n->at[0]].name), n->count,
         n->count == NAMES_MOST ? " or more" : "");
    u32 k = 0;
    for (; k < n->count && k < 6; k++)
        OutF(o, "%s%.*s", k ? ", " : "", Str8Expand(where_of(ix, n->at[k], arena)));
    if (k < n->count)
        OutF(o, " and %u more", n->count - k);
    OutStr(o, Str8Lit("\n"));
}

/* The place a tool is asked about, one only; NODE_NONE, said in o, if there is none such. Of several with that name it is the first,
 * and that is said, too */
internal u32 place_arg(Index *ix, JVal *args, Out *o) {
    Names n = names_arg(ix, args, "place", o);
    if (!n.count)
        return NODE_NONE;
    if (n.count > 1) {
        OutF(o, "%.*s is defined %u times. This is the first; ask by id for another: ",
             Str8Expand(ix->nodes[n.at[0]].name), n.count);
        for (u32 i = 1; i < n.count && i < 7; i++)
            OutF(o, "%s%.*s", i > 1 ? ", " : "", Str8Expand(ix->nodes[n.at[i]].id));
        OutStr(o, n.count > 7 ? Str8Lit(", ...\n\n") : Str8Lit("\n\n"));
    }
    return n.at[0];
}
