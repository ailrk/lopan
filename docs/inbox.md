# The inbox: messages from other programs

Any program can post a message to whoever has a project's map open: an
agent explaining a change, a test run reporting a failure, a script asking
the map to show a place. lopan doesn't care who writes. Each line is a
message, and the window shows it in the follow-mode timeline (`f`) next to
the changes it came with.

```sh
lopan tell DIR "rewrote the pack writer: one hash per object now"
lopan tell DIR --from tests --at src/pack.c:120 "pack_test failed here"
lopan tell DIR --from claude --focus src/gyt/gyt_pack.c#Pack_Stats
lopan tell DIR --from claude --focus --at src/a.c#one --at src/b.c#two
lopan tell DIR --from you --prompt "make writing packs faster"
echo "a longer message" | lopan tell DIR --from ci -
```

- `--from WHO` names the sender, shown before the message (default
  `$LOPAN_FROM`, else `someone`).
- `--session ID` says which of the sender's sessions it is of, if it has
  several at once (an agent open in two terminals). Any word without a
  space will do, the same one each time.
- `--at PLACE` ties the message to a place; clicking it goes there. Given
  several times, up to 32, it is about all of them.
- `--focus` asks the map to jump to the place. With several, it goes to
  where all of them are in view, and outlines them. The `agents` setting (`,`)
  decides whether it may:
  - `move` (default): always;
  - `follow`: only in follow mode;
  - `show`: never. The message is shown with the place a click away.
- `--prompt` marks a request someone made; it gets its own colour.

The text may use a little markdown: `**bold**`, `*emphasis*`, `` `code` ``,
`# headings`, `- lists`, links (shown by their words).

A place is a node id (`src/a.c#main`), `path:line` (the smallest place
covering that line), or a path. `DIR` may be a folder of the project that
is open: a place is then looked for in `DIR` first, so `lopan tell
proj/src --at a.c` is about `src/a.c`.

When you're not in follow mode, a message shows once as a toast. Messages
sent before the window opened aren't shown again.

## The file

There is one file per project, in your state directory, not in the
project and not in git: `~/.local/state/lopan/inbox/<name>-<hash of the
project path>`. Any number of programs can append to it. When it grows
past 1 MB, lopan cuts it down to its newer half, and the file then
begins with a line `cut TAB <bytes>`: how much was there before what it
still has. A message longer than 64 KB is cut short, and ends in `…`.

Each line looks like this:

```
<kind> TAB <time> TAB <from> TAB <place> TAB <text>
```

| field | |
|---|---|
| kind | `say`, `prompt`, `focus`, or `act`: what an agent is doing (reading, searching, running), shown as one quiet line that the next `act` from the same sender joins; a click opens it step by step, each step a click from its place |
| time | seconds since 1970. After it may stand, with a space before each, the sender's session (`-` if it isn't known) and the number of the message this one answers (`0`: none): `1798502094 0f0b41c8-720b`. Then, if it is about several places, all but the first, with a space in one written `\s`: `1798502094 - 0 src/b.c#two`. A lopan before 0.11 shows the first. Read the number up to the space |
| from | the sender |
| place | node id, `path:line`, path, or empty |
| text | the message; tab, newline, carriage return and backslash are written `\t` `\n` `\r` `\\` |

Two more kinds are for the window alone: `lopan-agent` says with `got` that it
gave the session the message of that number, and with `dropped` that it took
one back that the session hadn't been given yet
([agents.md](agents.md)). They have no text and are not shown.

The window reads none of this itself: `lopan-agent serve`, which it starts,
does, here and on the machine that a project is on
([agents-wire.md](agents-wire.md)). So `lopan tell` on that machine reaches the
map, too. Without `lopan-agent` beside lopan or on the `PATH`, nothing told is shown.

A program that can't run `lopan tell` can append these lines itself. It can
lose a line at the moment lopan cuts the file; `lopan tell` doesn't.

## Agents

Agents can do more than post messages: they can also query the map ("what
calls this?", "where is that defined?"). See [agents.md](agents.md).
