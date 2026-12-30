# Projects on another machine

> Early: what works, what doesn't yet, and the choices still open are at
> the end.

lopan can show a project that lives on another machine, one you reach over
ssh, tssh, a container or WSL. The window runs here. A second lopan runs
there, next to the files, and does the work there: listing, parsing,
matching names, git, edits. The two talk through any program that joins a
stdin and a stdout to that machine. A folder of this machine is read the
same way, by the `lopan-code` that the window starts beside itself. It is
what `lopan serve` hands over to, so it has to be there beside `lopan`, too.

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
| `remote.NAME.agent` | beside lopan there, else `lopan-agent` | `lopan-agent`'s command there ([below](#agents-on-the-other-machine)); `no`: none |
| `remote.NAME.editor` | | how to open a file there. Takes `{file}` (the path there) and `{line}` |

```
remote.workshop         ssh ann@workshop
remote.workshop.lopan   /home/ann/.nix-profile/bin/lopan
remote.workshop.editor  kitty -e ssh -t ann@workshop vim +{line} {file}

remote.dev              docker exec -i devbox
remote.pod              kubectl exec -i deploy/api --
remote.wsl              wsl
```

Then `lopan workshop:/home/ann/repo/shop` opens that directory on
workshop, and `lopan dev:/src` opens `/src` inside the container.

A name with no settings is a host for ssh, as with scp: `lopan
me@build-box:/src` runs `ssh me@build-box lopan serve`. That's enough when
lopan is on that machine's `PATH` for ssh commands.

**Give lopan's full path** (`remote.NAME.lopan`) when it isn't. A command
run through ssh doesn't read your login profile, so a `PATH` set up there
(nix, home-manager, `~/.local/bin` in `.bash_profile`) doesn't reach it.
When the shell there can't find lopan, the window says which setting to
add.

`remote.NAME` starts with the command itself (`ssh host`, `docker exec -i
box`, `env VAR=1 ssh host`): lopan runs it with `exec`, so that closing the
window, or quitting while the network has gone quiet, ends the connection
at once instead of waiting on it. `VAR=1 ssh host`, with nothing before the
variable, doesn't work that way; `env VAR=1 ssh host` does.

Don't put `-t` in `remote.NAME`: lopan's own connection must not get a
terminal. An editor that needs one (vim over ssh) has `-t` in
`remote.NAME.editor`.

The first connection may ask for a password. ssh asks on the terminal
lopan was started from; if there isn't one (lopan started from a desktop
menu), use a key or an agent.

### Agents on the other machine

To hear of the agents that run there, and to write to them
([agents.md](agents.md#writing-to-a-session-from-the-map)), the window runs a second command
by the same way, while the first goes on:

```
<how NAME is reached> <lopan-agent there> serve
```

If `remote.NAME.lopan` is the path of a `lopan`, the `lopan-agent` beside it is
taken, else the one on the `PATH` there; `remote.NAME.agent` names another. A
machine without one shows its map all the same: `i` says that it is missing.
If only `lopan` is linked into a folder of your `PATH` there, link `lopan-agent`
beside it, or name it.

ssh is asked twice then, once for each. With a key nobody notices. Where a password
is asked for, lopan doesn't ask you again (`ssh -o BatchMode=yes`): let the
second use the login of the first. In `~/.ssh/config`:

```
Host workshop
    ControlMaster auto
    ControlPath ~/.ssh/%C
    ControlPersist 1h
```

A command of your own in `remote.NAME` runs as it is, and may ask twice.

Both end with the window. If several names in your settings lead to one machine, each
works: lopan knows it again. How the two speak stands in [agents-wire.md](agents-wire.md).

The test of the protocol is lopan-code's `tests/remote-golden.sh`: a fixed list of
questions to `lopan serve` and what comes back, kept in
`tests/golden/expected/remote.txt` there.

## What crosses the network

The window asks and lopan there answers, one question at a time, each
message framed by its length:

```
WORD \t SIZE \n   SIZE bytes
```

Fields are tab-separated and escaped as in the index format. This is
protocol 3; there is one way to do each thing.

A line of a question may get a further field at its end without a new
number. So read each field up to the next tab, the last one you know too,
not to the end of the line, and pass over what follows.

A question's WORD is one of those below. An answer's WORD is `ok`, with
what the table says as its bytes, or `no`, with the reason in plain words:
when `open` is refused, that is what the user reads.

```
hello\t1\n3                     asked: the protocol the window speaks
ok\t11\n3\tmymap 1.0            answered: the same one, and who it is
```

The source's stdout is the connection: one line of its own there, and the
window takes it for an answer. What it has to say for itself goes to
stderr.

| asked | answered |
| --- | --- |
| `hello N` | the protocol the source speaks, and (optional) who it is: the first question, before anything is opened |
| `places MOST` | *not out yet:* what could be opened now, a line each (What could be opened, below). It comes in place of `open`: `quit` is next |
| `open DIR GRAIN [ARG...]` | the real root, its name, and (optional) flags, grains, the grains that can't be had this time, and folders it belongs to |
| `refresh [FLAGS VIEW]` | whether anything changed (`0` or `1`; `2`: not the map, but what is being read of it) and what it cost (`CHANGED MS PARSED`; asked with `halt`, whether the program stands still), then what the source has to say (`say`) and its stats (`stat`), a line each |
| `index-delta HAVE [MOST]` | the index as it is now: whole (`full V`), or what changed since version HAVE (`delta HAVE V`). MOST: only to a source with the flag `index-parts` (below) |
| `index-part V` | the next part of the whole index V (`V more`, or `V` with the last): only asked of a source that has just said `more` (below) |
| `files` | a line each, a node's id, or its id and a page (and the tab it is of); for each, its text, what is said about pieces of it, and its changes, as a `t` record |
| `grain NAME [CHOSEN]` | the same project, cut another way, on this connection (CHOSEN: only to a source with the flag `lit`, below): `ok`, or `no` (the window then opens it again). If what the window shows changed since the source was last told, a `refresh` with that view comes just before it: the map is cut again knowing what is looked at |
| `edit OP` | `DONE UNDO MESSAGE [NOW]`: done or not (`1` or `0`), the undo (with `0` empty, or of the part that stays done though the rest was refused), a message, and the id of what the edit made or moved, for the window to select; the last may be left out (docs/edit.md) |
| `find MAX WORDS` | what the source has that matches, on the map or not: only asked of one with the flag `find` (below) |
| `is ID [TAB K KEY]` | *not out yet:* what a node, or a cell on a page of it, stands for outside the map: only asked of one with the flag `is` (Links to another map, below) |
| `where MOST`, and an address a line | *not out yet:* which of its nodes these are: only asked of one with the flag `where` (below) |
| `paths MOST` | *not out yet:* the files its addresses may name: only asked of one whose root says `paths` (below) |
| `do WORD`, and an address a line below | *not out yet:* `DONE MESSAGE`: what the source offered to do at that place, clicked by a person: only asked for a WORD that its root offers (`offer`, below) |
| `layer NAME 1 [WORDS]`, `layer NAME 0` | `ok`, or `no` and why: a layer is wanted from now on, or not any more. Only asked for one that the root says can be asked for (`layer-ask`, below) |
| `quit` | nothing: the source ends. It also ends when its stdin does, as when the connection is cut. It has two seconds to put things in order, and is then ended |

**Being ended.** `quit` is the usual way, but not the only one: a window
closed while it waits for an answer, or while the project is still being
opened, ends the source with SIGTERM, and so may the system. A source that
holds something it must let go of (a program it has stopped, a lock)
lets go of it on that signal too. What it can't hear is SIGKILL, which
comes when it is still there three seconds after the end was asked for.

**Looking for changes.** About every 800 ms the window asks `refresh`,
on a thread of its own, so the network never holds up the window. The
question may carry two lines: flags, and the view.

```
FLAGS
X0  Y0  X1  Y1  SCALE  SEL  OPEN
```

FLAGS is a line of words, often empty: `paused` while the window is
paused, `halt` beside it (both below), `all` when every file is to be looked at, whatever a
watch says (F5, a script's `refresh`). The view is there when the part of
the map in sight changed since the window last said; else that line is
empty. With no flags and no change of view the question carries nothing,
which means the same: no flags, the view as last said.

The part of the map in sight, from X0 Y0 to X1 Y1 in map units (tilted,
what the tilt brings into sight as well); SCALE, how many pixels a map
unit is on screen; SEL, the id of the selection, or empty; OPEN, the size
in pixels at which a container shows its children: one whose
`sqrt(w * h) * SCALE` is at least OPEN is open. A source that builds only
what is in sight can build what is inside exactly when the window would
show it, and answer CHANGED 1. lopan has no use for the view: it builds
the whole map.

After the first line of the answer, a source can say things: each line
is `KIND PLACE TEXT`, fields as in the index. KIND is `say` (a word other
than `say`, `warn`, `stat` or `kind` is shown as say), PLACE a node id or
empty. The window shows them in its log, from the remote's name.

A warning is for what the reader should see once, whatever they are
looking at: `warn PLACE TEXT [ARG]`. The window shows it as a note on the
map, as it does its own. TEXT is given in the window's language when it
is a phrase the window knows, and `%.*s` in it stands for ARG. lopan's
own server warns this way, in its first answer, that it found no language
frontends, or which languages of the project it has no grammar for. Of
several warnings in one answer, only the last is shown.

```
refresh  FLAGS, X0 Y0 X1 Y1 SCALE SEL OPEN  (or nothing)
1  3  0                                   CHANGED MS PARSED
say  heap/arena-2  arena 2 grew by 4 MB   what it has to say, if anything
```

**Every link at once.** A source whose map is a shape worth seeing whole
can ask for all its links to be drawn, not only the selection's: an
attribute of the root for each type of edge, `a . all-links:TYPE`
(docs/format.md, "Every link at once"). It comes with the index, so it
can differ from one grain to the next.

**A stats panel.** A source can also show a few numbers about itself,
on a card left of the lines and layers, titled with the remote's name.
The card starts under its title; a click on the title opens it, and the
window remembers that. Its rows come in the refresh answer too, one `stat` line each:

```
stat  GROUP  NAME  VALUE  [FILL]  [PLACE]  [TIP]
stat  memory   heap   412 MB   0.40   heap/arena-2
stat  threads  main   38%      0.38            the main thread\nwaiting on a lock
```

Fields are as in the index; the optional ones can be left out from the
end, or left empty. The card's width is fixed, and so is how much of
each field it shows: GROUP up to 28 characters, NAME up to 12, VALUE up
to 10. Anything longer is cut with an ellipsis, and shown whole in the
row's tooltip.

- GROUP: a small heading. Rows of the same group are listed together, in
  the order they come.
- NAME and VALUE: text, as the source writes it ("412 MB", "38%"): the
  window doesn't read units.
- FILL: a number from 0 to 1. The window keeps a row's last 60 (one per
  answer with stats: under a minute at the window's pace) and draws them
  as a small line chart between the name and the value, 0 at the bottom
  and 1 at the top. A row without FILL has no chart.
- PLACE: a node id. Clicking the row goes there on the map.
- TIP: text shown when the pointer is on the row, in lines of some 65
  letters; `\n` breaks a line. After eight lines it ends in an ellipsis,
  so what matters most comes first.

An answer with any `stat` lines replaces the whole panel; one with none
leaves it as it was, and a bare `stat` line takes it away. A row's chart
goes on from one answer to the next while its GROUP and NAME stay the
same. Stats alone are not a change: the source answers CHANGED 0, and
the map isn't built again. lopan's own `lopan serve` sends none.

**Only what is read changed.** A log grows, or what took longer to find
out is there now, and the map is as it was: the source answers CHANGED
`2`. The window then asks again for the page it shows, and for no delta.
With no page open it does nothing. A window that doesn't know this (0.9.0
and before) takes it for "nothing changed", and goes on showing the page
it has until something else changes. The number is `1` when both changed.

**Only what changed.** After a refresh that says something changed, the
window asks `index-delta` with the version of the index it holds (empty
when it holds none). The answer's first line says which it is:

```
full 7                 the whole index follows; it is version 7
delta 6 7              what changed from version 6 to 7 follows
```

Every record of an index belongs to a node: `n`, `a`, `b` and `l` to the
node they name, `e` and `r` to their source. A delta first names the
nodes whose records changed or are new (`node ID`) and those gone (`drop
ID`), IDs written as in the index; then come all the records of the
changed nodes. The window drops every record of the nodes named and adds
the new ones. A source answers `full` whenever it can't say what changed
since HAVE (a version it never sent, or none).

After its first line a whole index is a file of the index format, with
that format's own first line; a delta has no such line. A folder of two
files, and then one of them renamed (`\t` is a tab; a hash may be left
empty):

```
full 1
lopan\t1
n\t.\t\tdir\t\t0\t0\tshop
n\ta\t.\tfile\t\t0\t0\ta.txt
n\tb\t.\tfile\t\t0\t0\tb.txt
```

```
delta 1 2
node\tb\twritten
n\tb\t.\tfile\t\t0\t0\tnew.txt
```

**An index in parts.** The index of a big project is gigabytes of text, and
the window takes no answer over 1 GB. A source with the flag
`index-parts` is asked `index-delta HAVE\tMOST`: no answer should be much
longer than MOST bytes. If the index is, the source answers `full 7 more`
with as many records as fit, and the window asks `index-part 7` until an
answer says `7` without `more`:

```
full 7 more            the first part of version 7 follows
7 more                 answers index-part 7: a part, and it isn't the last
7                      the last one
```

Each part is a file of the index format, with that format's own first line,
and ends at the end of a record. The records may come in any order, those of a node
in different parts, too. The parts are all of the index as it was when
`index-delta` was asked: what changes in between is for the next one. If
a part is refused or doesn't come, the window keeps the map it has and
asks for the whole index again. A delta longer than MOST is better
answered as a whole index in parts. `index-delta`, `open` or `grain` ends
an index of which parts are still left.

An index that doesn't come is not an empty one. If the first is missing
(the connection ended, or the answer was not `ok`), the project isn't
opened, and the window says why. If a later one is, the map stays as it
was and the window asks again at its next look.

A node mark can say what kind of change it was, as a third field: `node
ID KIND`. The window lights the node in that kind's colour, for that
kind's time; the log names the kind:

| KIND | means | colour | sign | lit |
| --- | --- | --- | --- | --- |
| `new` | something came here | green | + | 14 s |
| `removed` | something went away from here | red, dashed | - | 14 s |
| `written` | changed in place, as a plain change | orange | a square dot | 14 s |
| `busy` | busy, with nothing new to see | grey | three dots | 2 s after the last delta that says so |
| `grew` | its size went up | blue | a triangle up | 30 s |
| `shrank` | its size went down | violet | a triangle down | 30 s |

The sign stands in the box's corner, for readers who don't see the colours
apart. A box too small for it is filled instead: `new` whole, `grew` its
upper half, `shrank` its lower, `removed` not at all.

Without a KIND the node's hash decides: another one than before is a plain
change, in orange, as a saved file is; with the same hash, or none, the node
gets its new records and isn't lit. So a source may send a node again
without calling it a change, and one that sends no hashes says a KIND. A
KIND the window doesn't know is a plain change. A KIND lights the node even
when its records didn't change: a source says `node ID busy`, with the same
records, on each delta while it lasts. Busy is no change for follow mode
or `c`, and goes in no log. What kind a container had is the source's to
say; the window works nothing out from its children.

A legend says what the colours and signs mean: a card left of the stats (or of the
lines and layers, when there are no stats), with a row for each kind that
lit something in the last minute. The plain change gets a row only beside
another kind. Clicking a row goes to the nodes lit with that kind, the
biggest first, one more each click. A row's tooltip says what the kind
means; a source can say what it means here, in a line of the refresh
answer, next to the say and stat lines:

```
kind  KIND  TEXT
kind  busy  filled and emptied, nothing new (GHC's nursery)
```

The window keeps the last TEXT for each kind; without one, the tooltip has
the meaning in the table above. Once after `open` is enough, and again if
it changes. A KIND the window doesn't know is left out.

A source that builds only what is in sight can say that a node did not
change but only came into sight, or went out of it, as a kind of its
mark: `node ID shown`, `drop ID hidden`. The window adds or drops it the
same way, but as no change: no glow, nothing in the follow log, nothing
for `c`, and no note that the map was updated.

**Who uses it.** The card of a selected box counts the lines that lead to
it. If there are none, it says that this isn't known from the map, not
that nobody uses it. If a line leads to a box further out, the card names
that one. So send an `e` record also where a box lies inside the one that
uses it: no line is drawn for it, but the card counts it.

**Layers made when they are asked for.** A source with values at hand sends its
[layers](layers.md) in the index (`layer:NAME`, `layer-ran:NAME`). One that
would first have to work them out, from a git log or by running a command, says
that they can be asked for, with an attribute of the root:

```
a  .  layer-ask:churn     tint
a  .  layer-ask:coverage  tint own
```

The value is the drawing, as for `layer:NAME`, and then words. `own`: it runs
a command that came with the project. A word that isn't known is passed over.
`layer-about`, `layer-low` and `layer-high` go with it as with any layer. There
is no `layer:NAME` yet: that one always means that the values are here.

```
layer  churn     1               fields, escaped as in the index
layer  coverage  1  user
layer  churn     0
```

The answer `ok` comes at once and says only that it was heard. When the layer is
made, a `refresh` says that something changed, and in the delta the root has
`layer:NAME` and `layer-ran:NAME` instead of `layer-ask:NAME`, and the nodes
their values. The nodes that changed in nothing else are marked `shown`: the
window lights none of them, says nothing of a change, and keeps their texts. A
text is kept if its node is marked `shown` and its hash is the same as before
and not empty. While the layer is wanted, the source makes it anew
whenever the project changed; until that has come, the values before it stay. After
`layer NAME 0` the root has `layer-ask:NAME` again, and the values go, in one delta.
A layer that failed, or has something to say, is a `warn` line of a refresh:
a phrase, and the layer's name as its ARG (`layer %.*s failed`). One that failed
without ever having had values is not wanted any more: it isn't run again until somebody asks
again. One that had values keeps them, is tried again with the next change,
and its failure is said once.

`user` in the third field says that a person asked. A layer with the word
`own` is made only then; without it the answer is `no`. The window
sends the word when somebody turns the layer on there, or a script of theirs
does. It may send it again by itself for one that was turned on in that window and is still on, after
another grain say, but never for one it only knows from something written down:
opening a project runs none of its commands. lopan-agent never sends it, and
refuses such a layer before asking. It is a statement and no lock: a program that
speaks the protocol by itself can say `user`, but it could run the command
just as well.

**Finding what is not on the map.** The search box looks through the nodes
the window has. A source that sends only what is in sight has more than
that, and can be asked for the rest: it says `find` among its flags in the
answer to `open`. One that doesn't is never asked.

```
find  MAX  WORDS                 how many at most; what was typed
0                                MORE
pod/shop/worker-564vc  worker-564vc  pod  shop > worker      ID NAME KIND WHERE [TAB [K [AT]]]
```

All of them are fields, escaped as in the index. WORDS is what was typed,
up to 160 bytes, in the case it was typed; what matches is the source's to
say. MORE is `1` when there are more than these, `0` when these are all,
`?` when that isn't known. Then a line for each, the best first: a node's
ID, its NAME, its KIND, and WHERE it is, for people to read. The window
shows them under its own hits, without those that are among these: one
that is on the map counts as well, as a source may look through more than
names. If a NAME or a WHERE has the words as they were typed, the window's
own hits that only have their letters go below the source's rows. A source
that can't look now answers `no` and why.

**A row on a page.** What a source knows need not have a box: a service
that failed is a line in the machine's overview. Such a hit says after
WHERE in which of the node's tabs it is, on which page (as the source knows
it when it answers), on the cell with which key: TAB, K and AT, as in a
link (SPANS, below). Picked, it opens the editor on that row. Send them
only for what has no node of its own. Without TAB the hit is the node.
Several hits may name one node, each another row. A window before 0.11
doesn't know the three: it goes to the node, or leaves the hit out if that
is on its map already.

- It answers from what it holds: while it looks, nothing else can be asked,
  so the map stands still. After 5 seconds the window says that it got no
  answer; what comes later is dropped.
- It neither matches nor returns what it hides as a secret. A hit on a
  value it doesn't show would tell that it is there. What the map would
  show is what can be found.

The reader picks one, and the window asks for it as it does for the
selection: **SEL in the view may name a node the window doesn't have yet,
which a search found, and a source with `find` brings it, with all it is
in.** When it has come the map goes there. If it hasn't after three
looks, the window says so and lets it go.

**Links to another map.** *Not out yet: no lopan asks any of this so far, and
it may still change.* What a box stands for in the world outside the map can be
said, so that another map open beside it in the same window lights what it has
of it. An address says it, a line: a kind, then its fields, escaped as in the
index.

| address | means |
| --- | --- |
| `file PATH LINE0 LINE1 [NAME]` | lines of a file, from 1, both included; `0 0`: all of it. PATH is whole, without `.` and `..`; one whose beginning isn't known has no `/` in front. NAME: what is defined there, its last name only, without template arguments; of a function without a name the one around it |
| `process PID START` | PID as this machine's `/proc` has it, START the 22nd field of `/proc/PID/stat` |
| `memory PID START ADDR LENGTH` | ADDR in hex without `0x`, LENGTH in bytes, at least 1. Not for what is moved about while the program runs |

A kind is only what would be there with no map open. One that isn't listed here
has a domain or a project of its own before it (`example.org/tree`): lopan passes
it on without knowing it. Fields after those one knows are left alone.

A source that takes part says so among its flags in the answer to `open`: `is`,
`where`, or both. It is never told which other maps are open, nor who asks.

```
is  ID  [TAB  K  KEY]             what does this node stand for, or this cell on page K of its tab?
file  /src/shop/cache.c  58  58  cache_put
file  /src/shop/main.c  12  12  main
```

At most 16, the nearest first: what a reader would call the place comes before
what led there. A function that everything goes through (one that only wraps
another) comes last. If it stands for nothing that can be named, the answer is one
line, `none TEXT`, with the reason: `none  no line is known: built without debug
info`.

```
where  500                        which of your nodes are these? at most so many. Then an address a line
file  /src/shop/cache.c  40  71  cache_put
0                                 MORE: 0, 1 or ?, as for find
at  0  block/7f31  0.25           which address, from 0; the node; how much of it (as `lit`); words
at  0  block/9a02  1  through
none  0  nothing alive from here  the place is known, and nothing of it is there now
```

- Two `file` addresses are the same place if the file is the same and the lines
  overlap. PATH in the question is spelled as the source itself spells it.
- A NAME helps where lines have moved. What is at those lines and has that name
  comes first. If there is no such thing, and exactly one of that name elsewhere
  in the file, it is that one, and the line ends in the word `moved`. Else the
  lines alone count.
- The word `through`: the same node has a nearer place in code of the program's
  own, one that isn't only a wrapper. However many library calls lie between, it
  isn't said for those.
- Words have a space between them, and one that isn't known is passed over.
- `none` is for a file the source knows: `nothing alive from here`, or `no code
  from these lines is in this program`. An address it doesn't know at all it says
  nothing about: that is no fault, and nothing is shown.
- An ID may be of a node that isn't on the map, if the source has `find`: it is
  brought as for a search.
- TEXT is up to 60 characters, in the source's words. It answers at once, from what
  it knows: if none has begun after 2 seconds it is dropped, and a source that was
  late three times in a row isn't asked again until it is opened anew.
- An address longer than 4096 bytes, or with a control character in it, is left
  out.

A program built on another machine, or in a folder of its own, knows its files by
paths that aren't here. A source with such paths says so by an attribute of the
root, `a . paths WORD`; WORD is another whenever the list is another.

```
paths  2000                       the files its `file` addresses may name, at most so many
479                               how many there are
/build/shop/src/cache.c           and those, a line each, escaped as a field
```

If there are more, it sends some from all over the list, not the first. lopan
finds out which folder there is which folder here. The source doesn't hear it and
has nothing to do for it. (This list is asked for seldom, and waited for up to 10 seconds.)

A map of files (the flag `files`) needs none of this: lopan answers for it, from
its nodes and their lines. All of it is optional: a source without the flags is
never asked.

**What a program offers to do at a place of another map.** *Not out yet, and it
may still change.* A debugger can halt at a line, whichever map shows that line.
A source says what it can do with an address by attributes of the root, a WORD
of its own for each:

```
a  .  offer:halt    file  Halt when this line allocates  !halt
a  .  offer:unhalt  file  Don't halt here any more  halt
```

The value has fields of its own, KIND, TEXT and (optional) ONLY, with tabs
between them, and is escaped as any value is: a tab in it is written `\t`. A box
or a line in the editor of any map open in the same window that stands for an
address of that KIND has TEXT as a row in its menu, with the name of the program
that offers it.

- ONLY is the sign of a mark (below): the row is there only where this source
  has such a mark. With a `!` before it, only where it has none. So one row can
  take the place of the other. A box counts if a mark lies anywhere in its lines.
- For a box the lines are all of its own, for the editor the one with the cursor.
  TEXT should fit both.
- WORD, and the sign in ONLY, are up to 24 letters, digits, `-`, `_` and `.`.
  TEXT is up to 40 characters, in the source's words. Up to eight offers, sorted
  by WORD; more are left out, as is one that isn't written like this or has a
  control character in it.
- Several addresses may fit: the first of that KIND is sent, which is the
  nearest, and it is the one that ONLY is about.

```
do  halt                          the row was clicked. Then the address, a line
file  /build/shop/src/cache.c  40  71  cache_put
1  halts in cache_put             done or not (1 or 0), and a message
```

PATH is spelled as the source itself spells it, as for `where`. If lopan can't
tell which folder there is which folder here, the row isn't offered; nor is it in
a file that isn't among the source's `paths`, if it named them all. The message
(up to 200 characters) is shown at the foot, also when it was done. There is no
undo: what can be taken back has an offer of its own for that. A `do` is asked
once: if no answer comes within 10 seconds, the window says that it isn't known
whether it was done, and doesn't ask again.

Only picking the row sends a `do`. Nothing that another map's source says can
lead to one, and an agent has no word for it and isn't told of offers or marks.

**Marks at places of another map.** *Not out yet, and it may still change.* What
a source has to show at a line, whoever shows that line, is an attribute of the
root for each:

```
a  .  mark:thread-1  here  stands here  file  /build/shop/src/cache.c  58  58  cache_put
a  .  mark:halt-3    halt  halts here   file  /build/shop/src/cache.c  12  12  main
```

The value is SIGN, TEXT, and an address with all its fields, with tabs between
them and escaped once more as above. NAME (`thread-1`) is the source's own: the
same mark keeps it wherever it goes.

| SIGN | means |
| --- | --- |
| `here` | a program stands there, or a thread of it |
| `halt` | it halts if it comes there |

A SIGN that isn't known is drawn as a plain dot. Each is drawn beside the line in
the editor and on the smallest box on the map that has it; several at one place
are one sign with a number. TEXT (up to 60 characters) and the program's name are
in the tooltip.

- A mark goes, comes or moves with the root's attributes in a delta, and the root
  is then marked `shown` (above): nothing glows, and the follow log says nothing.
- If `here` is new or has moved and its place is out of sight, the map beside
  goes there; if it is in sight, nothing moves but the sign.
- If the lines have moved, the name in the address decides, as for `where`.
- Up to 200 marks, sorted by NAME; more are left out, and the window says so.
- A mark is no line of the answer to `refresh`: a window that doesn't know the
  word would show it as something said.

A source with offers or marks and none of the flags `is` and `where` is fine:
each is asked, or read, only for what it has.

**Files.** A file's text comes with what is said about pieces of it and
its changes, in a `t` record:

```
t  ID  TEXT  SPANS  HUNKS  [K  [TAB  [panel  KEY  [N  [shown]]]]]
```

each part escaped as an index field: TEXT the file's bytes, SPANS a line
per span (below), HUNKS a line per change (`LINE0 LINE1 ONLY_REMOVED
OLD`). K is there when the text is page K of the node, and TAB when
it is that of one of its tabs (below), not the node's own. The map never waits for a text: what it would draw but
doesn't have yet, it draws as grey lines, and the window asks for all of
those at once, `files` with an id a line (escaped as a field), on its
other thread. Every line asked gets a `t` record, in the order asked,
with empty parts when there is nothing.

A source can also send files before they are asked for: `t` records in a
delta or a whole index. A source that builds what is in sight sends the
files of what it just showed this way, so opening a region costs no round
trip at all. The window keeps a file until a delta names its node.

**Spans.** A line of SPANS says something about a piece of the text:

```
LINE  COL  LEN  CLASS  [KEY  [NOTE  [DST  [EDIT  [PAGE  [TAB  [K  [AT  [SHOWN]]]]]]]]]
```

LEN bytes at LINE COL, both from 1. The fields after are what is said;
all but CLASS may be left out from the end, and any may be empty.

| field | means |
| --- | --- |
| CLASS | its colour, a number: 1 comment, 2 string, 3 number, 4 keyword, 5 type, each as the theme paints it in code; 6 a heading, on a page or a panel; on a page the last one that begins a line stays in sight above what is under it, as a table's names of its columns should; empty, or one the window doesn't know: none |
| KEY | spans with the same key are one thing, a cell: in the editor the cursor goes from one cell to the next, and those of one key light together (a byte's hex digits and its character). On a tab a key is the same from one asking to the next, on every page of it: the reader is kept on a cell by it |
| NOTE | what it is, shown at the foot of the editor while the cursor is on it |
| DST | a node's id: clicked, the map goes there and the editor with it. It may be one that isn't on the map: a source with `find` is then asked for it as for what a search found (SEL, above), and TAB, K and AT hold when it has come |
| EDIT | an id the source takes in `edit`: the cell can be changed from the editor (below) |
| PAGE | with DST: the page of that node to land on, one of its `pages` |
| TAB, K, AT | with DST: into which of that node's tabs, at which page of it (as the source knows it when it writes the link; empty: where the tab opens), on the cell with which key. If that cell isn't there, on the first |
| SHOWN | the word `shown`: something is hidden here, and the reader can have it shown (The panel, below) |

A line with only a CLASS is a colour and nothing else: most spans are.

Spans may overlap, and for each field the narrowest span that covers a
piece and has the field says it. So a link is one span over a pointer's
eight bytes, and the cells of the bytes under it need not repeat it. A
cell without a note says what the first span of its key with one says (so
a field's note is sent once, not with each of its bytes); if its key has
none, what the narrowest wider span over it says.

Each field of a span line is escaped as an index field, the lines are
joined, and the whole of SPANS is escaped once more as a field of the `t`
record.

A node's own text on the map shows the colours; keys, notes and links are
for pages.

**What can be copied.** A node's id and name are the map's, and often no
use elsewhere. What other programs know it by (a path, an address, a
command) is said by an attribute for each, `a ID copy:WHAT VALUE`, and is
a row *Copy WHAT* in the menu of a right click, the root's too.

- WHAT is the source's own word, up to 24 bytes, shown as it is; only
  *Copy path* and *Copy name*, which lopan has itself, are in the
  window's language. Up to six rows, sorted by WHAT; more are left out.
- VALUE is one line. It is likely to be pasted into a terminal, and a
  source may be another machine: one with a line's end or any other
  control character in it isn't offered at all, not even a part.
- `copy:name` stands in place of the name on the map, which may hold more
  than the name, or only its last piece. The editor's title says it, too.
- What may be a secret isn't sent.
- It goes over the wire for each node: send what can't be made from the
  id.

**What it is.** A node's kind (`dir`, `file`) says how its box is drawn.
What it is to people is said by an attribute, `a ID what pod`: a word or
two, up to 40 bytes. The editor's title says it after the name, and the
card of a node in place of its kind.

**Pages.** A node can have more than its box should hold (a long log, a
big chunk of memory): an attribute says how many pages there are beyond
its text, `a ID pages N`, and may change with any delta. Selected, the
node shows a button by its box to unfold them; the pages are read in a
window, the editor, at the size of the screen whatever the zoom. While it is open it follows the selection, as a magnifier
would. Each page is asked for as it is shown, a line `ID K` of `files` (K
from 1 to N), and answered with a `t` record that ends in K; the window
keeps only the page it shows, and the node's own text is left as it was.

**A page begins with what matters most**, as the source sees it: what is
wrong, what is largest, what is nearest to its limit. Whoever reads it may
stop after the first lines. A log runs from the oldest to the newest
instead, and says with the flag `end` (Tabs, below) that the reader should
begin there. A table of happenings may begin with the newest.

A page of something live changes, and a source can't always tell which
pages did. So while the editor is open, every refresh that says something
changed is followed by the page shown being asked for again, and the
reader stays where they were. That is a page's size on the wire each
time, for as long as the editor is open. Not while paused; and a page
asked for during a pause is read as things are then, unless the source
kept it.

**Tabs.** A node that can be read by topics (a log, events, a
configuration) says so in an attribute, `a ID tabs VALUE`: a line for
each, in the order they are shown.

```
NAME  PAGES  [SAYS  [FLAGS]]
```

Each field is escaped, the lines are joined, and the whole is escaped
once more, as SPANS are.

| field | means |
| --- | --- |
| NAME | what the tab is called, and what it is asked for by: not empty (nor longer than 120 bytes), once in a node, the same in every language. The same name on another node is the same topic: the window stays on it when another node is selected, if that has it |
| PAGES | how many pages this topic has; at least 1. A log runs from the oldest page to the newest and has the flag `end`; a table of happenings may begin with the newest |
| SAYS | a few letters beside the name, known before anybody opens it: `981`, `none`, `can't be read` |
| FLAGS | words, a space between them. `first`: a window opened on this node opens on this tab, not on the first of the row; one already on a topic the node has stays on that. `end`: what matters is at the end (a log). It opens at the end of its last page, and the reader who is at the end stays there as it grows. A page before that is opened at its end, too, but for one read on to from the page before it. `panel`: there is more to say about what is on it (below). `parts`, with `panel`: the panel is in parts (below). `tint`: the cells of one KEY stand on a ground of one tone, by turns, anew after a heading and in each row of a table, on the page and in its panel (a chunk's bytes, field by field). `aside`: titles may stand beside what they are over (below). `find`: the source can look through all of the topic, not only the page that is here (below). `find-seen`, with `find`: it finds by nothing but what the pages show, so that nobody learns there what is hidden (below). A word the window doesn't know is passed over |

A page of a tab is asked for by a line `ID K NAME` of `files`, K from 1
to PAGES, and its `t` record ends in K and NAME. Nothing of a tab is
asked for before it is opened; while it is open it is asked for again as
any page is (or by CHANGED `2`, above), and the reader stays on the same cell (by its key), else on
the same line. A change of PAGES or SAYS is a change of the node, and
costs one: so not every line of a log is counted, nor every row.

On a tab with the flag `aside`, a title is a line whose first letter is a
heading (CLASS 6) and that is not all heading: a chunk's type, then its
address and size. Where the window has room, it may stand at the right of
the line below it, all of a page's in one column; else each has a line of
its own, as sent. It isn't kept in sight above what is under it, as other
headings are.

**Looking through all of a tab.** The editor's search looks through the page
that is here. On a tab with the flag `find` the reader can have the source
look through all of it: Enter where nothing on the page matches, Ctrl+Enter
or a click where something does. The window asks in `files` by a line

```
ID  K  NAME  find  TEXT
```

TEXT as it was typed (up to 120 bytes), K from 1. What it means is the source's to say: a
piece of a line in a log, a key or `column value` in a table. The `t` record
ends in the same fields, and may have one more, PAGES: how many pages the
answer has (without it, one). It is a page like any other, with colours, keys,
links, values that can be changed, and a panel, whose KEYs mean what they mean on the tab's own pages.

The page says itself what it is: what was looked for, how many were found
and whether that is all of them; that nothing was found; or why the source
didn't look (it would take too long, or TEXT can't be read), and what can be
asked instead. It is never empty. A source that is still looking says so on it, and
CHANGED `2` when there is more. The window asks for it again as for any
page, with the same TEXT, turns its pages, and goes back to the page and the
cell the reader came from when they end the search (Esc). To open another tab or
box, or to follow a link, ends the answer, too.
If a tab hides something, whoever searches could try guesses at it: `column
value` that finds a row says that the value is right. The person at the window
may; an agent that the user lets read the map may not. So lopan passes
an agent's search on only where the tab has the flag `find-seen`: there
the source looks at nothing but what its pages show, and what is hidden is not
found, whatever TEXT is. Without the flag the agent is told to read the pages.
A tab of one page needs neither flag for that: lopan asks for the page and
looks through its text itself. So a page that doesn't have all there is says
so in its first lines.

TEXT may be private: a source keeps it nowhere. Nobody is asked while the
words are typed, and a source without the flag never.

**The panel.** On a tab with the flag `panel`, more can be said about a
cell than its note has room for. When the cursor has rested on one for a
fifth of a second, the window asks for it in `files` by a line

```
ID  K  NAME  panel  KEY  [N]
```

KEY that of the cell; empty, where the cursor is on none: the tab as a
whole. N is there only if several cells of the page have that KEY (two rows
may look the same), and says which, from 0 in the order of SPANS. When a link has brought the
reader to a cell (AT), it is asked for at once. The `t` record ends in the
same fields (N may be left out), and its TEXT and SPANS are the panel: colours, headings, links and values that can be
changed, by the rules of a page. There a link or a value needs no KEY for
the cursor to stop at it. A KEY there that a cell of the page has, too, means
that cell (a field's name and value, and its bytes): with the cursor or the
pointer on either, both light. It is shown beside the page, or beneath it in a
narrow window, its lines wrapped to its width: what follows of a value
stands under it, where two spaces or more part it from its name. Lines
of three columns or more, parted so, are a table: they are not wrapped,
nor the lines of two columns that stand with them, and the panel scrolls
sideways. An empty TEXT: nothing to say, which the window says in its place.

On a tab with the flag `parts`, a line of the panel that is all heading
(CLASS 6, from its first letter to its last) and has no columns begins a part, and the
window may show the parts as tabs, called by that line. What stands before
the first is seen with each, and one with nothing under it is left out.
The window stays on the part the reader chose, by its name, from cell to
cell and box to box; where there is none of that name it shows the first.
So what says most about a cell comes first.

There, a table is a line that is all heading and has columns (three or
more, two spaces or more between them), and the lines under it up to an
empty one. Lines of it
that begin further in than the row above belong to that row, and the
window may fold them away: the source sends them all. A row is known again
by the KEY of its first cell, or by its first column.

**Showing what is hidden.** A source that hides a value (a password in a
row) says in the panel that it does. If the reader may see it, the span of
that word in the panel, or of the cell on the page, has the word `shown` as
its last field. Enter or a click on it asks for the panel of that cell with
one field more:

```
ID  K  NAME  panel  KEY  N  shown
```

Better mark the word in the panel than the cell on the page: on the page
the click that only chooses a row would show the value at once.

N is empty where no other cell has that KEY. The `t` record ends in the
same fields, and its TEXT has the value. It is seen in the panel only, never
on the page. While the cursor stays on that cell, the window asks so again
as it does for any panel. With the cursor on another cell, or another page,
tab or box, with Esc or the editor closed, it asks without the word, and
forgets the text. (While something is being typed, the first Esc ends
that, and the next one hides.) A source answers a question without it with the value
hidden, whatever was asked before.

The value may be copied from there, as the reader's own doing. Else neither
side writes it down: not into a log, a file, or anything kept for the next
time; and the window doesn't give it to a script or an agent: with
`--script` its letters are stars, in the state, in a copy and in a
picture. A window that doesn't know the word never asks: there it stays
hidden.

If the cursor has gone on, the answer is dropped, and the cell it is on
now is asked about. So KEY, with N, has to say by itself what the cell
is, whichever page came last. When what is read is asked for again (above),
the panel is, too, after the page, and the reader stays where they were
in it. While a value is typed, no other cell is asked about. A source
answers at once with what it knows; what takes longer it says is still
being looked for, and says CHANGED `2` when it is there.

A window that knows tabs doesn't look at the `pages` of a node that has
some. One that doesn't know them (0.9.0 and before) shows `pages`, so a
source that is to be read there, too, goes on giving that number and
answers `ID K`: its topics, one after the other. A source without tabs
is never asked for one.

**Changing a cell.** A cell whose span has an EDIT id can be given a new
value from the editor: `e` on it, the value typed at the foot of the
window (its border red meanwhile), Enter. The window sends the operation
any edit is (docs/edit.md):

```
edit
write  EDIT    TEXT
```

Its fields are those of any `write`: the third, the hash, is there and
empty (`write \t EDIT \t \t TEXT`). EDIT is the id as the source gave it
when `e` was pressed: the window doesn't make it up or take it apart. It
is that id that is sent at Enter, whatever is under the cursor by then. If the page comes
anew while the value is typed, the typing goes with the cell that has that
same id, wherever it is now; if no cell has it (the value changed, the row
went, another page or place is shown), the typing ends, nothing is sent,
and a note says so with what was typed (nothing is said if nothing was). A source that should refuse a write to
something that has changed since it was shown puts what it needs for
that in the id (a checksum of the bytes as they were). What TEXT means is
the source's to say: `ff` for a byte shown as `3e`, a number for a field
shown as one. The answer is an edit's: done or not, a message (shown when
it is refused), and the operation that undoes it, which `u` sends back.
After an edit or an undo the window asks for the page it shows again.

Two things a source of live memory can't promise: `paused` freezes what
it shows, not the program, so a write lands in a running process; and
what was shown may have moved or gone by the time it is written, which
is what the check in the id is for.

Clicked, the window has the keys until Esc or a click elsewhere: arrows
or h j k l move the cursor (from cell to cell where the page has cells,
passing over lines without any; letter by letter where it has none),
Page Up and Page Down or Ctrl+P and Ctrl+N turn the page, digits and
Enter go to a page (or click the page number). `[` and `]` still go back
and forward through what was looked at, and the window follows. Text is
selected by dragging or with Shift and the arrows, a word by a double
click; Ctrl+C copies it, or the cell under the cursor when nothing is
selected.

**Which source.** By default the other end is lopan (`lopan serve`). Any
other program that answers these questions can serve a place in lopan's
stead; it is named on the command line by its own name:

```sh
lopan PLACE                     # lopan reads the directory PLACE
lopan HOST:path                 # lopan on HOST reads it there
lopan PLACE --with PROGRAM      # PROGRAM here shows PLACE
lopan HOST:path --with PROGRAM  # PROGRAM on HOST shows it there
```

`HOST:path` is always a machine, as scp writes it: a remote the settings
describe (`remote.HOST`), or a host ssh reaches as it is. PROGRAM is a
program on the PATH, or a path; lopan runs it as `PROGRAM serve` and
talks to it on its stdin and stdout. What PLACE means is the source's to
say: a directory, a program to run, a process. A short name of your own
for a program is a line in the settings, `source.NAME PROGRAM`, and
`--with NAME` then means it; lopan itself knows no source by name.

**The same protocol, first.** Before it asks anything else the window
asks `hello` with the number of the protocol it speaks; the source
answers with the number it speaks and, if it likes, a name for itself
(`3`, `lopan 0.9.0`). If the numbers differ the window stops there and
says so in plain words, and nothing has been opened: a source that starts
a program on `open` has started none. A source that doesn't know `hello`
is told to be older than this protocol.

**Arguments for a source.** What comes after `--` on the command line is
the source's, not lopan's:

```sh
lopan PLACE --with PROGRAM -- one "two words" --three
```

Each argument is a field of `open` after DIR and GRAIN, whole, so one may
hold a space. The window keeps them with the place: they go again when it
opens the project again (from the list of recent ones, or at another
grain). lopan's own server takes none, and ignores any.

**What could be opened.** *Not out yet, and it may still change.* The page of a
new tab shows, beside the projects opened last, what each program that draws maps
could open now: a running program, a cluster, this machine. After `hello` it is
asked `places`, in place of `open`:

```
places  20                                                   at most so many
shop-server  up for 3 h, 412 MB  attaches  1234              a line each: NAME SAYS OPENS PLACE [ARG...]
staging  9 namespaces    /  --context  staging
```

- There are tabs between the fields, and each is escaped as in the index. PLACE
  and the ARGs are what one would type: `lopan PLACE --with PROGRAM -- ARG...`.
- NAME and SAYS are up to 60 characters, in the source's words. SAYS may be empty.
- OPENS is what comes of a click: `starts` a program, or `attaches` to one that
  runs. Empty: it only reads. The row says so, in the reader's language. A line
  with another word is left out.
- What is most useful comes first. An empty answer: there is nothing now.
- A source that doesn't know the word answers `no`, as to any question before
  `open` that it can't answer. It needs no flag, and isn't asked again as long as
  the window runs.

Asking is only looking. A source that is asked changes nothing, starts nothing,
attaches to nothing and asks no other machine, no cluster and no database: it
names what this machine knows at once (its processes, the contexts in a
settings file). Whoever sees the page sees the names, so there is no command line
of a process in them and no password. An ARG that shows hidden values or allows
changes is never among them: that is for the reader to type.

What the window does:

- It asks the programs that `lopan sources` lists, those on this machine that a
  recent project was opened with and those the settings name, and no others. One
  given by a relative path isn't asked: from here it might be another program.
- It asks up to 8 at once, each in a process of its own, when the page comes up.
  The page waits for none. One that hasn't answered within 2 seconds is ended;
  late three times in a row, it isn't asked again.
- A line is left out if NAME or PLACE begins with `-`, if PLACE could be read as
  `HOST:path`, or if PLACE or an ARG has a character in it that can't be seen or
  turns the writing. A local file with a colon in its name is given by its whole path.
- Nothing is opened without a click, and then by the program that said the line,
  on this machine, whatever the ARGs are.
- The answer is kept nowhere: not on the disk, in no log, and no agent is told.

**A source describes itself.** The other end doesn't have to be lopan.
Anything that answers these questions is a project to the window: a
plugin that maps something other than source files (a process's memory,
say). A source says what it does differently in the
flags, the optional third field of its answer to `open`, as words
separated by spaces (a word the window doesn't know is ignored):

| flag | what it means |
| --- | --- |
| `layout-given` | the source places every box itself: the index has a `b` record for every node, sized as docs/format.md says a box is (`b`: how big a text leaf's box is), and the window uses them as they come, after every refresh too. lopan lays nothing out (unless a node has no box) and keeps no layout of its own for the project |
| `boxes-relative` | a `b` record's x and y are from its parent's corner, not the map's: the window adds them up. Moving a container then changes only its own record, not its children's, so a delta stays small |
| `in-sight` | the source builds only what is in sight, from the view a refresh carries: paused, it is still told the view (below) |
| `find` | the source can be asked for what is not on the map, and brings what is then selected (above) |
| `can-halt` `can-halt:ask` | what the map shows, a running program, can be made to stand still while the window is paused (below). `:ask`: others may be waiting for it, so the window tells the user first what that may do |
| `is` `where` | *not out yet:* it takes part in links to another map: it says what a node stands for, and which nodes an address is (above). Each by its own word |
| `lit` | at another grain the source says where what was selected is in the new cut (below) |
| `index-parts` | an index too long for one answer can be had in parts (above). `lopan serve` says it |
| `files` | the map is of files: a node of kind `file` is one, its id is the path under ROOT, and its hash that of its text. The window then opens it in the reader's own editor (`e`; on another machine by `remote.NAME.editor`), copies locations as `path:line`, offers labels (`l`), groups (`G`) and lopan's own layers, and says how many files a look has read (PARSED) |
| `edit-move` `edit-rename` `edit-remove` `edit-new` | the reader may change the map by these operations of docs/edit.md, each by its own word. The window offers the key and the row in the menu only for those that are there. A value on a page (`write`) needs none of them: its span says that it can be changed. The undo is what `edit` answered, and needs no word either |
| `edit-many` | an `edit` may have several lines, if each is one of the file operations an undo is written in (`put`, `del`, `mkdir`, `rmdir`; docs/edit.md) and of a path of its own: they are done all or not at all, with one answer and one undo. Without the word the window sends them one by one |

`lopan serve` says `files` and all four `edit-` words. Before 0.11 it said
none of them, so if the other end calls itself `lopan` in its answer to
`hello` and doesn't say `files`, it is taken to offer them all.

The fourth field, GRAINS, lists the ways the source can cut its map, as
words (`address site owner`). The window's detail picker (`g`) then
offers those names, by number. Empty, or only words out of `file`,
`interface`, `def` and `block` on a map with the flag `files`: they are the
ones lopan has names for in the reader's language, and it offers them so.

The window remembers the grain its reader picked for a place, and asks
for that one in `open` the next time. GRAIN may also be a word the source
doesn't have: lopan's own (`def`, `file`), one it can't do this time, or
nothing. Then nobody has picked one it can show: it opens on the grain
that shows most, and puts that first in GRAINS, which is how the window
knows. The reader's choice isn't forgotten by this.

The fifth field, MISSING, is for the grains the source has but can't show
this time: a line each (the field is escaped as any other), the grain's
name, a space, and what would make it possible, in the source's words:

```
type build the program with -g
owner start it as root
```

`g` lists them pale under the others, with those words, and they can't be
picked. Keep the words short, 60 characters or so: longer is cut. A name
that is in GRAINS too is taken as one that can be had.

The sixth field, FOLDERS, names the folders of this machine that the map
belongs to: whole paths, a line each, 16 at most. A running program's could
be where its code is, a cluster's where its configuration is. The user can
write to any agent's session from any map ([agents.md](agents.md)), and
those that work in such a folder, or around it, stand first in the list.
That is all it does: it chooses nobody. Leave it out if you know none;
`/`, and what is no folder here, is passed over. What a source on another
machine says is meant for the agents there. A window before 0.11 doesn't read the field. It is not
kept in the map, so an exported page doesn't have it.

**What is chosen stays lit.** Something selected in one grain is often in
many places of another: all of one owner's blocks, by address. To a
source with the flag `lit`, `grain` brings a second field, CHOSEN: the id
of what is selected, as the grain before had it, or empty. The source then
marks where it is in the new cut, with an attribute of each node:

```
a  ID  lit  SHARE
```

SHARE says how much of the node it is, from 0 to 1: 1 for a block that is
all of it, 0.25 for a box a quarter of which is. A box is marked by its
source, as what is in it may not be on the map yet. The lines
come with the index and its deltas like any other, so they can follow
what comes and goes. The window outlines those nodes until the reader
selects something else or presses Esc; the source needn't be told, and
may leave the lines until the next `grain`.

An id of CHOSEN that the source doesn't know (it was started again, the
box is gone since) is passed over: `ok`, and nothing marked. Never `no`,
which would open the map again.

If the new cut has a node with the id CHOSEN, the window selects that,
and draws no `lit`. So an id has to mean the same thing in every grain
that has it: two grains that cut differently give their boxes different
ids (`owner/main`, `type/main`). And if the reader selected nothing since, the next
`grain` brings the same CHOSEN again, an id of a cut further back: a
source keeps what it stood for until a `grain` brings another. A source
without the flag loses nothing: the map comes with nothing selected, as
before.

**Paused.** Space pauses the window, so the map stays still to be read:
nothing changes on it, nothing comes into the log, follow mode doesn't
move it. For a project on this disk, and for a source that sends the
whole map (`lopan serve`), the window simply doesn't look while it is
paused: it already has everything. A source that says `in-sight` builds
the map from what is in sight, so it must still be told the view, or
zooming in would find nothing. The window keeps asking it `refresh` with
the view, each with the word `paused` in its flags, until Space is
pressed again. From the first refresh that says `paused` to the first
that doesn't, the source answers from its state as it was at the pause:
what the view opens comes as `node ID shown` and `drop ID hidden`, and
its files as usual, but no other changes, nothing said, and its stats as
they were. The first refresh without `paused` says CHANGED 1, and the
delta from the version frozen to the live one brings what changed
meanwhile.
The source should keep its own state going while paused and answer from a
copy taken at the pause, rather than hold events back to replay: what that
costs is then the size of its state, however long the pause.

**Paused, and the program held.** With the setting `pause` at `program`,
Space also stops what the map shows, if the source says `can-halt`. The
window then sends `paused halt` instead of `paused`. The source holds the
program when the words first come, looks anew, and says CHANGED 1: the map
is of the very moment the program stands in. Each answer to a refresh with
`halt` has a fourth field on its first line:

```
CHANGED  MS  PARSED  HALT
```

HALT is `halted`, or a sentence why not ("gdb (pid 41) holds it already").
The window shows that the program stands still only while it says `halted`,
else the sentence. A source tries once in each pause; a pause that began
without `halt` stays without. The program goes on at the first refresh
without `halt`, at `open` and at `quit`; `grain` keeps it held. It must
also go on when the source ends, however that happens, and when nobody has
asked anything for some time, since the end of a connection may go unseen.
heappopotamus takes 30 s. The window asks about every 800 ms while it is
paused so.

When Space ends such a pause the window writes the `refresh` without
`paused` at once, also while the source is still at another answer: one
question ahead at the most, and only this one. The answers come in the order
of the questions. The one it is at may be cut short, so that the program
needn't wait for it.

**Halted by itself.** A source can also halt because something happened that
the user asked it to watch for. It says so in the answer to any refresh,
with or without `paused`, and again in each while it stands:

```
CHANGED  MS  PARSED  halted  WHY  PLACE
```

WHY is a sentence of at most some 100 letters, PLACE a node's id; either may
be empty. The window pauses then, whatever the setting says and without
asking, goes to PLACE and shows WHY; its next refresh says `paused halt`. If
none comes, the program goes on by itself after a while, as above. So that
the source knows whether a window understands this, one that does says
`can-halt` in the flags of its first refresh, to a source that said it.

**The connection is a session.** At another grain the window asks `grain
NAME` on the connection it has, and the source keeps whatever it holds
(an attached process, what it learned). The next `index-delta` is whole.
Only if the source answers anything but `ok` does the window open it
again with the new grain, sending the ROOT of its answer to `open` back as
DIR; a source should answer with something it can open again, such as
the path it was given. `lopan serve` changes grain in place.

`tests/test-source.c` is a small source whose map is a file, used by the tests.
What the window asks of it, each way it can be, is kept in
`tests/golden/expected/remote-window.txt`.

The two ends must speak the same protocol (`hello` says which). One that
speaks another is refused with a message, never misread.

**What a source can rely on.** This document and docs/format.md are the
whole of what a source needs: the questions, the records, and how big a
box is. Until lopan 1.0.0 the protocol may still change. A change that
the two ends could misread each other over comes with a new number in
`hello`; something a reader can leave alone without harm (a new attribute
of the root, as `layer-colour:` was) needs none. From 1.0.0 on, a source
written to a protocol number keeps working with every lopan that speaks
that number.

## What stays here

The layout, labels, pins, searches and groups are kept on this machine,
in a directory of its own for each remote project (keyed by the remote's
name and the root there, so reaching it another way keeps the map):

```
~/.local/state/lopan/remote/<name>-<hash>/
```

That directory is what `Proj_Root` gives for a remote project. An HTML
export is written there. It is the project's name in the inbox of this computer, too; agents
on the other machine have theirs there.

A source on this machine that says `files` is no remote project in that
sense: its ROOT, if that is a directory here, is the project's root as if
lopan had opened it itself, so what was kept for it before is found.

## What works

- Opening `NAME:path` from the command line, the recent list keeping it,
  and errors said plainly ("… was not found on workshop: set
  remote.workshop.lopan …", "… is not a directory there").
- The map, code with its colours, git changes, refresh when files change
  there, and every edit (move, rename, remove, new file) with its undo.
- The saved layout, labels and pins, kept here.
- A source that has ended, or a connection that is gone, is said over the
  map, and `F5` opens it again. One that owes an answer for over five
  seconds may only be slow: that is said, a first `F5` says what a second
  one does, and the second ends it (SIGTERM; on Windows at once), with
  what it runs, and opens it again. While an edit is under way it can't be
  ended so.

Tested two ways. lopan-code's `tests/remote-golden.sh` keeps the protocol itself as it
is spoken. A property (`tests/ways.c`) opens random projects through a
stand-in transport (`env` in place of ssh) and checks that the index,
texts and colours are what a local reading gives, and that edits made
through it and their undo leave every byte as it was.

## Not done yet

- **Getting lopan there.** It has to be installed on the other machine.
  A `lopan remote install HOST` could copy a static build for that
  machine's system and processor to `~/.local/bin`.
- **The labeller** reads files here. It should ask for the text, or run there.
- **Imports list** (`Proj_Imports`) isn't asked yet.
- **The window here on Windows**: another machine is reached with `sh -c`,
  which Windows has only with MSYS2 or Git for Windows. A source on this
  machine is started without it if there is none, unless it is a script.
- **Big projects.** Only what changed crosses the network, but the window
  then reads its whole index again and builds the map anew: about 90 ms
  for 50,000 nodes.
- **A slow link.** One question at a time: a refresh in progress holds the
  connection, so files the map lacks meanwhile wait for it (drawn grey
  until then).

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
