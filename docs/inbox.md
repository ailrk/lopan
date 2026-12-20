# The inbox: messages from other programs

Anything can tell whoever has the map of a project open what it is
doing: an agent explaining a change, a test run saying what failed, a
script asking the map to show a place. lopan does not know who writes. A
line is a message, and the window shows it in the timeline of follow mode
(`f`), with the changes it went with.

```sh
lopan tell DIR "rewrote the pack writer: one hash per object now"
lopan tell DIR --from tests --at src/pack.c:120 "pack_test failed here"
lopan tell DIR --from claude --focus src/gyt/gyt_pack.c#Pack_Stats
lopan tell DIR --from you --prompt "make writing packs faster"
echo "a longer message" | lopan tell DIR --from ci -
```

- `--from WHO` names the sender; it is shown before the message
  (default `$LOPAN_FROM`, else `someone`).
- `--at PLACE` makes the message about a place: a click goes there.
- `--focus` asks the map to show the place. The settings (`,`, `agents`)
  say whether it may:
  - `move`, the default: always;
  - `follow`: only while following;
  - `show`: never. The message is shown, with the place a click away.
- `--prompt` is what someone asked, shown in its own colour.

A place is a node id (`src/a.c#main`), `path:line` (the smallest place
over that line), or a path.

Not following, a message appears once as a toast. Messages from before
the window was opened are not shown again.

## The file

One per project, in the user's state directory: not in the project, not
for git. Its path is `~/.local/state/lopan/inbox/<name>-<hash of the
project's path>`. Any number of programs append to it; it is cut to its
newer half when it passes 1 MB.

A line:

```
<kind> TAB <time> TAB <from> TAB <place> TAB <text>
```

| field | |
|---|---|
| kind | `say`, `prompt` or `focus` |
| time | seconds since 1970 |
| from | who |
| place | node id, `path:line`, path, or empty |
| text | the message; tab, newline, carriage return and backslash written `\t` `\n` `\r` `\\` |

A program that cannot run `lopan tell` can append such lines itself.

## Agents

For an agent there is more than telling: it can also ask the map things
(what calls this, where is that defined). See [agents.md](agents.md).
