#include "lopan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Layers that go by the index alone: level, steps, cycle, coupling. They are made here, on any map of code, by a call, on
 * the index as it is. Those that need the files (what git remembers, a project's own commands) are made by whoever has
 * these, when they are asked for (docs/remote.md, layer).
 *
 * The core does not know what a layer means: lang/layers names each one and says how it is drawn (lopan_table.h,
 * docs/layers.md).
 */

#define NONE NODE_NONE

/* of a map that is not of files there are none */
Layers *Layers_Load(Project *p) {
    Layers *l = Table_Make();
    if (!(Proj_Can(p) & Source_Files))
        return l;
    Table_Read(l, OS_FileRead(l->arena, Str8PathJoin(l->arena, Lopan_Home(l->arena), Str8Lit("layers"))),
               Str8PathDir(OS_ExePath(l->arena)), 0, b_true);
    u32 kept = 0;
    for (u32 i = 0; i < l->count; i++)
        if (Table_ByIndex(&l->v[i]))
            l->v[kept++] = l->v[i];
    l->count = kept;
    return l;
}

u32 Layers_Count(Layers *l) {
    return l->count;
}
String8 Layers_Name(Layers *l, u32 i) {
    return i < l->count ? l->v[i].name : Str8(0, 0);
}
String8 Layers_Drawing(Layers *l, u32 i) {
    return i < l->count ? l->v[i].drawing : Str8(0, 0);
}

/* the index says which layers there are, so whoever draws it can offer them */
void Layers_List(Layers *l, Index *ix) {
    for (u32 i = 0; i < l->count; i++)
        Table_Say(&l->v[i], ix, b_false);
}

b32 Layers_Has(Layers *l, String8 name) {
    return Table_Find(l, name) != 0;
}

/* What a layer says, in `arena`: the slow part, and it only reads the index, so it can be done beside a window that shows it.
 * Layers_Take puts the answer into the index. */
b32 Layers_Fetch(Layers *l, Index *ix, String8 name, Arena *arena, String8 *out, Out *message) {
    *out = Str8(0, 0);
    LayerDef *d = Table_Find(l, name);
    Out o = OutMake();
    b32 ok = d && Layer_Builtin(d->argv[2], ix, &o);
    if (ok)
        *out = Str8Copy(arena, OutString(&o));
    else if (message)
        OutF(message, "no layer called %.*s", Str8Expand(name));
    ArenaRelease(o.arena);
    return ok;
}

b32 Layers_Take(Layers *l, Index *ix, String8 name, String8 answer, Out *message) {
    LayerDef *d = Table_Find(l, name);
    if (d)
        Table_Take(d, ix, answer, message);
    return d != 0;
}

b32 Layers_Run(Layers *l, Index *ix, String8 name, Out *message) {
    Arena *arena = ArenaAlloc(GB(4));
    String8 answer;
    b32 ok = Layers_Fetch(l, ix, name, arena, &answer, message);
    if (ok)
        ok = Layers_Take(l, ix, name, answer, message);
    ArenaRelease(arena);
    return ok;
}

void Layers_Release(Layers *l) {
    Table_Release(l);
}

/* ---- the layers themselves ---- */

internal int cmp_u64_(void const *a, void const *b, void *ctx) {
    (void)ctx;
    u64 x = *(u64 const *)a, y = *(u64 const *)b;
    return (x > y) - (x < y);
}

internal u32 file_of_(Index *ix, u32 at) {
    for (; at != NONE; at = ix->nodes[at].parent) {
        if (ix->nodes[at].kind_id == Kind_File)
            return at;
        if (ix->nodes[at].kind_id == Kind_Dir)
            return NONE;
    }
    return NONE;
}

/* coupling: files that changed in the same commits three times or more
 * and that nothing in the code ties together: no call, use, import or
 * declaration between them, either way. Lines. (The index already has
 * what changed together, as `cochange` edges; this takes away the pairs
 * the code explains.) */
internal void layer_coupling(Index *ix, Out *out) {
    Arena *arena = ArenaAlloc(GB(2));
    /* pairs of files the code ties, as sorted (low, high) keys */
    u64 *tied = PushArray(arena, u64, ix->edge_count + 1);
    u32 tied_count = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (e->type_id == Edge_Cochange || Idx_IsLayer(ix, e->type) || e->src == NONE || e->dst == NONE)
            continue;
        u32 a = file_of_(ix, e->src), b = file_of_(ix, e->dst);
        if (a == NONE || b == NONE || a == b)
            continue;
        tied[tied_count++] = a < b ? ((u64)a << 32) | b : ((u64)b << 32) | a;
    }
    Sort(tied, tied_count, sizeof(u64), cmp_u64_, 0);
    u32 together = 0, found = 0;
    for (u32 i = 0; i < ix->edge_count; i++)
        if (ix->edges[i].type_id == Edge_Cochange)
            together++;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (e->type_id != Edge_Cochange || e->count < 3 || e->src == NONE || e->dst == NONE)
            continue;
        u64 key = e->src < e->dst ? ((u64)e->src << 32) | e->dst : ((u64)e->dst << 32) | e->src;
        u32 lo = 0, hi = tied_count;
        while (lo < hi) {
            u32 mid = (lo + hi) / 2;
            if (tied[mid] < key)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo < tied_count && tied[lo] == key)
            continue;
        OutStr(out, Str8Lit("e\tcoupling\t"));
        OutField(out, ix->nodes[e->src].id);
        OutStr(out, Str8Lit("\t"));
        OutField(out, ix->nodes[e->dst].id);
        OutF(out, "\t%u\n", e->count);
        found++;
    }
    if (!together)
        OutStr(out, Str8Lit("!\tno files here changed together often enough to tell\n"));
    else if (!found)
        OutStr(out, Str8Lit("!\tall that changes together is tied in the code: no hidden coupling found\n"));
    ArenaRelease(arena);
}

/* Some nodes as a graph (the files, or the children of one container):
 * an edge from one to each it calls, uses or imports something of.
 * Strongly connected components by two passes (Kosaraju), without
 * recursion: comp[] numbers them so that every edge between components
 * goes from a lower number to a higher one. */
typedef struct {
    u32 *nodes, count; /* node indices */
    u32 *local;        /* node -> index among them, or NONE */
    u32 *first, *to;   /* edges out, by file */
    u32 *rfirst, *rto; /* edges in */
    u32 *comp, comp_count;
    u32 *comp_size;
} Graph;

/* the files, in the order a search along the edges finishes with them */
internal u32 *finish_order(Graph *g, Arena *arena) {
    u32 fc = g->count;
    u32 *order = PushArray(arena, u32, fc + 1), done = 0;
    u8 *seen = PushArray(arena, u8, fc + 1);
    u32 *stack = PushArray(arena, u32, fc + 1), *next_edge = PushArray(arena, u32, fc + 1);
    for (u32 s = 0; s < fc; s++) {
        if (seen[s]) {
            continue;
        }
        u32 top = 0;
        stack[0] = s;
        next_edge[0] = g->first[s];
        seen[s] = 1;
        for (;;) {
            u32 x = stack[top];
            if (next_edge[top] < g->first[x + 1]) {
                u32 y = g->to[next_edge[top]++];
                if (!seen[y]) {
                    seen[y] = 1;
                    top++;
                    stack[top] = y;
                    next_edge[top] = g->first[y];
                }
            } else {
                order[done++] = x;
                if (!top) {
                    break;
                }
                top--;
            }
        }
    }
    return order;
}

/* Files that reach each other (a cycle) are one component: searched
 * against the edges, last finished first, each search is one. */
internal void find_components(Graph *g, Arena *arena, u32 *order) {
    u32 fc = g->count;
    u32 *stack = PushArray(arena, u32, fc + 1);
    g->comp = PushArray(arena, u32, fc + 1);
    g->comp_size = PushArray(arena, u32, fc + 1);
    for (u32 i = 0; i < fc; i++) {
        g->comp[i] = NONE;
    }
    for (u32 k = fc; k-- > 0;) {
        u32 s = order[k];
        if (g->comp[s] != NONE) {
            continue;
        }
        u32 c = g->comp_count++, top = 0;
        stack[top++] = s;
        g->comp[s] = c;
        while (top) {
            u32 x = stack[--top];
            g->comp_size[c]++;
            for (u32 e = g->rfirst[x]; e < g->rfirst[x + 1]; e++) {
                u32 y = g->rto[e];
                if (g->comp[y] == NONE) {
                    g->comp[y] = c;
                    stack[top++] = y;
                }
            }
        }
    }
}

/* The files and the code's lines between them (calls, uses, imports; not
 * within a file), both ways, and the components they make. */
/* the graph's edges, given as pairs of its own indices: both ways, and its rings */
internal void graph_finish(Graph *g, Arena *arena, u32 *src, u32 *dst, u32 edge_count) {
    Buckets out = Bucket(arena, src, dst, edge_count, g->count);
    Buckets in = Bucket(arena, dst, src, edge_count, g->count);
    g->first = out.first;
    g->to = out.list;
    g->rfirst = in.first;
    g->rto = in.list;
    find_components(g, arena, finish_order(g, arena));
}

/* the files, an edge from a file to each file it calls, uses or imports something of */
internal Graph file_graph(Index *ix, Arena *arena) {
    Graph g = { 0 };
    u32 n = ix->node_count;
    g.nodes = PushArray(arena, u32, n + 1);
    g.local = PushArray(arena, u32, n + 1);
    for (u32 i = 0; i < n; i++) {
        g.local[i] = NONE;
        if (ix->nodes[i].kind_id == Kind_File) {
            g.local[i] = g.count;
            g.nodes[g.count++] = i;
        }
    }

    u32 *src = PushArray(arena, u32, ix->edge_count + 1), *dst = PushArray(arena, u32, ix->edge_count + 1);
    u32 ec = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        b32 code = e->type_id == Edge_Call || e->type_id == Edge_Use || e->type_id == Edge_Import;
        if (!code || e->src == NONE || e->dst == NONE) {
            continue;
        }
        u32 a = file_of_(ix, e->src), b = file_of_(ix, e->dst);
        if (a == NONE || b == NONE || a == b) {
            continue;
        }
        src[ec] = g.local[a];
        dst[ec++] = g.local[b];
    }
    graph_finish(&g, arena, src, dst, ec);
    return g;
}

/* Where a file stands between what depends on nothing and what nothing
 * depends on (and, the same way, a definition among those beside it).
 *   steps   how far above the bottom: 0 uses no other file of the project,
 *           a file is one above the highest it uses. Absolute: a test that
 *           drives a whole library stands higher than the library's own
 *           entry point.
 *   level   the same as a share of the way, 0 to 100: steps below it over
 *           steps below and above it. Every entry point is 100 and every
 *           foundation 0, whichever part of the project it belongs to and
 *           however deep that part is.
 * Files that use each other in a ring share a place. */
internal void heights_write(Index *ix, Graph *gp, Arena *arena, Out *out, b32 relative) {
    Graph g = *gp;
    u32 *below = PushArray(arena, u32, g.comp_count + 1), *above = PushArray(arena, u32, g.comp_count + 1);
    Buckets members = Bucket(arena, g.comp, 0, g.count, g.comp_count);

    /* edges go from lower component numbers to higher: the highest are settled first for what is below */
    for (u32 c = g.comp_count; c-- > 0;) {
        u32 best = 0;
        for (u32 m = members.first[c]; m < members.first[c + 1]; m++) {
            u32 x = members.list[m];
            for (u32 e = g.first[x]; e < g.first[x + 1]; e++) {
                u32 d = g.comp[g.to[e]];
                if (d != c && below[d] + 1 > best) {
                    best = below[d] + 1;
                }
            }
        }
        below[c] = best;
    }
    /* and the lowest first for what is above: each passes its height on to what it uses */
    for (u32 c = 0; c < g.comp_count; c++) {
        for (u32 m = members.first[c]; m < members.first[c + 1]; m++) {
            u32 x = members.list[m];
            for (u32 e = g.first[x]; e < g.first[x + 1]; e++) {
                u32 d = g.comp[g.to[e]];
                if (d != c && above[c] + 1 > above[d]) {
                    above[d] = above[c] + 1;
                }
            }
        }
    }

    for (u32 i = 0; i < g.count; i++) {
        /* one tied to nothing has no place */
        b32 no_ties = g.first[i] == g.first[i + 1] && g.rfirst[i] == g.rfirst[i + 1];
        if (no_ties) {
            continue;
        }
        u32 c = g.comp[i];
        OutStr(out, Str8Lit("a\t"));
        OutField(out, ix->nodes[g.nodes[i]].id);
        if (relative) {
            u32 span = below[c] + above[c];
            u32 level = span ? (below[c] * 100 + span / 2) / span : 50;
            OutF(out, "\tlevel\t%u\n", level);
        } else {
            OutF(out, "\tsteps\t%u\n", below[c]);
        }
    }
}

/* inside a file, not a file or directory itself */
internal b32 inside_file(Index *ix, u32 at) {
    u32 kind = ix->nodes[at].kind_id;
    return kind != Kind_File && kind != Kind_Dir && file_of_(ix, at) != NONE;
}

/* Inside files, the children of each container as a graph of their own.
 * A call or use counts once, between the two children of the container
 * where its ends part ways: a method calling the one beside it, in its
 * class; calling a function beside the class, in the file, from the class. */
internal void inner_heights(Index *ix, Arena *arena, Out *out, b32 relative) {
    u32 n = ix->node_count;
    u32 *container = PushArrayNoZero(arena, u32, ix->edge_count + 1);
    u32 *from = PushArrayNoZero(arena, u32, ix->edge_count + 1), *to = PushArrayNoZero(arena, u32, ix->edge_count + 1);
    u32 pairs = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        b32 code = e->type_id == Edge_Call || e->type_id == Edge_Use || e->type_id == Edge_Import;
        if (!code || e->src == NONE || e->dst == NONE) {
            continue;
        }
        u32 under_a, under_b;
        u32 at = Idx_PartWays(ix, e->src, e->dst, &under_a, &under_b);
        if (at == NONE || under_a == NONE || under_b == NONE) {
            continue; /* the same place, or one holds the other */
        }
        if (!inside_file(ix, under_a) || !inside_file(ix, under_b)) {
            continue; /* between files: the files' own graph */
        }
        container[pairs] = at;
        from[pairs] = under_a;
        to[pairs] = under_b;
        pairs++;
    }

    Buckets by_container = Bucket(arena, container, 0, pairs, n);
    u32 *local = PushArrayNoZero(arena, u32, n + 1);
    for (u32 i = 0; i < n; i++) {
        local[i] = NONE;
    }
    for (u32 c = 0; c < n; c++) {
        u32 first = by_container.first[c], last = by_container.first[c + 1];
        if (first == last) {
            continue;
        }
        ArenaTemp t = ScratchGet(&arena, 1);
        Graph g = { 0 };
        g.local = local;
        g.nodes = PushArrayNoZero(t.arena, u32, 2 * (last - first) + 1);
        u32 *src = PushArrayNoZero(t.arena, u32, last - first + 1),
            *dst = PushArrayNoZero(t.arena, u32, last - first + 1);
        u32 edge_count = 0;
        for (u32 k = first; k < last; k++) {
            u32 p = by_container.list[k];
            u32 ends[2] = { from[p], to[p] };
            for (u32 e = 0; e < 2; e++) {
                if (local[ends[e]] == NONE) {
                    local[ends[e]] = g.count;
                    g.nodes[g.count++] = ends[e];
                }
            }
            src[edge_count] = local[from[p]];
            dst[edge_count] = local[to[p]];
            edge_count++;
        }
        graph_finish(&g, t.arena, src, dst, edge_count);
        heights_write(ix, &g, t.arena, out, relative);
        for (u32 k = 0; k < g.count; k++) {
            local[g.nodes[k]] = NONE;
        }
        ScratchRelease(t);
    }
}

/* level and steps: of the files among the files, and of what is inside a
 * file among what is beside it (the blocks of an opened file stand at
 * their own heights) */
internal void layer_height(Index *ix, Out *out, b32 relative) {
    Arena *arena = ArenaAlloc(GB(2));
    Graph files = file_graph(ix, arena);
    heights_write(ix, &files, arena, out, relative);
    inner_heights(ix, arena, out, relative);
    ArenaRelease(arena);
}

/* cycle: files that use each other in a ring, directly or through others.
 * A kind: each ring is a word of its own ("27 files: gyt.h"), named by
 * its size and the file in it that most of the others use; the biggest
 * first, so they get the colours. Past seven: "smaller rings". */
internal void layer_cycle(Index *ix, Out *out) {
    Arena *arena = ArenaAlloc(GB(2));
    Graph g = file_graph(ix, arena);
    /* per ring: the file with the most edges in from its own ring */
    u32 *best = PushArray(arena, u32, g.comp_count + 1), *best_in = PushArray(arena, u32, g.comp_count + 1);
    for (u32 c = 0; c < g.comp_count; c++)
        best[c] = NONE;
    for (u32 i = 0; i < g.count; i++) {
        u32 c = g.comp[i];
        if (g.comp_size[c] < 2)
            continue;
        u32 in = 0;
        for (u32 e = g.rfirst[i]; e < g.rfirst[i + 1]; e++)
            if (g.comp[g.rto[e]] == c)
                in++;
        if (best[c] == NONE || in > best_in[c]) {
            best[c] = i;
            best_in[c] = in;
        }
    }
    u8 *done = PushArray(arena, u8, g.comp_count + 1);
    u32 rings = 0;
    for (u32 c = 0; c < g.comp_count; c++)
        if (g.comp_size[c] >= 2)
            rings++;
    for (u32 pick = 0; pick < rings; pick++) {
        u32 c = NONE;
        for (u32 k = 0; k < g.comp_count; k++)
            if (g.comp_size[k] >= 2 && !done[k] && (c == NONE || g.comp_size[k] > g.comp_size[c]))
                c = k;
        if (c == NONE)
            break;
        done[c] = 1;
        for (u32 i = 0; i < g.count; i++) {
            if (g.comp[i] != c)
                continue;
            OutStr(out, Str8Lit("a\t"));
            OutField(out, ix->nodes[g.nodes[i]].id);
            OutStr(out, Str8Lit("\tcycle\t"));
            if (pick < 7) {
                OutF(out, "%u files: ", g.comp_size[c]);
                OutField(out, ix->nodes[g.nodes[best[c]]].name);
            } else
                OutStr(out, Str8Lit("smaller rings"));
            OutStr(out, Str8Lit("\n"));
        }
    }
    if (!rings)
        OutStr(out, Str8Lit("!\tno files use each other in a ring\n"));
    ArenaRelease(arena);
}

b32 Layer_Builtin(String8 name, Index *ix, Out *out) {
    if (Str8Match(name, Str8Lit("coupling")))
        layer_coupling(ix, out);
    else if (Str8Match(name, Str8Lit("level")))
        layer_height(ix, out, b_true);
    else if (Str8Match(name, Str8Lit("steps")))
        layer_height(ix, out, b_false);
    else if (Str8Match(name, Str8Lit("cycle")))
        layer_cycle(ix, out);
    else
        return b_false;
    return b_true;
}
