# Protocol 3: a draft

Not built. This is a proposal to read and argue with: what would change
from protocol 2 (`docs/remote.md`), why, and what each side would have to
do. Nothing here is decided until it moves into `docs/remote.md`.

## Why

Protocol 2 grew by one feature at a time, and it shows in five places:

1. Four marks in a delta where two would do (`shown` and `hidden` repeat
   `node` and `drop`).
2. Four ways to say something about a piece of text (colours, links,
   cells, changes), two of which work only on pages; and `page`, which is
   `files` with a number.
3. Two questions, `pause` and `resume`, for one bit of what the window is
   looking at.
4. A question, `touch`, whose only effect is on the next `refresh`.
5. Fields in the answer to `open` that only lopan's own server can fill,
   and a flag for every other source to say so.

The next feature wanted, changing a value from the pager, would have
added a fifth thing to (2). Better to settle (2) first.

Protocol 3 has fewer questions (7, from 11), one way to mark text, and
nothing in it that names a particular source.

## The questions

| asked | answered | from protocol 2 |
| --- | --- | --- |
| `hello N` | PROTOCOL [WHO] | new |
| `open DIR GRAIN [ARG...]` | ROOT NAME FLAGS GRAINS | two fields fewer (5); arguments as fields |
| `refresh` | CHANGED MS PARSED, then `say`, `stat`, `kind` lines | its body changes (3, 4) |
| `index-delta HAVE` | `full V` or `delta HAVE V`, then records | marks change (1) |
| `files` | a `t` record for each line asked | takes pages too (2) |
| `grain NAME` | `ok` or `no` | same |
| `edit OP` | done or not, the undo, a message | may name a piece of text (2) |
| `quit` | | same |

Gone: `page`, `pause`, `resume`, `touch`.

## 1. Marks in a delta

Two marks, each with an optional kind:

```
node  ID  [KIND]
drop  ID  [KIND]
```

`shown` and `hidden` become kinds: `node ID shown` is a node that came
into sight, `drop ID hidden` one that went out of it. Both are no change:
no glow, nothing in the log, nothing for `c`. The other kinds (`new`,
`removed`, `written`, `busy`, `grew`, `shrank`) stay as they are.

## 2. Text, and what is said about pieces of it

### One record for any text

```
t  ID  TEXT  SPANS  HUNKS  [K]
```

K is there when the text is page K of the node, not the node's own text.
The window keeps a page apart from the node's text, as it does now.

### `files` asks for either

A line of the question is a node's id, or its id and a page:

```
files
src/a.c
map-555555554000  3
```

Each line gets one `t` record, in the order asked. `page` is gone.

### Spans

SPANS has a line for each piece of the text that something is said about.
What is said is in fields after the place; all but CLASS may be left out
from the end, or left empty:

```
LINE  COL  LEN  CLASS  [KEY  [NOTE  [DST  [EDIT  [PAGE]]]]]
```

| field | means | was |
| --- | --- | --- |
| CLASS | its colour, as now (a number); empty: none | a PAINT line |
| KEY | pieces with the same key are one thing: the cursor goes from one to the next and they light together | a `c` record |
| NOTE | what it is, shown while the cursor is on it. Empty: the first note of its key | a `c` record |
| DST | a node's id: clicked, the map goes there | an `r` record after a page |
| EDIT | an id the source takes in `edit`: the piece can be changed (below) | new |
| PAGE | with DST: the page of that node to land on (a pointer into the middle of a big node) | new |

A line with only a CLASS is exactly a PAINT line of protocol 2, so most
of what a source sends (colours) doesn't change at all. A piece can have
several things said at once: a pointer in a hex page is coloured, is a
cell, and leads somewhere.

This works on any text, not only pages: a source could give cells or
links in a file's own text.

**Spans may overlap.** For each field, the narrowest span that covers a
piece and has that field says it; an empty field falls through to a wider
span. So a link is one span over a pointer's eight bytes, and the eight
cells under it need not repeat it. A source sends spans in order of LINE
and COL, a wider one before the narrower ones it covers.

**Escaping.** Each field of a span line is escaped as an index field
(a note may hold a backslash or a quote); the lines are then joined, and
the whole of SPANS escaped once more as a field of the `t` record.

**The index's own `r` and `e` records stay.** They are mentions and edges
between nodes, with their guess flag; only the `r` records that followed
a page become DST.

### Changing a piece of text

A span with an EDIT id can be changed from the pager. The window sends
the operation `docs/edit.md` already has:

```
edit
write  EDIT    TEXT          (the HASH field empty)
```

EDIT is the id as the source gave it; the window doesn't make it up or
take it apart. Several spans may carry the same EDIT id: a field of four
bytes is four hex cells, changed as one. The window sends no HASH: a
source that should refuse a change to something that has moved on since
it was shown puts what it needs for that in the id itself (a checksum of
the bytes as they were). The window then has nothing to compute, and
which spans make up a field is not its business.
The answer is as for any edit: done or not, a message, and the operation
that undoes it, which `u` sends back.

What TEXT means is the source's to say. For a byte shown as `3e`, `ff`.
For a field shown as an int, a number. A source that can't make sense of
it answers no, with a message.

The window sends this only when the reader asked to: `e` on the cell, a
value typed, Enter.

After an edit that was done, the window asks again for the page it shows:
a node's hash doesn't cover its pages, so nothing else would tell it.

Two things a source can't promise, to be said in the docs: `paused`
freezes what the source shows, not the program, so a write lands in a
running process; and where a collector moves things, the hash is what
catches a piece that moved between being shown and being written.

## 3 and 4. What a refresh carries

```
refresh
FLAGS
VIEW
```

FLAGS is a line of words, possibly empty:

| word | means | was |
| --- | --- | --- |
| `paused` | the window is paused: answer from the state as it was when this word first came, until a refresh without it | `pause`, `resume` |
| `all` | look at everything this time, whatever a watch says | `touch` |

VIEW is `X0 Y0 X1 Y1 SCALE SEL OPEN` as now, or an empty line: as last
said. A body with nothing in it is still a refresh: no flags, the view as
last said.

A page asked for during a pause is read as the program is then, unless
the source happened to keep it: "as it was" holds for the map, not for
pages.

**Pages going stale.** A page of live memory changes, and a source can't
always tell which pages did. While the pager is open, the window asks for
the page shown again after every refresh that says something changed
(unless paused).

What a paused source answers is unchanged from protocol 2 (what the view
opens, as `shown` and `hidden`; no changes; stats as they were; after the
pause, CHANGED 1 and the delta from the frozen version). A source that
sends the whole map is still simply not asked while the window is paused.

## 0. Which protocol, first

```
hello  N            answered: PROTOCOL  [WHO]
```

The window's first question, with the number it speaks; the source says
its own. If they differ nothing more is asked, and nothing was opened.
`open` therefore no longer carries the number.

## 5. The answer to `open`

```
ROOT  NAME  FLAGS  GRAINS
```

FRONTENDS and MISSING are gone, and with them the flag `no-frontends`. A
source with something to warn of (lopan's server: "no grammar for
Swift") says it in its first refresh.

**Arguments.** What follows DIR and GRAIN in the question are arguments
for the source, a field each, so one may hold a space (a program to map
and what it is run with). lopan's server takes none. On the command
line they come after `--`.

Such things are said as a warning, `warn PLACE TEXT [ARG]`, which the
window shows as a note on the map, as it showed these before; a `say`
line would only be in the log.

## Looked at and left alone

- **`open DIR GRAIN` and `grain NAME`.** Two ways to set the grain, but
  the second is what keeps a session, and the first is what a source that
  doesn't know `grain` falls back to.
- **`refresh`, then `index-delta`.** Two questions for one change. Joining
  them would save a round trip, but `refresh` is asked every 800 ms and
  should stay small; and the window asks `index-delta` alone when it
  opens.
- **The six kinds of change.** A fixed list, three of which (`busy`,
  `grew`, `shrank`) came from a heap. Letting a source declare its own
  kinds, with colours, is more than is needed yet.
- **`stat` and `kind` lines.** Particular to the window's cards, but
  small, and optional.

## Later

- **Colour classes.** They are a syntax highlighter's (comment, type,
  string), borrowed for "zero byte" and "pointer". A few neutral ones, or
  a source naming its own, would be cleaner. Not in protocol 3.

## What each side would do

**lopan, the window** (`src/project_remote.c`, the view):
- ask and read as above; one reader for spans, used for files and pages
- `Page` (`src/lopan_page.c`) made from spans: cells, links and colours
  from one list
- later, on its own: the edit mode in the pager

**lopan, the server** (`lopan serve`):
- answer protocol 3: marks, the refresh body, `open`'s answer, the `say`
  line for missing languages. It has no pages, cells or links to send

**A source with pages (a map of memory):**
- cells and links as spans inside the `t` record (its `c` and `r` records
  go); pages through `files`
- `shown` and `hidden` as kinds; `paused` from the refresh's flags
- later: EDIT ids on the bytes and fields that can be written, and `edit
  write` turned into a write to the process

**Tests:** `tests/fake-source.sh`, the two golden files of the protocol,
and the property tests of deltas.

Both ends say which protocol they speak in `open`, and a mismatch is
refused with a message, as now. There is no speaking both: lopan and
every source would move together.

## Order

1. Marks, the refresh body, `open`'s answer: mostly taking things out.
2. Spans and pages through `files`.
3. Editing from the pager, once (2) is in.
