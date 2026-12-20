/*
 * lopan-agent: lopan for coding agents (Claude Code, GitHub Copilot, and
 * any other). See docs/agents.md.
 *
 *   lopan-agent mcp [DIR]    the map as MCP tools (DIR: the project; default
 *                            the current directory)
 *   lopan-agent hook         an agent's event (its JSON on stdin) to the
 *                            inbox: what you asked, what it answered
 *
 * The agent starts it and talks JSON-RPC over stdin and stdout, a message
 * a line. There is no server to run: it lives as long as the agent's
 * session, holds the project's index, and keeps it up to date the way the
 * window does (told what changes, not looking).
 *
 * Two kinds of tools:
 *   asking the map      find, describe, inside, mentions
 *   talking to the user say, show (through the inbox, docs/inbox.md: the
 *                       window shows them in follow mode)
 *
 * This directory can be removed: nothing in lopan refers to it.
 */
#include "../src/lopan/lopan.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>

/* ---- JSON: just enough to read a request and write an answer ---- */

typedef enum { J_None, J_Null, J_Bool, J_Num, J_Str, J_Arr, J_Obj } JKind;
typedef struct JVal JVal;
struct JVal {
    JKind   kind;
    String8 str;                /* a string's text; a number's digits */
    String8 raw;                /* the value as written (an id is echoed as it came) */
    b32     b;
    JVal   *first, *next;       /* an array's items, an object's members */
    String8 key;                /* a member's name */
};

typedef struct { Arena *arena; u8 const *p, *end; b32 bad; } JParse;

internal void j_space(JParse *j) { while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) j->p++; }

internal u32 j_hex(JParse *j) {
    u32 v = 0;
    for (int i = 0; i < 4; i++) {
        if (j->p >= j->end) { j->bad = b_true; return 0; }
        u8 c = *j->p++;
        v = v * 16 + (c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0);
    }
    return v;
}

internal String8 j_string(JParse *j) {
    j->p++;                                         /* the opening quote */
    u8 *out = PushArrayNoZero(j->arena, u8, (usize)(j->end - j->p) * 2 + 4);
    usize n = 0;
    while (j->p < j->end && *j->p != '"') {
        u8 c = *j->p++;
        if (c != '\\') { out[n++] = c; continue; }
        if (j->p >= j->end) break;
        u8 e = *j->p++;
        if (e == 'n') out[n++] = '\n'; else if (e == 't') out[n++] = '\t'; else if (e == 'r') out[n++] = '\r';
        else if (e == 'b') out[n++] = 8; else if (e == 'f') out[n++] = 12;
        else if (e == 'u') {
            u32 cp = j_hex(j);
            if (cp >= 0xd800 && cp < 0xdc00 && j->p + 6 <= j->end && j->p[0] == '\\' && j->p[1] == 'u') {
                j->p += 2;
                u32 lo = j_hex(j);
                cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
            }
            if (cp < 0x80) out[n++] = (u8)cp;
            else if (cp < 0x800) { out[n++] = (u8)(0xc0 | cp >> 6); out[n++] = (u8)(0x80 | (cp & 63)); }
            else if (cp < 0x10000) { out[n++] = (u8)(0xe0 | cp >> 12); out[n++] = (u8)(0x80 | (cp >> 6 & 63)); out[n++] = (u8)(0x80 | (cp & 63)); }
            else { out[n++] = (u8)(0xf0 | cp >> 18); out[n++] = (u8)(0x80 | (cp >> 12 & 63)); out[n++] = (u8)(0x80 | (cp >> 6 & 63)); out[n++] = (u8)(0x80 | (cp & 63)); }
        } else out[n++] = e;                        /* \" \\ \/ */
    }
    if (j->p >= j->end) j->bad = b_true; else j->p++;
    return Str8(out, n);
}

internal JVal *j_value(JParse *j, u32 depth) {
    j_space(j);
    JVal *v = PushStruct(j->arena, JVal);
    if (j->p >= j->end || depth > 64) { j->bad = b_true; return v; }
    u8 const *start = j->p;
    u8 c = *j->p;
    if (c == '"') { v->kind = J_Str; v->str = j_string(j); }
    else if (c == '{' || c == '[') {
        b32 obj = c == '{';
        v->kind = obj ? J_Obj : J_Arr;
        j->p++;
        JVal **tail = &v->first;
        j_space(j);
        if (j->p < j->end && *j->p == (obj ? '}' : ']')) j->p++;
        else for (;;) {
            String8 key = {0};
            if (obj) {
                j_space(j);
                if (j->p >= j->end || *j->p != '"') { j->bad = b_true; break; }
                key = j_string(j);
                j_space(j);
                if (j->p >= j->end || *j->p != ':') { j->bad = b_true; break; }
                j->p++;
            }
            JVal *item = j_value(j, depth + 1);
            item->key = key;
            *tail = item; tail = &item->next;
            j_space(j);
            if (j->p < j->end && *j->p == ',') { j->p++; continue; }
            if (j->p < j->end && *j->p == (obj ? '}' : ']')) { j->p++; break; }
            j->bad = b_true; break;
        }
    } else if (c == 't' || c == 'f') { v->kind = J_Bool; v->b = c == 't'; j->p += c == 't' ? 4 : 5; }
    else if (c == 'n') { v->kind = J_Null; j->p += 4; }
    else {
        v->kind = J_Num;
        while (j->p < j->end && (*j->p == '-' || *j->p == '+' || *j->p == '.' || *j->p == 'e' || *j->p == 'E' || (*j->p >= '0' && *j->p <= '9'))) j->p++;
        v->str = Str8((u8*)start, (usize)(j->p - start));
        if (!v->str.size) j->bad = b_true;
    }
    if (j->p > j->end) { j->p = j->end; j->bad = b_true; }
    v->raw = Str8((u8*)start, (usize)(j->p - start));
    return v;
}

internal JVal *j_get(JVal *obj, char const *key) {
    if (!obj || obj->kind != J_Obj) return 0;
    for (JVal *m = obj->first; m; m = m->next) if (Str8Match(m->key, Str8C(key))) return m;
    return 0;
}
internal String8 j_str(JVal *obj, char const *key) { JVal *v = j_get(obj, key); return v && v->kind == J_Str ? v->str : Str8(0, 0); }

internal void j_put_str(Out *o, String8 s) {
    OutStr(o, Str8Lit("\""));
    usize from = 0;
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        if (c >= 0x20 && c != '"' && c != '\\') continue;
        OutStr(o, Str8Substr(s, from, i));
        if (c == '"') OutStr(o, Str8Lit("\\\"")); else if (c == '\\') OutStr(o, Str8Lit("\\\\"));
        else if (c == '\n') OutStr(o, Str8Lit("\\n")); else if (c == '\t') OutStr(o, Str8Lit("\\t")); else if (c == '\r') OutStr(o, Str8Lit("\\r"));
        else OutF(o, "\\u%04x", c);
        from = i + 1;
    }
    OutStr(o, Str8Skip(s, from));
    OutStr(o, Str8Lit("\""));
}

/* ---- the project, kept up to date ---- */

typedef struct {
    Project *proj;
    Index   *ix;
    String8  root;
    String8  from;              /* who the agent is, for the user's timeline */
    Arena   *keep;              /* what lives as long as the session */
} Mcp;

internal void mcp_fresh(Mcp *m) {
    b32 changed = Proj_Refresh(m->proj);
    if (m->ix && !changed) return;
    if (m->ix) Idx_Release(m->ix);
    m->ix = Idx_Make();
    Proj_Index(m->proj, m->ix);
}

internal String8 where_of(Index *ix, u32 n, Arena *arena) {
    Node *nd = &ix->nodes[n];
    u32 f = n;
    while (f != NODE_NONE && !Str8Match(ix->nodes[f].kind, Str8Lit("file"))) f = ix->nodes[f].parent;
    if (f == NODE_NONE || f == n || !nd->line0) return nd->id;
    if (nd->line1 > nd->line0) return Str8F(arena, "%.*s:%u-%u", Str8Expand(ix->nodes[f].id), nd->line0, nd->line1);
    return Str8F(arena, "%.*s:%u", Str8Expand(ix->nodes[f].id), nd->line0);
}

internal u8 lower(u8 c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* how well q is found in s, case aside: whole, at the start, inside; 0 not at all */
internal u32 match_score(String8 q, String8 s) {
    if (!q.size || q.size > s.size) return 0;
    b32 exact = q.size == s.size, prefix = b_true;
    for (usize i = 0; i < q.size; i++) if (lower(q.str[i]) != lower(s.str[i])) { prefix = b_false; break; }
    if (prefix) return exact ? 100 : 60;
    for (usize i = 1; i + q.size <= s.size; i++) {
        usize k = 0;
        while (k < q.size && lower(q.str[k]) == lower(s.str[i + k])) k++;
        if (k == q.size) return 30;
    }
    return 0;
}

/* ---- the tools ---- */

internal void tool_find(Mcp *m, Arena *arena, JVal *args, Out *o) {
    String8 q = Str8Trim(j_str(args, "query"));
    String8 kind = j_str(args, "kind");
    if (!q.size) { OutStr(o, Str8Lit("Say what to look for (query).")); return; }
    b32 by_path = Str8FindByte(q, '/') != STR8_NOT_FOUND || Str8FindByte(q, '#') != STR8_NOT_FOUND;
    Index *ix = m->ix;
    u32 best[30], scores[30], count = 0;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        if (!n->name.size || Str8Match(n->kind, Str8Lit("text"))) continue;
        if (kind.size && !Str8Match(n->kind, kind)) continue;
        u32 sc = match_score(q, by_path ? n->id : n->name);
        if (!sc) continue;
        if (!Str8Match(n->kind, Str8Lit("dir")) && !Str8Match(n->kind, Str8Lit("file"))) sc += 5;     /* definitions before files of the same name */
        u32 at = count;
        while (at > 0 && scores[at-1] < sc) at--;
        if (at >= ArrayCount(best)) continue;
        for (u32 k = Min(count, (u32)ArrayCount(best) - 1); k > at; k--) { best[k] = best[k-1]; scores[k] = scores[k-1]; }
        best[at] = i; scores[at] = sc;
        if (count < ArrayCount(best)) count++;
    }
    if (!count) { OutF(o, "Nothing called %.*s.", Str8Expand(q)); return; }
    for (u32 k = 0; k < count; k++) {
        Node *n = &ix->nodes[best[k]];
        OutF(o, "%.*s  %.*s  %.*s\n", Str8Expand(n->kind), Str8Expand(n->name), Str8Expand(where_of(ix, best[k], arena)));
        if (n->id.size && !Str8Match(n->id, where_of(ix, best[k], arena))) OutF(o, "    id %.*s\n", Str8Expand(n->id));
    }
}

typedef struct { u32 node, count; } Tie;
internal int cmp_tie(void const *a, void const *b) { Tie const *x = a, *y = b; return (x->count < y->count) - (x->count > y->count); }

internal b32 inside_of(Index *ix, u32 n, u32 anc) { for (; n != NODE_NONE; n = ix->nodes[n].parent) if (n == anc) return b_true; return b_false; }

internal void tool_describe(Mcp *m, Arena *arena, JVal *args, Out *o) {
    Index *ix = m->ix;
    String8 place = j_str(args, "place");
    u32 at = Idx_Place(ix, place);
    if (at == NODE_NONE) { OutF(o, "No place %.*s. Use find to look one up.", Str8Expand(place)); return; }
    Node *n = &ix->nodes[at];
    OutF(o, "%.*s %.*s\n", Str8Expand(n->kind), Str8Expand(n->name.size ? n->name : n->id));
    OutF(o, "at %.*s\n", Str8Expand(where_of(ix, at, arena)));
    OutF(o, "id %.*s\n", Str8Expand(n->id));
    if (n->label.size) OutF(o, "about: %.*s\n", Str8Expand(n->label));
    if (n->child_count) OutF(o, "%u inside (see inside)\n", n->child_count);
    /* what it is tied to, both ways: summed per place, the most first */
    Tie *out = PushArray(arena, Tie, ix->edge_count + 1), *in = PushArray(arena, Tie, ix->edge_count + 1);
    u32 no = 0, ni = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (Str8Match(e->type, Str8Lit("cochange"))) continue;
        b32 a = inside_of(ix, e->src, at), b = inside_of(ix, e->dst, at);
        if (a == b) continue;
        Tie *list = a ? out : in; u32 *cnt = a ? &no : &ni; u32 other = a ? e->dst : e->src;
        u32 k = 0;
        while (k < *cnt && list[k].node != other) k++;
        if (k == *cnt) { list[k].node = other; list[k].count = 0; (*cnt)++; }
        list[k].count += e->count;
    }
    qsort(out, no, sizeof(Tie), cmp_tie);
    qsort(in, ni, sizeof(Tie), cmp_tie);
    for (u32 side = 0; side < 2; side++) {
        Tie *list = side ? in : out; u32 cnt = side ? ni : no;
        OutF(o, "\n%s (%u):\n", side ? "used by" : "depends on", cnt);
        for (u32 k = 0; k < cnt && k < 25; k++) {
            Node *t = &ix->nodes[list[k].node];
            OutF(o, "  %.*s  %.*s%s", Str8Expand(t->name.size ? t->name : Str8Lit("(lines)")), Str8Expand(where_of(ix, list[k].node, arena)), list[k].count > 1 ? "" : "\n");
            if (list[k].count > 1) OutF(o, "  x%u\n", list[k].count);
        }
        if (cnt > 25) OutF(o, "  ... %u more\n", cnt - 25);
    }
    /* what the layers that ran say: none here, but attributes a project adds are worth seeing */
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (a->node != at || Str8Match(a->key, Str8Lit("cols")) || Str8Match(a->key, Str8Lit("bytes")) || Str8Match(a->key, Str8Lit("head"))
            || Str8Match(a->key, Str8Lit("flow")) || Str8Match(a->key, Str8Lit("scope"))) continue;
        OutF(o, "%.*s: %.*s\n", Str8Expand(a->key), Str8Expand(a->value));
    }
}

internal void tool_inside(Mcp *m, Arena *arena, JVal *args, Out *o) {
    Index *ix = m->ix;
    String8 place = j_str(args, "place");
    u32 at = place.size ? Idx_Place(ix, place) : ix->root;
    if (at == NODE_NONE) { OutF(o, "No place %.*s.", Str8Expand(place)); return; }
    Node *n = &ix->nodes[at];
    OutF(o, "%.*s %.*s: %u inside\n", Str8Expand(n->kind), Str8Expand(n->name.size ? n->name : n->id), n->child_count);
    u32 k = 0;
    for (u32 c = n->first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling) {
        Node *ch = &ix->nodes[c];
        if (Str8Match(ch->kind, Str8Lit("text")) && !ch->name.size) continue;          /* the lines between definitions */
        if (++k > 200) { OutStr(o, Str8Lit("... (more)\n")); break; }
        OutF(o, "  %.*s  %.*s  %.*s", Str8Expand(ch->kind), Str8Expand(ch->name.size ? ch->name : ch->id), Str8Expand(where_of(ix, c, arena)));
        if (ch->child_count) OutF(o, "  (%u inside)", ch->child_count);
        OutStr(o, Str8Lit("\n"));
    }
}

internal void tool_mentions(Mcp *m, Arena *arena, JVal *args, Out *o) {
    Index *ix = m->ix;
    String8 place = j_str(args, "place");
    u32 at = Idx_Place(ix, place);
    if (at == NODE_NONE) { OutF(o, "No place %.*s. Use find to look one up.", Str8Expand(place)); return; }
    u32 k = 0;
    for (u32 i = 0; i < ix->ref_count; i++) {
        Ref *r = &ix->refs[i];
        if (r->dst != at || Str8Match(r->type, Str8Lit("def"))) continue;     /* its own name where it is defined: not a mention */
        u32 f = r->src;
        while (f != NODE_NONE && !Str8Match(ix->nodes[f].kind, Str8Lit("file"))) f = ix->nodes[f].parent;
        if (++k > 100) continue;
        OutF(o, "%.*s:%u:%u  %.*s  in %.*s\n", Str8Expand(f == NODE_NONE ? r->src_id : ix->nodes[f].id), r->line, r->col,
             Str8Expand(r->type), Str8Expand(ix->nodes[r->src].name.size ? ix->nodes[r->src].name : Str8Lit("(lines)")));
    }
    if (!k) OutF(o, "Nothing mentions %.*s (that the index could match by name).", Str8Expand(place));
    else if (k > 100) OutF(o, "... %u in all\n", k);
    Unused(arena);
}

internal void tool_say(Mcp *m, Arena *arena, JVal *args, Out *o, b32 show) {
    InboxMsg msg = {0};
    msg.kind = show ? Str8Lit("focus") : Str8Lit("say");
    msg.from = m->from;
    msg.place = j_str(args, "place");
    msg.text = j_str(args, show ? "why" : "text");
    if (show && Idx_Place(m->ix, msg.place) == NODE_NONE) { OutF(o, "No place %.*s. Use find to look one up.", Str8Expand(msg.place)); return; }
    if (!show && !msg.text.size) { OutStr(o, Str8Lit("Nothing to say (text).")); return; }
    if (!Inbox_Append(m->root, msg)) { OutStr(o, Str8Lit("The message could not be written.")); return; }
    OutStr(o, show ? Str8Lit("Shown to the user, if they have the map open (and allow it).") : Str8Lit("Said."));
    Unused(arena);
}

/* ---- hooks: an agent tells what happens, without the model's help ---- */

/* Claude Code: hook_event_name UserPromptSubmit (prompt), Stop
 * (last_assistant_message). GitHub Copilot CLI: userPromptSubmitted (prompt,
 * no event name in its own format), subagentStop (response), notification
 * (message); its agentStop carries no text. Whatever is not recognised is
 * left alone. Always quiet, always exit 0: a hook must never get in the way. */
internal void run_hook(String8 dir, String8 from) {
    Arena *arena = ArenaAlloc(GB(1));
    String8 in = OS_ReadAll(arena, OS_STDIN);
    JParse j = { arena, in.str, in.str + in.size, b_false };
    JVal *ev = j_value(&j, 0);
    if (j.bad || ev->kind != J_Obj) return;
    String8 event = j_str(ev, "hook_event_name");
    InboxMsg m = {0};
    m.from = from;
    if (Str8Match(event, Str8Lit("UserPromptSubmit")) || (!event.size && j_get(ev, "prompt") && !j_get(ev, "toolName"))) {
        m.kind = Str8Lit("prompt"); m.text = j_str(ev, "prompt");
        if (!OS_Env("LOPAN_FROM").size) m.from = Str8Lit("you");
    } else if (Str8Match(event, Str8Lit("Stop")) || Str8Match(event, Str8Lit("SubagentStop"))) {
        m.kind = Str8Lit("say"); m.text = j_str(ev, "last_assistant_message");
    } else if (!event.size && j_get(ev, "response") && j_get(ev, "agentName")) {
        m.kind = Str8Lit("say"); m.text = j_str(ev, "response");
    } else if (Str8Match(event, Str8Lit("Notification")) || (!event.size && j_get(ev, "notification_type"))) {
        m.kind = Str8Lit("say"); m.text = j_str(ev, "message");
    }
    if (!m.kind.size || !Str8Trim(m.text).size) return;
    /* the project: as given, else where the agent works */
    String8 where = dir.size ? dir : j_str(ev, "cwd");
    if (!where.size) where = OS_Env("CLAUDE_PROJECT_DIR");
    if (!where.size) where = Str8Lit(".");
    String8 root = OS_RealPath(arena, where);
    if (root.size) Inbox_Append(root, m);
}

/* ---- the protocol ---- */

internal char const *tools_json =
    "{\"tools\":["
    "{\"name\":\"find\",\"description\":\"Find functions, types, files and directories by name in the project's map (lopan). Case does not matter; a query with / or # matches paths. Returns kind, name and file:lines.\","
      "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"query\":{\"type\":\"string\",\"description\":\"a name, part of one, or a path\"},\"kind\":{\"type\":\"string\",\"description\":\"only this kind: fn, type, struct, class, method, file, dir...\"}},\"required\":[\"query\"]}},"
    "{\"name\":\"describe\",\"description\":\"What a place in the code is, and what it is tied to: what it depends on (calls, uses, imports) and what uses it, the most first. A place is a node id (src/a.c#main), path:line, or a path.\","
      "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"place\":{\"type\":\"string\"}},\"required\":[\"place\"]}},"
    "{\"name\":\"inside\",\"description\":\"What is inside a directory, file or definition: its children with their kinds and lines. No place: the whole project.\","
      "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"place\":{\"type\":\"string\"}}}},"
    "{\"name\":\"mentions\",\"description\":\"Where a definition is written by name across the project: file:line:column and the place each mention is in. Matched by name, without a compiler.\","
      "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"place\":{\"type\":\"string\"}},\"required\":[\"place\"]}},"
    "{\"name\":\"say\",\"description\":\"A short message to the user, shown in lopan's timeline beside the changes as they happen (when they follow your work there). Say what you are doing and why at milestones, not every step. place: what it is about (a click takes them there).\","
      "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"},\"place\":{\"type\":\"string\"}},\"required\":[\"text\"]}},"
    "{\"name\":\"show\",\"description\":\"Show a place on the user's map: the map flies there and selects it. Use it when the user asks to see something, or to point at what you are talking about. The user's settings may only allow a pointer in the timeline.\","
      "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"place\":{\"type\":\"string\"},\"why\":{\"type\":\"string\",\"description\":\"a few words shown with it\"}},\"required\":[\"place\"]}}"
    "]}";

internal char const *instructions =
    "lopan is a map of this project's code. Use find, describe, inside and mentions to see how the code is built "
    "(what calls what, where something is defined and used) before reading files. The user may be watching your work "
    "on the map: say tells them, in a sentence, what you are doing and why at the important moments; show points the "
    "map at a place when they ask to see it or when it helps.";

internal void reply(Out *wire, String8 id, String8 result_json) {
    OutStr(wire, Str8Lit("{\"jsonrpc\":\"2.0\",\"id\":"));
    OutStr(wire, id);
    OutStr(wire, Str8Lit(",\"result\":"));
    OutStr(wire, result_json);
    OutStr(wire, Str8Lit("}\n"));
}

internal void reply_error(Out *wire, String8 id, int code, char const *message) {
    OutF(wire, "{\"jsonrpc\":\"2.0\",\"id\":%.*s,\"error\":{\"code\":%d,\"message\":", Str8Expand(id.size ? id : Str8Lit("null")), code);
    j_put_str(wire, Str8C(message));
    OutStr(wire, Str8Lit("}}\n"));
}

/* versions of the handshake this speaks: the client's is used when it is one of them */
internal char const *versions[] = { "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05" };

internal void handle(Mcp *m, Arena *arena, String8 line, Out *wire) {
    JParse j = { arena, line.str, line.str + line.size, b_false };
    JVal *msg = j_value(&j, 0);
    if (j.bad || msg->kind != J_Obj) { reply_error(wire, Str8(0, 0), -32700, "parse error"); return; }
    String8 method = j_str(msg, "method");
    JVal *idv = j_get(msg, "id");
    String8 id = idv ? idv->raw : Str8(0, 0);
    JVal *params = j_get(msg, "params");
    if (!idv) return;                                  /* a notification (initialized, cancelled): nothing to answer */
    if (Str8Match(method, Str8Lit("initialize"))) {
        String8 asked = j_str(params, "protocolVersion");
        char const *use = versions[0];
        for (u32 i = 0; i < ArrayCount(versions); i++) if (Str8Match(asked, Str8C(versions[i]))) use = versions[i];
        String8 client = j_str(j_get(params, "clientInfo"), "name");
        if (!OS_Env("LOPAN_FROM").size && client.size) {
            /* the name the user knows it by */
            if (Str8FindSubstr(client, Str8Lit("laude")) != STR8_NOT_FOUND) m->from = Str8Lit("claude");
            else if (Str8FindSubstr(client, Str8Lit("opilot")) != STR8_NOT_FOUND || Str8FindSubstr(client, Str8Lit("Visual Studio Code")) != STR8_NOT_FOUND) m->from = Str8Lit("copilot");
            else m->from = Str8Copy(m->keep, client);
        }
        Out r = OutMake();
        OutF(&r, "{\"protocolVersion\":\"%s\",\"capabilities\":{\"tools\":{}},\"serverInfo\":{\"name\":\"lopan\",\"version\":\"0.2.0\"},\"instructions\":", use);
        j_put_str(&r, Str8C(instructions));
        OutStr(&r, Str8Lit("}"));
        reply(wire, id, OutString(&r));
        ArenaRelease(r.arena);
    } else if (Str8Match(method, Str8Lit("ping"))) {
        reply(wire, id, Str8Lit("{}"));
    } else if (Str8Match(method, Str8Lit("tools/list"))) {
        reply(wire, id, Str8C(tools_json));
    } else if (Str8Match(method, Str8Lit("tools/call"))) {
        String8 name = j_str(params, "name");
        JVal *args = j_get(params, "arguments");
        mcp_fresh(m);
        Out text = OutMake();
        b32 known = b_true;
        if      (Str8Match(name, Str8Lit("find")))     tool_find(m, arena, args, &text);
        else if (Str8Match(name, Str8Lit("describe"))) tool_describe(m, arena, args, &text);
        else if (Str8Match(name, Str8Lit("inside")))   tool_inside(m, arena, args, &text);
        else if (Str8Match(name, Str8Lit("mentions"))) tool_mentions(m, arena, args, &text);
        else if (Str8Match(name, Str8Lit("say")))      tool_say(m, arena, args, &text, b_false);
        else if (Str8Match(name, Str8Lit("show")))     tool_say(m, arena, args, &text, b_true);
        else known = b_false;
        if (!known) reply_error(wire, id, -32602, "unknown tool");
        else {
            Out r = OutMake();
            OutStr(&r, Str8Lit("{\"content\":[{\"type\":\"text\",\"text\":"));
            j_put_str(&r, OutString(&text));
            OutStr(&r, Str8Lit("}],\"isError\":false}"));
            reply(wire, id, OutString(&r));
            ArenaRelease(r.arena);
        }
        ArenaRelease(text.arena);
    } else {
        /* includes server/discover: a client that probes with it falls back to initialize */
        reply_error(wire, id, -32601, "method not found");
    }
}

int main(int argc, char **argv) {
    Settings_Load();
    String8 cmd = argc > 1 ? Str8C(argv[1]) : Str8(0, 0);
    String8 dir = argc > 2 ? Str8C(argv[2]) : Str8(0, 0);
    if (Str8Match(cmd, Str8Lit("hook"))) {
        /* --from NAME: who the agent is; else claude, copilot... as the harness that runs it says, else "agent" */
        String8 from = OS_Env("LOPAN_FROM"), hdir = {0};
        for (int i = 2; i < argc; i++) {
            if (Str8Match(Str8C(argv[i]), Str8Lit("--from")) && i + 1 < argc) from = Str8C(argv[++i]);
            else hdir = Str8C(argv[i]);
        }
        run_hook(hdir, from.size ? from : Str8Lit("agent"));
        return 0;
    }
    if (!Str8Match(cmd, Str8Lit("mcp"))) {
        fprintf(stderr, "lopan-agent mcp [DIR]   the map as MCP tools for an agent (stdin, stdout)\n"
                        "lopan-agent hook [DIR] [--from NAME]   an agent's event (JSON on stdin) to the inbox\n"
                        "(docs/agents.md)\n");
        return Str8Match(cmd, Str8Lit("-h")) || Str8Match(cmd, Str8Lit("--help")) ? 0 : 2;
    }
    if (!dir.size) dir = Str8Lit(".");
    Mcp m = {0};
    m.keep = ArenaAlloc(MB(64));
    m.root = OS_RealPath(m.keep, dir);
    if (!m.root.size) { fprintf(stderr, "lopan-agent: %s does not exist\n", (char*)Str8CStr(m.keep, dir)); return 1; }
    m.from = OS_Env("LOPAN_FROM").size ? OS_Env("LOPAN_FROM") : Str8Lit("agent");
    m.proj = Proj_Open(m.root, Str8(0, 0), Proj_Quiet);
    Proj_KeepRunning(m.proj);

    /* a line in, a line out: stdout carries nothing else */
    Arena *arena = ArenaAlloc(GB(2));
    usize have = 0;
    u8 *buf = (u8*)OS_MemReserve(GB(1));            /* what has come in and is not yet a whole line */
    for (;;) {
        if (have + 65536 > GB(1)) have = 0;            /* a line of a gigabyte is no message */
        isize n = read(0, buf + have, 65536);
        if (n <= 0) break;                             /* the agent closed it: done */
        have += (usize)n;
        usize used = 0;
        for (;;) {
            u8 *nl = (u8*)memchr(buf + used, '\n', have - used);
            if (!nl) break;
            String8 line = Str8Trim(Str8(buf + used, (usize)(nl - (buf + used))));
            used = (usize)(nl - buf) + 1;
            if (!line.size) continue;
            arena->pos = 0;
            Out wire = OutMake();
            handle(&m, arena, line, &wire);
            OS_WriteAll(OS_STDOUT, OutString(&wire));
            ArenaRelease(wire.arena);
        }
        /* what is left of a line waits for the rest */
        if (used) { memmove(buf, buf + used, have - used); have -= used; }
    }
    return 0;
}
