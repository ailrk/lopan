# lopan's window and lopan-agent

How the two speak. What a user sees of it stands in [agents.md](agents.md).

Agents run on some machine: this one, or the one a project is on. `lopan-agent` runs there, beside them, and the window talks to it. The
window reads and writes no file of theirs. A source never hears of agents.

    window ──┬── lopan serve, or another source      the map            (remote.md)
             ├── lopan-agent serve, on this machine  the agents here
             └── lopan-agent serve, over there       the agents there, if the map is of a place there

`lopan-agent serve` is started by the window and ends with it: one for each window and machine. None stays behind, none listens on a port.
What several of them share is files on their machine, as before, so two windows, or two computers looking at one server, get along
without knowing of each other.

## Starting it

- **Here**: the `lopan-agent` beside the window's program, else the one on the `PATH`.
- **There**: a second time by the command `remote.NAME`, while the first runs. The program is `remote.NAME.agent` if that is set (`no`:
  none). Else, if `remote.NAME.lopan` is the path of a file called `lopan`, the `lopan-agent` beside it; if there is none, or `.lopan` names
  another source, the `lopan-agent` on the `PATH` there.
- The map waits for neither. Where lopan makes the command itself (`ssh NAME`), it adds `-o BatchMode=yes`: a second password is
  never asked for. If that is refused, the card says so, and how to share one login (`ControlMaster` in `~/.ssh/config`). A command of the
  user's own runs as it is, and may ask in the terminal once more.

**NAME is not the machine.** One may have several names in the settings, each with a source of its own. So `hello` says the machine's own
name, and an id that `serve` made up once and keeps in its state folder. The row of a session shows the machine's own name; what is to be
written into the settings shows NAME. Where id and name are those of this computer, both ways lead to the same files: the second is
ended, and no session stands there twice. (The id alone doesn't do: machines may share a home folder.)

Whatever comes from a machine is known in the window by that machine together with its own number: a session, `got`, a PASS, an asker. None can
speak as a session of another.

## The words

Framed as in [remote.md](remote.md): a word, a size, a body, whose fields stand with a tab between them, escaped as there. `ok` or `no` comes
back, in the order of the questions. A list in one field has a line for each.

| asked | answered |
|---|---|
| `hello N` | N of this protocol, `lopan-agent VERSION`, the machine's own name, its id. N counts by itself: it isn't the sources' protocol |
| `open MAP FILES FOLDERS DESK READERS` | FROM, where the news begins, and the desk's id (empty: there is none). MAP: the root, or for a map of something else a name that stays the same. FILES: `1` if it is of files on that machine. FOLDERS: whose sessions stand first. DESK: empty for none, `new`, or the id of the one it had. READERS: the askers the window still knows, so that `gone` can be said of them |
| `news FROM MS FLAGS` | the next FROM, a line's end, then the news. It is held until there is something, MS have passed (20000 at most), or another question comes: then it is answered first, maybe with nothing. A FROM that lies before what this line was given already counts as that: nothing is said twice. FLAGS: `older` while the list of sessions is open, as sessions of an older lopan are looked for among all programs; `now`: the sessions are looked at whenever that was done last |
| `write SESSION NUMBER KIND PLACE TEXT PASS` | a message to a session. KIND: `write`, `now` or `drop`, as in a mailbox. `no ended`, `no full` (the disk) |
| `answer QUESTION HOW WHAT SAYS TEXT` | what the window says to an agent that asked about its map |
| `forget READER` | a yes was taken back: answers to that one, not fetched yet, are taken away |
| `here FOLDERS` | how Claude Code is set up (`none`, `not`, `yes`, `stale`), whether an agent runs in FOLDERS (`none`, `unknown`, `runs`, `connected`), `copilot` if there is one (else empty), lopan's state folder, Claude's settings folder, and what calls lopan-agent in a terminal there |
| `setup AGENT` | `ok`, begun. How it ended comes with the news. Sent only by the user's click. `setup AGENT dry`: what it would do, for tests |
| `quit` | |

The news, a line each, in this order:

| | |
|---|---|
| `cut` | something of the inbox went before this window had it |
| `msg KIND AGO FROM SESSION NUMBER PLACES TEXT` | one of the inbox. NUMBER: the message it answers |
| `sessions LEFT-OUT` | the whole list follows, `session` lines. Only when anything of them has changed since the last answer, and with the first |
| `session BOX SESSION NAME FROM ROOT STARTED STATE SINCE CAN FLAGS` | CAN: `yes`, `none`, `not-set-up`, `other`, `older`. FLAGS: `belongs`, `last`, `no-tools`. BOX is what `write` takes as SESSION |
| `waiting` | the whole list follows, `wait` lines, by the same rule |
| `wait BOX NUMBER AGO PLACE TEXT` | a message from this map that is not handed on yet |
| `setup AGENT EXIT` | |
| `gone READER` | an asker's program has ended |
| `ask QUESTION KEYS` | an agent's question about the map, as it lies in `maps/` |

AGO, STARTED and SINCE are seconds ago, as two machines' clocks differ. `msg` stands before `ask`: that a message was handed on is known
before its PASS is shown. So `serve` takes the questions first, and reads the inbox after that.

## Who writes which file

All in `~/.local/state/lopan/` on the agents' machine. The window writes none of them.

| | written by | read by |
|---|---|---|
| `inbox/` | hooks, `mcp`, `mailbox`, `lopan tell`, any program | `serve` |
| `sessions/*.about`, `.done`, `of-*` | who attends the session: hooks, `mcp`, `mailbox` | `serve` |
| `sessions/*.mail`, `last-*` | `serve` | who attends the session, `serve` |
| `maps/` questions | `mcp` | `serve` |
| `maps/` answers, `*.take` | `serve` | `mcp`; `.take`: another `serve` |
| `machine`, the id | the first `serve` | `serve` |

An agent that runs already goes on with them. Two things are new: `.done` is written for every mailbox, also of `mcp` and `mailbox`, so that
it is known what still waits; and `ID.take`. A new `serve` that finds the desk it asks for held by one whose line is dead writes that file, and the
old one ends within 200 ms.

**One rule for handing on.** When a session may have its next message is decided by who attends it, in one function for `hook --wait`, `mcp`
and `mailbox`. The window's own copy of that rule goes. It sends each message at once and shows what becomes of it: waits, on its way, there.

**What waits outlives the window.** It is handed on also after that is closed, in its order. Opened again, the map shows what still waits
from it, and it can be taken back. A PASS is worth nothing without its window: the agent is then told in words that the map this came from
is closed and can't be read, and to answer from the message itself. A session that ends takes its mailbox with it, and what waited there. So
a window that is open keeps the words until `got`, and gives them back then.

That there is "no sign" of a message counts from when the session was free for it, not from when it was sent.

## A lost connection

The agents work on; nothing there waits for the window.

- **Nothing lost.** A message counts as sent when `write` was answered. Until then the window keeps it and sends it again, with the same
  number, but only after one `news`: if the session has ended meanwhile, the inbox alone knows that the message was handed on.
- **Nothing twice.** `serve` looks for the number in the mailbox first, and says `ok` if it is there already.
- **What was said meanwhile** comes with the next `news`: FROM counts from the first message there ever was. Only what was cut from the
  inbox, beyond 1 MB, is gone, and then the log says so (`cut`).
- The window tries again by itself after 1, 5, 15, then every 30 seconds. The sessions stand there pale meanwhile, with "no connection to
  NAME since ...". A command of the user's own is tried three times, then `F5` does it, as for the map.
- An agent's question in that time finds no desk, or no answer. It is told that the window is closed or can't be reached now, not "no".

**A line that died without a word** (a computer asleep, a network gone, a program between the two that lives on) closes no pipe. So the
window asks at least every 20 seconds, as MS is never more, and a `serve` that has heard nothing for 60 ends. A thread of its own sees to that, also while the
program is stuck in writing an answer. It gathers nothing for a window that doesn't ask: the news lie in the files, FROM is the window's to keep, and one
answer holds 256 KB at most, the rest comes with the next. A computer that wakes finds its line ended, and comes back as above.

## Several of them

- The list has the sessions of this computer and of the map's machine, with the machine's name on the latter. One that works in the
  map's folder is chosen only if it is the only one on both.
- Two windows on one map both hear what is said there. Each knows its own messages by number.
- Two computers with one map open at a server count as two windows.
- A session here can be asked about a map from elsewhere, as today: its window has a desk here.

## The user's yes

What an agent may know of a map that isn't of files on its own machine is decided in the window, by the user's click, and only there.
`serve` carries the question and the answer, and can't give a yes. It is written down nowhere, and holds for that machine (by id and name),
program, session, map and window. After a lost connection it holds on, if the same program asks. The line names the machine if it isn't this one, since what
is read then goes there.

A project on NAME needs no question for agents on NAME: they have its files. For agents here it does, as today.

## The card on a project elsewhere

It is about that machine, and says its name in each sentence.

| there | the card |
|---|---|
| no `lopan-agent` | Copy the whole folder of lopan there. If it lies there already, the very line for the settings, to be copied: `remote.NAME.agent /path/to/lopan-agent` |
| one that knows no `serve`, or another protocol | which of the two is older: update that one |
| no login without a password | how to share one login |
| an agent, not set up | "Connect Claude Code on NAME": what it changes in `~/.claude/settings.json` there; the click runs `setup` |

In each of these the map works as if nothing were wrong.

A command over ssh may lack what the user's terminal sets there, such as `XDG_STATE_HOME` or `CLAUDE_CONFIG_DIR`. Then `serve` finds no session, and
`setup` would write into another folder than Claude Code reads. So the card shows both folders before the click, as `here` says them.

## What stays out of it

- No word of a message, no PASS and no key stands on a command line, in a log or in an error.
- What comes from there is not trusted: sizes are limited, control characters taken out, and it can move only the map it was opened for.
- `serve` runs nothing it is told to but `setup`, and reads no file by a name from the window.
