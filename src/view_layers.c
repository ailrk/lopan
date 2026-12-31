/*
 * Layers on the map: what the index says there are, and how each is painted.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- layers ---- */

enum {
    Draw_Tint = 1,
    Draw_Kind,
    Draw_Mark,
    Draw_Lines
};

internal String8 layer_name(View *v, u32 k) {
    return Str8(v->layers[k].name, v->layers[k].name_len);
}

internal int cmp_f64_(void const *a, void const *b, void *ctx) {
    (void)ctx;
    f64 x = *(f64 const *)a, y = *(f64 const *)b;
    return (x > y) - (x < y);
}

/* The layers the index names (attributes of the root), keeping which were
 * on; then, per node, what the ones that are on say. */
/* text at most `cap` bytes long into a fixed field */
internal u32 copy_field(u8 *field, usize cap, String8 text) {
    u32 len = (u32)Min(text.size, cap);
    MemCopy(field, text.str, len);
    return len;
}

/* layer-NAME attributes of the root, which say how a layer is drawn and named */
internal String8 layer_attr(Index *ix, Arena *arena, char const *what, String8 name) {
    return Idx_Attr(ix, ix->root, Str8Cat2(arena, Str8C(what), name));
}

/* how a layer is drawn, from what the index says: tint, fade, scale, kind, mark or lines */
internal void layer_drawing(ViewLayer *l, String8 how) {
    l->style = 0;
    if (Str8Match(how, Str8Lit("fade"))) {
        l->style = 1;
    } else if (Str8Match(how, Str8Lit("scale"))) {
        l->style = 2;
    }
    if (Str8Match(how, Str8Lit("tint")) || l->style) {
        l->drawing = Draw_Tint;
    } else if (Str8Match(how, Str8Lit("kind"))) {
        l->drawing = Draw_Kind;
    } else if (Str8Match(how, Str8Lit("mark"))) {
        l->drawing = Draw_Mark;
    } else {
        l->drawing = Draw_Lines;
    }
}

internal int cmp_layers(void const *a, void const *b, void *ctx) {
    (void)ctx;
    ViewLayer const *x = a, *y = b;
    return Str8Cmp(Str8((u8 *)x->name, x->name_len), Str8((u8 *)y->name, y->name_len));
}

/* The layers the index lists, attributes of the root: `layer:NAME DRAWING`, then `layer-ask:NAME DRAWING [WORDS]`, whose
 * values can be asked for. Of two with one name the first counts, and one that is here before one that isn't. By name, so
 * that a row stays where it is when its values come. One that was on stays on, if it ran */
internal void layers_read(View *v) {
    Index *ix = v->ix;
    ViewLayer was[32];
    u32 was_count = v->layer_count;
    MemCopy(was, v->layers, sizeof(ViewLayer) * was_count);

    v->layer_count = 0;
    for (u32 at = 0; at < 2 * ix->attr_count; at++) {
        Attr *a = &ix->attrs[at % ix->attr_count];
        String8 lead = at < ix->attr_count ? Str8Lit("layer:") : Str8Lit("layer-ask:");
        String8 name = a->node == ix->root && Str8HasPrefix(a->key, lead) ? Str8Skip(a->key, lead.size) : Str8(0, 0);
        if (!name.size || name.size > 47 || v->layer_count == ArrayCount(v->layers)) {
            continue;
        }
        u32 twice = 0;
        while (twice < v->layer_count && !Str8Match(layer_name(v, twice), name))
            twice++;
        if (twice < v->layer_count) {
            continue;
        }
        ViewLayer *l = &v->layers[v->layer_count++];
        MemZero(l, sizeof(*l));
        MemCopy(l->name, name.str, name.size);
        l->name_len = (u32)name.size;
        String8 how = a->value;
        layer_drawing(l, Str8Eat(&how, ' '));

        ArenaTemp scratch = ScratchGet(0, 0);
        l->ran = layer_attr(ix, scratch.arena, "layer-ran:", name).size != 0;
        /* in English: translated when drawn */
        l->about_len = copy_field(l->about, sizeof(l->about), layer_attr(ix, scratch.arena, "layer-about:", name));
        l->low_len = copy_field(l->low, sizeof(l->low), layer_attr(ix, scratch.arena, "layer-low:", name));
        l->high_len = copy_field(l->high, sizeof(l->high), layer_attr(ix, scratch.arena, "layer-high:", name));
        ScratchRelease(scratch);

        for (u32 w = 0; w < was_count; w++) {
            b32 same = was[w].name_len == name.size && memcmp(was[w].name, name.str, name.size) == 0;
            if (same) {
                l->on = was[w].on && l->ran;
            }
        }
    }
    Sort(v->layers, v->layer_count, sizeof(ViewLayer), cmp_layers, 0);
}

/* the numbers a layer gives, sorted, each once */
internal u32 layer_values(Index *ix, Arena *arena, String8 name, f64 **out) {
    f64 *vals = PushArrayNoZero(arena, f64, ix->attr_count + 1);
    u32 count = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        if (Str8Match(ix->attrs[i].key, name)) {
            vals[count++] = strtod((char *)Str8CStr(arena, ix->attrs[i].value), 0);
        }
    }
    Sort(vals, count, sizeof(f64), cmp_f64_, 0);
    u32 distinct = 0;
    for (u32 i = 0; i < count; i++) {
        if (!i || vals[i] != vals[i - 1]) {
            vals[distinct++] = vals[i];
        }
    }
    *out = vals;
    return distinct;
}

/* where x stands among the sorted values: its index */
internal u32 rank_of(f64 *vals, u32 count, f64 x) {
    u32 lo = 0, hi = count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (vals[mid] < x) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

/* A tint: each node pale to strong by the rank of its value among those
 * there are (one file changed a thousand times does not leave the rest
 * pale). What holds them shows the most of what is inside, while closed. */
/* a number as a person writes it: a whole one in full (2000000, not 2e+06), another to six figures */
internal void number_plain(char *text, usize size, f64 value) {
    b32 whole = value == floor(value) && fabs(value) < 1e15;
    if (whole)
        snprintf(text, size, "%.0f", value);
    else
        snprintf(text, size, "%.6g", value);
}

internal void layer_tint(View *v, ViewLayer *l, String8 name) {
    Index *ix = v->ix;
    u32 n = ix->node_count;
    v->heat_style = l->style;
    v->heat = PushArrayNoZero(v->ix_arena, f32, n + 1);
    v->heat_own = PushArray(v->ix_arena, u8, n + 1);
    for (u32 i = 0; i < n; i++) {
        v->heat[i] = -1;
    }

    ArenaTemp scratch = ScratchGet(0, 0);
    f64 *vals;
    u32 distinct = layer_values(ix, scratch.arena, name, &vals);
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, name) || a->node == NONE) {
            continue;
        }
        f64 x = strtod((char *)Str8CStr(scratch.arena, a->value), 0);
        u32 rank = rank_of(vals, distinct, x);
        /* one value: none stands out, so all are pale (of two colours, between them) */
        f32 heat = l->style == 2 ? 0.5f : 0;
        if (distinct > 1) {
            heat = (f32)rank / (f32)(distinct - 1);
            heat = l->style == 1 ? 1 - heat : heat; /* fade: the lowest is the strongest */
        }
        v->heat[a->node] = heat;
        v->heat_own[a->node] = 1;
    }
    if (distinct) {
        f64 lowest = vals[0], highest = vals[distinct - 1];
        number_plain(l->lo, sizeof(l->lo), lowest);
        number_plain(l->hi, sizeof(l->hi), highest);
        snprintf(l->range, sizeof(l->range), "%s \xe2\x80\x93 %s", l->lo, l->hi);
        if (distinct == 1) /* one value has no other end */
            l->hi[0] = l->range[0] = 0;
    }

    /* what is inside first: an id says nothing of where a node is, so their order in the index doesn't do */
    u32 *order = Idx_PreOrder(ix, scratch.arena);
    for (u32 k = n; k-- > 0;) {
        u32 i = order[k], up = i == NONE ? NONE : N(v, i)->parent;
        if (up != NONE && !v->heat_own[up] && v->heat[i] > v->heat[up]) {
            v->heat[up] = v->heat[i];
        }
    }
    ScratchRelease(scratch);
}

/* ---- the words of a kind layer, and their colours ----
 *
 * A kind layer tells eight words apart (KIND_WORDS); each has a place in
 * the legend and one of eight colours. Left to itself, lopan gives both by
 * the order the words are met. Whoever made the layer can say them, a
 * line of the root for each word (docs/layers.md):
 *
 *     a  .  layer-colour:NAME:WORD  [PLACE ]COLOUR
 *
 * Words so named come first, by PLACE; a colour that a line names stays
 * that word's even while no node has the word, so no other word is given
 * it. Only words some node has are in the legend. */

/* the colours by name: their places in pal.kinds */
internal char const *kind_colour_names[KIND_WORDS] = { "blue", "amber", "green", "magenta",
                                                       "cyan", "red",   "lime",  "violet" };

enum {
    KIND_NAMED_MAX = 32, /* the words a layer's lines may name */
    KIND_SEEN_MAX = 64,  /* the different words looked at; any past that share the last colour */
    KIND_WORD_LEN = 39,  /* a word is told from another by this much of it */
};
#define KIND_NO_PLACE 0xffffffffu

typedef struct {
    String8 word;
    u32 place; /* KIND_NO_PLACE: named without one, after those that have one */
    u8 colour;
} KindNamed;

typedef struct {
    KindNamed v[KIND_NAMED_MAX];
    u32 count;
    b32 colour_taken[KIND_WORDS]; /* a line names it: not for a word that no line names */
} KindNames;

internal String8 kind_word_cut(String8 word) {
    return Str8Prefix(word, Min(word.size, (usize)KIND_WORD_LEN));
}

/* "4 red" or "red": the place if there is one, and the colour; false if it is neither */
internal b32 kind_colour_read(String8 value, u32 *place, u8 *colour) {
    String8 rest = Str8Trim(value);
    *place = KIND_NO_PLACE;

    b32 has_place = rest.size && rest.str[0] >= '0' && rest.str[0] <= '9';
    if (has_place) {
        String8 number = Str8Eat(&rest, ' ');
        for (usize i = 0; i < number.size; i++) {
            if (number.str[i] < '0' || number.str[i] > '9')
                return b_false;
        }
        *place = (u32)Min(Str8ToU64(number, 10), (u64)KIND_NO_PLACE - 1);
        rest = Str8Trim(rest);
    }

    for (u32 c = 0; c < KIND_WORDS; c++) {
        if (Str8Match(rest, Str8C(kind_colour_names[c]))) {
            *colour = (u8)c;
            return b_true;
        }
    }
    return b_false;
}

/* The word a line of the root names for this layer, if it is one of its
 * colour lines. With layers `a` and `a:b`, the key layer-colour:a:b:c is
 * the longer name's: the word c of a:b. */
internal b32 kind_colour_line(View *v, String8 layer, String8 key, String8 *word) {
    String8 lead = Str8Lit("layer-colour:");
    if (!Str8HasPrefix(key, lead))
        return b_false;
    String8 rest = Str8Skip(key, lead.size);

    b32 mine = rest.size > layer.size + 1 && Str8HasPrefix(rest, layer) && rest.str[layer.size] == ':';
    if (!mine)
        return b_false;

    for (u32 k = 0; k < v->layer_count; k++) {
        String8 other = layer_name(v, k);
        b32 longer = other.size > layer.size;
        b32 fits = rest.size > other.size + 1 && Str8HasPrefix(rest, other) && rest.str[other.size] == ':';
        if (longer && fits)
            return b_false;
    }
    *word = kind_word_cut(Str8Skip(rest, layer.size + 1));
    return word->size != 0;
}

internal b32 kind_named_before(KindNamed *a, KindNamed *b) {
    if (a->place != b->place)
        return a->place < b->place;
    return Str8Cmp(a->word, b->word) < 0;
}

/* what the lines of the root say of this layer's words: in the order of the legend */
internal void kind_names_read(View *v, String8 layer, KindNames *names) {
    Index *ix = v->ix;
    MemZero(names, sizeof(*names));

    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        String8 word;
        u32 place;
        u8 colour;
        if (a->node != ix->root || !kind_colour_line(v, layer, a->key, &word))
            continue;
        if (!kind_colour_read(a->value, &place, &colour))
            continue; /* a colour not known: as if the line was not sent */

        /* a word named twice: the line with the lowest place stands */
        KindNamed *known = 0;
        for (u32 k = 0; k < names->count; k++) {
            if (Str8Match(names->v[k].word, word))
                known = &names->v[k];
        }
        if (known && known->place <= place)
            continue;
        if (!known && names->count == KIND_NAMED_MAX)
            continue;
        if (!known)
            known = &names->v[names->count++];
        *known = (KindNamed){ word, place, colour };
    }

    for (u32 k = 0; k < names->count; k++)
        names->colour_taken[names->v[k].colour] = b_true;

    /* by place, then by word (few: an insertion sort) */
    for (u32 k = 1; k < names->count; k++) {
        KindNamed moving = names->v[k];
        u32 at = k;
        while (at > 0 && kind_named_before(&moving, &names->v[at - 1])) {
            names->v[at] = names->v[at - 1];
            at--;
        }
        names->v[at] = moving;
    }
}

/* the colour of the nth word no line names: one that no line names, while there is one */
internal u8 kind_free_colour(KindNames *names, u32 nth) {
    u8 free_colours[KIND_WORDS];
    u32 free_count = 0;
    for (u32 c = 0; c < KIND_WORDS; c++) {
        if (!names->colour_taken[c])
            free_colours[free_count++] = (u8)c;
    }
    if (!free_count)
        return (u8)(nth % KIND_WORDS);
    return free_colours[nth % free_count];
}

/* a word some node has, and where it stands among the others */
typedef struct {
    String8 word;
    u32 rank; /* named: its place among the named; else after them, in the order met */
    b32 named;
    u8 colour;
} KindSeen;

/* The words the nodes have for this layer, into the view's eight: the
 * named by their places, then the others as met. Those past the eighth
 * share the last. */
internal void kind_words_set(View *v, String8 layer) {
    Index *ix = v->ix;
    ArenaTemp scratch = ScratchGet(0, 0);
    KindNames *names = PushArray(scratch.arena, KindNames, 1);
    kind_names_read(v, layer, names);

    KindSeen *seen = PushArray(scratch.arena, KindSeen, KIND_SEEN_MAX);
    u32 seen_count = 0;
    u32 unnamed = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, layer) || a->node == NONE || !a->value.size)
            continue;
        String8 word = kind_word_cut(a->value);

        b32 met = b_false;
        for (u32 k = 0; k < seen_count && !met; k++)
            met = Str8Match(seen[k].word, word);
        if (met || seen_count == KIND_SEEN_MAX)
            continue;

        KindSeen *s = &seen[seen_count++];
        *s = (KindSeen){ word, 0, b_false, 0 };
        for (u32 k = 0; k < names->count; k++) {
            if (Str8Match(names->v[k].word, word)) {
                s->named = b_true;
                s->rank = k;
                s->colour = names->v[k].colour;
            }
        }
        if (!s->named) {
            s->rank = KIND_NAMED_MAX + unnamed;
            s->colour = kind_free_colour(names, unnamed);
            unnamed++;
        }
    }

    /* the eight with the lowest ranks, in that order */
    v->kind_count = 0;
    while (v->kind_count < KIND_WORDS) {
        KindSeen *next = 0;
        for (u32 k = 0; k < seen_count; k++) {
            b32 placed = seen[k].rank == KIND_NO_PLACE;
            if (!placed && (!next || seen[k].rank < next->rank))
                next = &seen[k];
        }
        if (!next)
            break;
        u32 q = v->kind_count++;
        v->kind_lens[q] = (u32)next->word.size;
        MemCopy(v->kind_words[q], next->word.str, next->word.size);
        v->kind_colour[q] = next->colour;
        next->rank = KIND_NO_PLACE; /* taken */
    }
    ScratchRelease(scratch);
}

/* the number of a word of the kind layer (1 to 8); one that is not among the eight shares the last */
internal u8 kind_word(View *v, String8 word) {
    String8 cut = kind_word_cut(word);
    for (u32 w = 0; w < v->kind_count; w++) {
        if (v->kind_lens[w] == cut.size && memcmp(v->kind_words[w], cut.str, cut.size) == 0) {
            return (u8)(w + 1);
        }
    }
    return (u8)v->kind_count;
}

/* the colour a word of the kind layer is painted with (q: 0 to 7) */
internal Color kind_color(View *v, u32 q) {
    return v->pal.kinds[v->kind_colour[q] % KIND_WORDS];
}

/* How much of what a box holds has each word, for the stripes of a closed
 * box: a part of 255 for each of the eight words, at least 1 for a word
 * that is there at all (one among a thousand is still to be seen). */
internal void kind_shares_of(u32 *votes, u8 *share) {
    u32 all = 0;
    for (u32 q = 1; q <= KIND_WORDS; q++) {
        all += votes[q];
    }
    for (u32 q = 1; q <= KIND_WORDS; q++) {
        u32 part = all ? (u32)((u64)votes[q] * 255 / all) : 0;
        if (votes[q] && !part) {
            part = 1;
        }
        share[q - 1] = (u8)part;
    }
}

/* A kind: each node coloured by its word. What holds them has no word of
 * its own: closed, it shows the words of what is in it, each by its share
 * (draw_kind_stripes). Each node's votes, word by word, are gathered from
 * the bottom up, through every box on the way: a word deep inside is
 * still counted at the top. kind_of of such a box is the word most have. */
internal void layer_kinds(View *v, String8 name) {
    Index *ix = v->ix;
    u32 n = ix->node_count;
    v->kind_of = PushArray(v->ix_arena, u8, n + 1);
    v->kind_own = PushArray(v->ix_arena, u8, n + 1);
    v->kind_share = PushArray(v->ix_arena, u8, (usize)(n + 1) * KIND_WORDS);
    kind_words_set(v, name);
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, name) || a->node == NONE || !a->value.size) {
            continue;
        }
        v->kind_of[a->node] = kind_word(v, a->value);
    }
    for (u32 i = 0; i < n; i++) {
        v->kind_own[i] = v->kind_of[i] != 0;
    }

    ArenaTemp scratch = ScratchGet(0, 0);
    enum {
        WORDS = KIND_WORDS + 1
    }; /* votes for words 1 to 8; 0 is none */
    u32 *votes = PushArray(scratch.arena, u32, (usize)(n + 1) * WORDS);
    u32 *order = Idx_PreOrder(ix, scratch.arena); /* what is inside first, whatever the ids */
    for (u32 k = n; k-- > 0;) {
        u32 i = order[k], up = i == NONE ? NONE : N(v, i)->parent;
        if (up == NONE) {
            continue;
        }
        u32 *mine = &votes[(usize)i * WORDS], *theirs = &votes[(usize)up * WORDS];
        if (v->kind_own[i]) {
            theirs[v->kind_of[i]]++;
        } else {
            for (u32 q = 1; q < WORDS; q++) {
                theirs[q] += mine[q];
            }
        }
    }
    for (u32 i = 0; i < n; i++) {
        if (v->kind_own[i]) {
            continue;
        }
        u32 *mine = &votes[(usize)i * WORDS];
        u32 best = 0;
        for (u32 q = 1; q < WORDS; q++) {
            if (mine[q] > mine[best]) {
                best = q;
            }
        }
        if (best && mine[best]) {
            v->kind_of[i] = (u8)best;
        }
        kind_shares_of(mine, &v->kind_share[(usize)i * KIND_WORDS]);
    }
    ScratchRelease(scratch);
}

/* A mark: the nodes that have it (1), and what holds them (2) */
internal void layer_marks(View *v, ViewLayer *l, String8 name) {
    Index *ix = v->ix;
    if (!v->marked) {
        v->marked = PushArray(v->ix_arena, u8, ix->node_count + 1);
    }
    u32 count = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, name) || a->node == NONE) {
            continue;
        }
        v->marked[a->node] = 1;
        count++;
        for (u32 up = N(v, a->node)->parent; up != NONE && !v->marked[up]; up = N(v, up)->parent) {
            v->marked[up] = 2;
        }
    }
    snprintf(l->range, sizeof(l->range), "%u", count);
}

/* What the layers that are on paint, worked out again: one tint and one
 * kind at a time, any number of marks. */
internal void layers_rebuild(View *v) {
    if (!v->ix) {
        return;
    }
    layers_read(v);

    /* a lines layer is its edge type, switched with its own row */
    for (u32 k = 0; k < v->layer_count; k++) {
        if (v->layers[k].drawing != Draw_Lines) {
            continue;
        }
        for (u32 t = 0; t < v->type_count; t++) {
            if (Str8Match(v->types[t], layer_name(v, k))) {
                v->type_on[t] = v->layers[k].on;
            }
        }
    }

    v->heat = 0;
    v->kind_of = 0;
    v->marked = 0;
    v->kind_count = 0;
    for (u32 k = 0; k < v->layer_count; k++) {
        ViewLayer *l = &v->layers[k];
        if (!l->on) {
            continue;
        }
        String8 name = layer_name(v, k);
        if (l->drawing == Draw_Tint && !v->heat) {
            layer_tint(v, l, name);
        } else if (l->drawing == Draw_Kind && !v->kind_of) {
            layer_kinds(v, name);
        } else if (l->drawing == Draw_Mark) {
            layer_marks(v, l, name);
        }
    }
}

void View_LayersChanged(View *v, String8 on) {
    if (!v->ix)
        return;
    layers_rebuild(v);
    for (u32 k = 0; k < v->layer_count; k++) {
        if (!on.size || !Str8Match(layer_name(v, k), on) || !v->layers[k].ran)
            continue;
        /* one layer at a time */
        for (u32 o = 0; o < v->layer_count; o++)
            if (o != k) {
                if (v->layers[o].on)
                    command(v, VCmd_Layer, Str8(0, 0), 0, layer_name(v, o));
                v->layers[o].on = b_false;
            }
        v->layers[k].on = b_true;
    }
    layers_rebuild(v);
    /* lines a layer brought are edges like any other: their types may be new */
    u32 sel = v->sel.at;
    select_node(v, sel);
}

b32 View_MenuPick(View *v, String8 label) {
    if (!v->menu_open)
        return b_false;
    for (u32 k = 0; k < v->menu_count; k++)
        if (v->menu[k].act && Str8HasPrefix(Str8(v->menu[k].label, v->menu[k].label_len), label)) {
            menu_do(v, k);
            return b_true;
        }
    return b_false;
}

void View_ToggleLayer(View *v, String8 name) {
    for (u32 k = 0; k < v->layer_count; k++)
        if (Str8Match(layer_name(v, k), name)) {
            toggle_layer(v, k);
            return;
        }
}

String8 View_LayerValue(View *v, String8 name) {
    if (!v->ix || v->sel.at == NONE)
        return Str8(0, 0);
    return Idx_Attr(v->ix, v->sel.at, name);
}

/* one colour of a layer on a box: filled, or (code being read) a border,
 * so the code stays on its own background; `reading` goes from 0 to 1 */
internal void layer_wash(View *v, f32 x, f32 y, f32 w, f32 h, Color c, f32 alpha, f32 reading) {
    Gfx *g = v->g;
    if (reading < 1)
        g->rect(g->ctx, x, y, w, h, Fade(c, alpha * (1 - reading)));
    if (reading > 0 && w > 6 && h > 6) {
        f32 t = Clamp(1.5f, Min(w, h) * 0.02f, U(v, 3));
        Gfx_Frame(g, x, y, w, h, t, Fade(c, Min(1, 0.25f + alpha * 1.4f) * reading));
    }
}

/* how many of the words of the kind layer there are in a box with no word of its own */
internal u32 kind_words_in(View *v, u32 i) {
    u8 *share = &v->kind_share[(usize)i * KIND_WORDS];
    u32 count = 0;
    for (u32 q = 0; q < KIND_WORDS; q++) {
        if (share[q])
            count++;
    }
    return count;
}

/* A closed box that holds more than one word: a stripe for each, in the
 * order of the legend, as wide as its share. No stripe is thinner than a
 * few pixels (or its even part of a narrow box), so the one rare word
 * among many is seen as far out as the box has a colour at all. */
internal void draw_kind_stripes(View *v, u32 i, f32 x, f32 y, f32 w, f32 h) {
    Gfx *g = v->g;
    u8 *share = &v->kind_share[(usize)i * KIND_WORDS];
    u32 count = kind_words_in(v, i);

    u32 all = 0;
    for (u32 q = 0; q < KIND_WORDS; q++)
        all += share[q];

    f32 least = Min(U(v, 4), w / (f32)count);
    f32 by_share = w - least * (f32)count; /* what is left to hand out by share */

    f32 at = x;
    for (u32 q = 0; q < KIND_WORDS; q++) {
        if (!share[q])
            continue;
        f32 stripe = least + by_share * (f32)share[q] / (f32)all;
        g->rect(g->ctx, at, y, stripe, h, Fade(kind_color(v, q), 0.30f));
        at += stripe;
    }
}

/* what the layers that are on paint over a node's own colour. `reading`:
 * how far a piece of code is zoomed in to read, 0 to 1 (its colour moves
 * from the whole box to its border) */
internal void draw_layer_paint(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, b32 open, f32 reading) {
    if (v->heat && v->heat[i] >= 0 && (v->heat_own[i] || !open)) {
        f32 t = v->heat[i];
        if (v->heat_style == 2) {
            /* two colours, so both ends are seen: blue low, red high, pale between */
            Color lo = v->pal.kinds[0], hi = v->pal.kinds[5];
            Color c = t < 0.5f ? lo : hi;
            layer_wash(v, x, y, w, h, c, 0.08f + 0.55f * fabsf(t - 0.5f) * 2, reading);
        } else {
            layer_wash(v, x, y, w, h, v->pal.heat, 0.05f + 0.62f * t * t, reading);
        }
    }
    if (v->kind_of && v->kind_of[i] && (v->kind_own[i] || !open)) {
        if (!v->kind_own[i] && kind_words_in(v, i) > 1)
            draw_kind_stripes(v, i, x, y, w, h);
        else
            layer_wash(v, x, y, w, h, kind_color(v, v->kind_of[i] - 1u), 0.30f, reading);
    }
}

internal void draw_layer_mark(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, b32 open) {
    Gfx *g = v->g;
    if (!v->marked || !v->marked[i] || (v->marked[i] == 2 && open))
        return;
    if (w < 6 || h < 6)
        return;
    f32 t = Clamp(1.5f, w * 0.02f, U(v, 3));
    Gfx_Frame(g, x, y, w, h, t, v->pal.mark);
    f32 r = Clamp(2, Min(w, h) * 0.07f, U(v, 6));
    Gfx_Disc(g, x + w - r * 1.6f, y + r * 1.6f, r, v->pal.mark);
}

internal void draw_node(View *v, u32 i) {
    Gfx *g = v->g;
    Node *n = N(v, i);
    Box64 b = cur_box(v, i);
    f64 s = v->s;
    f32 x = (f32)(b.x * s + v->ox), y = (f32)(b.y * s + v->oy), w = (f32)(b.w * s), h = (f32)(b.h * s);
    if (x > v->vx1 || y > v->vy1 || x + w < v->vx0 || y + h < v->vy0)
        return;
    if (w < 1.2f && h < 1.2f)
        return;
    /* interfaces: the code between definitions is not shown */
    if (v->ix->interface && n->first_child == NONE && !n->name.size && n->kind_id == Kind_Text)
        return;
    /* tilted, a box no one opened stands up as a block, drawn after the floor (draw_blocks) */
    if (!v->in_block && is_block(v, i)) {
        v->blocks[v->block_count++] = i;
        return;
    }
    b32 container = n->first_child != NONE;
    u8 cls = v->cls[i];
    Color fill = cls == 0 || v->grp[i] ? v->pal.dir[n->depth % 3] : container ? v->pal.file : leaf_color(v, n->kind);
    g->rect(g->ctx, x, y, w, h, fill);
    b32 open = container && is_open(v, i);
    if (v->heat || v->kind_of) {
        /* code, once its lines show, keeps its own background: the colour goes to its border */
        f32 reading = 0;
        if (!container && n->ncol)
            reading =
                (f32)clamp01(((f32)(2 * s) - 2.5f * v->window.ui) / (3.5f * v->window.ui)); /* lines 2.5 to 6 px high */
        draw_layer_paint(v, i, x, y, w, h, open, reading);
    }
    if (w > 5 && h > 5) {
        Color line = cls == 0 ? v->pal.dir_line : container ? v->pal.file_line : v->pal.leaf_line;
        Gfx_Frame(g, x, y, w, h, 1, line);
    }
    if (container) {
        if (open) {
            /* its name is placed first, so those inside keep clear of it; drawn last, over them.
             * (one read top to bottom has no title strip: its first line names it) */
            HeadName head;
            head.shown = b_false;
            u32 spots_outside = v->head_spots;
            if (n->head > 0)
                head_place(v, i, x, y, w, h, (f32)(n->head * s), &head);

            for (u32 c = n->first_child; c != NONE; c = N(v, c)->next_sibling)
                draw_node(v, c);

            v->head_spots = spots_outside; /* the boxes beside this one are not in it */
            draw_head(v, i, &head);
        } else {
            f32 name_y = y, name_h = h;
            below_heads(v, x, &name_y, w, &name_h);
            draw_name(v, i, x, name_y, change_name_w(v, i, w, h), name_h, 1, b_true);
        }
    } else {
        f32 lh = (f32)(2 * s);
        if (n->ncol && lh >= 1.3f)
            draw_text(v, i, b);
        if (n->name.size || cls == 1) {
            /* the name gives way to the text as its lines become readable;
             * a box with no text (lines 0 0: a library on a map of memory)
             * keeps its name, however close it is seen */
            b32 textless = !n->ncol || n->line1 == 0;
            f32 a = textless ? 1.0f : (f32)clamp01((TEXT_PX * v->window.ui + 1 - lh) / 4);
            if (a > 0.03f) {
                f32 name_y = y, name_h = h;
                below_heads(v, x, &name_y, w, &name_h);
                draw_name(v, i, x, name_y, change_name_w(v, i, w, h), name_h, a, b_false);
            }
        }
    }
    /* interfaces: what others can use has a bar down its side; what is only its file's own is pale */
    if (v->ix->interface && cls == 2) {
        if (n->private) {
            if (i != v->sel.at)
                g->rect(g->ctx, x, y, w, h, Fade(v->pal.bg, 0.5f));
        } /* (the one looked at stays readable: it has no bar) */
        else
            g->rect(g->ctx, x, y, Clamp(2, w * 0.025f, U(v, 4)), h, v->pal.in);
    }
    if (v->marked)
        draw_layer_mark(v, i, x, y, w, h, open);
    /* not committed: a bar down its left side, at whatever size it is seen */
    if (!open && v->mod[i]) {
        f32 t = Clamp(2, w * 0.03f, U(v, 4));
        g->rect(g->ctx, x, y, t, h, v->pal.glow);
    }
    f32 a;
    Color lit;
    if (!open && change_lit(v, i, &a, &lit)) {
        b32 read = !container && n->ncol && n->line1 && 2 * s >= TEXT_PX * v->window.ui;
        draw_change(v, v->change[i], x, y, w, h, read ? (f32)(2 * s) : 0, a, lit);
    }
}
