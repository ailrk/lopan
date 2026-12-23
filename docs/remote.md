# Projects on another machine

> Draft, on the `remote-projects` branch. What works, what doesn't yet, and
> the choices still open are at the end.

lopan can show a project that lives on another machine, one you reach over
ssh, tssh, a container or WSL. The window runs here. A second lopan runs
there, next to the files, and does the work there: listing, parsing,
matching names, git, edits. The two talk through any program that joins a
stdin and a stdout to that machine.

```sh
lopan me@build-box:/home/me/src/app      # through ssh
```

## How lopan reaches the other machine

A place written `host:path` (or `user@host:path`) is on another machine.
lopan runs:

```
<remote-shell> <host> <remote-lopan> serve
```

and talks to that program over its stdin and stdout. Nothing else is
needed: no port, no daemon, no file system mounted. If ssh works, lopan
works.

Settings (in lopan's settings file, `key value` lines):

| setting | default | what it is |
| --- | --- | --- |
| `remote-shell` | `ssh` | the command that reaches `host`. `tssh` works the same way |
| `remote-lopan` | `lopan` | lopan's command there, when it isn't on that machine's `PATH`. It may start with `env VAR=value` |
| `remote.NAME` | | how to reach `NAME:` places, as a whole command. Use it for anything that isn't `ssh host` |
| `remote-editor` | | how to open a file there. Takes `{file}` (the path there), `{line}` and `{via}` (the command that reaches the machine) |

Examples of `remote.NAME`:

```
remote.work     tssh -J gateway work-box
remote.dev      docker exec -i devbox
remote.pod      kubectl exec -i deploy/api --
remote.wsl      wsl
```

Then `lopan dev:/src` opens `/src` inside the container.

Examples of `remote-editor`:

```
remote-editor   code --remote ssh-remote+work-box {file}:{line}
remote-editor   kitty -e ssh -t work-box vim +{line} {file}
remote-editor   kitty -e {via} vim +{line} {file}
```

The last one reaches the file the way lopan does, whatever the machine,
but a terminal editor over ssh needs `-t`, which `{via}` doesn't have. For
those, write the command out in full, as in the second one. (Don't put
`-t` in `remote-shell`: lopan's own connection must not get a terminal.)

The first connection may ask for a password. ssh asks on the terminal
lopan was started from; if there isn't one (lopan started from a desktop
menu), use a key or an agent.

## What crosses the network

The window asks and lopan there answers, one question at a time, each
message framed by its length:

```
WORD \t SIZE \n   SIZE bytes
```

Fields are tab-separated and escaped as in the index format.

| asked | answered |
| --- | --- |
| `open DIR GRAIN` | the real root, its name, the protocol number, how many frontends, missing languages |
| `changed` | `1` if a refresh might find something (asked at most every half second) |
| `refresh` | whether anything changed, what it cost |
| `index` | the whole index (nodes, edges, attributes, mentions), as lopan writes it |
| `text PATH` | the file's bytes |
| `paint PATH` | its colours |
| `hunks PATH` | what git says changed in it |
| `edit OP` | done or not, the undo, a message (docs/edit.md) |
| `quit` | |

The window keeps what it was told (the index, texts, colours) until a
refresh says something changed.

lopan here and there must speak the same protocol (`open` says which). An
older lopan there is refused with a message, never misread.

## What stays here

The layout, labels, pins, searches and groups are kept on this machine,
in a directory of its own for each remote project (keyed by how it's
reached and the root there):

```
~/.local/state/lopan/remote/<name>-<hash>/
```

That directory is what `Proj_Root` gives for a remote project. An HTML
export is written there, and the inbox for agents is there too.

## What works in this draft

- Opening `host:path` and `NAME:path` from the command line, the recent
  list keeping them, and errors said plainly ("no lopan answered through
  …", "… is not a directory there").
- The map, code with its colours, git changes, refresh when files change
  there, and every edit (move, rename, remove, new file) with its undo.
- The saved layout, labels and pins, kept here.

Checked with a stand-in transport (`env` in place of ssh, and a script
that behaves like ssh: a host, then one command line for a shell): the
index through it is byte for byte what a local reading gives, and an edit
and its undo leave the files as they were. **Not yet tried over a real
ssh or tssh.**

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
