#include "lopan_index.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

/* ---- output ---- */

Out OutMake(void) {
    Out o = { .arena = ArenaAlloc(GB(4)) };
    return o;
}

void OutFlush(Out *o) {
    if (!o->to || !o->arena->pos)
        return;
    OS_WriteAll(o->to, Str8(o->arena->base, o->arena->pos));
    ArenaClear(o->arena);
}

void OutStr(Out *o, String8 s) {
    if (!s.size)
        return;
    MemCopy(ArenaPushPackedNoZero(o->arena, s.size, 1), s.str, s.size);
    /* written out as it goes: an index of a big project is gigabytes of text */
    if (o->to && o->arena->pos >= MB(8))
        OutFlush(o);
}

void OutF(Out *o, char const *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (n < (int)sizeof(buf)) {
        OutStr(o, Str8(buf, Max(n, 0)));
        return;
    }
    ArenaTemp t = ScratchGet(&o->arena, 1);
    char *all = PushArrayNoZero(t.arena, char, (usize)n + 1);
    va_start(args, fmt);
    vsnprintf(all, (usize)n + 1, fmt, args);
    va_end(args);
    OutStr(o, Str8(all, n));
    ScratchRelease(t);
}

/* Without printf for what layouts hold, numbers within a rounding of a
 * hundredth: those are not near a halfway point, where only printf knows
 * which way it rounds. The rest it is given. */
void OutF2(Out *o, f64 v) {
    f64 r = v * 100;
    if (r > -1e12 && r < 1e12) {
        i64 c = (i64)(r < 0 ? r - 0.5 : r + 0.5);
        f64 off = r - (f64)c;
        if (off > -0.25 && off < 0.25 && (c != 0 || !signbit(v))) { /* (-0.00 too is printf's) */
            u8 buf[24], *p = buf;
            u64 m = c < 0 ? (u64)-c : (u64)c;
            if (c < 0)
                *p++ = '-';
            p = PutU64(p, m / 100);
            *p++ = '.';
            *p++ = (u8)('0' + m / 10 % 10);
            *p++ = (u8)('0' + m % 10);
            OutStr(o, Str8(buf, p - buf));
            return;
        }
    }
    OutF(o, "%.2f", v);
}

void OutU32(Out *o, u32 v) {
    u8 buf[12];
    OutStr(o, Str8(buf, PutU64(buf, v) - buf));
}

void OutField(Out *o, String8 s) {
    /* the four bytes that are written escaped; the rest, nearly all, pass at one look each */
    static char const *const escapes[256] = { ['\\'] = "\\\\", ['\t'] = "\\t", ['\n'] = "\\n", ['\r'] = "\\r" };
    usize from = 0;
    for (usize i = 0; i < s.size; i++) {
        char const *esc = escapes[s.str[i]];
        if (!esc)
            continue;
        OutStr(o, Str8Substr(s, from, i));
        OutStr(o, Str8(esc, 2));
        from = i + 1;
    }
    OutStr(o, Str8Substr(s, from, s.size));
}

/* length of the valid UTF-8 sequence at p (0 if it isn't one) */
internal u32 utf8_len(u8 const *p, usize left) {
    u8 c = p[0];
    u32 n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
    if (!n || n > left)
        return 0;
    for (u32 i = 1; i < n; i++)
        if ((p[i] & 0xc0) != 0x80)
            return 0;
    return n;
}

void OutJson(Out *o, String8 s) {
    OutStr(o, Str8Lit("\""));
    usize from = 0;
    for (usize i = 0; i < s.size;) {
        u8 c = s.str[i];
        char esc[8];
        int en = 0;
        u32 len = 1;
        if (c == '"')
            en = snprintf(esc, sizeof(esc), "\\\"");
        else if (c == '\\')
            en = snprintf(esc, sizeof(esc), "\\\\");
        else if (c == '\n')
            en = snprintf(esc, sizeof(esc), "\\n");
        else if (c == '\t')
            en = snprintf(esc, sizeof(esc), "\\t");
        else if (c < 0x20 || c == '<' || c == 0x7f)
            en = snprintf(esc, sizeof(esc), "\\u%04x", c);
        else if (c >= 0x80) {
            len = utf8_len(s.str + i, s.size - i);
            if (!len) {
                len = 1;
                en = snprintf(esc, sizeof(esc), "?");
            }
        }
        if (en) {
            OutStr(o, Str8Substr(s, from, i));
            OutStr(o, Str8(esc, en));
            from = i + len;
        }
        i += len;
    }
    OutStr(o, Str8Substr(s, from, s.size));
    OutStr(o, Str8Lit("\""));
}

String8 OutString(Out *o) {
    return Str8(o->arena->base, o->arena->pos);
}

/* ---- building ---- */

Index *Idx_Make(void) {
    Arena *arena = ArenaAlloc(GB(8));
    Index *ix = PushStruct(arena, Index);
    ix->arena = arena;
    ix->node_arena = ArenaAlloc(GB(4));
    ix->edge_arena = ArenaAlloc(GB(4));
    ix->attr_arena = ArenaAlloc(GB(2));
    ix->label_arena = ArenaAlloc(GB(1));
    ix->box_arena = ArenaAlloc(GB(2));
    ix->ref_arena = ArenaAlloc(GB(4));
    ix->nodes = (Node *)ix->node_arena->base;
    ix->edges = (Edge *)ix->edge_arena->base;
    ix->attrs = (Attr *)ix->attr_arena->base;
    ix->labels = (Label *)ix->label_arena->base;
    ix->boxes = (Box *)ix->box_arena->base;
    ix->refs = (Ref *)ix->ref_arena->base;
    ix->root = NODE_NONE;
    return ix;
}

void Idx_Release(Index *ix) {
    ArenaRelease(ix->node_arena);
    ArenaRelease(ix->edge_arena);
    ArenaRelease(ix->attr_arena);
    ArenaRelease(ix->label_arena);
    ArenaRelease(ix->box_arena);
    ArenaRelease(ix->ref_arena);
    Intern_Release(&ix->strings);
    ArenaRelease(ix->arena);
}

void Idx_AddRef(Index *ix, String8 type, String8 src, u32 line, u32 col, String8 name, String8 dst, b32 guess) {
    Ref *r = GrowStruct(ix->ref_arena, Ref);
    r->type = Intern_Keep(&ix->strings, type);
    r->src_id = Intern_Id(&ix->strings, src);
    r->name = Intern_Keep(&ix->strings, name);
    r->dst_id = Intern_Id(&ix->strings, dst);
    r->line = line;
    r->col = col;
    r->guess = guess;
    ix->ref_count++;
}

enum {
    BOX_COLUMNS_MAX = 4096,       /* columns side by side in one box */
    BOX_COLUMN_WIDTH_MAX = 65536, /* characters across one column */
};

internal NodeKind kind_of(String8 kind) {
    if (Str8Match(kind, Str8Lit("dir")))
        return Kind_Dir;
    if (Str8Match(kind, Str8Lit("file")))
        return Kind_File;
    if (Str8Match(kind, Str8Lit("group")))
        return Kind_Group;
    if (Str8Match(kind, Str8Lit("text")))
        return Kind_Text;
    if (Str8Match(kind, Str8Lit("namespace")))
        return Kind_Namespace;
    return Kind_Other;
}

internal EdgeType type_of(String8 type) {
    if (Str8Match(type, Str8Lit("call")))
        return Edge_Call;
    if (Str8Match(type, Str8Lit("use")))
        return Edge_Use;
    if (Str8Match(type, Str8Lit("import")))
        return Edge_Import;
    if (Str8Match(type, Str8Lit("declare")))
        return Edge_Declare;
    if (Str8Match(type, Str8Lit("cochange")))
        return Edge_Cochange;
    return Edge_Other;
}

void Idx_AddNode(Index *ix, String8 id, String8 parent, String8 kind, String8 name, String8 hash, u32 line0,
                 u32 line1) {
    Node *n = GrowStruct(ix->node_arena, Node);
    n->id = Intern_Keep(&ix->strings, id);
    n->parent_id = Intern_Keep(&ix->strings, parent);
    n->kind = Intern_Keep(&ix->strings, kind);
    n->kind_id = (u8)kind_of(kind);
    n->name = Intern_Keep(&ix->strings, name);
    n->hash = Str8Copy(ix->arena, hash);
    n->line0 = line0;
    n->line1 = line1;
    n->added = ix->adding != 0;
    ix->node_count++;
}

void Idx_AddEdge(Index *ix, String8 type, String8 src, String8 dst, u32 count, String8 how) {
    Edge *e = GrowStruct(ix->edge_arena, Edge);
    e->type = Intern_Keep(&ix->strings, type);
    e->type_id = (u8)type_of(type);
    e->src_id = Intern_Id(&ix->strings, src);
    e->dst_id = Intern_Id(&ix->strings, dst);
    e->how = Intern_Keep(&ix->strings, how);
    e->count = count;
    e->added = ix->adding != 0;
    ix->edge_count++;
}

void Idx_AddAttr(Index *ix, String8 id, String8 key, String8 value) {
    Attr *a = GrowStruct(ix->attr_arena, Attr);
    a->id = Intern_Id(&ix->strings, id);
    a->key = Intern_Keep(&ix->strings, key);
    a->value = Intern_Keep(&ix->strings, value);
    a->added = ix->adding != 0;
    ix->attr_count++;
}

void Idx_AddLabel(Index *ix, String8 id, String8 hash, String8 text) {
    Label *l = GrowStruct(ix->label_arena, Label);
    l->id = Intern_Keep(&ix->strings, id);
    l->hash = Str8Copy(ix->arena, hash);
    l->text = Str8Copy(ix->arena, text);
    ix->label_count++;
}

/* ---- what went wrong ---- */

/* the first thing wrong is kept; later ones are its consequences, mostly */
internal void idx_fail(Index *ix, char const *fmt, ...) __attribute__((format(printf, 2, 3)));
internal void idx_fail(Index *ix, char const *fmt, ...) {
    if (ix->error.size) {
        return;
    }
    char buf[600];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    ix->error = Str8Copy(ix->arena, Str8(buf, Clamp(0, n, (int)sizeof(buf) - 1)));
}

String8 Idx_Error(Index *ix) {
    return ix->error;
}

void Idx_ClearError(Index *ix) {
    ix->error = Str8(0, 0);
}

/* ---- reading ---- */

internal f64 to_f64(String8 s) {
    char buf[64];
    usize n = Min(s.size, sizeof(buf) - 1);
    MemCopy(buf, s.str, n);
    buf[n] = 0;
    return strtod(buf, 0);
}

void Idx_Parse(Index *ix, String8 text, String8 where) {
    u32 line_no = 0;
    b32 header = b_false;
    /* a line's fields, unescaped, until the index keeps what it keeps of them */
    ArenaTemp tmp = ScratchGet(0, 0);
    u64 tmp_from = tmp.arena->pos;
    while (text.size) {
        ArenaPopTo(tmp.arena, tmp_from);
        String8 line = Str8Eat(&text, '\n');
        line_no++;
        if (line.size && line.str[line.size - 1] == '\r')
            line.size--;
        if (!line.size)
            continue;
        /* most lines escape nothing: asked once of the line, not of each field */
        b32 escaped = Str8FindByte(line, '\\') != STR8_NOT_FOUND;
        String8 f[10];
        u32 nf = 0;
        while (nf < ArrayCount(f)) {
            usize tab = Str8FindByte(line, '\t');
            String8 field = tab == STR8_NOT_FOUND ? line : Str8Prefix(line, tab);
            f[nf++] = escaped ? Str8Unescape(tmp.arena, field) : field;
            if (tab == STR8_NOT_FOUND)
                break;
            line = Str8Skip(line, tab + 1);
        }
        String8 r = f[0];
        if (Str8Match(r, Str8Lit("lopan"))) {
            if (nf < 2 || Str8ToU64(f[1], 10) != 1) {
                idx_fail(ix, "%.*s: format version %.*s is not supported", Str8Expand(where),
                         Str8Expand(nf > 1 ? f[1] : Str8Lit("?")));
                break;
            }
            header = b_true;
            continue;
        }
        if (!header) {
            idx_fail(ix, "%.*s: not a lopan file (no `lopan 1` line)", Str8Expand(where));
            break;
        }
        if (Str8Match(r, Str8Lit("n")) && nf >= 8) {
            Idx_AddNode(ix, f[1], f[2], f[3], f[7], f[4], (u32)Str8ToU64(f[5], 10), (u32)Str8ToU64(f[6], 10));
        } else if (Str8Match(r, Str8Lit("e")) && nf >= 6) {
            Idx_AddEdge(ix, f[1], f[2], f[3], (u32)Str8ToU64(f[4], 10), f[5]);
        } else if (Str8Match(r, Str8Lit("r")) && nf >= 7) {
            Idx_AddRef(ix, f[1], f[2], (u32)Str8ToU64(f[3], 10), (u32)Str8ToU64(f[4], 10), f[5], f[6],
                       nf > 7 && Str8FindByte(f[7], 'g') != STR8_NOT_FOUND);
        } else if (Str8Match(r, Str8Lit("a")) && nf >= 4) {
            Idx_AddAttr(ix, f[1], f[2], f[3]);
        } else if (Str8Match(r, Str8Lit("l")) && nf >= 4) {
            Idx_AddLabel(ix, f[1], f[2], f[3]);
        } else if (Str8Match(r, Str8Lit("b")) && nf >= 9) {
            f64 at[5]; /* x y w h head */
            b32 numbers = b_true;
            for (u32 i = 0; i < ArrayCount(at); i++) {
                at[i] = to_f64(f[2 + i]);
                numbers = numbers && isfinite(at[i]);
            }
            /* nan and inf are no place: one would spread to all that is laid out beside it, and be saved with them */
            if (!numbers)
                continue;
            Box *b = GrowStruct(ix->box_arena, Box);
            b->id = Intern_Keep(&ix->strings, f[1]);
            b->x = at[0];
            b->y = at[1];
            b->w = at[2];
            b->h = at[3];
            b->head = at[4];
            /* how many columns a text is set in, and how wide each is, in characters. More than
             * these no text has; a source that says four billion is wrong, and every column is
             * gone through when the text is drawn */
            b->ncol = (u32)Min(Str8ToU64(f[7], 10), (u64)BOX_COLUMNS_MAX);
            b->colw = (u32)Min(Str8ToU64(f[8], 10), (u64)BOX_COLUMN_WIDTH_MAX);
            ix->box_count++;
        } else if (r.size == 1 && (r.str[0] == 'n' || r.str[0] == 'e' || r.str[0] == 'a' || r.str[0] == 'l' ||
                                   r.str[0] == 'b' || r.str[0] == 'r')) {
            idx_fail(ix, "%.*s:%u: too few fields in `%.*s` record", Str8Expand(where), line_no, Str8Expand(r));
        }
        /* other record types: written by a newer tool, skipped */
    }
    ScratchRelease(tmp);
}

/* ---- an index held, and changed ---- */

void Idx_Drop(Index *ix, String8 const *ids, u32 count) {
    ArenaTemp t = ScratchGet(0, 0);
    /* the ids first, then the table: one that is new here has a number past those there were */
    u32 *gone_ids = PushArrayNoZero(t.arena, u32, count + 1);
    for (u32 i = 0; i < count; i++)
        gone_ids[i] = Intern_Id(&ix->strings, ids[i]);
    u8 *gone = PushArray(t.arena, u8, ix->strings.count + 1);
    for (u32 i = 0; i < count; i++)
        gone[gone_ids[i]] = 1;

    u32 kept = 0;
    for (u32 i = 0; i < ix->node_count; i++)
        if (!gone[Intern_Id(&ix->strings, ix->nodes[i].id)])
            ix->nodes[kept++] = ix->nodes[i];
    ix->node_count = kept;
    ArenaPopTo(ix->node_arena, kept * sizeof(Node));
    kept = 0;
    for (u32 i = 0; i < ix->edge_count; i++)
        if (!gone[ix->edges[i].src_id])
            ix->edges[kept++] = ix->edges[i];
    ix->edge_count = kept;
    ArenaPopTo(ix->edge_arena, kept * sizeof(Edge));
    kept = 0;
    for (u32 i = 0; i < ix->ref_count; i++)
        if (!gone[ix->refs[i].src_id])
            ix->refs[kept++] = ix->refs[i];
    ix->ref_count = kept;
    ArenaPopTo(ix->ref_arena, kept * sizeof(Ref));
    kept = 0;
    for (u32 i = 0; i < ix->attr_count; i++)
        if (!gone[ix->attrs[i].id])
            ix->attrs[kept++] = ix->attrs[i];
    ix->attr_count = kept;
    ArenaPopTo(ix->attr_arena, kept * sizeof(Attr));
    kept = 0;
    for (u32 i = 0; i < ix->label_count; i++)
        if (!gone[Intern_Id(&ix->strings, ix->labels[i].id)])
            ix->labels[kept++] = ix->labels[i];
    ix->label_count = kept;
    ArenaPopTo(ix->label_arena, kept * sizeof(Label));
    kept = 0;
    for (u32 i = 0; i < ix->box_count; i++)
        if (!gone[Intern_Id(&ix->strings, ix->boxes[i].id)])
            ix->boxes[kept++] = ix->boxes[i];
    ix->box_count = kept;
    ArenaPopTo(ix->box_arena, kept * sizeof(Box));
    ScratchRelease(t);
}

/* a string kept once, in the copy of the block they are all in */
internal String8 moved(String8 s, u8 const *from, u8 *to) {
    return s.size ? Str8(to + (s.str - from), s.size) : s;
}

internal void copy_records(Arena *to, Arena *from) {
    MemCopy(ArenaPushPackedNoZero(to, from->pos, 8), from->base, from->pos);
}

void Idx_Copy(Index *ix, Index *from) {
    Assert(!ix->node_count && !ix->edge_count && !ix->attr_count && !ix->ref_count);
    Intern_Copy(&ix->strings, &from->strings);
    u8 const *once = from->strings.list ? from->strings.text->base : 0;
    u8 *once_now = ix->strings.list ? ix->strings.text->base : 0;
    ix->error = Str8Copy(ix->arena, from->error);

    copy_records(ix->node_arena, from->node_arena);
    copy_records(ix->edge_arena, from->edge_arena);
    copy_records(ix->attr_arena, from->attr_arena);
    copy_records(ix->label_arena, from->label_arena);
    copy_records(ix->box_arena, from->box_arena);
    copy_records(ix->ref_arena, from->ref_arena);
    ix->node_count = from->node_count;
    ix->edge_count = from->edge_count;
    ix->attr_count = from->attr_count;
    ix->label_count = from->label_count;
    ix->box_count = from->box_count;
    ix->ref_count = from->ref_count;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        n->id = moved(n->id, once, once_now);
        n->parent_id = moved(n->parent_id, once, once_now);
        n->kind = moved(n->kind, once, once_now);
        n->name = moved(n->name, once, once_now);
        n->hash = Str8Copy(ix->arena, n->hash);
    }
    for (u32 i = 0; i < ix->edge_count; i++) {
        ix->edges[i].type = moved(ix->edges[i].type, once, once_now);
        ix->edges[i].how = moved(ix->edges[i].how, once, once_now);
    }
    for (u32 i = 0; i < ix->ref_count; i++) {
        ix->refs[i].type = moved(ix->refs[i].type, once, once_now);
        ix->refs[i].name = moved(ix->refs[i].name, once, once_now);
    }
    for (u32 i = 0; i < ix->attr_count; i++) {
        ix->attrs[i].key = moved(ix->attrs[i].key, once, once_now);
        ix->attrs[i].value = moved(ix->attrs[i].value, once, once_now);
    }
    for (u32 i = 0; i < ix->label_count; i++) {
        ix->labels[i].id = moved(ix->labels[i].id, once, once_now);
        ix->labels[i].hash = Str8Copy(ix->arena, ix->labels[i].hash);
        ix->labels[i].text = Str8Copy(ix->arena, ix->labels[i].text);
    }
    for (u32 i = 0; i < ix->box_count; i++)
        ix->boxes[i].id = moved(ix->boxes[i].id, once, once_now);
}

Index *Idx_Bare(Index *from) {
    Index *ix = Idx_Make();
    Idx_Copy(ix, from);
    ix->error = Str8(0, 0); /* told once */
    u32 kept = 0;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node n = ix->nodes[i], as_came = { 0 };
        if (n.added)
            continue;
        as_came.id = n.id;
        as_came.kind = n.kind;
        as_came.kind_id = n.kind_id;
        as_came.name = n.name;
        as_came.hash = n.hash;
        as_came.line0 = n.line0;
        as_came.line1 = n.line1;
        /* one shown inside a group is in what the group is in (apply_groups) */
        u32 up = n.parent;
        while (up != NODE_NONE && from->nodes[up].added)
            up = from->nodes[up].parent;
        as_came.parent_id = up == n.parent || up == NODE_NONE
                                ? n.parent_id
                                : moved(from->nodes[up].id, from->strings.text->base, ix->strings.text->base);
        ix->nodes[kept++] = as_came;
    }
    ix->node_count = kept;
    ArenaPopTo(ix->node_arena, kept * sizeof(Node));
    kept = 0;
    for (u32 i = 0; i < ix->edge_count; i++)
        if (!ix->edges[i].added)
            ix->edges[kept++] = ix->edges[i];
    ix->edge_count = kept;
    ArenaPopTo(ix->edge_arena, kept * sizeof(Edge));
    kept = 0;
    for (u32 i = 0; i < ix->attr_count; i++)
        if (!ix->attrs[i].added)
            ix->attrs[kept++] = ix->attrs[i];
    ix->attr_count = kept;
    ArenaPopTo(ix->attr_arena, kept * sizeof(Attr));
    ix->label_count = ix->box_count = 0;
    ArenaPopTo(ix->label_arena, 0);
    ArenaPopTo(ix->box_arena, 0);
    return ix;
}

Index *Idx_Repack(Index *ix) {
    Index *now = Idx_Make();
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        Idx_AddNode(now, n->id, n->parent_id, n->kind, n->name, n->hash, n->line0, n->line1);
    }
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        Idx_AddEdge(now, e->type, Idx_Id(ix, e->src_id), Idx_Id(ix, e->dst_id), e->count, e->how);
    }
    for (u32 i = 0; i < ix->ref_count; i++) {
        Ref *r = &ix->refs[i];
        Idx_AddRef(now, r->type, Idx_Id(ix, r->src_id), r->line, r->col, r->name, Idx_Id(ix, r->dst_id), r->guess);
    }
    for (u32 i = 0; i < ix->attr_count; i++)
        Idx_AddAttr(now, Idx_Id(ix, ix->attrs[i].id), ix->attrs[i].key, ix->attrs[i].value);
    for (u32 i = 0; i < ix->label_count; i++)
        Idx_AddLabel(now, ix->labels[i].id, ix->labels[i].hash, ix->labels[i].text);
    copy_records(now->box_arena, ix->box_arena);
    now->box_count = ix->box_count;
    for (u32 i = 0; i < now->box_count; i++)
        now->boxes[i].id = Intern_Keep(&now->strings, ix->boxes[i].id);
    now->error = Str8Copy(now->arena, ix->error);
    Idx_Release(ix);
    return now;
}

/* ---- linking ---- */

internal int cmp_str8(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(*(String8 const *)a, *(String8 const *)b);
}

internal int cmp_node(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(((Node const *)a)->id, ((Node const *)b)->id);
}

/* edges and mentions are sorted after their ends are resolved: nodes are
 * in id order, so comparing node numbers is comparing ids, without the
 * string compares */
internal int cmp_edge(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Edge const *x = (Edge const *)a, *y = (Edge const *)b;
    /* the types are few: ranked once in Idx_Link, in the order of their names */
    if (x->type_rank != y->type_rank)
        return x->type_rank < y->type_rank ? -1 : 1;
    if (x->src != y->src)
        return x->src < y->src ? -1 : 1;
    if (x->dst != y->dst)
        return x->dst < y->dst ? -1 : 1;
    return Str8Cmp(x->how, y->how);
}

internal int cmp_ref(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Ref const *x = (Ref const *)a, *y = (Ref const *)b;
    if (x->src != y->src)
        return x->src < y->src ? -1 : 1;
    if (x->line != y->line)
        return x->line < y->line ? -1 : 1;
    if (x->col != y->col)
        return x->col < y->col ? -1 : 1;
    return Str8Cmp(x->type, y->type);
}

/* by node (resolved first: node numbers are in id order), key, value */
internal int cmp_attr(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Attr const *x = (Attr const *)a, *y = (Attr const *)b;
    if (x->node != y->node)
        return x->node < y->node ? -1 : 1;
    int c = Str8Cmp(x->key, y->key);
    if (!c)
        c = Str8Cmp(x->value, y->value);
    return c;
}

internal int cmp_label(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Label const *x = (Label const *)a, *y = (Label const *)b;
    int c = Str8Cmp(x->id, y->id);
    if (!c)
        c = Str8Cmp(x->hash, y->hash);
    if (!c)
        c = Str8Cmp(x->text, y->text);
    return c;
}

String8 Idx_Id(Index *ix, u32 id) {
    return Intern_Str(&ix->strings, id);
}

u32 Idx_Find(Index *ix, String8 id) {
    if (!ix->table_size)
        return NODE_NONE;
    u32 mask = ix->table_size - 1;
    for (u32 at = (u32)Str8Hash(id) & mask;; at = (at + 1) & mask) {
        u32 n = ix->table[at];
        if (n == NODE_NONE)
            return NODE_NONE;
        if (Str8Match(ix->nodes[n].id, id))
            return n;
    }
}

void Idx_LinkLabels(Index *ix) {
    /* labels: one written for this version of the node wins */
    Sort(ix->labels, ix->label_count, sizeof(Label), cmp_label, 0);
    for (u32 i = 0; i < ix->node_count; i++) {
        ix->nodes[i].label = Str8(0, 0);
        ix->nodes[i].label_stale = b_false;
    }
    u32 orphans = 0;
    for (u32 i = 0; i < ix->label_count; i++) {
        Label *l = &ix->labels[i];
        u32 at = Idx_Find(ix, l->id);
        if (at == NODE_NONE) {
            orphans++;
            continue;
        }
        Node *n = &ix->nodes[at];
        b32 fresh = Str8Match(l->hash, n->hash);
        if (n->label.size && !n->label_stale && !fresh)
            continue;
        n->label = l->text;
        n->label_stale = !fresh;
    }
    /* A label whose node is gone still fits a node with exactly that
     * content and no label: the file was renamed or moved. */
    if (orphans)
        for (u32 i = 0; i < ix->node_count; i++) {
            Node *n = &ix->nodes[i];
            if (n->label.size || !n->hash.size || n->kind_id != Kind_File)
                continue;
            for (u32 k = 0; k < ix->label_count; k++) {
                Label *l = &ix->labels[k];
                if (!Str8Match(l->hash, n->hash) || Idx_Find(ix, l->id) != NODE_NONE)
                    continue;
                n->label = l->text;
                break;
            }
        }
}

/* nodes sorted by id, one per id, and the table that finds them */
internal void index_nodes(Index *ix) {
    Sort(ix->nodes, ix->node_count, sizeof(Node), cmp_node, 0);
    u32 kept = 0;
    for (u32 i = 0; i < ix->node_count; i++) {
        if (kept && Str8Match(ix->nodes[kept - 1].id, ix->nodes[i].id)) {
            OS_EPrintF("warning: node %.*s appears twice; kept the first\n", Str8Expand(ix->nodes[i].id));
            continue;
        }
        ix->nodes[kept++] = ix->nodes[i];
    }
    ix->node_count = kept;
    ArenaPopTo(ix->node_arena,
               (usize)ix->node_count * sizeof(Node)); /* what is added after this goes where the array now ends */

    ix->table_size = 16;
    while (ix->table_size < ix->node_count * 2)
        ix->table_size *= 2;
    ix->table = PushArrayNoZero(ix->arena, u32, ix->table_size);
    for (u32 i = 0; i < ix->table_size; i++)
        ix->table[i] = NODE_NONE;
    for (u32 i = 0; i < ix->node_count; i++) {
        u32 mask = ix->table_size - 1, at = (u32)Str8Hash(ix->nodes[i].id) & mask;
        while (ix->table[at] != NODE_NONE)
            at = (at + 1) & mask;
        ix->table[at] = i;
    }
    /* and by the number of its id: edges, mentions and attributes give their ends so */
    ix->node_of_id_count = ix->strings.count;
    ix->node_of_id = PushArrayNoZero(ix->arena, u32, ix->node_of_id_count + 1);
    for (u32 k = 0; k <= ix->node_of_id_count; k++)
        ix->node_of_id[k] = NODE_NONE;
    for (u32 i = 0; i < ix->node_count; i++) {
        u32 id = Intern_Id(&ix->strings, ix->nodes[i].id);
        if (id < ix->node_of_id_count)
            ix->node_of_id[id] = i;
    }
}

u32 Idx_FindId(Index *ix, u32 id) {
    if (id < ix->node_of_id_count)
        return ix->node_of_id[id];
    return Idx_Find(ix, Idx_Id(ix, id)); /* a string kept after the table was made */
}

/* Groups. An attribute `group` on a node says it is shown inside a box of
 * that name within its parent: a way to give a flat directory or a long
 * file some parts without touching the code. The box is a node of kind
 * `group`, made here, with the node moved under it. Its id is the
 * parent's id and the group's name. */
internal String8 group_id(Index *ix, Node *parent, String8 name) {
    b32 in_file = parent->kind_id != Kind_Dir;
    if (Str8Match(parent->id, Str8Lit(".")))
        return Str8Cat2(ix->arena, Str8Lit("@group:"), name);
    return Str8F(ix->arena, "%.*s%s@group:%.*s", Str8Expand(parent->id), in_file ? "#" : "/", Str8Expand(name));
}

internal void apply_groups(Index *ix) {
    u32 before = ix->node_count;
    b32 any = b_false;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, Str8Lit("group")) || !a->value.size)
            continue;
        u32 at = Idx_FindId(ix, a->id);
        if (at == NODE_NONE || at >= before)
            continue;
        Node *n = &ix->nodes[at];
        u32 up = Idx_Find(ix, n->parent_id);
        if (up == NODE_NONE || up >= before)
            continue;
        Node *parent = &ix->nodes[up];
        if (parent->kind_id == Kind_Group)
            continue; /* done in an earlier link */
        if (n->kind_id == Kind_Group)
            continue;
        String8 gid = group_id(ix, parent, a->value);
        b32 exists = Idx_Find(ix, gid) != NODE_NONE;
        for (u32 k = before; k < ix->node_count && !exists; k++)
            exists = Str8Match(ix->nodes[k].id, gid);
        String8 parent_id = parent->id;
        if (!exists)
            Idx_AddNode(ix, gid, parent_id, Str8Lit("group"), a->value, Str8(0, 0), 0, 0);
        ix->nodes[at].parent_id = gid; /* (Idx_AddNode does not move the array) */
        any = b_true;
    }
    if (any)
        index_nodes(ix);
}

/* the attributes alone: sorted, tied to their nodes, one per node and key.
 * Enough after adding attributes to an index that is linked. */
void Idx_LinkAttrs(Index *ix) {
    /* to the nodes first, so they sort by number and not by id */
    u32 known = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr a = ix->attrs[i];
        a.node = Idx_FindId(ix, a.id);
        if (a.node != NODE_NONE)
            ix->attrs[known++] = a;
    }
    Sort(ix->attrs, known, sizeof(Attr), cmp_attr, 0);
    u32 out = 0;
    for (u32 i = 0; i < known; i++) {
        Attr a = ix->attrs[i];
        if (out && ix->attrs[out - 1].node == a.node && Str8Match(ix->attrs[out - 1].key, a.key))
            continue;
        ix->attrs[out++] = a;
        Node *n = &ix->nodes[a.node];
        if (Str8Match(a.key, Str8Lit("cols")))
            n->cols = (u32)Str8ToU64(a.value, 10);
        if (Str8Match(a.key, Str8Lit("wraps")))
            n->wraps = (u32)Str8ToU64(a.value, 10);
        if (Str8Match(a.key, Str8Lit("wraps_full")))
            n->wraps_full = (u32)Str8ToU64(a.value, 10);
        if (Str8Match(a.key, Str8Lit("bytes")))
            n->bytes = Str8ToU64(a.value, 10);
        if (Str8Match(a.key, Str8Lit("sig"))) {
            String8 rest = a.value;
            n->sig = (u32)Str8ToU64(Str8Eat(&rest, ' '), 10);
            n->sig_line = (u32)Str8ToU64(Str8Eat(&rest, ' '), 10);
            n->sig_byte = (u32)Str8ToU64(rest, 10);
        }
        if (Str8Match(a.key, Str8Lit("scope")))
            n->private = Str8Match(a.value, Str8Lit("file"));
        if (a.node == ix->root && Str8Match(a.key, Str8Lit("view")))
            ix->interface = Str8Match(a.value, Str8Lit("interface"));
    }
    ix->attr_count = out;
    ArenaPopTo(ix->attr_arena,
               (usize)ix->attr_count * sizeof(Attr)); /* what is added after this goes where the array now ends */
}

/* each node's children, from the parents given (in id order) */
internal void link_children(Index *ix, u32 const *parent) {
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        n->parent = n->first_child = n->last_child = n->next_sibling = NODE_NONE;
        n->child_count = 0;
        n->depth = 0;
    }
    for (u32 i = 0; i < ix->node_count; i++) {
        u32 p = parent[i];
        if (p == NODE_NONE) {
            continue;
        }
        Node *n = &ix->nodes[i], *pn = &ix->nodes[p];
        n->parent = p;
        if (pn->last_child == NODE_NONE) {
            pn->first_child = i;
        } else {
            ix->nodes[pn->last_child].next_sibling = i;
        }
        pn->last_child = i;
        pn->child_count++;
    }
}

/* each node's depth, from the root down; how many nodes the root reaches */
internal u32 link_depths(Index *ix, u8 *reached) {
    ArenaTemp scratch = ScratchGet(&ix->arena, 1);
    u32 *order = Idx_PreOrder(ix, scratch.arena);
    u32 count = 0;
    for (u32 k = 0; k < ix->node_count && order[k] != NODE_NONE; k++, count++) {
        Node *n = &ix->nodes[order[k]];
        reached[order[k]] = 1;
        if (n->parent != NODE_NONE) {
            n->depth = ix->nodes[n->parent].depth + 1;
        }
    }
    ScratchRelease(scratch);
    return count;
}

/* The tree, from each node's parent id; children keep id order. One root
 * (the first node with no parent); what has no parent that exists goes under
 * it, and so does a ring of parents, cut there. Each such thing is said
 * (Idx_Error), as the index is not what it says. */
internal void link_tree(Index *ix) {
    ix->root = NODE_NONE;
    if (!ix->node_count) {
        return;
    }
    ArenaTemp scratch = ScratchGet(&ix->arena, 1);
    u32 *parent = PushArrayNoZero(scratch.arena, u32, ix->node_count + 1);
    for (u32 i = 0; i < ix->node_count && ix->root == NODE_NONE; i++) {
        if (!ix->nodes[i].parent_id.size) {
            ix->root = i;
        }
    }
    if (ix->root == NODE_NONE) {
        idx_fail(ix, "no root node (a node with an empty parent)");
        ix->root = 0;
    }
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        parent[i] = NODE_NONE;
        if (i == ix->root) {
            continue;
        }
        if (!n->parent_id.size) {
            idx_fail(ix, "two root nodes: %.*s and %.*s", Str8Expand(ix->nodes[ix->root].id), Str8Expand(n->id));
            parent[i] = ix->root;
            continue;
        }
        u32 p = Idx_Find(ix, n->parent_id);
        if (p == NODE_NONE || p == i) {
            idx_fail(ix, "node %.*s: parent %.*s does not exist", Str8Expand(n->id), Str8Expand(n->parent_id));
            p = ix->root;
        }
        parent[i] = p;
    }
    link_children(ix, parent);

    /* a ring of parents is not reached from the root: each of its nodes goes under the root */
    u8 *reached = PushArray(scratch.arena, u8, ix->node_count + 1);
    if (link_depths(ix, reached) != ix->node_count) {
        idx_fail(ix, "the nodes do not form one tree (a cycle of parents)");
        for (u32 i = 0; i < ix->node_count; i++) {
            if (!reached[i]) {
                parent[i] = ix->root;
            }
        }
        link_children(ix, parent);
        MemZero(reached, ix->node_count);
        link_depths(ix, reached);
    }
    ScratchRelease(scratch);
}

void Idx_Link(Index *ix) {
    u32 kept = 0;
    index_nodes(ix);
    apply_groups(ix);

    link_tree(ix);

    /* a group's hash is made from what is in it, like a directory's: a
     * label written for it holds until its members change. Children
     * first, so a group in a group is made from its inner group's hash as
     * it now is (not as it was read) */
    ArenaTemp order_scratch = ScratchGet(&ix->arena, 1);
    u32 *order = Idx_PreOrder(ix, order_scratch.arena);
    for (u32 k = ix->node_count; k-- > 0;) {
        if (order[k] == NODE_NONE)
            continue;
        Node *n = &ix->nodes[order[k]];
        if (n->kind_id != Kind_Group)
            continue;
        HashCtx ctx;
        HashBegin(&ctx);
        for (u32 c = n->first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling) {
            Node *child = &ix->nodes[c];
            HashUpdate(&ctx, child->kind);
            HashUpdate(&ctx, Str8Lit(" "));
            HashUpdate(&ctx, child->hash);
            HashUpdate(&ctx, Str8Lit(" "));
            HashUpdate(&ctx, child->name);
            HashUpdate(&ctx, Str8Lit("\n"));
        }
        n->hash = HashToHex(ix->arena, HashEnd(&ctx));
    }
    ScratchRelease(order_scratch);

    /* edges: resolved, sorted, equal ones merged */
    kept = 0;
    u32 dropped = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge e = ix->edges[i];
        e.src = Idx_FindId(ix, e.src_id);
        e.dst = Idx_FindId(ix, e.dst_id);
        if (e.src == NODE_NONE || e.dst == NODE_NONE) {
            /* LOPAN_DEBUG: the first few by name, for tracing where they came from */
            if (dropped < 3 && OS_Env("LOPAN_DEBUG").size)
                OS_EPrintF("dropped edge %.*s -> %.*s (%s missing)\n", Str8Expand(Intern_Str(&ix->strings, e.src_id)),
                           Str8Expand(Intern_Str(&ix->strings, e.dst_id)),
                           e.src == NODE_NONE ? "its source" : "its target");
            dropped++;
            continue;
        }
        ix->edges[kept++] = e;
    }
    if (dropped && (!ix->open_edges || OS_Env("LOPAN_DEBUG").size))
        OS_EPrintF("warning: %u edges name nodes that do not exist; dropped\n", dropped);
    {
        /* each type's rank among the types there are, by name */
        ArenaTemp tt = ScratchGet(&ix->arena, 1);
        String8 *types = PushArrayNoZero(tt.arena, String8, kept + 1);
        u32 type_count = 0;
        for (u32 i = 0; i < kept; i++) {
            Edge *e = &ix->edges[i];
            if (type_count && Str8Match(types[type_count - 1], e->type))
                continue; /* edges come in runs of one type */
            u32 t = 0;
            while (t < type_count && !Str8Match(types[t], e->type))
                t++;
            if (t == type_count)
                types[type_count++] = e->type;
        }
        Sort(types, type_count, sizeof(String8), cmp_str8, 0);
        for (u32 i = 0; i < kept; i++) {
            Edge *e = &ix->edges[i];
            u32 lo = 0, hi = type_count;
            while (lo < hi) {
                u32 mid = (lo + hi) / 2;
                if (Str8Cmp(types[mid], e->type) < 0)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            e->type_rank = lo;
        }
        ScratchRelease(tt);
    }
    Sort(ix->edges, kept, sizeof(Edge), cmp_edge, 0);
    u32 out = 0;
    for (u32 i = 0; i < kept; i++) {
        if (out && cmp_edge(&ix->edges[out - 1], &ix->edges[i], 0) == 0) {
            ix->edges[out - 1].count += ix->edges[i].count;
            continue;
        }
        ix->edges[out++] = ix->edges[i];
    }
    ix->edge_count = out;
    ArenaPopTo(ix->edge_arena,
               (usize)ix->edge_count * sizeof(Edge)); /* what is added after this goes where the array now ends */

    /* mentions: by the file position they are written at */
    kept = 0;
    for (u32 i = 0; i < ix->ref_count; i++) {
        Ref r = ix->refs[i];
        r.src = Idx_FindId(ix, r.src_id);
        r.dst = Idx_FindId(ix, r.dst_id);
        if (r.src == NODE_NONE || r.dst == NODE_NONE)
            continue;
        ix->refs[kept++] = r;
    }
    ix->ref_count = kept;
    ArenaPopTo(ix->ref_arena,
               (usize)ix->ref_count * sizeof(Ref)); /* what is added after this goes where the array now ends */
    Sort(ix->refs, ix->ref_count, sizeof(Ref), cmp_ref, 0);

    Idx_LinkAttrs(ix);

    Idx_LinkLabels(ix);

    /* boxes */
    for (u32 i = 0; i < ix->box_count; i++) {
        Box *b = &ix->boxes[i];
        u32 at = Idx_Find(ix, b->id);
        if (at == NODE_NONE)
            continue;
        Node *n = &ix->nodes[at];
        n->has_box = b_true;
        n->x = b->x;
        n->y = b->y;
        n->w = b->w;
        n->h = b->h;
        n->head = b->head;
        n->ncol = b->ncol;
        n->colw = b->colw;
    }
    /* given to the nodes, the records are done with: linking again must not put back a box the layout has since moved */
    ix->box_count = 0;
    ArenaClear(ix->box_arena);
}

u32 Idx_PartWays(Index *ix, u32 a, u32 b, u32 *under_a, u32 *under_b) {
    u32 pa = NODE_NONE, pb = NODE_NONE;
    while (ix->nodes[a].depth > ix->nodes[b].depth) {
        pa = a;
        a = ix->nodes[a].parent;
    }
    while (ix->nodes[b].depth > ix->nodes[a].depth) {
        pb = b;
        b = ix->nodes[b].parent;
    }
    while (a != b) {
        pa = a;
        a = ix->nodes[a].parent;
        pb = b;
        b = ix->nodes[b].parent;
    }
    *under_a = pa;
    *under_b = pb;
    return a;
}

u32 *Idx_PreOrder(Index *ix, Arena *arena) {
    u32 *order = PushArrayNoZero(arena, u32, ix->node_count + 1);
    for (u32 i = 0; i <= ix->node_count; i++)
        order[i] = NODE_NONE;
    if (ix->root == NODE_NONE)
        return order;
    u32 count = 0, at = ix->root;
    /* walk without a stack: down to the first child, else to the next
     * sibling of the nearest ancestor that has one */
    while (at != NODE_NONE && count < ix->node_count) {
        order[count++] = at;
        Node *n = &ix->nodes[at];
        if (n->first_child != NODE_NONE) {
            at = n->first_child;
            continue;
        }
        while (at != NODE_NONE && ix->nodes[at].next_sibling == NODE_NONE)
            at = ix->nodes[at].parent;
        if (at != NODE_NONE)
            at = ix->nodes[at].next_sibling;
    }
    return order;
}

String8 Idx_Attr(Index *ix, u32 node, String8 key) {
    u32 lo = 0, hi = ix->attr_count;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        Attr *a = &ix->attrs[mid];
        int c = a->node != node ? (a->node < node ? -1 : 1) : Str8Cmp(a->key, key);
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < ix->attr_count && ix->attrs[lo].node == node && Str8Match(ix->attrs[lo].key, key))
        return ix->attrs[lo].value;
    return Str8(0, 0);
}

internal b32 is_in(Index *ix, u32 at, u32 node) {
    while (at != NODE_NONE && at != node)
        at = ix->nodes[at].parent;
    return at == node;
}

b32 Idx_Unclear(Index *ix, u32 node) {
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, Str8Lit("unclear")) || !is_in(ix, a->node, node))
            continue;
        if (node == NODE_NONE)
            return b_true;
        String8 places = a->value;
        Str8Eat(&places, '\n');
        while (places.size) {
            String8 line = Str8Eat(&places, '\n');
            if (!is_in(ix, Idx_Find(ix, Str8Eat(&line, '\t')), node))
                return b_true;
        }
    }
    return b_false;
}

b32 Idx_IsLayer(Index *ix, String8 name) {
    if (ix->root == NODE_NONE || name.size > 100)
        return b_false;
    u8 buf[128];
    MemCopy(buf, "layer:", 6);
    MemCopy(buf + 6, name.str, name.size);
    return Idx_Attr(ix, ix->root, Str8(buf, 6 + name.size)).size != 0;
}

/* ---- writing ---- */

/* the lists of an index in the order they are written: how far a writing in parts has come is one of these and a row */
enum {
    Part_Nodes,
    Part_Attrs,
    Part_Edges,
    Part_Refs,
    Part_Labels,
    Part_Boxes,
    Part_End,
};

/* is the next row of this list to be written now? The one after the last begins the next list */
internal b32 part_row(IdxAt *at, u32 list, u32 count, Out *o, u64 end) {
    if (at->list != list)
        return b_false;
    if (at->row >= count) {
        at->list++;
        at->row = 0;
        return b_false;
    }
    return o->arena->pos < end;
}

/* two numbers, each between tabs: without printf, as a big index has millions of them */
internal void write_numbers(Out *o, u32 a, u32 b) {
    u8 buf[32], *p = buf;
    *p++ = '\t';
    p = PutU64(p, a);
    *p++ = '\t';
    p = PutU64(p, b);
    *p++ = '\t';
    OutStr(o, Str8(buf, p - buf));
}

b32 Idx_WritePart(Index *ix, Out *o, u32 what, u8 const *of, IdxAt *at, u64 most) {
    u64 end = most ? o->arena->pos + most : ~(u64)0;
    OutStr(o, Str8Lit("lopan\t1\n"));
    for (; part_row(at, Part_Nodes, what & Idx_Nodes ? ix->node_count : 0, o, end); at->row++) {
        u32 i = at->row;
        Node *n = &ix->nodes[i];
        if (of && !of[i])
            continue;
        OutStr(o, Str8Lit("n\t"));
        OutField(o, n->id);
        OutStr(o, Str8Lit("\t"));
        OutField(o, n->parent_id);
        OutStr(o, Str8Lit("\t"));
        OutField(o, n->kind);
        OutStr(o, Str8Lit("\t"));
        OutField(o, n->hash);
        write_numbers(o, n->line0, n->line1);
        OutField(o, n->name);
        OutStr(o, Str8Lit("\n"));
    }
    for (; part_row(at, Part_Attrs, what & Idx_Attrs ? ix->attr_count : 0, o, end); at->row++) {
        u32 i = at->row;
        Attr *a = &ix->attrs[i];
        if (of && !of[a->node])
            continue;
        OutStr(o, Str8Lit("a\t"));
        OutField(o, Idx_Id(ix, a->id));
        OutStr(o, Str8Lit("\t"));
        OutField(o, a->key);
        OutStr(o, Str8Lit("\t"));
        OutField(o, a->value);
        OutStr(o, Str8Lit("\n"));
    }
    for (; part_row(at, Part_Edges, what & Idx_Edges ? ix->edge_count : 0, o, end); at->row++) {
        u32 i = at->row;
        Edge *e = &ix->edges[i];
        if (of && !of[e->src])
            continue;
        OutStr(o, Str8Lit("e\t"));
        OutField(o, e->type);
        OutStr(o, Str8Lit("\t"));
        OutField(o, Idx_Id(ix, e->src_id));
        OutStr(o, Str8Lit("\t"));
        OutField(o, Idx_Id(ix, e->dst_id));
        OutStr(o, Str8Lit("\t"));
        OutU32(o, e->count);
        OutStr(o, Str8Lit("\t"));
        OutField(o, e->how);
        OutStr(o, Str8Lit("\n"));
    }
    for (; part_row(at, Part_Refs, what & Idx_Refs ? ix->ref_count : 0, o, end); at->row++) {
        u32 i = at->row;
        Ref *r = &ix->refs[i];
        if (of && !of[r->src])
            continue;
        OutStr(o, Str8Lit("r\t"));
        OutField(o, r->type);
        OutStr(o, Str8Lit("\t"));
        OutField(o, Idx_Id(ix, r->src_id));
        write_numbers(o, r->line, r->col);
        OutField(o, r->name);
        OutStr(o, Str8Lit("\t"));
        OutField(o, Idx_Id(ix, r->dst_id));
        if (r->guess)
            OutStr(o, Str8Lit("\tg"));
        OutStr(o, Str8Lit("\n"));
    }
    for (; part_row(at, Part_Labels, what & Idx_Labels ? ix->label_count : 0, o, end); at->row++) {
        u32 i = at->row;
        Label *l = &ix->labels[i];
        OutStr(o, Str8Lit("l\t"));
        OutField(o, l->id);
        OutStr(o, Str8Lit("\t"));
        OutField(o, l->hash);
        OutStr(o, Str8Lit("\t"));
        OutField(o, l->text);
        OutStr(o, Str8Lit("\n"));
    }
    for (; part_row(at, Part_Boxes, what & Idx_Boxes ? ix->node_count : 0, o, end); at->row++) {
        u32 i = at->row;
        Node *n = &ix->nodes[i];
        if (!n->has_box || (of && !of[i]))
            continue;
        OutStr(o, Str8Lit("b\t"));
        OutField(o, n->id);
        f64 v[5] = { n->x, n->y, n->w, n->h, n->head };
        for (u32 k = 0; k < 5; k++) {
            OutStr(o, Str8Lit("\t"));
            OutF2(o, v[k]);
        }
        OutStr(o, Str8Lit("\t"));
        OutU32(o, n->ncol);
        OutStr(o, Str8Lit("\t"));
        OutU32(o, n->colw);
        OutStr(o, Str8Lit("\n"));
    }
    return at->list == Part_End;
}

void Idx_Spare(Index *ix, IdxAt const *at) {
    struct {
        u32 list, count;
        void *rows;
        usize size;
    } const lists[] = { { Part_Nodes, ix->node_count, ix->nodes, sizeof(Node) },
                        { Part_Attrs, ix->attr_count, ix->attrs, sizeof(Attr) },
                        { Part_Edges, ix->edge_count, ix->edges, sizeof(Edge) },
                        { Part_Refs, ix->ref_count, ix->refs, sizeof(Ref) } };
    for (u32 i = 0; i < ArrayCount(lists); i++) {
        u32 rows = at->list > lists[i].list ? lists[i].count : at->list == lists[i].list ? at->row : 0;
        if (rows)
            OS_MemSpare(lists[i].rows, rows * lists[i].size);
    }
}

void Idx_WriteOf(Index *ix, Out *o, u32 what, u8 const *of) {
    IdxAt at = { 0 };
    Idx_WritePart(ix, o, what, of, &at, 0);
}

void Idx_Write(Index *ix, Out *o, u32 what) {
    Idx_WriteOf(ix, o, what, 0);
}

/* A place as people and programs write it: a node id (src/a.c#main),
 * path:line (the smallest place over that line; path:10-20 starts at 10),
 * or a path. NODE_NONE if there is no such place. */
u32 Idx_Place(Index *ix, String8 place) {
    place = Str8Trim(place);
    if (!place.size)
        return NODE_NONE;
    u32 at = Idx_Find(ix, place);
    if (at != NODE_NONE)
        return at;
    if (Str8HasPrefix(place, Str8Lit("./")))
        return Idx_Place(ix, Str8Skip(place, 2));
    usize colon = Str8FindByteRev(place, ':');
    if (colon == STR8_NOT_FOUND)
        return NODE_NONE;
    String8 path = Str8Prefix(place, colon), line_s = Str8Skip(place, colon + 1);
    usize dash = Str8FindByte(line_s, '-');
    if (dash != STR8_NOT_FOUND)
        line_s = Str8Prefix(line_s, dash);
    if (Str8HasPrefix(path, Str8Lit("./")))
        path = Str8Skip(path, 2);
    u32 file = Idx_Find(ix, path);
    if (file == NODE_NONE)
        return NODE_NONE;
    u32 line = (u32)Str8ToU64(line_s, 10);
    if (!line)
        return file;
    for (u32 cur = file;;) {
        u32 next = NODE_NONE;
        for (u32 c = ix->nodes[cur].first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling)
            if (ix->nodes[c].line0 <= line && line <= ix->nodes[c].line1) {
                next = c;
                break;
            }
        if (next == NODE_NONE)
            return cur;
        cur = next;
    }
}
