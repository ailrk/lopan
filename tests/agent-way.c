/* agent-way.c: the window's end of the line to lopan-agent (src/lopan_agents.c) driven by words on stdin, a line each, for tests:
 *
 *   agent-way HOST [desk]     HOST: as in the settings (remote.HOST); `-`: this computer
 *   write SESSION NUMBER TEXT | drop SESSION NUMBER | here | setup | again | older | map KEY | wait MS | until STATE | quit
 *
 * until: the line is in that state, or 20 s are over (a slow machine takes its time to start a program).
 * It prints what is new, a line each, with the ms since the start left out: a test looks for what must be there. */
#include "../src/lopan.h"
#include <stdio.h>
#include <string.h>

static char const *states[] = { "off", "starting", "on", "gone", "none", "older", "newer", "login" };

static void print_news(AgentWay *w, AgentNews *n) {
    for (; n; n = n->next)
        switch (n->kind) {
        case News_On:
            printf("on %.*s %.*s %.*s\n", Str8Expand(Way_Version(w)), Str8Expand(Way_Machine(w)),
                   Str8Expand(Way_Id(w)));
            break;
        case News_Off:
            printf("off %s\n", states[Way_State(w)]);
            break;
        case News_Cut:
            puts("cut");
            break;
        case News_Msg:
            printf("msg %.*s from %.*s session %.*s number %llu: %.*s\n", Str8Expand(n->msg.kind),
                   Str8Expand(n->msg.from), Str8Expand(n->msg.session), (unsigned long long)n->msg.number,
                   Str8Expand(n->msg.text));
            break;
        case News_Sessions:
            printf("sessions %u and %u:", n->count, n->left_out);
            for (u32 i = 0; i < n->count; i++)
                printf(" %.*s=%.*s", Str8Expand(n->sessions[i].id), Str8Expand(n->sessions[i].state));
            puts("");
            break;
        case News_Waiting:
            printf("waiting %u:", n->count);
            for (u32 i = 0; i < n->count; i++)
                printf(" %llu", (unsigned long long)n->waits[i].number);
            puts("");
            break;
        case News_Refused:
            printf("refused %llu %.*s\n", (unsigned long long)n->msg.number, Str8Expand(n->text));
            break;
        case News_Setup:
            printf("setup %.*s %d\n", Str8Expand(n->text), n->exit);
            break;
        case News_Here:
            printf("here %.*s %.*s%s\n", Str8Expand(n->here.setup), Str8Expand(n->here.runs),
                   n->here.copilot ? " copilot" : "");
            break;
        case News_Gone:
            printf("gone %.*s\n", Str8Expand(n->text));
            break;
        case News_Ask:
            printf("ask %.*s\n", Str8Expand(n->question));
            Way_Answer(w, n->question, "asked", (AskPart){ 0 }, Str8(0, 0));
            break;
        }
    fflush(stdout);
}

/* state: ends as soon as the line is in it; 0: goes on for all of ms */
static void steps(AgentWay *w, Arena *arena, u64 ms, String8 state) {
    u64 until = OS_NowMs() + ms, worst = 0;
    do {
        ArenaClear(arena);
        u64 t0 = OS_NowMs();
        AgentNews *n = Way_Step(w, arena);
        worst = Max(worst, OS_NowMs() - t0);
        print_news(w, n);
        OS_SleepMs(5);
    } while (OS_NowMs() < until && !(state.size && Str8Match(state, Str8C(states[Way_State(w)]))));
    if (worst > 400) /* (whoever waits for an answer waits longer: WAY_ANSWER_MS, WAY_NEWS_MS) */
        printf("held up for %llu ms\n", (unsigned long long)worst);
}

int main(int argc, char **argv) {
    Settings_Load();
    Arena *arena = ArenaAlloc(MB(64));
    AgentWay *w = Way_Make(argc > 1 && strcmp(argv[1], "-") ? Str8C(argv[1]) : Str8(0, 0));
    WayMap map = { .key = Str8Lit("/tmp/p"), .folders = Str8Lit("/tmp/p"), .files = argc < 3 };
    if (argc > 2)
        map.desk = Str8Lit("new");
    Way_Open(w, &map);
    char line[4096];
    while (fgets(line, sizeof(line), stdin)) {
        String8 rest = Str8Trim(Str8C(line)), word = Str8Eat(&rest, ' ');
        if (Str8Match(word, Str8Lit("wait")))
            steps(w, arena, Str8ToU64(rest, 10), Str8(0, 0));
        else if (Str8Match(word, Str8Lit("until")))
            steps(w, arena, 20000, rest);
        else if (Str8Match(word, Str8Lit("write"))) {
            String8 session = Str8Eat(&rest, ' ');
            u64 number = Str8ToU64(Str8Eat(&rest, ' '), 10);
            Way_Write(w, session, number, "write", Str8(0, 0), rest, Str8(0, 0));
        } else if (Str8Match(word, Str8Lit("drop"))) {
            String8 session = Str8Eat(&rest, ' ');
            Way_Write(w, session, Str8ToU64(rest, 10), "drop", Str8(0, 0), Str8(0, 0), Str8(0, 0));
        } else if (Str8Match(word, Str8Lit("here")))
            Way_AskHere(w);
        else if (Str8Match(word, Str8Lit("setup")))
            Way_Setup(w, Str8Lit("claude"), b_true);
        else if (Str8Match(word, Str8Lit("again")))
            Way_Again(w);
        else if (Str8Match(word, Str8Lit("older")))
            Way_Older_Too(w, b_true);
        else if (Str8Match(word, Str8Lit("map"))) {
            map.key = rest;
            Way_Open(w, &map);
        }
    }
    printf("state %s\n", states[Way_State(w)]);
    Way_Close(w, b_true);
    return 0;
}
