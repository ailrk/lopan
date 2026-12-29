/*
 * A page of a node, read in the editor (docs/remote.md, Pages): its lines,
 * its cells in order with an index by line, the cursor's steps, words and
 * selections. Nothing here draws or knows the window: the view keeps a
 * Page and asks it where things are.
 */
#include "lopan.h"
#include "base_sort.h"

#define NONE NODE_NONE /* no cell */

/* ---- making one ---- */

internal int cmp_cell_place(void const *a, void const *b, void *ctx) {
    (void)ctx;
    PageCell const *x = a;
    PageCell const *y = b;
    if (x->line != y->line)
        return x->line < y->line ? -1 : 1;
    if (x->col != y->col)
        return x->col < y->col ? -1 : 1;
    return 0;
}

internal int cmp_paint_place(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Paint const *x = a;
    Paint const *y = b;
    if (x->line != y->line)
        return x->line < y->line ? -1 : 1;
    if (x->col != y->col)
        return x->col < y->col ? -1 : 1;
    if (x->len != y->len)
        return x->len > y->len ? -1 : 1; /* the wider first */
    return 0;
}

internal int cmp_cell_key(void const *a, void const *b, void *ctx) {
    PageCell const *cells = ctx;
    return Str8Cmp(cells[*(u32 const *)a].key, cells[*(u32 const *)b].key);
}

/* Each cell told which it is of those with its key. And a cell without a note says what the first of its key with one says (in
 * the order they came: Sort keeps it), so a field's note is sent once */
internal void cells_by_key(PageCell *cells, u32 count) {
    ArenaTemp t = ScratchGet(0, 0);
    u32 *order = PushArrayNoZero(t.arena, u32, count + 1);
    for (u32 n = 0; n < count; n++)
        order[n] = n;
    Sort(order, count, sizeof(u32), cmp_cell_key, cells);
    for (u32 a = 0; a < count;) {
        String8 key = cells[order[a]].key;
        if (!key.size) { /* each a thing of its own */
            a++;
            continue;
        }
        String8 note = Str8(0, 0);
        u32 b = a;
        for (; b < count && Str8Match(cells[order[b]].key, key); b++) {
            cells[order[b]].nth = b - a;
            if (!note.size)
                note = cells[order[b]].note;
        }
        if (b - a == 1)
            cells[order[a]].nth = NODE_NONE;
        for (u32 n = a; n < b; n++)
            if (!cells[order[n]].note.size)
                cells[order[n]].note = note;
        a = b;
    }
    ScratchRelease(t);
}

/* is that byte inside a letter, not its first? */
internal b32 inside_letter(String8 s, usize at) {
    return at < s.size && (s.str[at] & 0xc0) == 0x80;
}

/* the first byte of the letter that byte is of */
internal usize letter_start(String8 s, usize at) {
    while (at > 0 && inside_letter(s, at))
        at--;
    return at;
}

/* past the last byte of it */
internal usize letter_end(String8 s, usize at) {
    at++;
    while (inside_letter(s, at))
        at++;
    return Min(at, s.size);
}

/* how many places of the grid a line's letters take before its byte `upto`; past its end each byte is one */
internal u32 places_before(String8 line, usize upto) {
    u32 places = 0;
    for (usize b = 0; b < line.size && b < upto; b++) {
        if (!inside_letter(line, b))
            places += Utf8Cells(line.str + b, line.size - b);
    }
    return places;
}

internal void find_lines(Page *page, Arena *arena) {
    String8 text = page->text;
    u32 count = 1;
    for (usize i = 0; i < text.size; i++)
        count += text.str[i] == '\n';
    /* a last newline ends the last line; it doesn't start another */
    if (text.size && text.str[text.size - 1] == '\n')
        count--;
    page->lines = count;
    page->line_at = PushArrayNoZero(arena, u32, count + 1);
    u32 l = 0;
    page->line_at[l++] = 0;
    for (usize i = 0; i < text.size && l < count; i++)
        if (text.str[i] == '\n')
            page->line_at[l++] = (u32)i + 1;
    /* past the last line's end, as if a newline followed it */
    b32 ends_in_newline = text.size && text.str[text.size - 1] == '\n';
    page->line_at[count] = (u32)text.size + (ends_in_newline ? 0 : 1);
    page->widest = 0;
    for (u32 k = 1; k <= count; k++)
        page->widest = Max(page->widest, places_before(Page_Line(page, k), ~(usize)0));
}

/* where each line's cells start: cells_from[l] is the first cell on line l or after it */
internal void index_cells(Page *page, Arena *arena) {
    page->cells_from = PushArrayNoZero(arena, u32, page->lines + 2);
    u32 c = 0;
    for (u32 l = 0; l <= page->lines + 1; l++) {
        while (c < page->cell_count && page->cells[c].line < l)
            c++;
        page->cells_from[l] = c;
    }
}

/* does span a cover span b (and more)? */
internal b32 span_covers(TextSpan const *a, TextSpan const *b) {
    return a->line == b->line && a->col <= b->col && a->col + a->len >= b->col + b->len && a->len > b->len;
}

/* a cell still without a note takes that of the narrowest wider span over it that has one */
internal void notes_from_wider(Page *page, TextSpan const *spans, u32 count) {
    ArenaTemp t = ScratchGet(0, 0);
    /* the spans with a note, by line: noted_from[l] is the first on line l or after */
    u32 *noted = PushArrayNoZero(t.arena, u32, count + 1);
    u32 noted_count = 0;
    for (u32 n = 0; n < count; n++)
        if (spans[n].note.size && spans[n].line >= 1 && spans[n].line <= page->lines)
            noted[noted_count++] = n;
    u32 *first_on = PushArray(t.arena, u32, page->lines + 2);
    for (u32 k = noted_count; k-- > 0;)
        first_on[spans[noted[k]].line] = k + 1; /* + 1: 0 is none */
    for (u32 c = 0; c < page->cell_count; c++) {
        PageCell *cell = &page->cells[c];
        if (cell->note.size || !first_on[cell->line])
            continue;
        TextSpan as_span = { .line = cell->line, .col = cell->col, .len = cell->len };
        u32 best_len = ~0u;
        for (u32 k = first_on[cell->line] - 1; k < noted_count && spans[noted[k]].line == cell->line; k++) {
            TextSpan const *wide = &spans[noted[k]];
            if (span_covers(wide, &as_span) && wide->len < best_len) {
                best_len = wide->len;
                cell->note = wide->note; /* the answer's: copied below */
            }
        }
    }
    ScratchRelease(t);
}

/* how many columns a line has: parted by two spaces or more (but for two after a sentence, which some type) */
internal u32 line_columns(String8 line) {
    u32 columns = 0;
    usize gap = 2;
    for (usize b = 0; b < line.size; b++) {
        if (line.str[b] == ' ') {
            gap++;
            continue;
        }
        b32 sentence =
            gap == 2 && b >= 3 && (line.str[b - 3] == '.' || line.str[b - 3] == '!' || line.str[b - 3] == '?');
        columns += gap >= 2 && !sentence;
        gap = 0;
    }
    return columns;
}

/* does line `l` begin as a heading (CLASS 6 from its first letter)? `paint`: where to look on from, line by line;
 * `whole`: is it one to its last letter? */
internal b32 heads_line(Page const *page, u32 l, u32 *paint, b32 *whole) {
    String8 line = Page_Line(page, l);
    usize letter = 0;
    while (letter < line.size && line.str[letter] == ' ')
        letter++;
    b32 heading = b_false;
    *whole = b_false;
    while (line.size && line.str[line.size - 1] == ' ')
        line.size--;
    for (; *paint < page->paint_count && page->paints[*paint].line <= l; (*paint)++) {
        Paint const *p = &page->paints[*paint];
        b32 its = p->line == l && p->cls == Paint_Heading;
        heading |= its && p->col == letter + 1;
        *whole |= its && p->col - 1u < line.size && p->col - 1u + p->len >= line.size;
    }
    return heading;
}

/* Which lines are a table's, and which is its heading: that is one from end to end, the names of the columns. One that
 * begins as a heading and goes on as text (a chunk's type, its address and size) is over something else */
internal void find_tables(Page *page, Arena *arena) {
    page->table = PushArray(arena, u32, page->lines + 2);
    page->title = PushArray(arena, u8, page->lines + 2);
    u32 paint = 0, head = 0;
    for (u32 l = 1; l <= page->lines; l++) {
        String8 line = Page_Line(page, l);
        u32 columns = line_columns(line);
        b32 whole;
        if (heads_line(page, l, &paint, &whole)) {
            head = whole && columns >= 3 ? l : 0;
            page->title[l] = !whole;
        } else if (!columns)
            head = 0;
        page->table[l] = head;
    }
}

void Page_Make(Page *page, Arena *arena, PageAnswer const *answer) {
    MemZero(page, sizeof(*page));
    page->text = Str8Copy(arena, answer->text);
    find_lines(page, arena);

    u32 count = answer->span_count;
    page->paints = PushArray(arena, Paint, count + 1);
    page->links = PushArray(arena, PageLink, count + 1);
    page->hidden = PushArray(arena, PageHidden, count + 1);
    page->cells = PushArray(arena, PageCell, count + 1);
    for (u32 n = 0; n < count; n++) {
        TextSpan const *sp = &answer->spans[n];
        /* off the page's lines, or empty: left out */
        if (sp->line < 1 || sp->line > page->lines || sp->col < 1 || sp->len < 1)
            continue;
        if (sp->has_class) {
            Paint *paint = &page->paints[page->paint_count++];
            paint->line = sp->line;
            paint->col = (u16)Min(sp->col, 0xffffu);
            paint->len = (u16)Min(sp->len, 0xffffu);
            paint->cls = sp->cls;
        }
        if (sp->dst.size) {
            PageLink *link = &page->links[page->link_count++];
            link->line = sp->line;
            link->col = sp->col;
            link->len = sp->len;
            link->dst = Str8Copy(arena, sp->dst);
            link->page = sp->page;
            link->tab = Str8Copy(arena, sp->tab);
            link->tab_page = sp->tab_page;
            link->at = Str8Copy(arena, sp->at);
        }
        if (sp->shown)
            page->hidden[page->hidden_count++] = (PageHidden){ sp->line, sp->col, sp->len };
        b32 a_stop = answer->stops && (sp->dst.size || sp->edit.size || sp->shown);
        if (sp->key.size || a_stop) {
            PageCell *cell = &page->cells[page->cell_count++];
            cell->line = sp->line;
            cell->col = sp->col;
            cell->len = sp->len;
            cell->key = Str8Copy(arena, sp->key);
            cell->note = sp->note; /* the answer's, until every note is settled */
            cell->edit = Str8Copy(arena, sp->edit);
            cell->names = sp->dst.size && !sp->edit.size;
        }
    }
    /* drawn line by line, a wider colour before the narrower ones on it, which then show */
    Sort(page->paints, page->paint_count, sizeof(Paint), cmp_paint_place, 0);
    find_tables(page, arena);
    page->begins = PushArray(arena, u8, page->lines + 2);
    if (answer->begins)
        MemCopy(page->begins, answer->begins, page->lines + 1);

    cells_by_key(page->cells, page->cell_count);
    notes_from_wider(page, answer->spans, count);
    for (u32 c = 0; c < page->cell_count; c++)
        page->cells[c].note = Str8Copy(arena, page->cells[c].note);
    Sort(page->cells, page->cell_count, sizeof(PageCell), cmp_cell_place, 0);
    index_cells(page, arena);
}

b32 Page_HidesAt(Page const *page, PagePos at) {
    for (u32 k = 0; k < page->hidden_count; k++) {
        PageHidden const *h = &page->hidden[k];
        if (h->line == at.line && at.col >= h->col && at.col - h->col < h->len)
            return b_true;
    }
    return b_false;
}

internal int cmp_key_tone(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(((KeyTone const *)a)->key, ((KeyTone const *)b)->key);
}

/* where the key stands in page->tones, or would */
internal u32 tone_at(Page const *page, String8 key) {
    u32 lo = 0, hi = page->tone_count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (Str8Cmp(page->tones[mid].key, key) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

u32 Page_Tone(Page const *page, String8 key) {
    u32 at = key.size ? tone_at(page, key) : page->tone_count;
    return at < page->tone_count && Str8Match(page->tones[at].key, key) ? page->tones[at].tone : 0;
}

/* Has what stands under one heading, the cells `c` up to `to`, anything to tell apart: a cell wider than two letters, or
 * two of a key side by side? A chunk whose type nobody knows has a key for each byte: every one in a tone of its own
 * would flicker, and say nothing */
internal b32 tones_say_something(Page const *page, u32 c, u32 to) {
    for (; c < to; c++) {
        PageCell const *k = &page->cells[c];
        if (k->len > 2 || (c + 1 < to && k[1].line == k->line && k[1].col <= k->col + k->len + 2 && k->key.size &&
                           Str8Match(k[1].key, k->key)))
            return b_true;
    }
    return b_false;
}

#define TABLE_COLUMNS 128

/* A table's columns: where the names of each stand in its heading, and whether it has a turn: one that has cells, but
 * for the first where that only names the row (the address of the chunk it is of) */
typedef struct {
    u32 from[TABLE_COLUMNS], to[TABLE_COLUMNS], turn[TABLE_COLUMNS]; /* turn: from 1; 0: none */
    u32 count;
} TableColumns;

/* the column a cell stands in: the one whose name is over it, or nearest to it (numbers stand to the right) */
internal u32 table_column(TableColumns const *t, PageCell const *k) {
    u32 best = 0, away = ~0u, from = k->col - 1, to = from + k->len;
    for (u32 c = 0; c < t->count; c++) {
        u32 d = from >= t->to[c] ? from - t->to[c] + 1 : to <= t->from[c] ? t->from[c] - to + 1 : 0;
        if (d < away) {
            best = c;
            away = d;
        }
    }
    return best;
}

/* of the table under the heading `head`, whose cells are c up to `to` */
internal void table_columns(Page const *page, u32 head, u32 c, u32 to, TableColumns *t) {
    MemZero(t, sizeof(*t));
    String8 line = Page_Line(page, head);
    usize gap = 2;
    for (usize b = 0; b < line.size; b++) {
        if (line.str[b] == ' ') {
            gap++;
            continue;
        }
        if (gap >= 2) {
            if (t->count == TABLE_COLUMNS)
                break;
            t->from[t->count++] = (u32)b;
        }
        t->to[t->count - 1] = (u32)b + 1;
        gap = 0;
    }
    for (; c < to; c++) {
        PageCell const *k = &page->cells[c];
        b32 names_row = k->names && page->cells_from[k->line] == c;
        if (page->table[k->line] == head && k->line != head && k->key.size && !names_row)
            t->turn[table_column(t, k)] = 1;
    }
    for (u32 n = 0, turn = 0; n < t->count; n++)
        t->turn[n] = t->turn[n] ? ++turn : 0;
}

/* does another key stand right beside the cell, `other` places in the page's cells from it, and has that tone already? */
internal b32 tone_beside(Page const *page, u32 c, u32 other, u32 tone) {
    PageCell const *a = &page->cells[Min(c, other)], *b = &page->cells[Max(c, other)];
    return a->line == b->line && b->col <= a->col + a->len + 2 && Page_Tone(page, page->cells[other].key) == tone;
}

/* By turns, in the order they are read, and anew after each heading: like
 * things below like headings (chunks of one type) have like tones, and the
 * eye learns which is which. In a table each row is such a thing: a column has
 * one tone from top to bottom, whatever a row leaves out, and so a field has
 * the same in a table of its values as among the bytes. A tone that stands
 * right beside it already is not taken. Under a heading where all that would
 * say nothing (tones_say_something) there is none */
void Page_Tones(Page *page, Arena *arena) {
    page->tones = PushArray(arena, KeyTone, page->cell_count + 1);
    for (u32 c = 0; c < page->cell_count; c++)
        page->tones[c].key = page->cells[c].key;
    Sort(page->tones, page->cell_count, sizeof(KeyTone), cmp_key_tone, 0);
    for (u32 c = 0; c < page->cell_count; c++) /* each key once */
        if (page->tones[c].key.size &&
            (!page->tone_count || !Str8Match(page->tones[page->tone_count - 1].key, page->tones[c].key)))
            page->tones[page->tone_count++].key = page->tones[c].key;

    u32 *head = PushArrayNoZero(arena, u32, page->cell_count + 1); /* the last heading's line, for each cell */
    for (u32 c = 0, line = 0, begins = 0, paint = 0; c < page->cell_count; c++) {
        b32 whole;
        while (line < page->cells[c].line)
            if (heads_line(page, ++line, &paint, &whole) || page->begins[line])
                begins = line;
        head[c] = begins;
    }
    u32 last = 0, under = 0; /* under: the cells of this heading end there */
    b32 plain = b_false, table = b_false;
    TableColumns columns;
    for (u32 c = 0; c < page->cell_count; c++) {
        PageCell const *k = &page->cells[c];
        if (c == under) {
            while (under < page->cell_count && head[under] == head[c])
                under++;
            last = 0;
            plain = !tones_say_something(page, c, under);
            table = !plain && head[c] && page->table[head[c]] == head[c];
            if (table)
                table_columns(page, head[c], c, under, &columns);
        }
        if (plain || !k->key.size || Page_Tone(page, k->key))
            continue;
        u32 turn = last;
        if (table && page->table[k->line] == head[c]) {
            turn = columns.turn[table_column(&columns, k)];
            if (!turn || (k->names && page->cells_from[k->line] == c))
                continue;
            page->tones[tone_at(page, k->key)].tone = (turn - 1) % PAGE_TONES + 1;
            continue;
        }
        u32 next = c + 1, tone = turn % PAGE_TONES + 1;
        while (next < page->cell_count && Str8Match(page->cells[next].key, k->key))
            next++;
        while ((c && tone_beside(page, c, c - 1, tone)) ||
               (next < page->cell_count && tone_beside(page, next - 1, next, tone)))
            tone = ++turn % PAGE_TONES + 1;
        page->tones[tone_at(page, k->key)].tone = tone;
        last = turn + 1;
    }
}

u32 Page_Aside(PageAnswer const *answer, Arena *arena, PageAnswer *out) {
    enum {
        ASIDE_GAP = 3,
        ASIDE_LEAST = 24
    };
    ArenaTemp t = ScratchGet(&arena, 1);
    Page page;
    Page_Make(&page, t.arena, answer);
    /* which of them have a line to stand beside, and how wide it all gets */
    u8 *moves = PushArray(t.arena, u8, page.lines + 3);
    u32 body = 0, title = 0;
    b32 under = b_false;
    for (u32 l = 1; l <= page.lines; l++) {
        String8 line = Page_Line(&page, l), next = Page_Line(&page, l + 1);
        u32 wide = Page_PlaceAt(&page, (PagePos){ l, (u32)line.size + 1 });
        moves[l] = page.title[l] && l < page.lines && Str8Trim(next).size && !page.title[l + 1];
        if (moves[l])
            title = Max(title, wide);
        else if (under)
            body = Max(body, wide);
        under |= moves[l];
    }
    if (!title) {
        ScratchRelease(t);
        return 0;
    }
    u32 *line_to =
        PushArray(t.arena, u32, page.lines + 2); /* where each line is then, and how many bytes in it begins */
    u32 *in = PushArray(t.arena, u32, page.lines + 2);
    u8 *begins = PushArray(arena, u8, page.lines + 3);
    u32 lines = 0;
    for (u32 l = 1; l <= page.lines; l++) {
        if (moves[l])
            continue;
        line_to[l] = ++lines;
        if (moves[l - 1]) {
            String8 line = Page_Line(&page, l);
            u32 wide = Page_PlaceAt(&page, (PagePos){ l, (u32)line.size + 1 });
            line_to[l - 1] = lines;
            in[l - 1] = (u32)line.size + body + ASIDE_GAP - wide;
            begins[lines] = 1;
        }
    }
    MemZero(out, sizeof(*out));
    out->stops = answer->stops;
    out->begins = begins;
    out->spans = PushArrayNoZero(arena, TextSpan, answer->span_count + 1);
    for (u32 k = 0; k < answer->span_count; k++) {
        TextSpan sp = answer->spans[k];
        if (sp.line >= 1 && sp.line <= page.lines) {
            sp.col += in[sp.line];
            sp.line = line_to[sp.line];
        }
        out->spans[out->span_count++] = sp;
    }
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    for (u32 l = 1; l <= page.lines; l++) {
        if (moves[l])
            continue;
        String8 line = Page_Line(&page, l);
        OutStr(&o, line);
        if (moves[l - 1]) {
            for (u32 k = (u32)line.size; k < in[l - 1]; k++)
                OutStr(&o, Str8Lit(" "));
            OutStr(&o, Page_Line(&page, l - 1));
        }
        OutStr(&o, Str8Lit("\n"));
    }
    out->text = Str8(start, (usize)(arena->base + arena->pos - start));
    ScratchRelease(t);
    return body + ASIDE_GAP + Min(title, (u32)ASIDE_LEAST);
}

String8 Page_Line(Page const *page, u32 line) {
    if (line < 1 || line > page->lines)
        return Str8(0, 0);
    u32 from = page->line_at[line - 1];
    u32 to = page->line_at[line] - 1; /* before its newline */
    return Str8Substr(page->text, from, Max(from, to));
}

/* ---- cells ---- */

u32 Page_CellAt(Page const *page, PagePos at) {
    if (at.line < 1 || at.line > page->lines)
        return NONE;
    /* cells may overlap (a field, and the bytes in it): the narrowest there */
    u32 best = NONE;
    for (u32 c = page->cells_from[at.line]; c < page->cells_from[at.line + 1]; c++) {
        PageCell const *k = &page->cells[c];
        b32 covers = at.col >= k->col && at.col < k->col + k->len;
        if (covers && (best == NONE || k->len < page->cells[best].len))
            best = c;
    }
    return best;
}

u32 Page_CellNear(Page const *page, u32 line, u32 col) {
    if (line < 1 || line > page->lines)
        return NONE;
    u32 best = NONE;
    u32 gap = ~0u;
    for (u32 c = page->cells_from[line]; c < page->cells_from[line + 1]; c++) {
        PageCell const *k = &page->cells[c];
        u32 last = k->col + k->len - 1;
        u32 d = 0;
        if (col < k->col)
            d = k->col - col;
        else if (col > last)
            d = col - last;
        if (d < gap) {
            gap = d;
            best = c;
        }
    }
    return best;
}

internal PagePos cell_pos(Page const *page, u32 c) {
    PagePos p = { page->cells[c].line, page->cells[c].col };
    return p;
}

/* ---- the cursor ---- */

u32 *Page_Places(Arena *arena, String8 line) {
    u32 *place = PushArrayNoZero(arena, u32, line.size + 1);
    u32 at = 0, before = 0;
    for (usize b = 0; b < line.size; b++) {
        if (!inside_letter(line, b)) {
            before = at;
            at += Utf8Cells(line.str + b, line.size - b);
        }
        place[b] = before;
    }
    place[line.size] = at;
    return place;
}

u32 Page_PlaceAt(Page const *page, PagePos at) {
    String8 line = Page_Line(page, at.line);
    usize b = at.col ? at.col - 1 : 0;
    if (b >= line.size)
        return places_before(line, line.size) + (u32)(b - line.size);
    return places_before(line, letter_start(line, b));
}

u32 Page_ColAt(Page const *page, u32 line, u32 place) {
    String8 s = Page_Line(page, line);
    u32 at = 0;
    for (usize b = 0; b < s.size; b = letter_end(s, b)) {
        at += Utf8Cells(s.str + b, s.size - b);
        if (place < at)
            return (u32)b + 1;
    }
    return (u32)s.size + 1 + (place - at);
}

/* Where what follows of a wrapped line stands: under its second column. That
 * begins after two spaces or more, or, where a name fills the first column,
 * after one, in the place it has on the line above (`above`; 0: none) */
internal u32 wrap_indent(String8 line, u32 const *place, u32 cols, u32 above) {
    usize b = 0;
    while (b < line.size && line.str[b] == ' ')
        b++;
    u32 indent = place[b];
    for (usize k = b + 1; k < line.size; k++) {
        if (line.str[k] == ' ' || line.str[k - 1] != ' ')
            continue;
        b32 after_two = k >= 2 && line.str[k - 2] == ' ';
        if (after_two || place[k] == above) {
            indent = place[k];
            break;
        }
    }
    return indent <= cols / 2 ? indent : 0; /* (no room beside it: from the left) */
}

/* how far a row goes that begins at byte `from` and has `room` places; it is not broken before the place `least` (a
 * long value begins beside its name, not under it) */
internal usize wrap_end(String8 line, u32 const *place, usize from, u32 room, u32 least) {
    usize end = from;
    while (end < line.size && place[letter_end(line, end)] - place[from] <= room)
        end = letter_end(line, end);
    if (end == line.size)
        return end;
    if (end == from)
        return letter_end(line, from); /* a letter at least */
    if (line.str[end] == ' ')
        return end;
    for (usize b = end; b > from + 1 && place[b - 1] > least; b--) {
        if (line.str[b - 1] == ' ' && line.str[b - 2] != ' ')
            return b - 1;
    }
    return end; /* one long word: a path, an address */
}

/* is one of the lines that stand together from `l` on (to an empty one) a table's? */
internal b32 table_from(Page const *page, u32 l) {
    for (; l <= page->lines && Page_Line(page, l).size; l++) {
        if (line_columns(Page_Line(page, l)) >= 3)
            return b_true;
    }
    return b_false;
}

/* by line: is all of it a heading? In `arena`, lines + 2 of them */
internal u8 *heading_lines(Page const *page, Arena *arena) {
    u8 *heading = PushArray(arena, u8, page->lines + 2);
    for (u32 k = 0; k < page->paint_count; k++) {
        Paint const *p = &page->paints[k];
        if (p->cls == Paint_Heading && p->col == 1 && p->line <= page->lines && p->len >= Page_Line(page, p->line).size)
            heading[p->line] = 1;
    }
    return heading;
}

u32 Page_Parts(Page const *page, Arena *arena, PagePart **out) {
    ArenaTemp t = ScratchGet(&arena, 1);
    u8 *heading = heading_lines(page, t.arena);
    u32 most = 0, count = 0;
    for (u32 l = 1; l <= page->lines; l++)
        most += heading[l];
    PagePart *parts = *out = PushArray(arena, PagePart, most + 1);
    for (u32 l = 1; l <= page->lines; l++) {
        String8 line = Str8Trim(Page_Line(page, l));
        if (heading[l] && line.size && line_columns(line) < 2) {
            parts[count++] = (PagePart){ .name = line, .line = l, .to = l };
        } else if (count) {
            parts[count - 1].to = l;
            parts[count - 1].filled |= line.size > 0;
        }
    }
    ScratchRelease(t);
    return count;
}

u32 *Page_Inner(Page const *page, Arena *arena) {
    ArenaTemp t = ScratchGet(&arena, 1);
    u32 *inner = PushArray(arena, u32, page->lines + 2);
    u32 *held = PushArray(t.arena, u32, page->lines + 1); /* the rows that may still go on, the outermost first */
    u32 *in = PushArray(t.arena, u32, page->lines + 2);   /* how far in each begins */
    u32 depth = 0;
    for (u32 l = 1; l <= page->lines; l++) {
        String8 line = Page_Line(page, l);
        while (in[l] < line.size && line.str[in[l]] == ' ')
            in[l]++;
        if (!page->table[l] || page->table[l] == l) { /* no table's, or its heading */
            depth = 0;
            continue;
        }
        while (depth && in[held[depth - 1]] >= in[l])
            depth--;
        for (u32 k = 0; k < depth; k++)
            inner[held[k]] = l - held[k];
        held[depth++] = l;
    }
    ScratchRelease(t);
    return inner;
}

PageRow *Page_Wrap(Page const *page, Arena *arena, u32 cols, u8 const *hide, u32 *count, u32 *widest) {
    cols = Max(cols, 4u);
    /* one after the other in the arena (nothing else is put there meanwhile): a row for each letter would be the
     * most, and to ask for so many is too much for a text of many MB */
    PageRow *rows = GrowFrom(arena, PageRow);
    u32 n = 0, above = 0;
    b32 table = b_false, together = b_false; /* the line before was not empty, and its lines have a table among them */
    *widest = 0;
    for (u32 l = 1; l <= page->lines; l++) {
        String8 line = Page_Line(page, l);
        if (!together)
            table = table_from(page, l);
        together = line.size > 0;
        if (hide && hide[l])
            continue;
        ArenaTemp t = ScratchGet(&arena, 1);
        u32 *place = Page_Places(t.arena, line);
        u32 indent = line.size ? wrap_indent(line, place, cols, above) : 0;
        above = indent;
        usize from = 0;
        do {
            u32 in = from ? indent : 0;
            usize to = table && line_columns(line) >= 2 ? line.size
                                                        : wrap_end(line, place, from, cols - in, from ? 0 : indent);
            *GrowStruct(arena, PageRow) = (PageRow){ l, (u32)from, (u32)to, in };
            n++;
            *widest = Max(*widest, in + place[to] - place[from]);
            while (to < line.size && line.str[to] == ' ')
                to++; /* the space it was broken at is not drawn */
            from = to;
        } while (from < line.size);
        ScratchRelease(t);
    }
    *count = n;
    return rows;
}

/* on the page, and on the first byte of a letter */
PagePos Page_Clamp(Page const *page, PagePos at) {
    at.line = Clamp(1u, at.line, Max(1u, page->lines));
    String8 line = Page_Line(page, at.line);
    at.col = Clamp(1u, at.col, Max(1u, (u32)line.size));
    at.col = (u32)letter_start(line, at.col - 1) + 1;
    return at;
}

PagePos Page_Home(Page const *page, b32 end) {
    if (page->cell_count)
        return cell_pos(page, end ? page->cell_count - 1 : 0);
    PagePos p = { end ? Max(1u, page->lines) : 1, 1 };
    return p;
}

/* without cells: a letter across, a line down */
internal i32 step_letters(Page const *page, PagePos *cur, i32 across, i32 down) {
    if (across) {
        String8 line = Page_Line(page, cur->line);
        if (across < 0 && cur->col > 1) {
            cur->col = (u32)letter_start(line, cur->col - 2) + 1;
        } else if (across > 0) {
            usize next = letter_end(line, cur->col - 1);
            if (next < line.size)
                cur->col = (u32)next + 1;
        }
        return 0;
    }
    i64 to = (i64)cur->line + down;
    if (to < 1)
        return -1;
    if (to > page->lines)
        return 1;
    cur->line = (u32)to;
    *cur = Page_Clamp(page, *cur);
    return 0;
}

i32 Page_Step(Page const *page, PagePos *cur, i32 across, i32 down) {
    if (!page->cell_count)
        return step_letters(page, cur, across, down);
    if (across) {
        u32 at = Page_CellAt(page, *cur);
        if (at == NONE)
            at = Page_CellNear(page, cur->line, cur->col);
        if (at == NONE)
            return 0; /* a line without cells: nowhere across */
        i64 to = (i64)at + across;
        if (to < 0)
            return -1;
        if (to >= page->cell_count)
            return 1;
        *cur = cell_pos(page, (u32)to);
        return 0;
    }
    /* down or up: lines without cells (a fold, the header) are passed over */
    for (i64 line = (i64)cur->line + down; line >= 1 && line <= page->lines; line += down) {
        u32 c = Page_CellNear(page, (u32)line, cur->col);
        if (c != NONE) {
            *cur = cell_pos(page, c);
            return 0;
        }
    }
    return down < 0 ? -1 : 1;
}

/* ---- selections ---- */

void Page_Order(PagePos *a, PagePos *b) {
    b32 after = a->line > b->line || (a->line == b->line && a->col > b->col);
    if (!after)
        return;
    PagePos t = *a;
    *a = *b;
    *b = t;
}

String8 Page_Slice(Page const *page, Arena *arena, PagePos a, PagePos b) {
    Page_Order(&a, &b);
    u32 end_cell = Page_CellAt(page, b);
    if (end_cell != NONE) {
        PageCell const *k = &page->cells[end_cell];
        b.col = k->col + k->len - 1; /* a cell at the end: the whole of it */
    }
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    for (u32 l = a.line; l <= b.line && l <= page->lines; l++) {
        String8 line = Page_Line(page, l);
        usize from = l == a.line ? Min((usize)a.col - 1, line.size) : 0;
        usize to = l == b.line ? Min((usize)b.col, line.size) : line.size;
        from = letter_start(line, from); /* whole letters */
        if (to && to < line.size)
            to = letter_end(line, to - 1);
        if (to > from)
            OutStr(&o, Str8Substr(line, from, to));
        if (l < b.line)
            OutStr(&o, Str8Lit("\n"));
    }
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

b32 Page_Word(Page const *page, PagePos at, PagePos *from, PagePos *to) {
    String8 line = Page_Line(page, at.line);
    if (at.col < 1 || at.col > line.size || line.str[at.col - 1] == ' ')
        return b_false;
    u32 a = at.col;
    u32 b = at.col;
    while (a > 1 && line.str[a - 2] != ' ')
        a--;
    while (b < line.size && line.str[b] != ' ')
        b++;
    from->line = to->line = at.line;
    from->col = a;
    to->col = b;
    return b_true;
}

/* ---- the topics a node can be read by ---- */

/* a word among FLAGS, which are parted by spaces */
internal b32 tab_flag(String8 flags, String8 word) {
    while (flags.size) {
        if (Str8Match(Str8Eat(&flags, ' '), word))
            return b_true;
    }
    return b_false;
}

/* a line of `tabs`: NAME PAGES [SAYS [FLAGS]]. The fields unescaped in `arena`; false if it names nothing */
internal b32 tab_read(Arena *arena, String8 line, Tab *tab) {
    MemZero(tab, sizeof(*tab));
    tab->name = Str8Unescape(arena, Str8Eat(&line, '\t'));
    u64 pages = Str8ToU64(Str8Eat(&line, '\t'), 10);
    tab->pages = (u32)Clamp((u64)1, pages, (u64)0xffffffff);
    tab->says = Str8Unescape(arena, Str8Eat(&line, '\t'));
    String8 flags = Str8Unescape(arena, Str8Eat(&line, '\t'));
    tab->first = tab_flag(flags, Str8Lit("first"));
    tab->end = tab_flag(flags, Str8Lit("end"));
    tab->panel = tab_flag(flags, Str8Lit("panel"));
    tab->parts = tab->panel && tab_flag(flags, Str8Lit("parts"));
    tab->tint = tab_flag(flags, Str8Lit("tint"));
    tab->aside = tab_flag(flags, Str8Lit("aside"));
    tab->find = tab_flag(flags, Str8Lit("find"));
    tab->find_seen = tab->find && tab_flag(flags, Str8Lit("find-seen"));
    return tab->name.size > 0 && tab->name.size <= TAB_NAME_MAX;
}

u32 Tab_Named(Tab const *tabs, u32 count, String8 name) {
    for (u32 i = 0; i < count; i++) {
        if (Str8Match(tabs[i].name, name))
            return i;
    }
    return NODE_NONE;
}

/* a node's tabs, in `arena`, in the order of their row; how many: 0 if it has none */
u32 Tabs_Read(String8 lines, Arena *arena, Tab **out) {
    *out = 0;
    if (!lines.size)
        return 0;
    u32 most = 1;
    for (usize i = 0; i < lines.size; i++)
        most += lines.str[i] == '\n';
    Tab *tabs = PushArray(arena, Tab, most);
    u32 count = 0;
    while (lines.size) {
        Tab tab;
        /* a name that was there already is no other topic: it could not be asked for */
        if (tab_read(arena, Str8Eat(&lines, '\n'), &tab) && Tab_Named(tabs, count, tab.name) == NODE_NONE)
            tabs[count++] = tab;
    }
    *out = tabs;
    return count;
}
