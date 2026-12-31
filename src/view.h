#ifndef VIEW_H
#define VIEW_H

/*
 * The map on screen: camera, what is drawn at each zoom, selection, search,
 * the panels. It draws through gfx.h and is told about input in its own
 * terms, so it does not know which window system or renderer is behind it.
 * What it cannot do itself (open an editor, write a file) it hands back as
 * a command for the application to carry out.
 */

#include "lopan.h"
#include "gfx.h"

typedef struct View View;

enum {
    VKey_None,
    VKey_Escape,
    VKey_Enter,
    VKey_Backspace,
    VKey_Delete,
    VKey_Tab,
    VKey_Up,
    VKey_Down,
    VKey_Left,
    VKey_Right,
    VKey_Home,
    VKey_End,
    VKey_PageUp,
    VKey_PageDown,
    VKey_F2,
    VKey_F5,
    /* letters with Ctrl or Alt held arrive as their lowercase ASCII code */
};
enum {
    VMod_Shift = 1,
    VMod_Ctrl = 2,
    VMod_Alt = 4
};
enum {
    VButton_Left = 1,
    VButton_Middle,
    VButton_Right,
    VButton_Back,
    VButton_Forward
};

#define VIEW_MAPS_MOST 32 /* maps in one window */
typedef u32 MapNo;        /* the number of a map in the window, as that gives it: never twice; 0: none */

typedef enum {
    VCmd_None,
    VCmd_Quit,
    VCmd_Edit,         /* open `path` at `line` in the user's editor */
    VCmd_Export,       /* write the map as a page */
    VCmd_Rescan,       /* look at the disk now */
    VCmd_OpenProject,  /* ask for another directory */
    VCmd_CloseProject, /* back to the start */
    VCmd_Fullscreen,
    VCmd_Op, /* an edit of the project: `text` is one operation (docs/edit.md);
                           with has_pos, what it makes should land at x, y on the map */
    VCmd_Undo,
    VCmd_Redo,
    VCmd_Arrange, /* boxes were moved by hand: lay out again, keeping them (line 1: keeping none, all afresh) */
    VCmd_Copy,    /* put `text` on the clipboard */
    VCmd_Paste,   /* give what is on the clipboard to View_Paste */
    VCmd_Grain,   /* cut the map at the grain in `text`: file, interface, def or block */
    VCmd_Label,   /* run the labeller */
    VCmd_Setting, /* the window's setting named in `path`: line 0, take its next value; line 1, it is now `text` */
    VCmd_Begins, /* a new map begins with `text` for the look named in `path` (MapLook). No map that is open changes by it */
    VCmd_Dark,     /* light and dark change places, for all of the window, until it is closed */
    VCmd_Searched, /* the places gone to from the search changed: `text` is their ids, a line each, newest first; keep it */
    VCmd_Pins,     /* the pins changed: `text` is all of them, `id<tab>note` a line; keep it */
    VCmd_Layer, /* the layer named in `text` was switched on (line 1) or off (line 0): run it, or stop running it */
    VCmd_Group, /* find parts in big directories and long files; or, if there are groups, drop them */
    VCmd_Pause, /* paused (space): it began (line 1; 2: and what the map shows is to stand still, too) or ended (line 0) */
    VCmd_Find, /* ask the source for the words `text`, at most `line` of what matches (View_SetFound) */
    VCmd_Look, /* look for changes now: something is awaited */
    VCmd_Page, /* page `line` (from 1) of the node `path`, of its tab `text` if it has tabs, is to be shown (View_SetPage) */
    VCmd_Write, /* `text` to the agent's session with the mailbox `path`, about the place `key`, by `number`; line 1: not to
                 * be held till the session rests; 2: taken back, if it is still held */
    VCmd_Connect, /* the user wants their Claude Code connected: `lopan-agent setup claude` */
    VCmd_LinkFolder, /* the user says which folder it is: the row `line` of View_SetLinkAsk; or, with 9, that it isn't so any more */
    VCmd_Offer,      /* row `line` of View_SetMenuOffers was clicked, in the menu of that `number` (View_MenuTurn) */
    VCmd_ShowIn,     /* the box `path` is to be shown on the map `number`: what stands for it there */
    VCmd_ShowMap,    /* `map` is to come in front, and goes to what is in `text`: something was clicked that is on it */
    VCmd_KeysToChat, /* what is typed goes to the chat from now on: what `map` was typing into lets go of the keys */
    VCmd_PanelsBack, /* the panels of `map` are to be seen: the chat is on it */
    VCmd_ToastOn,    /* `text` is said at the foot of `map` */
    VCmd_ReaderAnswer, /* the user's answer `line` (ReadMay) to the agent's program `number`, which asked to read `map` */
    VCmd_ChatReads,    /* the sentence beside the chat's line was clicked, which is about `map` */
    VCmd_NoRead, /* the user said No to the session `number` (its id, hashed), or took the leave out: what was written to it
                  * before gives none any more. 0: to all */
    VCmd_Panel, /* the same, and what there is to say about the cell `key` on it is */
} ViewCmdKind;

typedef struct {
    ViewCmdKind kind;
    MapNo
        map; /* the one it is for: the window hands it on at once (View_HandsOn). 0: the one it comes from, in its turn */
    String8 path, text;
    String8 key; /* VCmd_Panel: a cell's key, and which of those with it (PageAsk). VCmd_Page: what is looked for */
    u32 nth;
    b32 shown; /* VCmd_Panel: with what is hidden in it (PageAsk) */
    u64 number;
    u32 line;
    b32 may_read; /* VCmd_Write: the user lets that session read this map (View_ChatMayRead) */
    b32 has_pos;
    f64 x, y;
} ViewCmd;

typedef struct Talk
    Talk; /* the log, the chat and who asks to read: the window has them once, whatever maps are in it */
Talk *Talk_Make(void);
View *View_MakeIn(Talk *talk,
                  MapNo no); /* a map in that window. It knows of no other one: only what those say (View_Tell) */
View *View_Make(void);       /* the only one in a window of its own */
void View_Release(View *v);  /* with its index. What it had together with others stays */
/* What was said, and what is being written, goes with the map it was about. The window decides when: not for the same place opened
 * again, whose source had ended */
void View_TalkClear(View *v);
/* The maps that are seen: `front`, and `beside` to the right of it, or 0. The log and the chat stand on `front`, and so does what an
 * agent asks about one that isn't seen. `works`: the one of them that the user works on; keys go there, and what is written is
 * about it */
void Talk_Show(Talk *talk, MapNo front, MapNo beside, MapNo works);
/* What the log, the chat and an agent's question have to know of this map: does it follow, what is selected, who asks to read it.
 * Said to the talk as values, by the window for each map, before another one is drawn or gets a key */
void View_Tell(View *v);
/* what another map asked of this one, by way of the window: a command with this one's number in it */
void View_Handed(View *v, ViewCmd const *c, f64 now);
b32 View_OnTalk(View *v, f32 x, f32 y); /* is that place on the log or the chat, or on a question? They are of no map */
void View_RoomShared(View *v); /* it has another part of the window from now on: what was selected in sight stays so */
b32 View_Dragged(View *v);     /* a button is held that went down on it: the pointer is its own, wherever that goes */
b32 View_IsRead(View *v);      /* does an agent read this map, by the user's yes? */
/* Is something being written that is lost if this map is closed? `last`: with it the chat goes, too */
b32 View_Writes(View *v, b32 last);
/* whom the chat's line writes to; empty: nobody. `elsewhere`: not to be reached from the map in front, but from another one */
String8 View_ChatTo(View *v);
void View_SetElsewhere(View *v, b32 elsewhere);
/* a new index for the same or another project; the view keeps it (and
 * releases the one before). Boxes must be laid out. */
void View_SetIndex(View *v, Project *p, Index *ix, f64 now);
void View_Clear(View *v); /* no project: the index goes; draw nothing of it until the next */
Index *View_Index(View *v);
u64 View_IndexTurn(View *v); /* another with every index it is given: what points into one goes with it */
/* the boxes of the index it has were laid out again: move to them */
void View_Relaid(View *v, f64 now);
/* select without moving the camera; false if there is no such node */
b32 View_Select(View *v, String8 id);
/* What the window has, the same for each of its maps */
typedef struct {
    b32 dark;
    f32 ui;        /* size of interface text; 1 = 96 dpi */
    b32 left_pans; /* a left drag always pans (the default), else (`left select`) on code it picks text */
} ViewWindow;
void View_SetWindow(View *v, ViewWindow const *window);
/* How the user has set one map: nobody but they, on that map, changes it. A new map begins as they left the last thing they set on
 * any: each is said to the app by its key and its value in words (VCmd_Begins), and comes back so (Look_Put) */
typedef struct {
    b32 tilted;        /* `view`: 3D is asked for */
    u32 mini_size;     /* `minimap`: 0 small, 1 big, 2 put away */
    b32 panels_hidden; /* `panels`: every one put away, the map alone (the button in the corner, \\) */
    b32 panel_folded;  /* `panel`: the lines and layers are under their title */
    b32 info_folded;   /* `info`: what the selection depends on and what uses it is one line of counts */
    b32 stats_folded;  /* `stats`: what a source counts is under its title: so it starts, as the card is often tall */
    b32 follow;        /* `follow`: go to each change as it arrives */
    f32 split;         /* `split`: the log's share of the left side, 0.15 to 0.85 */
} MapLook;
MapLook Look_Fresh(void); /* as it is where nothing was ever set */
#define LOOK_KEYS 8
extern char const *const look_keys[LOOK_KEYS];
b32 Look_Has(String8 key);
void Look_Put(MapLook *look, String8 key, String8 value);
String8 Look_Said(MapLook const *look, String8 key, Arena *arena); /* empty: as it is by itself */
void View_SetLook(View *v, MapLook const *look);
/* one of these, set by the user on that map: `value`, or the next there is if `typed` isn't so. It is what a new one begins with, too */
void View_ChangeLook(View *v, String8 key, b32 typed, String8 value);
/* the index got what a layer says (or not): look at its layers again.
 * `on`, if not empty, is a layer to switch on now that it has run. */
void View_LayersChanged(View *v, String8 on);
/* what layer `name` says of the selection; empty if nothing */
String8 View_LayerValue(View *v, String8 name);
void View_ToggleLayer(View *v, String8 name);
b32 View_MenuPick(View *v, String8 label);
/* as a click on the row of the open menu that starts so */ /* as a click on its row */
/* What can be set, for the panel the , key opens: a name, what it is now,
 * a word on what it does. `text`: its value is typed (else a click takes
 * the next of a few). The view copies them. */
typedef struct {
    String8 key, value, hint;
    b32 text;
} ViewSetting;
void View_Settings(View *v, ViewSetting *rows, u32 count);
void View_SetFollow(View *v, b32 follow);
b32 View_Following(View *v);
/* paused (space): the map is to stay as it is, so it can be read: no
 * changes, no messages, no following, until space again */
b32 View_Paused(View *v);
/* whether space makes what the map shows stand still, too: a program that is held. Ask: the user is told first what that may
 * do, once for each map opened */
typedef enum {
    Halt_No,
    Halt_Yes,
    Halt_Ask
} HaltMay;
void View_SetHalts(View *v, HaltMay may);
/* How that stands, as the source says: `halted`, or why it isn't. Halted by itself (why, and at which place), the window pauses,
 * too, and goes there. leaving: it was let go, and hasn't said yet that it goes on */
b32 View_SetHalted(View *v, String8 said, String8 why, String8 place, b32 leaving);
/* what the view holds of its index (view_kept.c), for a script: listed, and one of it set */
/* A place a source found that is not on the map yet, asked for by its id:
 * told to the source as what is selected (View_AskedFor: empty when none)
 * until an index has it, when it is selected and gone to; or given up */
void View_AskFor(View *v, String8 id);
String8 View_AskedFor(View *v);
void View_AskedDrop(View *v);
String8 View_Held(View *v, Arena *arena);
b32 View_HeldSet(View *v, String8 name, String8 what);
void View_SetFeedFolded(View *v, b32 folded);
void View_SetTouch(View *v, b32 touch);       /* the input is a finger: taps may wander further */
void View_SetLines(View *v, LongLines lines); /* long lines cut, wrapped or whole: as the layout was made with */
void View_Fling(View *v, f32 vx, f32 vy);     /* the map was flicked: it glides on (pixels a second) */
/* the editor's window as the reader drew it: "980x560"; its panel's part of it in hundredths, beside the page and
 * beneath it: "40 35"; "closed" if they put it away. Empty: as it comes */
void View_SetEditorLayout(View *v, String8 place, String8 size, String8 split, String8 panel);
/* the places gone to from the search in earlier runs (ids, a line each, newest first): offered when the box is empty */
void View_SetSearched(View *v, String8 ids);
/* the pins kept from earlier runs (`id<tab>note` a line) */
void View_SetPins(View *v, String8 pins);
/* those it has, the same way: fewer than it was given, if they were more than it holds */
String8 View_Pins(View *v, Arena *arena);
u32 View_PinCount(View *v);
String8 View_State(View *v, Arena *arena); /* what a test checks: `key value` lines (the script's state) */
/* for a test that presses each button there is: the k-th of those in sight, what kind it is (Hot_*), and which of its kind. False: there
 * are no more */
b32 View_Button(View *v, u32 k, u32 *kind, u32 *nth, f32 *x, f32 *y);
/* from the inbox: a message (say, prompt) for the timeline of follow mode */
/* session: which of the sender's it is of, by its id; empty: not known */
/* answers: the number of the user's message this is the answer to; 0: none */
void View_Message(View *v, String8 kind, String8 from, String8 session, u64 answers, String8 place, String8 text,
                  f64 now);
/* the agents' sessions that run, as they are to stand in the list, those that can't be written to (why_not) too, and how many
 * more there are (Sessions_List); the time, seconds since 1970; and the least number the
 * next message may have, which no other window gives (its last CHAT_WINDOW_DIGITS are this window's own) */
#define CHAT_WINDOW_DIGITS 100000
b32 View_SetSessions(View *v, AgentSession const *all, u32 count, u32 left_out, u64 unix_now, u64 number);
/* The messages from this map that no session has been given yet, on one machine: all whose mailbox begins with `machine` (empty:
 * this computer). Those this window doesn't know are from another one, or from before it was opened: they stand in the log, too,
 * and can be taken back. True: a frame is due */
b32 View_SetWaiting(View *v, String8 machine, WayWait const *waits, u32 count, f64 now);
/* in a session's number: from here on it says on which machine that is, and isn't shown. (Numbers are the same to the view if all of
 * it is) */
#define VIEW_SESSION_ON "@"
/* what another program says of itself, to be shown: on one line, with nothing in it that turns or hides what stands beside it */
String8 View_Said(Arena *arena, String8 s);
/* What calls this lopan's lopan-agent in a terminal, for the commands that are shown and copied: the word alone, unless there it
 * is none, or one of an older lopan, which would do another thing; then its path */
void View_SetAgentWord(View *v, String8 word);
/* What there is of agents, for the card that helps to begin with one (view_start.c). Looked up about once a second while
 * View_StartAsks says that it could be shown, and not else. True: a frame is due */
typedef struct {
    ClaudeThere claude;
    AgentThere runs;
    b32 copilot;                   /* Copilot CLI is there */
    b32 folder;                    /* the map is of a folder on this machine */
    b32 history;                   /* ... of code, with git */
    String8 state_dir, claude_dir; /* on another machine: where lopan keeps its own there, and Claude its settings */
} AgentHere;
b32 View_StartAsks(View *v);
b32 View_SetAgentHere(View *v, AgentHere here, f64 now);
void View_SetStartAway(View *v, b32 away); /* the setting agent-card is away: only i brings it */
/* Claude has a server called lopan that isn't ours, and keeps it: said where it is said what was changed */
void View_SetOtherServer(View *v, b32 other);
void View_Connected(View *v, String8 why_not, b32 by_hand, f64 now); /* VCmd_Connect is done; or why not */
void View_NotWritten(View *v, u64 number); /* VCmd_Write: the session has ended, or the disk is full */
/* the machine whose agents that is about, and how it is with the line to its lopan-agent */
typedef struct {
    String8 name; /* what it calls itself; empty: this computer */
    String8 host; /* what the settings call it (remote.NAME) */
    WayState state;
    b32 never;   /* there never was one */
    String8 why; /* what the way there said last, if it said why */
} ViewMachine;
b32 View_SetMachine(View *v, ViewMachine const *at); /* true: a frame is due */
b32 View_ChatChooses(View *v);                       /* the list of the sessions is open */
b32 View_ChatWaits(View *v); /* something is on its way to a session: look at the sessions often */
/* An agent's program wants to read this map (view_reader.c); `word`: which one, a number nobody else has. `session`:
 * its number, `title` what it is called (may be empty), `machine` where it runs (empty: here). The line that asks the user is shown once. False: no room for another. What it may, only the user
 * changes: by a click, or by a message to it under the sentence that says so (View_ChatMayRead) */
typedef enum {
    Read_Asked,
    Read_Yes,
    Read_No
} ReadMay;
b32 View_ReaderAsks(View *v, u64 word, String8 name, String8 session, String8 title, String8 machine, String8 why);
ReadMay View_ReaderMay(View *v, u64 word); /* one that hasn't asked: Read_Asked */
void View_ReaderGone(View *v, u64 word);   /* its program has ended */
/* That one has shown that it is the session a message was written to which lets it read (VCmd_Write, may_read). False: the
 * user has said No to it, or took the leave back since */
b32 View_ReaderGiven(View *v, u64 word);
/* agents can ask this window for its map (a map of something else than code here): what is written to a session can let it */
void View_SetAsked(View *v, b32 can);
/* what a message to the session that is written to now does, as the line says it */
typedef enum {
    ChatRead_Nothing, /* there is nothing to say: a map here, or that session reads it already */
    ChatRead_May,     /* it may then read this map; a click takes that out */
    ChatRead_MayNot /* the user took it out, which a click puts back; or said No: then it brings the question up again */
} ChatRead;
ChatRead View_ChatMayRead(View *v);
void View_ReadersGone(View *v); /* another map, or another connection to its source */
/* what the user opened, in their words, and the program that shows it (empty: lopan itself): the line names the map so */
void View_SetPlace(View *v, String8 place, String8 program);
String8 View_Place(View *v);
/* someone asks to show a place (a node id, path:line, path); false if there is no such place */
b32 View_Show(View *v, String8 place, String8 from, String8 session, f64 now);
/* what can be done with the map (Proj_Can); the rest isn't offered. Before this is said, all of it */
void View_SetCan(View *v, u32 can);
/* the next index is the same project cut another way: its boxes are others, and nothing changed */
/* same_cut: at the same detail level, too: then the reader stays where they are on it */
void View_SamePlace(
    View *v,
    b32 same_cut); /* the next index is of another Project, but of the same place: the way back ([) goes on over it */
/* [ leads to a place of another grain, and the map is cut so for it: the id of its box; empty: it isn't for that */
String8 View_CutFor(View *v);
/* the map is cut at another grain (after View_SetGrain): to where [ leads, or else to `chosen`, if that is on it. False: nothing is selected */
b32 View_GrainCame(View *v, String8 chosen);
void View_CutAnew(View *v);
void View_SetGrain(View *v, String8 grain); /* the grain the map is cut at now, for the picker */
Color View_Background(View *v);
void View_Draw(View *v, Gfx *g, f64 now);
u32 View_Cursor(View *v);    /* 0 arrow, 1 a click does something here, 2 carrying a box, 3 text,
                             * 4 an edge moved left and right, 5 up and down, 6 and 7 a corner (\ and /) */
b32 View_Animating(View *v); /* draw again soon */
b32 View_Glides(View *v);    /* the log does, where the wheel sent it */
/* seconds until the picture changes with nothing happening (a caret blinks); below zero: never */
f64 View_NextChange(View *v, f64 now);
void View_Toast(View *v, String8 text, f64 now);
void View_ToastNews(View *v, String8 text, f64 now); /* of what happened by itself: gives way to an answer */
void View_ToastBad(View *v, String8 text, f64 now);  /* something was refused: in red */
void View_Refused(View *v, String8 op, String8 why); /* an edit was, and why */

void View_MouseMove(View *v, f32 x, f32 y);
void View_MouseDown(View *v, u32 button, f32 x, f32 y, u32 clicks, u32 mods);
void View_MouseUp(View *v, u32 button, f32 x, f32 y);
void View_Wheel(View *v, f32 x, f32 y, f32 dy, u32 mods, f64 when); /* when it was turned, by the clock of the frames */
/* fingers on a pad moved it by so many pixels: where it scrolls one to one (the log); else false, and it is a wheel */
/* What turned the wheel, fingers on a touchpad or a wheel? SDL doesn't say: it tells what fingers move in tenths of a point,
 * and a wheel in notches, or in eighths of one. So a step like 0.3 is of fingers; one of 5 or 10 points could be of either,
 * and is what the steps around it are. `when`: in seconds */
typedef struct {
    b32 pad;
    u32 device;
    u32 unsure; /* steps in a row that could be a wheel's */
    f64 when;
} WheelKind;
b32 View_WheelIsPad(WheelKind *k, u32 device, f32 dx, f32 dy, f64 when);
b32 View_WheelFinger(View *v, f32 x, f32 y, f32 px);
void View_WheelAcross(View *v, f32 x, f32 y, f32 dx); /* sideways: only the editor's texts go that way */
void View_ZoomBy(View *v, f32 x, f32 y, f64 factor);  /* at once, the point (x, y) staying put: a pinch */
void View_PanBy(View *v, f32 dx, f32 dy);
void View_MouseCancel(View *v); /* the button is no longer down, and it was no click (a second finger came) */
/* a Mac's keys in a box that is typed into, as the others' (cmd: it is held) */
void View_MacKey(u32 *key, u32 *mods, b32 cmd);
/* where the cursor of the box typed into was drawn, for an input method; false: nothing is typed into */
b32 View_CaretAt(View *v, f32 *x, f32 *y, f32 *w, f32 *h, f32 *cursor);
void View_Key(View *v, u32 key, u32 mods);
void View_Text(View *v, String8 utf8);
void View_Paste(View *v,
                String8 s); /* into the box being typed into, as if typed: its first line. No box: a search is opened */
void View_FindTick(View *v, f64 now); /* between frames: a search may be due to ask the source, or to stop waiting */
/* what is wrong with the source, over the map for as long as it is so; empty: nothing */
void View_SetTrouble(View *v, String8 text);
/* what the source has that matches `words` (VCmd_Find) */
void View_SetFound(View *v, String8 words, FindAnswer const *answer);
/* what the source is told is selected: the selection, or what a search found there and is still to come */
String8 View_Sought(View *v);
b32 View_Looked(View *v, f64 now); /* a look was answered (its index, if any, is set): has it come? */
String8 View_Typed(View *v);       /* what is in the box being typed into; empty if none is open */
/* the next thing the application should do; VCmd_None when there is none */
ViewCmd View_NextCommand(View *v);
/* The next of those that are for a map by its number, whatever stands before it: what the user clicked there holds from the click
 * on, however long this map's program takes. False: there is none */
b32 View_HandsOn(View *v, ViewCmd *c);
b32 View_TakeCommand(
    View *v, ViewCmdKind kind); /* those of a kind that wait are taken out, whatever is before them; was there any? */
ViewCmdKind View_PeekCommand(View *v); /* the kind of the next one, left where it is */
void View_SetBusy(View *v, b32 busy);  /* the project is being worked on elsewhere: read nothing new from it */

/* for scripts and tests: act as if the user had asked for it */
b32 View_Goto(View *v, String8 id); /* select and fit, no animation */
void View_Fit(View *v);             /* the whole map */
void View_Search(View *v, String8 query);
void View_Zoom(View *v, f64 factor);
String8 View_Selection(View *v); /* id; empty if none */
/* the part of the map in sight (map units; tilted, what the tilt brings in
 * too) and the scale (pixels per map unit) */
void View_Viewport(View *v, f64 *x0, f64 *y0, f64 *x1, f64 *y1, f64 *scale, f64 *open_px);
/* a source's stats panel, from its stat lines (docs/remote.md), under
 * `title`; they replace the rows there were. A bare `stat` puts it away */
void View_SetStats(View *v, String8 title, String8 lines);
/* what the editor asked for (VCmd_Page, VCmd_Panel), its text and colours */
void View_SetPage(View *v, PageAsk const *of, PageAnswer const *page);
void View_NoPage(View *v, PageAsk const *of); /* or: it did not come */
void View_PanelTick(View *v, f64 now);        /* between frames: the panel may be due to be asked for */
/* for scripts: the editor opened for the selection (unfold), or moved: a
 * page number, next, prev, close, or `tab NAME` */
void View_Unfold(View *v);
b32 View_TakeLink(View *v, String8 id); /* the selection's link to that place, taken: a step of the trail */
/* an edit was made (or undone): the page shown, if any, is asked for again, as it is now */
void View_PageAgain(View *v);
/* an operation was done (or undone), and what undoes it: on a page, a value written has another edit id now,
 * which is the one its undo names */
void View_Wrote(View *v, String8 op, String8 undo);
void View_ReadChanged(View *v); /* the same, when the source says that what is being read changed */
void View_PageGo(View *v, String8 how);
/* what a kind of change (new, removed, written, busy, grew, shrank) means
 * here, as the source says: the tooltip of its row in the legend */
void View_SetKindMeaning(View *v, String8 kind, String8 text);
/* the files the map would have drawn but whose text is not here yet (a
 * project elsewhere): their ids, in `arena`; the list starts again empty */
u32 View_TakeWanted(View *v, Arena *arena, String8 **ids);
/* a source's own grains, as words, for the picker; empty: lopan's */
void View_SetGrains(View *v, String8 words);
/* those it can't show this time, a line each: the name, a space, what would make it possible */
void View_SetGrainsMissing(View *v, String8 lines);
String8 View_GrainsMissing(View *v, Arena *arena); /* those the picker has, as they came */
/* what was selected before the grain changed, by its id: where it is now is lit until something is selected (view_lit.c) */
/* what another map lights on this one (view_linked.c) */
typedef struct {
    String8 id;
    f32 share;
    b32 through; /* only by way of something nearer */
} ViewLinked;
/* Lit in place of what was; the map moves only if none of it is in sight, or `go`. note: a line at its foot */
void View_SetLinked(View *v, ViewLinked const *hits, u32 count, String8 note, b32 go);
String8 View_Linked(View *v, Arena *arena); /* for a script */
/* rows under that note, of which one is picked (VCmd_LinkFolder): which folder of the program is this map's? Up to two; none: 0 */
#define LINK_ASKS   2
#define LINK_FORGET 9
void View_SetLinkAsk(View *v, String8 const *rows, u32 count);
void View_SetLinkChosen(View *v, b32 chosen); /* a folder was picked: the map's menu can take that back */
typedef struct {
    MapNo no;
    String8 name;
} ViewOther;
/* What programs offer to do at the box whose menu is open (app_links.c): rows in it, each with the program's name */
#define VIEW_OFFERS 8
typedef struct {
    String8 text, program;
} ViewOffer;
u64 View_MenuTurn(View *v, u32 *node); /* the box's menu that is open, another number each time; 0: none is */
void View_SetMenuOffers(View *v, ViewOffer const *offers, u32 count);
/* the other maps that may have what this one shows: a row for each in a box's menu (VCmd_ShowIn) */
void View_SetOtherMaps(View *v, ViewOther const *all, u32 count);
void View_SetChosen(View *v, String8 id);
String8 View_Chosen(View *v);            /* empty: none, or let go */
String8 View_Lit(View *v, Arena *arena); /* the nodes lit, a line each: SHARE ID */
b32 View_Pick(View *v, String8 id);      /* as Shift+click on it: one more picked */
u32 View_Related(View *v, b32 used_by);  /* how many places the selection is tied to, one way */
u32 View_WayCount(View *v);              /* places on the way being shown (w); 0 if none */
String8 View_WayAt(View *v, u32 i);

#endif /* VIEW_H */
