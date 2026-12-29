#include "lopan.h"

#include "viewer_html.h" /* generated from src/viewer.html (see the justfile) */

/*
 * The viewer page: src/viewer.html with the map's data in place of
 * its __LOPAN_DATA__ marker, as JSON:
 *
 *   name    of the project
 *   kinds   node kinds, types: edge types (the records hold indexes)
 *   nodes   in depth-first order (so a subtree is a range), each
 *           [parent, kind, name, id, x, y, w, h, head, ncol, colw,
 *            file, line0, line1, label, stale, changed]
 *   edges   [src, dst, type, count]
 *   refs    mentions matched to another node: [src, dst, line, column,
 *           length], the last two in bytes of that line
 *   files   the text of every file that has text; nodes point into it
 *   paint   per file, how to colour it: line, column, length, class, ...
 *           (when the project is at hand; classes as Paint_* in lopan.h)
 */

#define DATA_MARKER "__LOPAN_DATA__"

internal u32 intern(String8 *table, u32 *count, String8 s) {
    for (u32 i = 0; i < *count; i++)
        if (Str8Match(table[i], s))
            return i;
    table[*count] = s;
    return (*count)++;
}

#define FILES_ASKED 64

/* the texts of the next files from order[*at] on, asked of a project served elsewhere in one question; *at: where
 * they end. False if they didn't come */
internal b32 ask_texts(Index *ix, Project *proj, u32 *order, u32 *at) {
    String8 paths[FILES_ASKED];
    u32 count = 0;
    for (; *at < ix->node_count && count < FILES_ASKED; (*at)++) {
        Node *n = &ix->nodes[order[*at]];
        if (n->kind_id == Kind_File && n->line1)
            paths[count++] = n->id;
    }
    return Proj_Fetch(proj, paths, count);
}

b32 Html_Write(Index *ix, String8 root, Project *proj, Out *o) {
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 page = Str8(viewer_html, viewer_html_len);
    usize at = Str8FindSubstr(page, Str8Lit(DATA_MARKER));
    if (at == STR8_NOT_FOUND)
        OS_Die(Str8Lit("viewer.html has no data marker"));
    OutStr(o, Str8Prefix(page, at));

    u32 *order = Idx_PreOrder(ix, scratch.arena);
    u32 *num = PushArrayNoZero(scratch.arena, u32, ix->node_count);
    i32 *file = PushArrayNoZero(scratch.arena, i32, ix->node_count);
    for (u32 k = 0; k < ix->node_count; k++)
        num[order[k]] = k;

    String8 *kinds = PushArrayNoZero(scratch.arena, String8, ix->node_count + 1); /* as many as there are, at most */
    String8 *types = PushArrayNoZero(scratch.arena, String8, ix->edge_count + 1);
    u32 kind_count = 0, type_count = 0;

    Out files = OutMake(), paint = OutMake();
    u32 file_count = 0, stale_files = 0;
    /* its files are not on this disk, or not at `root` */
    b32 served = proj && Proj_IsRemote(proj);
    b32 hash_is_text = !proj || (Proj_Can(proj) & Source_Files); /* else it may be of anything */
    u32 asked = 0;
    b32 whole = b_true;
    OutStr(o, Str8Lit("{\"v\":1,\"name\":"));
    OutJson(o, ix->node_count ? ix->nodes[ix->root].name : Str8(0, 0));
    OutStr(o, Str8Lit(",\n\"nodes\":[\n"));
    for (u32 k = 0; k < ix->node_count && whole; k++) {
        u32 i = order[k];
        Node *n = &ix->nodes[i];
        u32 kind = intern(kinds, &kind_count, n->kind);

        file[i] = n->parent != NODE_NONE ? file[n->parent] : -1;
        if (served && k == asked)
            whole = ask_texts(ix, proj, order, &asked);
        if (n->kind_id == Kind_File) {
            file[i] = -1;
            if (n->line1) {
                ArenaTemp t = ArenaTempBegin(scratch.arena);
                String8 text =
                    served ? Proj_Text(proj, n->id) : OS_FileRead(t.arena, Str8PathJoin(t.arena, root, n->id));
                if (hash_is_text && !Str8Match(HashToHex(t.arena, HashBytes(text)), n->hash))
                    stale_files++;
                if (file_count) {
                    OutStr(&files, Str8Lit(",\n"));
                    OutStr(&paint, Str8Lit(",\n"));
                }
                OutJson(&files, text);
                OutStr(&paint, Str8Lit("["));
                if (proj) {
                    u32 count;
                    Paint *pt = Proj_Paint(proj, n->id, &count);
                    for (u32 q = 0; q < count; q++)
                        OutF(&paint, "%s%u,%u,%u,%u", q ? "," : "", pt[q].line, pt[q].col, pt[q].len, pt[q].cls);
                }
                OutStr(&paint, Str8Lit("]"));
                file[i] = (i32)file_count++;
                ArenaTempEnd(t);
            }
        }
        OutF(o, "[%d,%u,", n->parent == NODE_NONE ? -1 : (i32)num[n->parent], kind);
        OutJson(o, n->name);
        OutStr(o, Str8Lit(","));
        OutJson(o, n->id);
        f64 v[5] = { n->x, n->y, n->w, n->h, n->head };
        for (u32 q = 0; q < 5; q++) {
            OutStr(o, Str8Lit(","));
            OutF2(o, v[q]);
        }
        OutF(o, ",%u,%u,%d,%u,%u,", n->ncol, n->colw, file[i], n->line0, n->line1);
        OutJson(o, n->label);
        OutF(o, ",%d,%d]%s\n", n->label_stale ? 1 : 0, Idx_Attr(ix, i, Str8Lit("changed")).size ? 1 : 0,
             k + 1 < ix->node_count ? "," : "");
    }
    OutStr(o, Str8Lit("],\n\"edges\":[\n"));
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        u32 type = intern(types, &type_count, e->type);
        OutF(o, "[%u,%u,%u,%u]%s", num[e->src], num[e->dst], type, e->count, i + 1 < ix->edge_count ? "," : "");
        if (i % 12 == 11)
            OutStr(o, Str8Lit("\n"));
    }
    OutStr(o, Str8Lit("],\n\"refs\":[\n"));
    {
        b32 first = b_true;
        for (u32 i = 0; i < ix->ref_count; i++) {
            Ref *r = &ix->refs[i];
            if (r->src == r->dst)
                continue; /* a definition's own name */
            OutF(o, "%s[%u,%u,%u,%u,%u]", first ? "" : ",", num[r->src], num[r->dst], r->line, r->col,
                 (u32)r->name.size);
            first = b_false;
            if (i % 12 == 11)
                OutStr(o, Str8Lit("\n"));
        }
    }
    OutStr(o, Str8Lit("],\n\"kinds\":["));
    for (u32 i = 0; i < kind_count; i++) {
        if (i)
            OutStr(o, Str8Lit(","));
        OutJson(o, kinds[i]);
    }
    OutStr(o, Str8Lit("],\n\"types\":["));
    for (u32 i = 0; i < type_count; i++) {
        if (i)
            OutStr(o, Str8Lit(","));
        OutJson(o, types[i]);
    }
    OutStr(o, Str8Lit("],\n\"files\":[\n"));
    OutStr(o, OutString(&files));
    OutStr(o, Str8Lit("\n],\n\"paint\":[\n"));
    OutStr(o, OutString(&paint));
    OutStr(o, Str8Lit("\n]}"));

    OutStr(o, Str8Skip(page, at + sizeof(DATA_MARKER) - 1));
    if (stale_files)
        OS_EPrintF("warning: %u files changed since the index was made; their text may not line up\n", stale_files);
    ArenaRelease(files.arena);
    ArenaRelease(paint.arena);
    ScratchRelease(scratch);
    return whole;
}
