# lopan and coding agents

A coding agent (Claude Code, GitHub Copilot, or anything else) can work
with lopan in two ways:

- **It queries the map.** Where something is defined, what calls what,
  what a file contains: questions it would otherwise answer by reading
  files one by one.
- **It keeps you informed.** What it is doing and why shows up in lopan's
  timeline in follow mode (`f`), next to the file changes as they happen,
  with each place a click away. When you ask it to show you something,
  your map goes there.

Both go through two general-purpose pieces: the inbox ([inbox.md](inbox.md);
any program can write to it with `lopan tell`) and `lopan-agent`, a program
that lies beside `lopan`. The window starts it to hear of agents at all, so keep
the two together.

## What works with which agent

| | how | Claude Code | GitHub Copilot | others |
|---|---|---|---|---|
| file changes in the timeline | lopan watches the files | yes | yes | yes |
| reading other maps you have open, once you allow it | MCP | yes | not tried | not tried |
| querying the map; `say`, `show` | MCP (`lopan-agent mcp`) | yes | yes (VS Code, CLI) | any with MCP |
| the same without MCP | `lopan tell` from a shell | yes | yes | any that runs commands |
| your prompts in the timeline | hooks (`lopan-agent hook`) | yes | yes (CLI) | where it has hooks |
| every reply in the timeline | hooks | yes | no: its stop event has no text, so it narrates with `say` | where hooks include it |
| what it reads, searches and runs, as one quiet line | hooks (after each tool) | yes | yes (CLI) | where hooks include it |
| what you write in lopan's window reaches the session | Claude Code: a hook that waits. Copilot: an extension | yes, from Claude Code 2.1.287 on | written, not tried (CLI) | with `lopan-agent mailbox` |
| asked to narrate with `say` and point with `show` | hooks (a line of context with each prompt, while lopan has the project open) | yes | no | |

## Setup

For the agents, `lopan-agent` has to be on your `PATH` as well (`just build` puts it in `dist/`,
`nix build` in `result/bin/`). After an update, run `setup` again to get
hooks added since.

**Without a terminal:** where Claude Code runs in the project's folder and
isn't connected yet, `f` (or `i`) shows a card that offers it. The click runs
`lopan-agent setup claude` for you; the card says before it what that changes,
and afterwards how to undo it. It never comes without `f` or `i`, and its ×
puts it away for good (`i` still brings it). That one runs, lopan can see on
Linux only; elsewhere the card waits for `i`.

**Recommended: set it up once for all projects, with no files in any of
them.**

    lopan-agent setup claude      # or: setup copilot
    lopan-agent status            # show what is set up
    lopan-agent remove claude     # undo it

`setup` only touches your own configuration:

| | Claude Code | GitHub Copilot CLI |
|---|---|---|
| the MCP server | `claude mcp add --scope user` (Claude's own command) | `~/.copilot/mcp-config.json` |
| the hooks | `~/.claude/settings.json` | `~/.copilot/hooks/lopan.json` |
| the way in for what you write in the window | (the MCP server) | `~/.copilot/extensions/lopan/extension.mjs` |

It adds its entries alongside yours and leaves everything else alone,
keeping a copy of the original file next to it (`.before-lopan`).
`--dry-run` shows what it would change. `remove` takes out only what
`setup` added. A server of your own that is called `lopan` stays as it is,
too: `setup claude` does the rest, says so and ends with 4. Where it finds no
`claude`, it changes nothing and ends with 3.

Nothing is written to any project, and nothing happens in a project lopan
doesn't have open: the hooks pass nothing on, and `say` and `show` tell the
agent nobody is watching. All they keep is which session is open and whether
it works, so that lopan knows if you open it later ([below](#several-sessions-at-once)). Messages are stored in your
state directory ([inbox.md](inbox.md)), never in the project.

You don't need an `AGENTS.md` either. Just ask the agent to use lopan when
you want it to ("show me what calls Pack_Stats on the map"); the tools
describe themselves.

**For teams that want it in the repository.** Commit `agents/mcp.json` as
`.mcp.json` at the project root (both Claude Code and Copilot read it).
Everyone then needs `lopan-agent` on their `PATH`. Hooks are better kept
personal, through `setup`. `agents/AGENTS.md` is a paragraph you can add
to the project's `AGENTS.md` if you want agents to narrate their work
without being asked.

## Writing to a session from the map

Under the search box, the log of follow mode has a line to write in. Press
`i`, choose one of the agents' sessions, and write:

- **Enter** sends, **Shift+Enter** starts a new line, **Esc** leaves the
  line and keeps the words. The arrows, **Home**, **End**, **Ctrl** with them
  for words, **Shift** to select, **Ctrl+Z** and the mouse work as in any
  text box.
- What you have selected goes along ("about `pack.c`"); the × leaves it out.
- While you write to a session, only that one talks in the log. The others
  are a number at its top, in red when one waits for your yes. Click it, or
  the name, to choose another. Once you have chosen, lopan never changes it.
- The answer stands under your message. What Claude says at the end of its
  turn is behind `more`. A name in an answer that is one place on the map
  is a link to it.
- The wheel scrolls the log, and so do **Page Up** and **Page Down** while
  you write. What comes in meanwhile doesn't move what you read: its number
  stands at the lower edge, and a click on it goes to the newest.

**Which sessions there are.** The list has every session that runs with
`lopan-agent`, whatever folder it works in, so you can write from any map: of
code, a running program, a cluster, a database. First come those that work in
the folder the map is of (or one that its program names,
[remote.md](remote.md)), then the one you last wrote to from this map, then
the newest. If only one works in the folder of the map, it is the one you
write to, without being chosen: with `i`, or once you follow changes with `f`.
That lets it read nothing by itself. Those that can't be written to are pale,
and say why. On Linux those that were started with an older lopan stand there
too, with their folder: start them again. (On macOS and Windows lopan can't
see them.)

**What you ask from a map is answered there**, also if the session works in
another folder: the prompt, what it says, and the end of its turn. What it reads
and runs meanwhile stands where the code is open. The next thing you type in
its terminal ends that. With a message from a map of something else than code
here, the agent is told the map's name, to ask it with its tools if you let it
([below](#letting-an-agent-read-a-map-of-something-else)). Two windows
can write to one session: it gets one message at a time, and each window its
own answers. What you write stays in that session's own record of the
conversation, wherever it works.

**Claude Code** needs `lopan-agent setup claude`, once, and nothing when you
start it. A hook of lopan's waits beside each session until you write to it;
then it ends, and Claude Code wakes with your message. What you have half
typed in the terminal stays. The terminal shows `Stop hook feedback` and then
the answer, not what you asked.

- Sessions that are open while you run `setup` get the hook within some
  seconds, as Claude Code reads its settings again when they change. If one
  doesn't come up in the list, start it again. One that had no `lopan-agent`
  before can answer you, but has no tools for the map until you do.
- This needs Claude Code 2.1.287 or later. With an older one `setup` leaves
  it out, and says so: update Claude Code and run `setup` again.
- `setup` writes `lopan-agent` if the one on your `PATH` can wait, and else the
  whole path of the one you run. When that is gone later, or an older one
  stands in its place, `lopan-agent status` says so: run `setup` again.
- One small process waits for each session, and ends with it. After eleven
  days without a word it ends too, until the next turn.
- If you start Claude Code with
  `--dangerously-load-development-channels server:lopan`, messages go that way
  (it asks you to confirm that each time), and the hook keeps out.
- If a message begins no turn, lopan says after ten seconds that there is no
  sign of the session having it, and keeps it: a click brings its words back.

**A message waits until the session has finished.** In our trials Claude
almost never followed an instruction that reached it in the middle of other
work. So your messages wait beside the session, in their order, and it gets
them one at a time when it rests. Until then you can take one back with the ×,
or click it to have its words in the line again. A message counts as sent when the session
shows that it has it. What still waits when you close lopan's window is handed
on all the same. Open the map again, and it shows what waits, and you can take
it back. A leave to read the map ends with the window, though: the session is
then told that the map is closed. When a session ends, what waited for it ends
there, too, but an open window keeps the words.
One message holds 32 KB; if a paste doesn't fit, lopan says so and adds
nothing of it.

The dot beside a session's name is green when it rests, and blinks while it
works. It has another colour when the session waits for your yes, and is a
ring when lopan doesn't know.

- Stopping Claude Code with Esc runs no hook, so the session still looks
  busy. After five minutes lopan offers `send anyway`.
- A session you have just opened counts as resting until its hooks tell
  otherwise. Without the hooks (in `~/.claude/settings.json`) lopan doesn't
  know what a session does. It then says so, and sends only when you click
  `send anyway`.
- `lopan` and `lopan-agent` have to be of the same kind of mailbox: after
  an update, start the session again.
- On Windows this hasn't been tried with Claude Code itself.

**On a project on another machine**, the list has the sessions there as well
as those on this computer, with the machine's name on them. You write to one
as to one here. lopan starts the `lopan-agent` there for it, by the same way
as `lopan` ([remote.md](remote.md#agents-on-the-other-machine)), and ends it with the window.
So lopan's whole folder has to be there, too, and each machine's Claude Code needs
`lopan-agent setup claude` once.

- The agents there don't depend on it. If the connection goes, they work on,
  and what you wrote to them waits there. lopan tries again by itself, sends
  what hadn't arrived, once, and shows what was said meanwhile.
- `i` shows what is missing if there is no `lopan-agent` there, it is too old,
  or ssh would ask for a password a second time.
- The card that connects Claude Code does it on that machine then, and
  says so. It names the folders it writes to there: a command over ssh may
  lack what your terminal there sets, such as `CLAUDE_CONFIG_DIR`.
- An agent there has the project's files, and needs no leave to read them. One on this
  computer does ([below](#letting-an-agent-read-a-map-of-something-else)).

**GitHub Copilot CLI: written by its documentation, not tried yet.** Nobody
has run this with Copilot itself, only with a program in its place. `setup
copilot` adds an extension of your own, which Copilot CLI starts with each
session (as of 1.0.108); it hands your messages on as prompts, and tells lopan
whether the session works, rests or waits for your yes. A message costs you
what one typed there does. If the extension doesn't run, the session stands
pale in the list, and nothing else changes. After `/clear` it is another
session: choose it again.

**Another agent** can be written to if a program can hand it a prompt. Such a
program starts `lopan-agent mailbox --from NAME --session ID --pid AGENT DIR`,
gets each message as a line of JSON when the session rests, and tells it, a
line each, what the session does. `agents/lopan_agent.c` has the lines
(`mail_event`), and Copilot's extension is an example.

**Who else can write there.** Whoever can write files as you can also write
to your session this way, as they could in any case. No other user of the
machine can. The messages lie in `~/.local/state/lopan/sessions/` on the
session's machine, readable by you alone, until the session ends. Nothing that comes in through the
[inbox](inbox.md) or `lopan tell` is passed on to a session.

## Letting an agent move your map

`show` (or `lopan tell --focus`) asks the map to jump to a place. Given
several, the map goes to where all of them are in view and outlines them;
`Esc`, or selecting something, ends that. The timeline has one line for
them, and a click on it lights them up again. The
`agents` setting (in the `,` panel) controls this:

- `move` (default): the map jumps there;
- `follow`: only while you're in follow mode;
- `show`: never; the timeline shows what it wanted to point at, a click away.

What goes along with a message you are writing doesn't change with it: that
is settled with your first letter, until you select something else yourself.

## What stands as `you`

Claude Code also sends itself prompts: when a job in the background has
ended, or another session writes to it. In the timeline those are
`claude`'s. For now that is a guess, by how the text begins: Claude Code
2.1.331 doesn't tell its hooks who wrote a prompt. As soon as it does, that
alone decides. Until then a prompt of yours that begins with the same words
is shown as `claude`'s.

## Several sessions at once

Two Claude Code sessions on one project both write as `claude`. Each
message also says which session it is of ([inbox.md](inbox.md)): the
hooks are told by the agent, `say` and `show` ask what the hooks were told
last. For that a hook leaves the session's id and name, and whether it
works, rests or waits for your yes, in `~/.local/state/lopan/sessions/`,
readable by you alone, and deletes those of agents that have ended.

Whether it works is what the agent said last, not certain: when you stop
Claude Code with Esc, no hook is run, and it seems to go on until your next
prompt. If you set lopan up with 0.10 or before, run `lopan-agent setup
claude` again: it adds the hook that tells when Claude Code waits for you.

- Without the hooks, `say` and `show` go by the session Claude Code was
  started with. After `/clear` that is the one before.
- GitHub Copilot tells its MCP servers no session. `say` and `show` know it
  from the extension ([above](#writing-to-a-session-from-the-map)), which has
  not been tried with Copilot yet; without it they say none.
- On Windows this has been tried under Wine, with another program in Claude
  Code's place.

## Letting an agent read a map of something else

A window can show more than this project's code: a running program, a
cluster, a database ([remote.md](remote.md)), or a project on another machine.
An agent gets nothing of such a map until you allow it. When it asks, a line
comes up in that window:

    claude 0f0b "mend the cart" wants to read this map: prod:shop
    opened with my-source
    It says: "to see why the shop is slow"               [Allow]  [No]

If the agent runs on another machine, the line says which: what it reads goes
there.

- **The line is answered by a click**, and only once it has stood still for a
  second. No key does it, no setting, and nothing an agent writes. Until then
  the agent is told that you were asked, not what the map is of.
- **Writing to a session from such a map lets it read the map, too.** Beside
  the line you write in stands that it may then, and a click on that takes it
  out: then only your words go, and the name of what they are about. The
  leave holds as if you had clicked Allow, and for the session you wrote to
  alone: lopan sends a word along that nobody else is told. It is given when
  the session gets the message, and only if the sentence had stood there for
  a second. After a No, or when you have stopped it, writing gives nothing:
  the sentence says that the session may not read the map. A click on it
  brings the question up again, and only Allow lets the session read.
- **Allow** holds for that session, this map and this window, until you close
  it, open something else, or the agent ends. After `/clear` it is another
  session, and you are asked anew. (Without the hooks lopan doesn't hear of
  `/clear`; the sign then goes on naming the session before.) Nothing of it is kept on
  disk. A sign at the foot of the window says who may read; a click on it
  ends that.
- **No** holds as long. A sign says so for a minute; click it if you want to
  be asked again. After that the sentence beside the line does the same.
- Each question it asks then stands in the log as one quiet line.

The map is named as you opened it, not as its program calls itself. What the
agent says of itself is in its own words: any program could call itself
`claude`.

What it reads goes where everything it reads goes: to its maker's servers.
What you take back is what comes next, not what it has read. A value the
map's program hides stays hidden from an agent, also after you had it shown
to you.

**This is no wall around what the map shows.** An agent that may run commands
as you can start the same programs itself and read your files. The question
keeps lopan from being the way in.

The questions and answers lie in `~/.local/state/lopan/maps/`, readable by you
alone, each until it is read, ten seconds at the most. A question goes to the
window that shows the map; the program behind it isn't started a second time.

## Tools

| tool | arguments | returns |
|---|---|---|
| `find` | `query`, `kind` | places by name or path: kind, name, file:lines, id |
| `describe` | `place` | what it is, what it depends on and what uses it, most-connected first |
| `callers` | `place`, `depth` (2), `down`, `from` | who calls or uses it, and who calls those, level by level, each once, with the line of the call; and whether it calls itself. Several names, with commas between them, are answered at once, in 40 rows for all. Of a file or module: which files import it, directly and through others. `down`: what it calls instead, what is near the caller first |
| `path_between` | `from`, `to` | the shortest chain of calls from one to the other, with the line of each next call. If there is none: the nearest place that leads to both (in the directory that holds both, if there is one), or where what leads to `to` begins |
| `unused` | `place`, `kind` (functions), `from` | what nothing in the project calls or names, also what only such functions name. Not what the language, a library or a test runner may call, such as `__init__`; and what may be meant somewhere, as in `x.draw()`, is only counted |
| `inside` | `place` (none: the project), `by`, `from` | the contents of a directory, file or definition, the largest first |
| `maps` | `why` | the maps of other things you have open and allow it to read (above) |
| `read` | `map`, `place`, `tab`, `page`, `key`, `n`, `part`, `find`, `from` | what a thing on such a map says in full: its tabs, a page of one, or, with `key`, the details of one line |
| `mentions` | `place` | every place its name appears: file:line:column. If the name has several definitions and it isn't known which is meant, that is said, with the places and the definitions |
| `say` | `text`, `place`, `answers` | a message in the user's timeline; `answers`: the number of the user's message it answers |
| `show` | `place` or `places`, `why`, `map` | moves the user's map to the place, or lights up all of `places`, 32 at most, where all are in view (if the settings allow). Which of them are no places is said. `map`: a map of something else, which the user has to allow, as for `read` |

A place is a name (`main`), a node id (`src/a.c#main`), `path:line`, a path,
or a module (`Data.Map`). `callers`, `path_between` and `unused` take all
definitions of a name together; the others take the first and name the rest.
Calls are matched by name, so none of them sees a call through a pointer or
a name that a macro builds. Where a name has several definitions and nothing
says which is meant, `callers` and `path_between` go to each and say `maybe`.
The server
keeps the project's index in memory and updates it as files change; it
costs nothing while nothing changes.

`inside` goes by lines. With `by` it goes by one of lopan's own
[layers](layers.md): `churn`, `age`, `level`, `steps`, `owner` or `cycle`. A
directory without a value of its own shows the first one in it, and
where that is. An answer has at most 40 rows and 4 KB. Its last line says
what is missing, and the number to go on `from`:

    and 20 more, together 1925 of the 33865 lines; go on with from=41

A project's own layers run commands, so an agent can't ask for them.

With `by` `changes` it says only what is different, new, moved or gone in
the place since the agent last asked for that, whoever changed it; the first
time, since its first question of any kind. With `map` it does the same for
any other map.

    Since you last asked, 3 minutes ago: 1 new, 2 different.
      different  fn  main  id src/a.c#main  lines 10-31
      new  dir  net  (12 inside)
      different  fn  twice  id src/b.c#twice  lines 4-9

Of a changed file it names the functions in it that differ, and the file only
where none does. A new directory is one row. A function that merely slid
down hasn't changed. On a map that holds only what you look at, what comes
into sight and goes out of it isn't told. lopan forgets it when the
agent's program or your window ends.

With `map`, as `maps` names it, `find`, `describe` and `inside` ask that map
instead of the code. A place is then an id on it, and `by` a layer it has;
without `by` the largest box comes first. A box without a value of its own
shows the first one in it here, too, and the first line has what the map says
of the layer, such as its unit. `read` gives a page as its program
wrote it, 4 KB at a time. A line there ends in its key, `[backup]`, and with
that key the agent gets what the panel beside the page shows you. It names
lines by key, since a live page may have moved by the next question, and is
told when what it goes on with has changed since the part before. `find` in
`read` looks through a whole tab. Has it one page, lopan looks through that
itself and gives the lines with their numbers. With more pages the map's
program looks, if it can and says that it finds by nothing it hides
(`find-seen`, [remote.md](remote.md)): else an agent could try guesses at a
hidden value.

## Other agents

An agent with MCP support only needs the `.mcp.json` entry in its own
config file. An agent that can run shell commands can use `lopan tell`. A
harness with hooks can pipe its events to `lopan-agent hook`, which
understands Claude Code's and Copilot CLI's events. Anything else can
write to the inbox directly ([inbox.md](inbox.md)).
