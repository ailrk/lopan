#include "lopan_index.h"
#include "../third_party/cbelt/cbelt.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

/* nodes by their numbers; a byte for each of something; texts */
Slice(IdxNodes, u32);
Slice(IdxParents, u32);
Slice(IdxMarks, u8);
Slice(IdxTexts, String8);
GrowingArray(IdxTextArray, IdxTexts, String8);

/* ---- output ---- */

Out OutMake(void) {
    Out o = { .arena = ArenaAlloc(GB(4)) };
    return o;
}

#define CBELT_UNSAFE                                                                                                   \
    "bytes written one behind the other: the arena is the text, and a buffer has room for what a number takes"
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
#undef CBELT_UNSAFE

void OutField(Out *o, String8 s) {
    /* the four bytes that are written escaped; the rest, nearly all, pass at one look each */
    static char const *const escapes[256] = { ['\\'] = "\\\\", ['\t'] = "\\t", ['\n'] = "\\n", ['\r'] = "\\r" };
    usize from = 0;
    for (usize i = 0; i < s.size; i++) {
        char const *esc = escapes[s.str[i]];
        if (!esc)
            continue;
        OutStr(o, Str8Substr(s, from, i));
        OutStr(o, Str8Literal(esc));
        from = i + 1;
    }
    OutStr(o, Str8Substr(s, from, s.size));
}

/* length of the valid UTF-8 sequence s begins with (0 if it isn't one) */
internal u32 utf8_len(String8 s) {
    u8 c = s.str[0];
    u32 n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
    if (!n || n > s.size)
        return 0;
    for (u32 i = 1; i < n; i++)
        if ((s.str[i] & 0xc0) != 0x80)
            return 0;
    return n;
}

void OutJson(Out *o, String8 s) {
    static u8 const digits[] = "0123456789abcdef";
    OutStr(o, Str8Lit("\""));
    usize from = 0;
    for (usize i = 0; i < s.size;) {
        u8 c = s.str[i];
        u8 code[] = { '\\', 'u', '0', '0', digits[c >> 4], digits[c & 15] };
        String8 esc = { 0 };
        u32 len = 1;
        if (c == '"')
            esc = Str8Lit("\\\"");
        else if (c == '\\')
            esc = Str8Lit("\\\\");
        else if (c == '\n')
            esc = Str8Lit("\\n");
        else if (c == '\t')
            esc = Str8Lit("\\t");
        else if (c < 0x20 || c == '<' || c == 0x7f)
            esc = Str8Of(code);
        else if (c >= 0x80) {
            len = utf8_len(Str8Skip(s, i));
            if (!len) {
                len = 1;
                esc = Str8Lit("?");
            }
        }
        if (esc.size) {
            OutStr(o, Str8Substr(s, from, i));
            OutStr(o, esc);
            from = i + len;
        }
        i += len;
    }
    OutStr(o, Str8Substr(s, from, s.size));
    OutStr(o, Str8Lit("\""));
}

#define CBELT_UNSAFE "the arena is the text"
String8 OutString(Out *o) {
    return Str8(o->arena->base, o->arena->pos);
}
#undef CBELT_UNSAFE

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
    PushCountedInPlace(ix->ref_arena, ix->refs, ix->ref_count);
    Ref *r = &ix->refs[ix->ref_count - 1];
    r->type = Intern_Keep(&ix->strings, type);
    r->src_id = Intern_Id(&ix->strings, src);
    r->name = Intern_Keep(&ix->strings, name);
    r->dst_id = Intern_Id(&ix->strings, dst);
    r->line = line;
    r->col = col;
    r->guess = guess;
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
    PushCountedInPlace(ix->node_arena, ix->nodes, ix->node_count);
    Node *n = &ix->nodes[ix->node_count - 1];
    n->id = Intern_Keep(&ix->strings, id);
    n->parent_id = Intern_Keep(&ix->strings, parent);
    n->kind = Intern_Keep(&ix->strings, kind);
    n->kind_id = (u8)kind_of(kind);
    n->name = Intern_Keep(&ix->strings, name);
    n->hash = Str8Copy(ix->arena, hash);
    n->line0 = line0;
    n->line1 = line1;
    n->added = ix->adding != 0;
}

void Idx_AddEdge(Index *ix, String8 type, String8 src, String8 dst, u32 count, String8 how) {
    PushCountedInPlace(ix->edge_arena, ix->edges, ix->edge_count);
    Edge *e = &ix->edges[ix->edge_count - 1];
    e->type = Intern_Keep(&ix->strings, type);
    e->type_id = (u8)type_of(type);
    e->src_id = Intern_Id(&ix->strings, src);
    e->dst_id = Intern_Id(&ix->strings, dst);
    e->how = Intern_Keep(&ix->strings, how);
    e->count = count;
    e->added = ix->adding != 0;
}

void Idx_AddAttr(Index *ix, String8 id, String8 key, String8 value) {
    PushCountedInPlace(ix->attr_arena, ix->attrs, ix->attr_count);
    Attr *a = &ix->attrs[ix->attr_count - 1];
    a->id = Intern_Id(&ix->strings, id);
    a->key = Intern_Keep(&ix->strings, key);
    a->value = Intern_Keep(&ix->strings, value);
    a->added = ix->adding != 0;
}

void Idx_AddLabel(Index *ix, String8 id, String8 hash, String8 text) {
    PushCountedInPlace(ix->label_arena, ix->labels, ix->label_count);
    Label *l = &ix->labels[ix->label_count - 1];
    l->id = Intern_Keep(&ix->strings, id);
    l->hash = Str8Copy(ix->arena, hash);
    l->text = Str8Copy(ix->arena, text);
}

/* ---- what went wrong ---- */

/* the first thing wrong is kept; later ones are its consequences, mostly */
internal void idx_fail(Index *ix, char const *fmt, ...) __attribute__((format(printf, 2, 3)));
#define CBELT_UNSAFE "text formatted into a buffer; what is too long is cut"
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
#undef CBELT_UNSAFE

String8 Idx_Error(Index *ix) {
    return ix->error;
}

void Idx_ClearError(Index *ix) {
    ix->error = (String8){ 0 };
}

/* ---- reading ---- */

#define CBELT_UNSAFE                                                                                                   \
    "strtod wants a text that ends in a 0; and a number that is read is a line where the format says so"
internal f64 to_f64(String8 s) {
    char buf[64];
    usize n = Min(s.size, sizeof(buf) - 1);
    MemCopy(buf, s.str, n);
    buf[n] = 0;
    return strtod(buf, 0);
}
internal u32 to_line(String8 s) {
    return (u32)Str8ToU64(s, 10);
}
#undef CBELT_UNSAFE

void Idx_Parse(Index *ix, String8 text, String8 where) {
    u32 line_no = 0;
    b32 header = b_false;
    /* a line's fields, unescaped, until the index keeps what it keeps of them */
    ArenaTemp tmp = ScratchGet(0, 0);
    u64 tmp_from = tmp.arena->pos;
    while (text.size) {
#define CBELT_UNSAFE "of the line before nothing is needed any more"
        ArenaPopTo(tmp.arena, tmp_from);
#undef CBELT_UNSAFE
        String8 line = Str8Eat(&text, '\n');
        line_no++;
        if (line.size && line.str[line.size - 1] == '\r')
            line = Str8Chop(line, 1);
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
            Idx_AddNode(ix, f[1], f[2], f[3], f[7], f[4], to_line(f[5]), to_line(f[6]));
        } else if (Str8Match(r, Str8Lit("e")) && nf >= 6) {
            Idx_AddEdge(ix, f[1], f[2], f[3], (u32)Str8ToU64(f[4], 10), f[5]);
        } else if (Str8Match(r, Str8Lit("r")) && nf >= 7) {
            Idx_AddRef(ix, f[1], f[2], to_line(f[3]), (u32)Str8ToU64(f[4], 10), f[5], f[6],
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
            PushCountedInPlace(ix->box_arena, ix->boxes, ix->box_count);
            Box *b = &ix->boxes[ix->box_count - 1];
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
        } else if (r.size == 1 && (r.str[0] == 'n' || r.str[0] == 'e' || r.str[0] == 'a' || r.str[0] == 'l' ||
                                   r.str[0] == 'b' || r.str[0] == 'r')) {
            idx_fail(ix, "%.*s:%u: too few fields in `%.*s` record", Str8Expand(where), line_no, Str8Expand(r));
        }
        /* other record types: written by a newer tool, skipped */
    }
    ScratchRelease(tmp);
}

/* ---- an index held, and changed ---- */

#define CBELT_UNSAFE "count ids, as the caller says"
/* a mark at the number of each of these ids */
internal IdxMarks ids_marked(Index *ix, Arena *arena, String8 const *ids, u32 count) {
    /* all of them first, then the table: one that is new here has a number past those there were */
    for (u32 i = 0; i < count; i++)
        Intern_Id(&ix->strings, ids[i]);
    IdxMarks marks = IdxMarksMake(arena, ix->strings.count + 1);
    for (u32 i = 0; i < count; i++)
        marks.v[Intern_Id(&ix->strings, ids[i])] = 1;
    return marks;
}
#undef CBELT_UNSAFE

void Idx_Drop(Index *ix, String8 const *ids, u32 count) {
    ArenaTemp t = ScratchGet(0, 0);
    IdxMarks gone = ids_marked(ix, t.arena, ids, count);

    u32 kept = 0;
    for (u32 i = 0; i < ix->node_count; i++)
        if (!gone.v[Intern_Id(&ix->strings, ix->nodes[i].id)])
            ix->nodes[kept++] = ix->nodes[i];
    CutCountedInPlace(ix->node_arena, ix->nodes, ix->node_count, kept);
    kept = 0;
    for (u32 i = 0; i < ix->edge_count; i++)
        if (!gone.v[ix->edges[i].src_id])
            ix->edges[kept++] = ix->edges[i];
    CutCountedInPlace(ix->edge_arena, ix->edges, ix->edge_count, kept);
    kept = 0;
    for (u32 i = 0; i < ix->ref_count; i++)
        if (!gone.v[ix->refs[i].src_id])
            ix->refs[kept++] = ix->refs[i];
    CutCountedInPlace(ix->ref_arena, ix->refs, ix->ref_count, kept);
    kept = 0;
    for (u32 i = 0; i < ix->attr_count; i++)
        if (!gone.v[ix->attrs[i].id])
            ix->attrs[kept++] = ix->attrs[i];
    CutCountedInPlace(ix->attr_arena, ix->attrs, ix->attr_count, kept);
    kept = 0;
    for (u32 i = 0; i < ix->label_count; i++)
        if (!gone.v[Intern_Id(&ix->strings, ix->labels[i].id)])
            ix->labels[kept++] = ix->labels[i];
    CutCountedInPlace(ix->label_arena, ix->labels, ix->label_count, kept);
    kept = 0;
    for (u32 i = 0; i < ix->box_count; i++)
        if (!gone.v[Intern_Id(&ix->strings, ix->boxes[i].id)])
            ix->boxes[kept++] = ix->boxes[i];
    CutCountedInPlace(ix->box_arena, ix->boxes, ix->box_count, kept);
    ScratchRelease(t);
}

#define CBELT_UNSAFE "each arena is copied as one block, and what pointed into the one points as far into the other"
/* a string kept once, in the copy of the block they are all in */
internal String8 moved(String8 s, u8 const *from, u8 *to) {
    return s.size ? Str8(to + (s.str - from), s.size) : s;
}

internal void *copy_records(Arena *to, Arena *from) {
    MemCopy(ArenaPushPackedNoZero(to, from->pos, 8), from->base, from->pos);
    return to->base;
}

void Idx_Copy(Index *ix, Index *from) {
    Assert(!ix->node_count && !ix->edge_count && !ix->attr_count && !ix->ref_count);
    Intern_Copy(&ix->strings, &from->strings);
    u8 const *once = from->strings.list ? from->strings.text->base : 0;
    u8 *once_now = ix->strings.list ? ix->strings.text->base : 0;
    ix->error = Str8Copy(ix->arena, from->error);

    ix->node_count = from->node_count;
    ix->nodes = (Node *)copy_records(ix->node_arena, from->node_arena);
    ix->edge_count = from->edge_count;
    ix->edges = (Edge *)copy_records(ix->edge_arena, from->edge_arena);
    ix->attr_count = from->attr_count;
    ix->attrs = (Attr *)copy_records(ix->attr_arena, from->attr_arena);
    ix->label_count = from->label_count;
    ix->labels = (Label *)copy_records(ix->label_arena, from->label_arena);
    ix->box_count = from->box_count;
    ix->boxes = (Box *)copy_records(ix->box_arena, from->box_arena);
    ix->ref_count = from->ref_count;
    ix->refs = (Ref *)copy_records(ix->ref_arena, from->ref_arena);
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
#undef CBELT_UNSAFE

Index *Idx_Bare(Index *from) {
    Index *ix = Idx_Make();
    Idx_Copy(ix, from);
    ix->error = (String8){ 0 }; /* told once */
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
        as_came.parent_id =
            up == n.parent || up == NODE_NONE ? n.parent_id : Intern_Keep(&ix->strings, from->nodes[up].id);
        ix->nodes[kept++] = as_came;
    }
    CutCountedInPlace(ix->node_arena, ix->nodes, ix->node_count, kept);
    kept = 0;
    for (u32 i = 0; i < ix->edge_count; i++)
        if (!ix->edges[i].added)
            ix->edges[kept++] = ix->edges[i];
    CutCountedInPlace(ix->edge_arena, ix->edges, ix->edge_count, kept);
    kept = 0;
    for (u32 i = 0; i < ix->attr_count; i++)
        if (!ix->attrs[i].added)
            ix->attrs[kept++] = ix->attrs[i];
    CutCountedInPlace(ix->attr_arena, ix->attrs, ix->attr_count, kept);
    CutCountedInPlace(ix->label_arena, ix->labels, ix->label_count, 0);
    CutCountedInPlace(ix->box_arena, ix->boxes, ix->box_count, 0);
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
    for (u32 i = 0; i < ix->box_count; i++) {
        Box b = ix->boxes[i];
        String8 id = Intern_Keep(&now->strings, b.id);
        PushCountedInPlace(now->box_arena, now->boxes, now->box_count);
        now->boxes[i] = (Box){ id, b.x, b.y, b.w, b.h, b.head, b.ncol, b.colw };
    }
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
        ix->nodes[i].label = (String8){ 0 };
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
    /* what is added after this goes where the array now ends */
    CutCountedInPlace(ix->node_arena, ix->nodes, ix->node_count, kept);

    u32 size = 16;
    while (size < ix->node_count * 2)
        size *= 2;
    MakeCounted(ix->arena, ix->table, ix->table_size, size);
    for (u32 i = 0; i < ix->table_size; i++)
        ix->table[i] = NODE_NONE;
    for (u32 i = 0; i < ix->node_count; i++) {
        u32 mask = ix->table_size - 1, at = (u32)Str8Hash(ix->nodes[i].id) & mask;
        while (ix->table[at] != NODE_NONE)
            at = (at + 1) & mask;
        ix->table[at] = i;
    }
    /* and by the number of its id: edges, mentions and attributes give their ends so */
    MakeCounted(ix->arena, ix->node_of_id, ix->node_of_id_count, ix->strings.count);
    for (u32 k = 0; k < ix->node_of_id_count; k++)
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
            Idx_AddNode(ix, gid, parent_id, Str8Lit("group"), a->value, (String8){ 0 }, 0, 0);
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
        u32 node = Idx_FindId(ix, a.id);
        if (node == NODE_NONE)
            continue;
        a.node = node;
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
    /* what is added after this goes where the array now ends */
    CutCountedInPlace(ix->attr_arena, ix->attrs, ix->attr_count, out);
}

/* each node's children, from the parents given (in id order) */
internal void link_children(Index *ix, IdxParents parent) {
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        n->parent = n->first_child = n->last_child = n->next_sibling = NODE_NONE;
        n->child_count = 0;
        n->depth = 0;
    }
    for (u32 i = 0; i < ix->node_count; i++) {
        u32 p = parent.v[i];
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
internal IdxNodes pre_order(Index *ix, Arena *arena);
internal u32 link_depths(Index *ix, IdxMarks reached) {
    ArenaTemp scratch = ScratchGet(&ix->arena, 1);
    IdxNodes order = pre_order(ix, scratch.arena);
    for (u32 k = 0; k < order.count; k++) {
        u32 at = order.v[k];
        Node *n = &ix->nodes[at];
        reached.v[at] = 1;
        if (n->parent != NODE_NONE) {
            n->depth = ix->nodes[n->parent].depth + 1;
        }
    }
    u32 count = (u32)order.count;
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
    IdxParents parent = IdxParentsMakeNoZero(scratch.arena, ix->node_count);
    u32 root = 0;
    while (root < ix->node_count && ix->nodes[root].parent_id.size)
        root++;
    if (root == ix->node_count) {
        idx_fail(ix, "no root node (a node with an empty parent)");
        root = 0;
    }
    ix->root = root;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        parent.v[i] = NODE_NONE;
        if (i == root) {
            continue;
        }
        if (!n->parent_id.size) {
            idx_fail(ix, "two root nodes: %.*s and %.*s", Str8Expand(ix->nodes[root].id), Str8Expand(n->id));
            parent.v[i] = root;
            continue;
        }
        u32 p = Idx_Find(ix, n->parent_id);
        if (p == NODE_NONE || p == i) {
            idx_fail(ix, "node %.*s: parent %.*s does not exist", Str8Expand(n->id), Str8Expand(n->parent_id));
            p = root;
        }
        parent.v[i] = p;
    }
    link_children(ix, parent);

    /* a ring of parents is not reached from the root: each of its nodes goes under the root */
    IdxMarks reached = IdxMarksMake(scratch.arena, ix->node_count);
    if (link_depths(ix, reached) != ix->node_count) {
        idx_fail(ix, "the nodes do not form one tree (a cycle of parents)");
        for (u32 i = 0; i < ix->node_count; i++) {
            if (!reached.v[i]) {
                parent.v[i] = root;
            }
        }
        link_children(ix, parent);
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
    IdxNodes order = pre_order(ix, order_scratch.arena);
    for (usize k = order.count; k-- > 0;) {
        Node *n = &ix->nodes[order.v[k]];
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
        u32 src = Idx_FindId(ix, e.src_id), dst = Idx_FindId(ix, e.dst_id);
        if (src == NODE_NONE || dst == NODE_NONE) {
            /* LOPAN_DEBUG: the first few by name, for tracing where they came from */
            if (dropped < 3 && OS_Env("LOPAN_DEBUG").size)
                OS_EPrintF("dropped edge %.*s -> %.*s (%s missing)\n", Str8Expand(Intern_Str(&ix->strings, e.src_id)),
                           Str8Expand(Intern_Str(&ix->strings, e.dst_id)),
                           src == NODE_NONE ? "its source" : "its target");
            dropped++;
            continue;
        }
        e.src = src;
        e.dst = dst;
        ix->edges[kept++] = e;
    }
    if (dropped && (!ix->open_edges || OS_Env("LOPAN_DEBUG").size))
        OS_EPrintF("warning: %u edges name nodes that do not exist; dropped\n", dropped);
    {
        /* each type's rank among the types there are, by name */
        ArenaTemp tt = ScratchGet(&ix->arena, 1);
        IdxTextArray types = { 0 };
        for (u32 i = 0; i < kept; i++) {
            Edge *e = &ix->edges[i];
            if (types.count && Str8Match(types.v[types.count - 1], e->type))
                continue; /* edges come in runs of one type */
            usize t = 0;
            while (t < types.count && !Str8Match(types.v[t], e->type))
                t++;
            if (t == types.count)
                IdxTextArrayPush(tt.arena, &types, e->type);
        }
        Sort(types.v, types.count, sizeof(String8), cmp_str8, 0);
        for (u32 i = 0; i < kept; i++) {
            Edge *e = &ix->edges[i];
            u32 lo = 0, hi = (u32)types.count;
            while (lo < hi) {
                u32 mid = (lo + hi) / 2;
                if (Str8Cmp(types.v[mid], e->type) < 0)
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
    /* what is added after this goes where the array now ends */
    CutCountedInPlace(ix->edge_arena, ix->edges, ix->edge_count, out);

    /* mentions: by the file position they are written at */
    kept = 0;
    for (u32 i = 0; i < ix->ref_count; i++) {
        Ref r = ix->refs[i];
        u32 src = Idx_FindId(ix, r.src_id), dst = Idx_FindId(ix, r.dst_id);
        if (src == NODE_NONE || dst == NODE_NONE)
            continue;
        r.src = src;
        r.dst = dst;
        ix->refs[kept++] = r;
    }
    /* what is added after this goes where the array now ends */
    CutCountedInPlace(ix->ref_arena, ix->refs, ix->ref_count, kept);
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
    CutCountedInPlace(ix->box_arena, ix->boxes, ix->box_count, 0);
}

#define CBELT_UNSAFE "what is deeper than something has a parent, and two of one depth meet at the root at last"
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
#undef CBELT_UNSAFE

/* the nodes the root reaches, those that hold others first (there is room for one more than there are nodes) */
internal IdxNodes pre_order(Index *ix, Arena *arena) {
    IdxNodes order = IdxNodesMakeNoZero(arena, (usize)ix->node_count + 1);
    u32 count = 0, at = ix->root;
    /* walk without a stack: down to the first child, else to the next
     * sibling of the nearest ancestor that has one */
    while (at != NODE_NONE && count < ix->node_count) {
        order.v[count++] = at;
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
    return IdxNodesSub(order, 0, count);
}

#define CBELT_UNSAFE "pre_order made room for one more than there are nodes"
u32 *Idx_PreOrder(Index *ix, Arena *arena) {
    IdxNodes order = pre_order(ix, arena);
    u32 *all = order.v;
    for (usize i = order.count; i <= ix->node_count; i++)
        all[i] = NODE_NONE;
    return all;
}
#undef CBELT_UNSAFE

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
    return (String8){ 0 };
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
    String8 lead = Str8Lit("layer:"), key = Str8Of(buf);
    Str8Put(key, 0, lead);
    Str8Put(key, lead.size, name);
    return Idx_Attr(ix, ix->root, Str8Prefix(key, lead.size + name.size)).size != 0;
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

#define CBELT_UNSAFE "two numbers and three tabs have room in 32 bytes"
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
#undef CBELT_UNSAFE

#define CBELT_UNSAFE "a byte, and a row, for each node"
/* of: whose records are written; 0: all */
internal b32 left_out(u8 const *of, u32 node) {
    return of && !of[node];
}
/* in the lists that have a row for each node */
internal u32 node_of_row(IdxAt const *at) {
    return at->row;
}
#undef CBELT_UNSAFE

b32 Idx_WritePart(Index *ix, Out *o, u32 what, u8 const *of, IdxAt *at, u64 most) {
    u64 end = most ? o->arena->pos + most : ~(u64)0;
    OutStr(o, Str8Lit("lopan\t1\n"));
    for (; part_row(at, Part_Nodes, what & Idx_Nodes ? ix->node_count : 0, o, end); at->row++) {
        u32 i = node_of_row(at);
        Node *n = &ix->nodes[i];
        if (left_out(of, i))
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
        if (left_out(of, a->node))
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
        if (left_out(of, e->src))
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
        if (left_out(of, r->src))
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
        u32 i = node_of_row(at);
        Node *n = &ix->nodes[i];
        if (!n->has_box || left_out(of, i))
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

#define CBELT_UNSAFE "memory given back to the system, by its place and size"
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
#undef CBELT_UNSAFE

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
