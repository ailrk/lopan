/*
 * Frontends: the table of them, running them, reading what they say, and keeping it between runs.
 *
 * Part of lopan_project.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- the frontends table ---- */

String8 Lopan_Home(Arena *arena) {
    String8 env = OS_Env("LOPAN_HOME");
    if (env.size)
        return Str8Copy(arena, env);
    String8 dir = Str8PathDir(OS_ExePath(arena));
    String8 a = Str8PathJoin(arena, dir, Str8Lit("lang"));
    if (OS_StatPath(a).kind == OS_Kind_Dir)
        return a;
    String8 b = OS_RealPath(arena, Str8PathJoin(arena, dir, Str8Lit("../share/lopan")));
    return b;
}

/* a frontend that stays, started: it answers for a few files at a time (--serve) */
internal void front_serve(Project *p, FrontCmd *fc) {
    String8 argv[40];
    for (u32 k = 0; k < fc->argc; k++)
        argv[k] = fc->argv[k];
    argv[fc->argc] = Str8Lit("--serve");
    fc->proc = OS_ProcStart(argv, fc->argc + 1, p->root, p->quiet);
}

internal void load_frontends(Project *p) {
    Arena *arena = p->arena;
    String8 text = OS_FileRead(arena, Str8PathJoin(arena, p->home, Str8Lit("frontends")));
    u32 cap = 256;
    p->exts = PushArray(arena, FrontExt, cap);
    p->cmds = PushArray(arena, FrontCmd, cap);
    String8 exe_dir = Str8PathDir(OS_ExePath(arena));
    while (text.size) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        if (!line.size || line.str[0] == '#')
            continue;
        usize sp = 0;
        while (sp < line.size && line.str[sp] != ' ' && line.str[sp] != '\t')
            sp++;
        String8 ext = Str8Prefix(line, sp);
        String8 cmd = Str8Trim(Str8Skip(line, sp));
        /* words before the command say how lopan treats it:
         *   serve          it can stay running (given --serve)
         *   names=X        the language its names belong to, when that is not
         *                  the command's last word (TypeScript, JavaScript)
         *   reach=project  a name may mean a definition in any file of the
         *                  language, not only in files reached by imports
         *                  (C: a header does not import the file that defines) */
        b32 serves = b_false;
        u32 reach = Reach_Imports;
        String8 space = { 0 };
        for (;;) {
            usize k = 0;
            while (k < cmd.size && cmd.str[k] != ' ' && cmd.str[k] != '\t')
                k++;
            String8 word = Str8Prefix(cmd, k);
            if (Str8Match(word, Str8Lit("serve")))
                serves = b_true;
            else if (Str8HasPrefix(word, Str8Lit("names=")))
                space = Str8Skip(word, 6);
            else if (Str8Match(word, Str8Lit("reach=project")))
                reach = Reach_Project;
            else if (Str8Match(word, Str8Lit("reach=directory")))
                reach = Reach_Directory;
            else if (Str8Match(word, Str8Lit("reach=imports")))
                reach = Reach_Imports;
            else
                break;
            cmd = Str8Trim(Str8Skip(cmd, k));
        }
        if (!cmd.size || p->ext_count == cap)
            continue;
        if (!space.size) {
            usize k = cmd.size;
            while (k > 0 && cmd.str[k - 1] != ' ' && cmd.str[k - 1] != '\t')
                k--;
            space = Str8Skip(cmd, k);
        }
        u32 c = 0;
        while (c < p->cmd_count && !Str8Match(p->cmds[c].line, cmd))
            c++;
        if (c == p->cmd_count) {
            FrontCmd *fc = &p->cmds[p->cmd_count++];
            fc->line = cmd;
            fc->serves = serves;
            fc->argv = PushArray(arena, String8, 34);
            String8 rest = cmd;
            while (rest.size && fc->argc < 30) {
                usize k = 0;
                while (k < rest.size && rest.str[k] != ' ' && rest.str[k] != '\t')
                    k++;
                fc->argv[fc->argc++] = Str8Prefix(rest, k);
                rest = Str8Trim(Str8Skip(rest, k));
            }
            /* a plugin shipped next to lopan is found without PATH */
            if (Str8FindByte(fc->argv[0], '/') == STR8_NOT_FOUND) {
                String8 near = Str8PathJoin(arena, exe_dir, Str8Cat2(arena, fc->argv[0], Str8Lit(OS_EXE)));
                if (OS_StatPath(near).kind == OS_Kind_File)
                    fc->argv[0] = near;
            }
            /* files only: the frontends still read definitions, for what names mean */
            if (p->grain.size && !Str8Match(p->grain, Str8Lit("def")) && !p->file_grain && !p->iface_grain) {
                fc->argv[fc->argc++] = Str8Lit("--grain");
                fc->argv[fc->argc++] = p->grain;
            }
        }
        p->exts[p->ext_count].ext = ext;
        p->exts[p->ext_count].space = space;
        p->exts[p->ext_count].reach = reach;
        p->exts[p->ext_count++].cmd = c;
    }
}

internal u32 front_for(Project *p, String8 path, String8 *space, u32 *reach) {
    String8 ext = ext_of(path);
    *space = Str8(0, 0);
    *reach = Reach_Imports;
    if (!ext.size)
        return NONE;
    for (u32 i = 0; i < p->ext_count; i++)
        if (Str8Match(p->exts[i].ext, ext)) {
            *space = p->exts[i].space;
            *reach = p->exts[i].reach;
            return p->exts[i].cmd;
        }
    return NONE;
}

/* ---- from a plugin's answer to nodes ---- */

internal int cmp_fdef(void const *a, void const *b, void *ctx) {
    (void)ctx;
    FDef const *x = a, *y = b;
    if (x->line0 != y->line0)
        return x->line0 < y->line0 ? -1 : 1;
    if (x->line1 != y->line1)
        return x->line1 > y->line1 ? -1 : 1;
    return 0;
}

internal int cmp_paint(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Paint const *x = a, *y = b;
    if (x->line != y->line)
        return x->line < y->line ? -1 : 1;
    if (x->col != y->col)
        return x->col < y->col ? -1 : 1;
    return (x->len < y->len) - (x->len > y->len); /* the longer first: a comment over what is in it */
}

internal int cmp_pref(void const *a, void const *b, void *ctx) {
    (void)ctx;
    PRef const *x = a, *y = b;
    if (x->line != y->line)
        return x->line < y->line ? -1 : 1;
    return (x->col > y->col) - (x->col < y->col);
}

internal b32 blank_lines(String8 text, u32 *line_at, u32 l0, u32 l1) {
    if (l0 > l1)
        return b_true;
    for (usize i = line_at[l0 - 1]; i < line_at[l1]; i++) {
        u8 c = text.str[i];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
            return b_false;
    }
    return b_true;
}

/* A function's head, for the interface grain: the lines from its start
 * (its doc comment, its attributes) through its signature. The signature
 * ends where the body opens, outside any brackets: a `{`, an `=` or `:=`,
 * a `:` or a `do` at the end of the line, a `, do:`; and in a language
 * that has none of these (Ruby, Lua, Lisps), at a line whose brackets are
 * closed with the next line further in. Any language, no compiler asked.
 * The line the body opens on is cut there, so what shows is the
 * prototype alone: `void f(int x)`, not `void f(int x) {`. A type given
 * apart from its equations (Haskell, Agda) is the prototype; a docstring
 * right after it (Python) is its doc. Returns the head's lines, 0 when it
 * is all of it or not known; *cut_line (its own line, 1-based in the
 * file) is kept to *cut_byte bytes (0: whole). */
internal usize lead_of(String8 s) {
    usize i = 0;
    while (i < s.size && (s.str[i] == ' ' || s.str[i] == '\t'))
        i++;
    return i;
}

internal u32 head_lines(PNode *n, String8 text, u32 *line_at, u32 *cut_line, u32 *cut_byte) {
    *cut_line = 0;
    *cut_byte = 0;
    if (!n->name_line || n->name_line < n->line0 || n->name_line > n->line1)
        return 0;
    u32 end = 0;
    String8 first = Str8Substr(text, line_at[n->name_line - 1], line_at[n->name_line]);
    usize lead = lead_of(first);
    /* a Lisp form: its own opening bracket is not one left open */
    b32 lisp = lead < first.size && first.str[lead] == '(';
    i32 depth = lisp ? -1 : 0;
    b32 typed = b_false; /* a line before was a type given apart (`f :: T`, `f : T`) */
    for (u32 l = n->name_line; l <= n->line1 && l < n->name_line + 8 && !end; l++) {
        String8 s = Str8Substr(text, line_at[l - 1], line_at[l]);
        while (s.size && (s.str[s.size - 1] == '\n' || s.str[s.size - 1] == '\r'))
            s.size--;
        usize last = s.size;
        while (last && (s.str[last - 1] == ' ' || s.str[last - 1] == '\t'))
            last--;
        usize at = (usize)-1;
        b32 type_line = b_false;
        for (usize i = 0; i < last && at == (usize)-1; i++) {
            u8 ch = s.str[i], nx = i + 1 < last ? s.str[i + 1] : 0, pv = i ? s.str[i - 1] : 0;
            if (ch == '(' || ch == '[')
                depth++;
            else if (ch == ')' || ch == ']') {
                depth--;
                /* a Lisp form's parameters closed with its body still to come on the line: cut after them */
                if (lisp && l == n->name_line && depth == 0) {
                    usize rest = i + 1;
                    while (rest < last && (s.str[rest] == ' ' || s.str[rest] == '\t'))
                        rest++;
                    if (rest < last && s.str[rest] != ')')
                        at = i + 1;
                }
            } else if (depth <= 0) {
                if (ch == ':' && nx == ':')
                    type_line = b_true;
                if (ch == ':' && pv == ' ' && nx == ' ')
                    type_line = b_true;
                if (ch == '{')
                    at = i;
                else if (ch == ':' && nx == '=')
                    at = i;
                else if (ch == '=' && nx != '=' && nx != '>' && pv != '=' && pv != '!' && pv != '<' && pv != '>' &&
                         pv != ':' && pv != '+' && pv != '-' && pv != '*' && pv != '/')
                    at = i;
                else if (ch == ':' && i + 1 == last && pv != ':')
                    at = i;
                else if (ch == ',' && i + 4 < last && Str8HasPrefix(Str8Skip(Str8Prefix(s, last), i), Str8Lit(", do:")))
                    at = i;
                else if (ch == 'd' && nx == 'o' && i + 2 == last && (pv == ' ' || pv == ')'))
                    at = i;
            }
        }
        if (at != (usize)-1) {
            /* the equations after a type said apart: the type is the prototype */
            if (typed && l > n->name_line) {
                end = l - 1;
                break;
            }
            while (at && (s.str[at - 1] == ' ' || s.str[at - 1] == '\t'))
                at--;
            if (at <= lead_of(s)) {
                end = l > n->name_line ? l - 1 : l;
                break;
            } /* the brace on a line of its own */
            end = l;
            *cut_line = l;
            *cut_byte = (u32)at;
            break;
        }
        if (last && s.str[last - 1] == ';' && depth <= 0) {
            end = l;
            break;
        } /* a prototype already */
        if (type_line)
            typed = b_true;
        /* no opener: brackets closed, and the next line further in, not going on from this one */
        if (depth <= 0 && !typed && l < n->line1 && last) {
            u8 tail = s.str[last - 1];
            String8 next = Str8Substr(text, line_at[l], line_at[l + 1]);
            usize nl = lead_of(next);
            u8 head = nl < next.size ? next.str[nl] : 0;
            b32 goes_on = Str8FindByte(Str8Lit(",\\([|&+-*/<>=:."), tail) != STR8_NOT_FOUND ||
                          Str8FindByte(Str8Lit("-=|,.+*&:"), head) != STR8_NOT_FOUND;
            if (nl > lead && nl < next.size && !goes_on) {
                end = l;
                break;
            }
        }
    }
    if (!end)
        end = Min(n->line1, n->name_line + 7);
    /* a docstring that opens the body */
    if (end < n->line1) {
        String8 s = Str8Trim(Str8Substr(text, line_at[end], line_at[end + 1]));
        String8 q3 = Str8Lit("\"\"\""), q1 = Str8Lit("'''");
        b32 raw = s.size && s.str[0] == 'r';
        String8 body = raw ? Str8Skip(s, 1) : s;
        if (Str8HasPrefix(body, q3) || Str8HasPrefix(body, q1)) {
            String8 q = Str8HasPrefix(body, q1) ? q1 : q3;
            u32 l = end + 1;
            b32 closed = Str8FindSubstr(Str8Skip(body, 3), q) != STR8_NOT_FOUND;
            while (!closed && l < n->line1 && l < end + 40) {
                l++;
                closed = Str8FindSubstr(Str8Substr(text, line_at[l - 1], line_at[l]), q) != STR8_NOT_FOUND;
            }
            end = l;
        }
    }
    u32 span = n->line1 - n->line0 + 1, sig = end - n->line0 + 1;
    if (sig >= span && !*cut_byte)
        return 0;
    return Min(sig, span);
}

internal b32 callable_kind(String8 kind);

internal void node_finish(Arena *arena, PNode *n, String8 text, u32 *line_at) {
    String8 own = Str8Substr(text, line_at[n->line0 - 1], line_at[n->line1]);
    u32 lines;
    n->hash = HashToHex(arena, HashBytes(own));
    Scan_TextMetrics(own, &lines, &n->cols);
    n->wraps = n->cols > LOPAN_WRAP ? Scan_TextWraps(own, LOPAN_WRAP) : 0;
    n->wraps_full = n->cols > LOPAN_FULL ? Scan_TextWraps(own, LOPAN_FULL) : 0;
    n->sig = callable_kind(n->kind) ? head_lines(n, text, line_at, &n->sig_line, &n->sig_byte) : 0;
}

/* nodes by parent, then by the name their id is made of (own) */
typedef struct {
    PNode *nodes;
    String8 *own;
} SiblingNames;

internal int cmp_sibling_name(void const *a, void const *b, void *ctx) {
    SiblingNames *sn = (SiblingNames *)ctx;
    u32 x = *(u32 const *)a, y = *(u32 const *)b;
    u32 px = sn->nodes[x].parent, py = sn->nodes[y].parent;
    if (px != py)
        return px < py ? -1 : 1;
    int c = Str8Cmp(sn->own[x], sn->own[y]);
    if (c)
        return c;
    return (x > y) - (x < y); /* in source order */
}

/* the kinds of definition that have a body of code, where what is defined stays inside */
internal b32 callable_kind(String8 kind) {
    char const *k[] = { "fn", "method", "macro", "theorem", "instance", "label", "test" };
    for (u32 i = 0; i < ArrayCount(k); i++)
        if (Str8Match(kind, Str8C(k[i])))
            return b_true;
    return b_false;
}

/* a file's places being made from what its frontend said */
typedef struct {
    PFile *f;
    Arena *arena; /* what the file keeps */
    String8 text;
    u32 *line_at; /* the byte where line k + 1 starts */
    PNode *nodes;
    u32 node_count, cap;
    u32 *last_child; /* of each node, by node + 1; [0] is the file's */
    PName *names;    /* the names others can mean the nodes by */
    u32 name_count;
    PSite *sites; /* where each definition's own name is written */
    u32 site_count;
    u32 *owner; /* the innermost node on each line */
} Assembly;

internal void name_add(Assembly *a, String8 name, u32 node, b32 member, b32 private) {
    PName *n = &a->names[a->name_count++];
    n->name = name;
    n->node = node;
    n->member = member;
    n->private = private;
}

/* where a definition's name is written, if the frontend said */
internal void site_add(Assembly *a, FDef *d, u32 node) {
    if (!d->name_line) {
        return;
    }
    PSite *s = &a->sites[a->site_count++];
    s->name = d->name;
    s->line = d->name_line;
    s->col = d->name_col;
    s->node = node;
}

/* where each line starts, and past the last, the end of the text */
internal u32 *line_starts(Arena *arena, String8 text, u32 lines) {
    u32 *line_at = PushArrayNoZero(arena, u32, lines + 2);
    u32 l = 0;
    line_at[l++] = 0;
    for (usize i = 0; i < text.size && l <= lines; i++) {
        if (text.str[i] == '\n') {
            line_at[l++] = (u32)i + 1;
        }
    }
    while (l <= lines + 1) {
        line_at[l++] = (u32)text.size;
    }
    return line_at;
}

/* Each definition a node, inside the one around it (they come sorted, a
 * parent before its children). One with the same lines as the node around
 * it, or sharing a line with the node before it, is not a place of its own,
 * only another name; a signature and its clauses (one name, one kind,
 * nothing between) are one node. */
internal void place_defs(Assembly *a) {
    PFile *f = a->f;
    PNode *nodes = a->nodes;
    u32 *stack = PushArrayNoZero(a->arena, u32, f->def_count + 1),
        depth = 0; /* the nodes around the next: no deeper than there are definitions */
    for (u32 i = 0; i < f->def_count; i++) {
        FDef d = f->defs[i];
        if (d.line0 < 1) {
            d.line0 = 1;
        }
        if (d.line1 > f->lines) {
            d.line1 = f->lines;
        }
        if (d.line1 < d.line0) {
            continue;
        }

        /* the node around it, and its last child so far */
        while (depth && nodes[stack[depth - 1]].line1 < d.line0) {
            depth--;
        }
        u32 up = depth ? stack[depth - 1] : NONE;
        if (up != NONE && d.line1 > nodes[up].line1) {
            d.line1 = nodes[up].line1;
        }
        u32 *last = &a->last_child[up == NONE ? 0 : up + 1];
        u32 prev = *last;

        /* only another name of a node there is */
        u32 merge = NONE;
        if (up != NONE && d.line0 == nodes[up].line0 && d.line1 == nodes[up].line1) {
            merge = up;
        } else if (prev != NONE && d.line0 <= nodes[prev].line1) {
            merge = prev;
        }
        if (merge != NONE) {
            site_add(a, &d, merge);
            if (!d.anon && d.name.size && !Str8Match(d.name, nodes[merge].name)) {
                name_add(a, d.name, merge, d.member, d.private);
            }
            continue;
        }

        /* another clause of the node before */
        PNode *pn = prev != NONE ? &nodes[prev] : 0;
        b32 clause = pn && !d.anon && !pn->anon && Str8Match(pn->name, d.name) && Str8Match(pn->kind, d.kind) &&
                     blank_lines(a->text, a->line_at, pn->line1 + 1, d.line0 - 1);
        if (clause) {
            pn->line1 = d.line1;
            site_add(a, &d, prev);
            stack[depth++] = prev;
            continue;
        }

        /* a node of its own */
        if (a->node_count == a->cap) {
            continue;
        }
        u32 at = a->node_count++;
        PNode *n = &nodes[at];
        n->kind = d.kind;
        n->name = d.name;
        n->line0 = d.line0;
        n->line1 = d.line1;
        n->parent = up;
        n->anon = d.anon;
        n->private = d.private;
        n->seq = d.seq;
        n->member = d.member;
        n->entry = d.entry;
        n->name_line = d.name_line;
        if (!d.anon && d.name.size) {
            name_add(a, d.name, at, d.member, d.private);
        }
        site_add(a, &d, at);
        *last = at;
        stack[depth++] = at;
    }
}

/* Other names a definition goes by, given to the node that owns their line.
 * An enumerator, a constructor, a constant in the body of a function is that
 * function's own: no name anyone else could mean (any language). */
internal void alias_names(Assembly *a) {
    PFile *f = a->f;
    for (u32 i = 0; i < f->alias_count; i++) {
        FAlias *al = &f->aliases[i];
        u32 at = al->line >= 1 && al->line <= f->lines ? a->owner[al->line] : NONE;
        if (at == NONE || Str8Match(a->nodes[at].name, al->name) || callable_kind(a->nodes[at].kind)) {
            continue;
        }
        name_add(a, al->name, at, a->nodes[at].member, a->nodes[at].private);
    }
}

/* Ids: the file's path, #, then the names down to the node. A second of
 * the same name beside the first is ~2, and so on. */
internal void make_ids(Assembly *a, u32 def_nodes) {
    Arena *arena = a->arena;
    PNode *nodes = a->nodes;
    String8 *own = PushArrayNoZero(arena, String8, def_nodes + 1);
    u32 *by_name = PushArrayNoZero(arena, u32, def_nodes + 1);
    u32 *nth = PushArray(arena, u32, def_nodes + 1);
    for (u32 i = 0; i < def_nodes; i++) {
        own[i] = nodes[i].name.size ? nodes[i].name : Str8Cat2(arena, Str8Lit("@"), nodes[i].kind);
        by_name[i] = i;
    }

    /* sorted by parent and name: a run of one name under one parent counts up */
    SiblingNames sn = { nodes, own };
    Sort(by_name, def_nodes, sizeof(u32), cmp_sibling_name, &sn);
    for (u32 k = 0; k < def_nodes; k++) {
        u32 i = by_name[k];
        u32 before = k ? by_name[k - 1] : NONE;
        b32 same = before != NONE && nodes[before].parent == nodes[i].parent && Str8Match(own[before], own[i]);
        nth[i] = same ? nth[before] + 1 : 1;
    }

    for (u32 i = 0; i < def_nodes; i++) { /* parents come before their children */
        PNode *n = &nodes[i];
        String8 up;
        if (n->parent == NONE) {
            up = Str8Cat2(arena, a->f->path, Str8Lit("#"));
        } else {
            up = Str8Cat2(arena, nodes[n->parent].id, Str8Lit("."));
        }
        if (nth[i] > 1) {
            n->id = Str8F(arena, "%.*s%.*s~%u", Str8Expand(up), Str8Expand(own[i]), nth[i]);
        } else {
            n->id = Str8Cat2(arena, up, own[i]);
        }
    }
}

internal b32 blank_line(Assembly *a, u32 line) {
    return blank_lines(a->text, a->line_at, line, line);
}

/* Text nodes for the lines of a container (NONE: the file) that no child
 * covers, without the blank lines at their ends: @head before the first
 * child, @after:CHILD after each. */
internal void text_gaps(Assembly *a, u32 container, u32 def_nodes) {
    Arena *arena = a->arena;
    PNode *nodes = a->nodes;
    if (a->last_child[container == NONE ? 0 : container + 1] == NONE) {
        return; /* no children: its text is its own */
    }
    u32 from = container == NONE ? 1 : nodes[container].line0;
    u32 to = container == NONE ? a->f->lines : nodes[container].line1;
    String8 up;
    if (container == NONE) {
        up = Str8Cat2(arena, a->f->path, Str8Lit("#"));
    } else {
        up = Str8Cat2(arena, nodes[container].id, Str8Lit("."));
    }

    String8 after = { 0 };
    u32 line = from;
    b32 first = b_true;
    for (u32 k = 0; k <= def_nodes; k++) {
        b32 end = k == def_nodes;
        if (!end && nodes[k].parent != container) {
            continue;
        }
        /* the gap before child k (or before the end) */
        u32 g0 = line, g1 = end ? to : nodes[k].line0 - 1;
        while (g0 <= g1 && blank_line(a, g0)) {
            g0++;
        }
        while (g1 >= g0 && blank_line(a, g1)) {
            g1--;
        }
        if (g0 <= g1 && a->node_count < a->cap) {
            PNode *n = &nodes[a->node_count++];
            n->kind = Str8Lit("text");
            n->line0 = g0;
            n->line1 = g1;
            n->parent = container;
            n->gap = b_true;
            n->anon = b_true;
            if (first) {
                n->id = Str8Cat2(arena, up, Str8Lit("@head"));
            } else {
                n->id = Str8F(arena, "%.*s@after:%.*s", Str8Expand(up), Str8Expand(after));
            }
            for (u32 l = g0; l <= g1; l++) {
                a->owner[l] = a->node_count - 1;
            }
        }
        if (end) {
            break;
        }
        first = b_false;
        after = Str8Skip(nodes[k].id, up.size);
        line = nodes[k].line1 + 1;
    }
}

/* What a file's frontend said (its definitions, aliases and mentions), made
 * into its places: nodes with ids, the names they go by, where those are
 * written, and the node each mention is in. */
internal void assemble(Project *p, PFile *f) {
    f->node_count = f->name_count = f->site_count = 0;
    f->nodes = 0;
    f->names = 0;
    f->sites = 0;
    if (!f->lines || !f->def_count) {
        for (u32 i = 0; i < f->ref_count; i++) {
            f->refs[i].node = NONE;
        }
        return;
    }
    /* The text, read again for this: the project does not keep it (see
     * Proj_Text). It may have changed since the file was listed; the next
     * refresh sees to that, and here the lines are counted again. */
    ArenaTemp tmp = ScratchGet(0, 0);
    String8 text = f->text.size ? f->text : OS_FileRead(tmp.arena, Str8PathJoin(tmp.arena, p->root, f->path));
    Scan_TextMetrics(text, &f->lines, &f->cols);

    Assembly a = { .f = f, .arena = p->arena, .text = text };
    a.line_at = line_starts(tmp.arena, text, f->lines);
    Sort(f->defs, f->def_count, sizeof(FDef), cmp_fdef, 0);
    a.cap = f->def_count * 2 + 2;
    a.nodes = PushArray(p->arena, PNode, a.cap);
    a.last_child = PushArrayNoZero(tmp.arena, u32, a.cap + 1);
    a.names = PushArray(p->arena, PName, f->def_count + f->alias_count + 1);
    a.sites = PushArray(p->arena, PSite, f->def_count + 1);
    for (u32 i = 0; i <= a.cap; i++) {
        a.last_child[i] = NONE;
    }

    place_defs(&a);
    u32 def_nodes = a.node_count;

    /* the innermost definition on each line */
    a.owner = PushArrayNoZero(tmp.arena, u32, f->lines + 2);
    for (u32 l = 0; l <= f->lines + 1; l++) {
        a.owner[l] = NONE;
    }
    for (u32 i = 0; i < def_nodes; i++) {
        for (u32 l = a.nodes[i].line0; l <= a.nodes[i].line1; l++) {
            a.owner[l] = i;
        }
    }

    alias_names(&a);
    make_ids(&a, def_nodes);
    for (u32 c = 0; c <= def_nodes; c++) {
        text_gaps(&a, c == def_nodes ? NONE : c, def_nodes);
    }
    for (u32 i = 0; i < a.node_count; i++) {
        node_finish(p->arena, &a.nodes[i], text, a.line_at);
    }

    /* each mention: the node its line is in */
    for (u32 i = 0; i < f->ref_count; i++) {
        PRef *r = &f->refs[i];
        r->node = r->line >= 1 && r->line <= f->lines ? a.owner[r->line] : NONE;
    }
    f->nodes = a.nodes;
    f->node_count = a.node_count;
    f->names = a.names;
    f->name_count = a.name_count;
    f->sites = a.sites;
    f->site_count = a.site_count;
    ScratchRelease(tmp);
}

/* ---- running the plugins ---- */

internal u32 file_find(Project *p, String8 path) {
    u32 lo = 0, hi = p->file_count;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        int c = Str8Cmp(p->files[mid].path, path);
        if (!c)
            return mid;
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return NONE;
}

#define PUSH_GROW(arena, arr, count, cap, T)                                                                           \
    do {                                                                                                               \
        if ((count) == (cap)) {                                                                                        \
            u32 ncap_ = (cap) ? (cap) * 2 : 16;                                                                        \
            T *grown_ = PushArrayNoZero((arena), T, ncap_);                                                            \
            if (count)                                                                                                 \
                MemCopy(grown_, (arr), sizeof(T) * (count));                                                           \
            (arr) = grown_;                                                                                            \
            (cap) = ncap_;                                                                                             \
        }                                                                                                              \
    } while (0)

internal void capture_file(Project *p, PFile *f, u8 *from, u8 *to) {
    if (!p->capture || !f || to <= from)
        return;
    b32 open_end = to[-1] != '\n';
    OutF(p->capture, "F\t%.*s\t%.*s\t%llu\n", Str8Expand(f->hash), Str8Expand(p->capture_cmd),
         (unsigned long long)((usize)(to - from) + (open_end ? 1 : 0)));
    OutStr(p->capture, Str8(from, (usize)(to - from)));
    if (open_end)
        OutStr(p->capture, Str8Lit("\n"));
}

/* A file whose answer is all read: its colours copied out of the answer
 * (which goes once it is read), its nodes made from its definitions, and
 * those let go: they live in the answer's scratch, and are of no use after */
internal void file_read(Project *p, PFile *f) {
    if (!f)
        return;
    f->paint_packed = paints_pack(p->arena, f->paint_raw);
    f->paint_raw = Str8(0, 0);
    Sort(f->refs, f->ref_count, sizeof(PRef), cmp_pref, 0);
    assemble(p, f);
    f->dirty = b_false;
    f->defs = 0;
    f->def_count = 0;
    f->aliases = 0;
    f->alias_count = 0;
}

/* the file of an answer being read: its records go into arrays whose room is known */
typedef struct {
    Project *p;
    Arena *tmp; /* fields with escapes, undone, until interned; and what assemble() uses up */
    PFile *f;   /* 0: a file not wanted (not dirty, not known): its records are passed over */
    u32 def_cap, alias_cap, ref_cap, imp_cap;
    u8 *seg;        /* where the file's lines began */
    u8 *paint_from; /* where its colours begin */
} AnswerFile;

/* How many of each record the file that starts at `ahead` has, so each
 * array is made once at its size: grown by doubling in an arena, every
 * smaller copy would stay behind */
internal void answer_make_room(AnswerFile *a, String8 ahead) {
    PFile *f = a->f;
    u32 nd = 0, na = 0, nr = 0, ni = 0;
    while (ahead.size) {
        String8 l = Str8Eat(&ahead, '\n');
        if (l.size < 2 || l.str[1] != '\t')
            continue;
        u8 c = l.str[0];
        if (c == 'f')
            break;
        nd += c == 'd';
        na += c == 'a';
        nr += c == 'r';
        ni += c == 'i';
    }
    if (nd) {
        f->defs = PushArrayNoZero(a->tmp, FDef, nd);
        a->def_cap = nd;
    }
    if (na) {
        f->aliases = PushArrayNoZero(a->tmp, FAlias, na);
        a->alias_cap = na;
    }
    if (nr) {
        f->refs = PushArrayNoZero(a->p->arena, PRef, nr);
        a->ref_cap = nr;
    }
    if (ni) {
        f->imps = PushArrayNoZero(a->p->arena, FImp, ni);
        a->imp_cap = ni;
    }
}

/* f PATH: the file before it is done, and this one begins (`rest` is what follows the line) */
internal void answer_file(AnswerFile *a, String8 path, u8 *line_start, String8 rest, u8 *end) {
    Project *p = a->p;
    capture_file(p, a->f, a->seg, line_start);
    file_read(p, a->f);
    a->seg = rest.size ? rest.str : end;
    u32 at = file_find(p, field(a->tmp, path));
    PFile *f = at != NONE && p->files[at].dirty ? &p->files[at] : 0;
    a->f = f;
    a->def_cap = a->alias_cap = a->ref_cap = a->imp_cap = 0;
    a->paint_from = 0;
    if (!f)
        return;
    f->def_count = f->alias_count = f->ref_count = f->imp_count = f->paint_count = f->mod_count = 0;
    f->paint_raw = Str8(0, 0);
    answer_make_room(a, rest);
}

/* d KIND LINE0 LINE1 NAME [FLAGS [NAME_LINE NAME_COL]] */
internal void answer_def(AnswerFile *a, String8 *fld, u32 nf) {
    PFile *f = a->f;
    PUSH_GROW(a->tmp, f->defs, f->def_count, a->def_cap, FDef);
    FDef *d = &f->defs[f->def_count++];
    MemZero(d, sizeof(*d));
    d->kind = interned(a->p, field(a->tmp, fld[1]));
    d->line0 = (u32)Str8ToU64(fld[2], 10);
    d->line1 = (u32)Str8ToU64(fld[3], 10);
    d->name = interned(a->p, field(a->tmp, fld[4]));
    String8 flags = nf > 5 ? fld[5] : Str8(0, 0);
    for (usize k = 0; k < flags.size; k++) {
        if (flags.str[k] == 'a')
            d->anon = b_true;
        if (flags.str[k] == 'p')
            d->private = b_true;
        if (flags.str[k] == 's')
            d->seq = b_true;
        if (flags.str[k] == 'm')
            d->member = b_true;
        if (flags.str[k] == 'e')
            d->entry = b_true;
    }
    if (!d->name.size)
        d->anon = b_true;
    if (nf >= 8) {
        d->name_line = (u32)Str8ToU64(fld[6], 10);
        d->name_col = (u32)Str8ToU64(fld[7], 10);
    }
}

/* a LINE NAME */
internal void answer_alias(AnswerFile *a, String8 *fld) {
    PFile *f = a->f;
    PUSH_GROW(a->tmp, f->aliases, f->alias_count, a->alias_cap, FAlias);
    FAlias *al = &f->aliases[f->alias_count++];
    al->line = (u32)Str8ToU64(fld[1], 10);
    al->name = interned(a->p, field(a->tmp, fld[2]));
}

/* r TYPE LINE COL NAME [FLAGS [QUALIFIER]] */
internal void answer_ref(AnswerFile *a, String8 *fld, u32 nf) {
    PFile *f = a->f;
    PUSH_GROW(a->p->arena, f->refs, f->ref_count, a->ref_cap, PRef);
    PRef *x = &f->refs[f->ref_count++];
    x->type = atom(a->p, field(a->tmp, fld[1]));
    x->line = (u32)Str8ToU64(fld[2], 10);
    x->col = (u32)Str8ToU64(fld[3], 10);
    x->name = atom(a->p, field(a->tmp, fld[4]));
    x->node = NONE;
    x->member = nf > 5 && Str8FindByte(fld[5], 'm') != STR8_NOT_FOUND;
    x->qual = nf > 6 ? atom(a->p, field(a->tmp, fld[6])) : 0;
}

/* i LINE TARGET [FLAGS [ALIAS]] */
internal void answer_import(AnswerFile *a, String8 *fld, u32 nf) {
    PFile *f = a->f;
    PUSH_GROW(a->p->arena, f->imps, f->imp_count, a->imp_cap, FImp);
    FImp *im = &f->imps[f->imp_count++];
    String8 flags = nf > 3 ? fld[3] : Str8(0, 0);
    im->line = (u32)Str8ToU64(fld[1], 10);
    im->target = interned(a->p, field(a->tmp, fld[2]));
    im->passed = Str8FindByte(flags, 'x') != STR8_NOT_FOUND;
    im->qualified = Str8FindByte(flags, 'q') != STR8_NOT_FOUND;
    im->text = Str8FindByte(flags, 't') != STR8_NOT_FOUND;
    im->alias = nf > 4 ? interned(a->p, field(a->tmp, fld[4])) : Str8(0, 0);
}

/* a line's fields, as they are (escapes not undone); how many */
internal u32 answer_fields(String8 line, String8 *fld, u32 max) {
    u32 nf = 0;
    while (nf < max) {
        b32 last = Str8FindByte(line, '\t') == STR8_NOT_FOUND;
        fld[nf++] = Str8Eat(&line, '\t');
        if (last)
            break;
    }
    return nf;
}

/* An answer, read where it is. What is kept is taken out of it: names
 * (interned, see atom()), numbers, and the lines of colour; nothing points
 * into it afterwards, so whoever holds it may let it go. */
internal void parse_answer(Project *p, String8 out, String8 who, b32 header_seen) {
    ArenaTemp tmp = ScratchGet(0, 0);
    AnswerFile a = { .p = p, .tmp = tmp.arena };
    u8 *end = out.str + out.size;
    b32 header = header_seen;
    while (out.size) {
        String8 line = Str8Eat(&out, '\n');
        if (!line.size)
            continue;
        /* A colour (most lines are). Colours are half of what a frontend
         * says, and only a file whose text is shown needs them: their lines
         * are noted where they are (copied out at the end of the file,
         * capture_file), and read when asked for (Proj_Paint) */
        if (a.f && header && line.size > 2 && line.str[0] == 'p' && line.str[1] == '\t') {
            if (!p->colours)
                continue;
            if (!a.paint_from)
                a.paint_from = line.str;
            a.f->paint_raw = Str8(a.paint_from, (usize)(line.str + line.size - a.paint_from));
            continue;
        }
        String8 fld[8];
        u32 nf = answer_fields(line, fld, ArrayCount(fld));
        String8 r = fld[0];
        if (Str8Match(r, Str8Lit("lopan-front"))) {
            header = nf >= 2 && Str8ToU64(fld[1], 10) == 1;
            if (header)
                continue;
        }
        if (!header) {
            OS_EPrintF("warning: `%.*s` does not speak the frontend protocol; ignored\n", Str8Expand(who));
            ScratchRelease(tmp);
            return;
        }
        if (Str8Match(r, Str8Lit("f")) && nf >= 2) {
            answer_file(&a, fld[1], fld[0].str, out, end);
            continue;
        }
        if (!a.f || r.size != 1)
            continue;
        switch (r.str[0]) {
        case 'd':
            if (nf >= 5)
                answer_def(&a, fld, nf);
            break;
        case 'a':
            if (nf >= 3)
                answer_alias(&a, fld);
            break;
        case 'r':
            if (nf >= 5)
                answer_ref(&a, fld, nf);
            break;
        case 'i':
            if (nf >= 3)
                answer_import(&a, fld, nf);
            break;
        case 'm': /* m NAME */
            if (nf >= 2 && a.f->mod_count < ArrayCount(a.f->mods))
                a.f->mods[a.f->mod_count++] = interned(p, field(tmp.arena, fld[1]));
            break;
        default:
            break;
        }
    }
    capture_file(p, a.f, a.seg, end);
    file_read(p, a.f);
    ScratchRelease(tmp);
}

/* ---- what the frontends said, kept between runs ---- */

internal int cmp_kept(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(((Kept const *)a)->key, ((Kept const *)b)->key);
}

/* everything a frontend's answer depends on besides the file: the table,
 * the grammars and queries, the plugins beside this program */
internal String8 kept_stamp(Project *p, Arena *arena) {
    Out o = OutMake();
    OutStr(&o, p->grain);
    String8 dirs[2] = { p->home, Str8PathDir(OS_ExePath(arena)) };
    for (u32 d = 0; d < 2; d++) {
        if (!dirs[d].size)
            continue;
        /* where it is installed counts too: in a store every file has the same date */
        OutStr(&o, Str8Lit("\n"));
        OutStr(&o, dirs[d]);
        OS_DirEntries es = OS_DirListKinds(arena, dirs[d]);
        for (u32 i = 0; i < es.count; i++) {
            OS_Stat st = OS_StatPath(Str8PathJoin(arena, dirs[d], es.names[i]));
            if (st.kind != OS_Kind_File)
                continue;
            OutF(&o, "\n%.*s %llu %llu", Str8Expand(es.names[i]), (unsigned long long)st.size,
                 (unsigned long long)st.mtime);
        }
    }
    String8 stamp = HashToHex(arena, HashBytes(OutString(&o)));
    ArenaRelease(o.arena);
    return stamp;
}

internal void kept_load(Project *p) {
    p->kept_first = b_true;
    p->kept_stamp = kept_stamp(p, p->arena);
    String8 path = Proj_CachePath(p, p->arena, "parsed");
    if (!path.size)
        return;
    p->kept_arena = ArenaAlloc(GB(8));
    String8 all = OS_FileRead(p->kept_arena, path);
    String8 head = Str8Eat(&all, '\n');
    String8 magic = Str8Eat(&head, '\t');
    if (!Str8Match(magic, Str8Lit("lopan-parsed 1")) || !Str8Match(head, p->kept_stamp))
        return;
    u32 cap = 0;
    while (all.size) {
        String8 line = Str8Eat(&all, '\n');
        String8 tag = Str8Eat(&line, '\t'), hash = Str8Eat(&line, '\t'), cmd = Str8Eat(&line, '\t');
        usize n = (usize)Str8ToU64(line, 10);
        if (!Str8Match(tag, Str8Lit("F")) || n > all.size)
            break; /* cut short: what is whole is kept */
        PUSH_GROW(p->kept_arena, p->kept, p->kept_count, cap, Kept);
        Kept *k = &p->kept[p->kept_count++];
        k->key = Str8(hash.str, (usize)(cmd.str + cmd.size - hash.str)); /* "hash<tab>cmd", as written */
        k->raw = Str8Prefix(all, n);
        k->used = b_false;
        all = Str8Skip(all, n);
    }
    Sort(p->kept, p->kept_count, sizeof(Kept), cmp_kept, 0);
}

internal Kept *kept_find(Project *p, String8 hash, String8 cmd) {
    if (!p->kept_count)
        return 0;
    u8 buf[160];
    if (hash.size + cmd.size + 1 > sizeof(buf))
        return 0;
    MemCopy(buf, hash.str, hash.size);
    buf[hash.size] = '\t';
    MemCopy(buf + hash.size + 1, cmd.str, cmd.size);
    String8 key = Str8(buf, hash.size + 1 + cmd.size);
    u32 lo = 0, hi = p->kept_count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        int c = Str8Cmp(p->kept[mid].key, key);
        if (c == 0)
            return &p->kept[mid];
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

/* After the first refresh: the file is written again with what was of use
 * and what is new, so it does not keep every version a file ever had.
 * After later ones: what is new is added at its end. */
internal void kept_store(Project *p, Out *fresh) {
    Arena *arena = ArenaAlloc(MB(1));
    String8 path = Proj_CachePath(p, arena, "parsed");
    if (path.size && p->kept_first) {
        u32 unused = 0;
        for (u32 i = 0; i < p->kept_count; i++)
            if (!p->kept[i].used)
                unused++;
        b32 there = p->kept_count != 0;
        if (!there || unused || OutString(fresh).size) {
            Out o = OutMake();
            OutF(&o, "lopan-parsed 1\t%.*s\n", Str8Expand(p->kept_stamp));
            for (u32 i = 0; i < p->kept_count; i++) {
                Kept *k = &p->kept[i];
                if (!k->used)
                    continue;
                OutF(&o, "F\t%.*s\t%llu\n", Str8Expand(k->key), (unsigned long long)k->raw.size);
                OutStr(&o, k->raw);
            }
            OutStr(&o, OutString(fresh));
            OS_MakeDirs(Str8PathDir(path));
            OS_FileWrite(path, OutString(&o));
            ArenaRelease(o.arena);
        }
    } else if (path.size && OutString(fresh).size) {
        OS_FileAppend(path, OutString(fresh));
    }
    if (p->kept_first) {
        if (p->kept_arena)
            ArenaRelease(p->kept_arena);
        p->kept_arena = 0;
        p->kept = 0;
        p->kept_count = 0;
        p->kept_first = b_false;
    }
    ArenaRelease(arena);
}

internal int cmp_file_size(void const *a, void const *b, void *ctx) {
    u32 x = *(u32 const *)a, y = *(u32 const *)b;
    PFile *files = (PFile *)ctx;
    u64 sx = files[x].size, sy = files[y].size;
    if (sx != sy)
        return sx > sy ? -1 : 1;
    return (x > y) - (x < y);
}

/* The files frontend c is to read (changed, of its language, with lines),
 * their old answers cleared; into mine. A path with a newline in it cannot
 * be passed on a line. */
internal u32 front_files(Project *p, u32 c, u32 *mine) {
    u32 n = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        if (!f->dirty || f->front != c || !f->lines) {
            continue;
        }
        if (Str8FindByte(f->path, '\n') != STR8_NOT_FOUND) {
            continue;
        }
        f->def_count = f->alias_count = f->ref_count = f->imp_count = f->paint_count = 0;
        f->paint_raw = Str8(0, 0);
        mine[n++] = i;
    }
    return n;
}

/* Files read before, by this frontend as it is now: their kept answers are
 * taken, and they are left out of mine. How many are left. */
internal u32 front_from_kept(Project *p, FrontCmd *fc, String8 cmd_key, u32 *mine, u32 n) {
    Out again = OutMake();
    OutStr(&again, Str8Lit("lopan-front 1\n"));
    u32 left = 0;
    for (u32 k = 0; k < n; k++) {
        PFile *f = &p->files[mine[k]];
        b32 keyable = Str8FindByte(f->path, '\t') == STR8_NOT_FOUND && Str8FindByte(f->path, '\\') == STR8_NOT_FOUND;
        Kept *kept = keyable ? kept_find(p, f->hash, cmd_key) : 0;
        if (!kept) {
            mine[left++] = mine[k];
            continue;
        }
        kept->used = b_true;
        OutStr(&again, Str8Lit("f\t"));
        OutStr(&again, f->path);
        OutStr(&again, Str8Lit("\n"));
        OutStr(&again, kept->raw);
    }
    if (left < n) {
        parse_answer(p, OutString(&again), fc->line, b_true);
    }
    ArenaRelease(again.arena);
    return left;
}

/* A few files, and a frontend that stays running: asked, with no start-up
 * to pay. False if it died (it is then run the usual way). */
internal b32 front_ask_server(Project *p, FrontCmd *fc, u32 *mine, u32 n, Arena *scratch, Out *fresh) {
    if (!fc->proc.pid) {
        front_serve(p, fc);
    }
    Out list = OutMake();
    for (u32 k = 0; k < n; k++) {
        OutStr(&list, p->files[mine[k]].path);
        OutStr(&list, Str8Lit("\n"));
    }
    OutStr(&list, Str8Lit("\n"));
    String8 answer;
    fc->asked_ms = OS_NowMs();
    b32 answered = OS_ProcAsk(&fc->proc, scratch, OutString(&list), Str8Lit("."), &answer);
    if (answered) {
        p->capture = p->keeps ? fresh : 0;
        parse_answer(p, answer, fc->line, b_true);
        p->capture = 0;
    } else {
        OS_ProcStop(&fc->proc);
        fc->serves = b_false;
    }
    ArenaRelease(list.arena);
    return answered;
}

/* The files dealt out to as many runs as there are processors (its work is
 * all in reading code, file by file), by size, biggest first, each to the
 * run with the least so far, so the runs end together. */
internal void front_run_all(Project *p, u32 c, u32 *mine, u32 n, Out *fresh) {
    FrontCmd *fc = &p->cmds[c];
    u32 runs = Min(OS_CpuCount(), (n + 15) / 16);
    runs = Clamp(1, runs, 32);
    Sort(mine, n, sizeof(u32), cmp_file_size, p->files);

    Out lists[32];
    u64 load[32] = { 0 };
    String8 inputs[32], outputs[32];
    Arena *arenas[32];
    i32 codes[32];
    for (u32 r = 0; r < runs; r++) {
        lists[r] = OutMake();
    }
    for (u32 k = 0; k < n; k++) {
        u32 least = 0;
        for (u32 r = 1; r < runs; r++) {
            if (load[r] < load[least]) {
                least = r;
            }
        }
        OutStr(&lists[least], p->files[mine[k]].path);
        OutStr(&lists[least], Str8Lit("\n"));
        load[least] += p->files[mine[k]].size + 2000;
    }
    for (u32 r = 0; r < runs; r++) {
        inputs[r] = OutString(&lists[r]);
    }
    u32 ok = OS_RunMany(fc->argv, fc->argc, p->root, p->quiet, runs, inputs, outputs, arenas, codes);

    /* exit 3 or not found: this frontend is not installed. Its files are
     * text, and it is not asked again. Anything else is said once. */
    for (u32 r = 0; r < runs && ok != runs; r++) {
        if (codes[r] == 3 || codes[r] == 127) {
            fc->missing = b_true;
        } else if (codes[r] != 0 && !fc->warned && !p->quiet) {
            fc->warned = b_true;
            OS_EPrintF("warning: frontend `%.*s` failed (exit %d); its files are shown as text\n", Str8Expand(fc->line),
                       codes[r]);
        }
    }
    for (u32 r = 0; r < runs; r++) {
        p->capture = p->keeps && codes[r] == 0 ? fresh : 0; /* an answer cut short is not kept */
        parse_answer(p, outputs[r], fc->line, b_false);
        p->capture = 0;
        ArenaRelease(arenas[r]);
        ArenaRelease(lists[r].arena);
    }
}

/* frontend c reads its files: from what was kept, from a frontend that
 * stays, or by running it. How many files it read. */
internal u32 front_read(Project *p, u32 c, Out *fresh) {
    FrontCmd *fc = &p->cmds[c];
    Arena *scratch = ArenaAlloc(GB(1));
    u32 *mine = PushArrayNoZero(scratch, u32, p->file_count + 1);
    u32 n = front_files(p, c, mine);
    if (fc->missing) {
        n = 0;
    }
    String8 cmd_key = HashToHex(scratch, HashBytes(fc->line));
    if (n && p->kept_count) {
        n = front_from_kept(p, fc, cmd_key, mine, n);
    }
    p->capture_cmd = cmd_key;

    u32 parsed = 0;
    /* a few files changed in a project that is kept open: a frontend that
     * stays is asked, and started for it. Not at the first reading: that
     * one runs and ends, whatever the number of files */
    b32 a_change = p->read_once && p->keep_running;
    if (n && n <= 8 && fc->serves && a_change && front_ask_server(p, fc, mine, n, scratch, fresh)) {
        parsed += n;
        n = 0;
    }
    if (n) {
        front_run_all(p, c, mine, n, fresh);
        parsed += n;
    }
    ArenaRelease(scratch);
    return parsed;
}

/* every changed file read by its frontend, then made into places; what was
 * read is kept for next time. How many files were read. */
internal u32 run_frontends(Project *p) {
    u32 parsed = 0;
    Out fresh = OutMake();
    OS_SetEnv("LOPAN_HOME", p->home);
    for (u32 c = 0; c < p->cmd_count; c++) {
        parsed += front_read(p, c, &fresh);
    }
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        if (!f->dirty) {
            continue;
        }
        Sort(f->refs, f->ref_count, sizeof(PRef), cmp_pref, 0);
        assemble(p, f);
        f->dirty = b_false;
    }
    if (p->keeps) {
        kept_store(p, &fresh);
    }
    ArenaRelease(fresh.arena);
    p->read_once = b_true;
    return parsed;
}
