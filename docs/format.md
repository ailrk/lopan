# The lopan format, version 1

One text format carries everything between lopan's stages: the structure
extracted from a project, the labels a labeller writes, the boxes the
layout computes.
A stage reads the records it knows and adds its own; a file may hold any
subset of the record types, and several files are merged by reading them
one after another.

The format is the part of lopan meant to last. It's small enough that you
could write it from another language in an afternoon. (Language frontends speak a smaller
protocol and leave ids and hashes to lopan: see lopan-code's docs/frontends.md. A tool that
knows a whole project, such as a compiler's index, can instead write this
format directly.)

## Lines and fields

- UTF-8 text, one record per line, lines end with LF.
- The first line is `lopan`, a tab, `1`.
- Fields are separated by one tab. Inside a field, backslash, tab, LF and CR
  are written `\\`, `\t`, `\n`, `\r`. A field may be empty.
- The first field is the record type. Readers skip types they do not know,
  and ignore fields after the ones listed here.
- Order does not matter to a reader. `lopan` writes nodes, attributes, edges,
  labels and boxes, each sorted by their fields as bytes, so the same input
  gives the same bytes.

## n: a node

```
n  <id>  <parent>  <kind>  <hash>  <line0>  <line1>  <name>
```

The nodes form one tree. Exactly one node, the root, has an empty parent.

| field | meaning |
|---|---|
| `id` | unique, and stable when the code around the node changes: made from names, never from positions |
| `parent` | id of the containing node |
| `kind` | what it is, an open vocabulary: `dir`, `file`, `fn`, `struct`, `text`... Tools give meaning to `dir` and `file` only; the window also colours a box without children by it |
| `hash` | 32 hex digits naming this version of the node (below) |
| `line0`, `line1` | its lines in its file, 1-based and inclusive; `0 0` when it has no text of its own (a directory, a binary file) |
| `name` | what to call it on the map; may be empty |

Ids as lopan writes them:

```
.                                   the root
src/base                            a directory: its path
src/base_intern.c                   a file: its path
src/base_intern.c#Intern_Id         a definition
src/base_intern.c#Intern_Id~2       a second one of that name beside it
src/ui/box.js#Box.area              a definition inside another
src/ui/box.js#Box.@if_statement     one without a name: @ and its kind
src/base_intern.c#@head             text before the first definition
src/base_intern.c#@after:Intern_Id  text after a definition
```

On another program's map a name may go on after two spaces with what is
less than a name, such as a count or a size: `Node  x40,000  1.2 MB`. The
map draws that part small below the name, and leaves it out where there
is room for one line only.

A node's file is its nearest ancestor of kind `file` (or itself).

### Hashes

A hash is the first 16 bytes of a SHA-256, in hex.

- A node with text: of the bytes of its lines (a file: of its whole content).
- A directory: of one line per child in id order, `<kind> <hash> <name>` LF.

So an edit changes the hash of the smallest node around it and of every
node above that one, and nothing else. Labels and other derived data are
keyed by hash: after an edit, only that path needs redoing.

## e: an edge

```
e  <type>  <src>  <dst>  <count>  <how>
```

A relation between two nodes, by id. Edges are written once, between the
smallest nodes they are known for; a tool that wants the relation between
two files or two directories lifts the edges to them (an edge between two
functions is also an edge between their files).

| field | meaning |
|---|---|
| `type` | open vocabulary. Built in: `call`, `use`, `import` (src depends on dst) and `cochange` (changed in the same commits; no direction, src < dst) |
| `count` | how many times: mentions, or commits |
| `how` | how it was found, so a reader can judge it: `name` (a name matched, not resolved by a compiler), `path`, `git` |

## r: a mention

```
r  <type>  <src>  <line>  <col>  <name>  <dst>  [g]
```

One place where a name is written, and the node it was matched to: the
edges of type `call` and `use` are these, counted. `src` is the smallest
node around the mention, `line` its line in the file and `col` the 1-based
byte column where the name starts. Tools use them to jump from a name in
the code to its definition, and to rename. A last field `g` says the match is a guess:
other definitions in the project have that name too, and the nearest was
taken (or `x.name` was taken for one member of several). The window
marks these with a faint dotted line under the name. `lopan scan` writes them when
asked (`--refs`).

A mention of type `def` has the same node as `src` and `dst` and counts in
no edge: without `g` it is the definition's own name, with `g` a place
inside the definition that names it again, as a function's call of itself
does. For what depends on what, leave out mentions whose `src` is their
`dst`.

## a: an attribute

```
a  <id>  <key>  <value>
```

Anything else about a node. The tools read `cols` (widest line, in
characters with tabs 4 wide), `bytes` (file size) and `head` (the start of
a file's text on one line, for whoever labels it), `flow` (`seq`: the
children are steps in source order, to be stacked top to bottom, not
arranged by their edges), `scope` (`file`: not visible outside its
file) and `changed` (on the smallest node that holds lines differing from
the last git commit: `lines`, or `new` for a file git does not know).
`unclear` is on each definition of a name that has several, when somewhere
it isn't known which is meant: a function there once for every system, and
its callers. No edge or mention is written for such a place. The value is
how often, and the language; then for each file its path, a tab, and the
`line:col` of each place, the first 100 of all.
`itself` is on a definition that calls itself: the line of the first such
call, counted from the definition's first (0), and how many there are. No
edge is written for them; the mentions are, as `def` (see r). `called` (`outside`) is on one that
something outside the code may call: the language itself, a library it is
given to, a test runner. `named` (`unsure`) is on one whose name is mentioned somewhere
where it isn't known what is meant, as in `x.draw()` with several `draw`.
A source can also say `lit`: how much of the node, from 0 to 1, is what was
selected before the grain changed ([remote.md](remote.md)).

### Layers

What layers there are, and how each is shown, is said by attributes of
the root (`.`). [layers.md](layers.md) says what they mean; a source that
has layers of its own sends them in its index.

| key | value |
|---|---|
| `layer:<name>` | how it is drawn: `tint`, `fade`, `scale`, `kind`, `mark` or `lines` |
| `layer-ask:<name>` | the source makes it when it is asked to ([remote.md](remote.md)): how it is drawn, then words, `own` among them if it runs a command that came with the project. It has no `layer:<name>` until it was made |
| `layer-ran:<name>` | it has run: how many records it gave. A layer without it can't be turned on |
| `layer-about:<name>` | a line on what it shows, for the legend |
| `layer-low:<name>`, `layer-high:<name>` | what the two ends of a tint's colours mean |
| `layer-colour:<name>:<word>` | for a `kind`: the place and the colour of one word, `[<place> ]<colour>` |

The window takes 32 layers at most, and leaves out one whose name is longer
than 47 bytes. A name said twice is one layer, and
`layer:` goes before `layer-ask:`.

A reader that doesn't know one of these keys leaves it alone.

### Every link at once

The window draws the links of what is selected. A map that is a shape
worth seeing whole (a list, a tree, a plan's dependencies) can ask for
all its links to be drawn, faint, under the selection's own, with an
attribute of the root for each type of edge to draw whole:

```
a  .  all-links:<type>  1
a  .  all-links:*       1       every type
```

`<type>` is the edge type whole, as the `e` records have it; it may hold
a space. The value isn't read. The line being there is what counts.

- A node in a closed box is stood for by the box. Links inside one
  closed box are not drawn; those between the same two boxes are one
  line. None is left out: the more there are in sight, the fainter each.
- A type turned off in the lines panel is off here too. A type named
  that no edge has: nothing, and no error.
- The reader turns the whole of it off and on (a row of the lines panel,
  or `L`), on any map, a map of code too. The lines of the root say how
  the map starts: they count when the map is opened and when its grain
  changes (a grain that asks for it turns it on, the grain that doesn't
  turns it off, whatever the reader had set at the one before). In
  between, a source may send or drop the lines as its map grows and
  shrinks, and the window follows, until the reader presses `L`: from
  then their choice holds, till the next grain or map.
- An edge to a node that isn't in the index is not drawn.

A reader that doesn't know these keys leaves them alone.

### Groups

An attribute `group` puts a node in a box of that name inside its parent:

```
a  src/base_lz.c#Lz_Decompress  group  decoding
a  src/base_lz.c#hdec_sym       group  decoding
```

It is a way to give a flat directory or a long file some parts without
touching the code. When an index is read, lopan makes the box: a node of
kind `group` (id: the parent's id, `/@group:` or, inside a file,
`#@group:`, and the name) with the node under it. A group has no text and
no hash; it exists on the map only. `lopan group` writes such attributes
from the edges; a labeller or a person can write better ones.

## l: a label

```
l  <id>  <hash>  <text>
```

A sentence saying what the node is for. `hash` is the hash of the node the
label was written for; when it is not the node's current hash the label is
stale: still shown, and asked for again by `lopan jobs`.

## b: a box

```
b  <id>  <x>  <y>  <w>  <h>  <head>  <ncol>  <colw>
```

Where the node is on the map, in absolute coordinates. The unit is one
character cell: a character is 1 wide and a line of text 2 high. A child's
box is inside its parent's; siblings do not overlap.

| field | meaning |
|---|---|
| `head` | containers: height of the strip at the top kept free for the title |
| `ncol`, `colw` | text leaves: the text is set in `ncol` columns of `colw` characters, 4 apart, 2 from the left and right edges and 1 from the top; `0 0` otherwise |

**How big a text leaf's box is.** Whoever makes the boxes (lopan, or a
source that places its own: `layout-given`, docs/remote.md) sizes a leaf
that shows text by this rule, and the window draws by it:

```
rows = the lines of text, divided among the columns, rounded up
w    = ncol * colw + (ncol - 1) * 4 + 4
h    = rows * 2 + 2
```

The 4 added to `w` is 2 at each side; the 2 added to `h` is 1 above the
first line and 1 below the last. Each line is one row: make `colw` as
wide as the longest line, since the window doesn't promise to show what
is past it. (lopan itself wraps very long lines, and says so in the
node's attributes; a source that places its own boxes leaves those out.)
So a leaf of 6 lines, none over 40 characters, in one column, is 44 wide
and 14 high.

These numbers are part of the format: a box made by them shows its text
whole, and they don't change without the format's version changing.
