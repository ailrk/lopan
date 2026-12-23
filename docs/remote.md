# Projects on another machine

> Early: what works, what doesn't yet, and the choices still open are at
> the end.

lopan can show a project that lives on another machine, one you reach over
ssh, tssh, a container or WSL. The window runs here. A second lopan runs
there, next to the files, and does the work there: listing, parsing,
matching names, git, edits. The two talk through any program that joins a
stdin and a stdout to that machine.

```sh
lopan me@build-box:/home/me/src/app      # through ssh
```

## How lopan reaches the other machine

A place written `NAME:path` is on another machine. lopan runs

```
<how NAME is reached> <lopan there> serve
```

and talks to that program over its stdin and stdout. Nothing else is
needed: no port, no daemon, no file system mounted. If ssh works, lopan
works.

Each remote is a name in lopan's settings file (`key value` lines), with
everything about it under that name:

| setting | default | what it is |
| --- | --- | --- |
| `remote.NAME` | `ssh NAME` | the command that reaches it: ssh, tssh, `docker exec -i box`, anything that runs a command with its stdin and stdout |
| `remote.NAME.lopan` | `lopan` | lopan's command there |
| `remote.NAME.editor` | | how to open a file there. Takes `{file}` (the path there) and `{line}` |

```
remote.burrita         ssh fatmonad@burrita
remote.burrita.lopan   /home/fatmonad/.nix-profile/bin/lopan
remote.burrita.editor  kitty -e ssh -t fatmonad@burrita vim +{line} {file}

remote.dev             docker exec -i devbox
remote.pod             kubectl exec -i deploy/api --
remote.wsl             wsl
```

Then `lopan burrita:/home/fatmonad/repo/noodleos` opens that directory on
burrita, and `lopan dev:/src` opens `/src` inside the container.

A name with no settings is a host for ssh, as with scp: `lopan
me@build-box:/src` runs `ssh me@build-box lopan serve`. That's enough when
lopan is on that machine's `PATH` for ssh commands.

**Give lopan's full path** (`remote.NAME.lopan`) when it isn't. A command
run through ssh doesn't read your login profile, so a `PATH` set up there
(nix, home-manager, `~/.local/bin` in `.bash_profile`) doesn't reach it.
When the shell there can't find lopan, the window says which setting to
add.

Don't put `-t` in `remote.NAME`: lopan's own connection must not get a
terminal. An editor that needs one (vim over ssh) has `-t` in
`remote.NAME.editor`.

The first connection may ask for a password. ssh asks on the terminal
lopan was started from; if there isn't one (lopan started from a desktop
menu), use a key or an agent.

The test of the protocol is `tests/remote-golden.sh`: a fixed list of
questions to `lopan serve` and what comes back, kept in
`tests/golden/expected/remote.txt`.

## What crosses the network

The window asks and lopan there answers, one question at a time, each
message framed by its length:

```
WORD \t SIZE \n   SIZE bytes
```

Fields are tab-separated and escaped as in the index format.

| asked | answered |
| --- | --- |
| `open DIR GRAIN` | the real root, its name, the protocol number, how many frontends, missing languages, and (optional) flags and grains |
| `grain NAME` | the same project, cut another way, on this connection: `ok`, or `no` (the window then opens it again) |
| `news` | to a source that says `says`: what it has to say, a line each (`KIND PLACE TEXT`) |
| `changed` | `1` if a refresh might find something (asked at most every half second) |
| `refresh` | whether anything changed, what it cost |
| `index` | the whole index (nodes, edges, attributes, mentions), as lopan writes it |
| `index-delta HAVE` | the index as it is now: whole (`full V`), or what changed since version HAVE (`delta HAVE V`); see below |
| `text PATH` | the file's bytes |
| `paint PATH` | its colours |
| `hunks PATH` | what git says changed in it |
| `file PATH` | the three at once: a line with their sizes (`TEXT PAINT HUNKS`, in bytes), then each |
| `edit OP` | done or not, the undo, a message (docs/edit.md) |
| `view X0 Y0 X1 Y1 SCALE SEL OPEN` | to a source that wants it: `1` if it now has something else to show, else `0` |
| `quit` | |

The window keeps what it was told (the index, texts, colours) until a
refresh says something changed.

**Only what changed.** After a refresh the window asks `index-delta`
with the version of the index it holds (empty when it holds none). The
answer's first line says which it is:

```
full 7                 the whole index follows; it is version 7
delta 6 7              what changed from version 6 to 7 follows
```

Every record of an index belongs to a node: `n`, `a`, `b` and `l` to the
node they name, `e` and `r` to their source. A delta first names the
nodes whose records changed or are new (`node ID`) and those gone (`drop
ID`), IDs written as in the index; then come all the records of the
changed nodes. The window drops every record of the nodes named and adds
the new ones.

**A file's text in one go.** The window asks `file PATH` for a file it is
about to draw: one round trip for the text, its colours and its changes,
instead of three. A source that doesn't know `file` (an answer that is not
three sizes and what they say) is asked `text`, `paint` and `hunks` from
then on. Better still, a source can send a file before it is asked: a
line `t ID TEXT PAINT HUNKS` in a delta or a whole index, the three parts
escaped as index fields (PAINT and HUNKS in the lines their own answers
have). The window keeps them as if it had asked, and nothing is asked for
that file until a delta names its node again. A source that builds what
is in sight sends the files of what it just showed this way: on a slow
link, opening a region then costs no round trip per file.

A source that builds only what is in sight (`wants-view`) can say that a
node did not change but only came into sight, or went out of it: `shown
ID` in place of `node ID`, `hidden ID` in place of `drop ID`. The window
adds or drops it the same way, but as no change: no glow, nothing in the
follow log, nothing for `c`. A source answers `full` whenever it can't say what changed
since HAVE (a version it never sent, or none).

The window keeps a file's text, colours and changes until a delta names
its node, so a node whose records stay the same (its hash, above all) is
not asked for again. A source that doesn't know `index-delta` (any answer
that is neither `full` nor `delta`) gets `index` from then on, whole each
time.

The other end doesn't have to be lopan. Anything that answers these
questions is a project to the window: a plugin that maps something other
than source files, such as heappopotamus for a process's memory. A source
says what it does differently in the flags, the optional sixth field of
its answer to `open`, as words separated by spaces:

| flag | what it means |
| --- | --- |
| `layout-given` | the source places every box itself: the index has a `b` record for every node, and the window uses them as they come, after every refresh too. lopan lays nothing out (unless a node has no box) and keeps no layout of its own for the project |
| `no-frontends` | the source doesn't read code with lopan's language frontends, so having none (FRONTENDS 0) is not a problem to point out |
| `boxes-relative` | a `b` record's x and y are from its parent's corner, not the map's: the window adds them up. Moving a container then changes only its own record, not its children's, so a delta stays small |
| `wants-view` | the source is told what the window shows (`view`, below), so it can build only that part |
| `says` | the source has things to say: the window asks `news` each time it looks for changes, and shows what comes in its log, from the source |
| `one-look` | a look for changes is one question: `refresh` carries the view, and its answer what the source has to say (below). The window then never asks `view`, `news` or `changed` |

The ROOT a source gives in its answer to `open` is what the window asks
to open again: at another grain (`g`), it sends ROOT back as DIR. A
source should answer with something it can open again, such as the path
it was given.

**What is in sight.** A source that says `wants-view` is told what the
window shows when that changes, at most as often as the window asks
whether anything changed (under a second):

```
view  X0  Y0  X1  Y1  SCALE  SEL
```

The part of the map in sight, from X0 Y0 to X1 Y1 in map units (tilted,
what the tilt brings into sight as well); SCALE, how many pixels a map
unit is on screen; SEL, the id of the selection, or empty; OPEN, the size
in pixels at which a container shows its children: one whose
`sqrt(w * h) * SCALE` is at least OPEN is open, so a source can build what
is inside exactly when the window would show it. The source
answers `1` when it now has something different to show for that view
(the chunks of a region the window opened, say), and the window refreshes
at once; `0` otherwise. What it then shows comes the usual way, in the
index (as a delta, if it can).

**A source describes itself; the connection is a session.** The window
makes no guess about what is on the other end:

- *Grains.* The seventh field of the answer to `open`, GRAINS, lists the
  ways the source can cut its map, as words (`address site owner`). The
  window's detail picker (`g`) then offers those names, by number, instead
  of lopan's own; empty, it offers lopan's (file, interface, def, block).
- *Changing grain.* The window asks `grain NAME` on the connection it has,
  and the source keeps whatever it holds (an attached process, what it
  learned). The next `index-delta` is whole. Only if the source answers
  anything but `ok` does the window open it again with the new grain, as
  it does for a project on this disk. `lopan serve` changes grain in place.
- *Saying things.* A source that says `says` is asked `news` each time
  the window looks for changes. Each line of the answer is `KIND PLACE
  TEXT`, fields as in the index: KIND is `say` (others are shown as say),
  PLACE a node id or empty. The window shows them in its log, from the
  remote's name.
- *One question a look.* The window looks for changes about every 800 ms,
  on a thread of its own, so the network never holds up the window. A
  source asked one by one gets `view` (when it changed), `news` and
  `changed`, then `refresh` if something may have changed: up to four
  round trips. A source that says `one-look` gets only `refresh`, every
  time, with the view as its body when it changed (empty otherwise), and
  answers on the first line as usual; what it has to say follows, a line
  each as in `news`. CHANGED is 1 when it has something else to show, the
  view's doing included.

  ```
  refresh  X0 Y0 X1 Y1 SCALE SEL OPEN       (or nothing)
  1  3  0                                   CHANGED MS PARSED
  say  heap/arena-2  arena 2 grew by 4 MB   what it has to say, if anything
  ```

A source that sends no flags and no grains (lopan's own `lopan serve`)
gets everything as described above. `tests/fake-source.sh` is a small source of this
kind, used by the tests.

lopan here and there must speak the same protocol (`open` says which). An
older lopan there is refused with a message, never misread.

## What stays here

The layout, labels, pins, searches and groups are kept on this machine,
in a directory of its own for each remote project (keyed by the remote's
name and the root there, so reaching it another way keeps the map):

```
~/.local/state/lopan/remote/<name>-<hash>/
```

That directory is what `Proj_Root` gives for a remote project. An HTML
export is written there, and the inbox for agents is there too.

## What works

- Opening `NAME:path` from the command line, the recent list keeping it,
  and errors said plainly ("… was not found on burrita: set
  remote.burrita.lopan …", "… is not a directory there").
- The map, code with its colours, git changes, refresh when files change
  there, and every edit (move, rename, remove, new file) with its undo.
- The saved layout, labels and pins, kept here.

Tested two ways. `tests/remote-golden.sh` keeps the protocol itself as it
is spoken. A property (`tests/props.c`) opens random projects through a
stand-in transport (`env` in place of ssh) and checks that the index,
texts and colours are what a local reading gives, and that edits made
through it and their undo leave every byte as it was.

## Not done yet

- **Getting lopan there.** It has to be installed on the other machine.
  A `lopan remote install HOST` could copy a static build for that
  machine's system and processor to `~/.local/bin`.
- **Layers that need git** (churn, age, owner) run here, in the local
  directory, and find nothing. They should run there. The other layers
  read only the index, so they work.
- **The labeller** reads files here. It should ask for the text, or run there.
- **Agents.** An agent on the other machine writes to the inbox there; the
  window reads the one here. `lopan serve` could pass the inbox on.
- **Imports list** (`Proj_Imports`) isn't asked yet.
- **The window here on Windows**: the transport is run with `sh -c`, which
  Windows has only with MSYS2 or Git for Windows.
- **Big projects.** The index is sent whole after each change: a few MB
  for a big repository. It could be compressed, or only what changed sent.
- **A slow link.** A refresh in progress holds the connection, so a file
  opened meanwhile waits for it. A second connection for texts would fix
  that.

## Choices still open

1. **Run lopan there (this draft) or read the files from here?** Reading
   from here (sshfs, or a small helper that lists and reads files) needs
   nothing installed there except the helper, but every file crosses the
   network on the first look, git runs over the network, and the frontends
   need the files on this disk. Running lopan there sends only the
   index and the files you open, so it stays fast on large projects.
   The cost is installing lopan there.
2. **How places are written.** `host:path` like scp, plus named remotes
   for everything else. A URL form (`ssh://host/path`) could be added.
3. **Where the map is kept.** Here (this draft), so that a machine you
   can't write to still has your layout. Alternatively in `.lopan/` there,
   when it exists, to share it with others on that machine.
