# Layers

The map shows where things are and how they connect. A layer adds
something else on top: how often each file changes, which files depend on
each other in a cycle, who owns what, what a test run covered. lopan
doesn't know what a layer means; it only knows a few ways to draw one.

## What a layer is

A command. It gets the index on stdin ([format.md](format.md)), runs in
the project directory (so it can call git, or read a file another tool
left there), and prints records in the same format under its own name:

```
a  <node>  <layer>  <value>            something about a node
e  <layer>  <src>  <dst>  [<count>]    a line between two nodes
```

A line starting with `!` is a message for the user, not data for the
map. It is shown once, when the layer is turned on (`! no coverage.info
here: run the tests first`).

Fields are tab-separated, and nodes are referred to by id, as in the
index. Anything else it prints, including records under another name, is
ignored. A non-zero exit code means it failed, and none of its output is
used.

## The table

`lang/layers`, next to lopan, lists the layers; a project can add its
own in `.lopan/layers`. One line each:

```
name  drawing  ["a line on what it shows"]  [low="…"] [high="…"]  command...
```

That line is all it takes to get the standard interface:

- a row in the panel, with the quoted description shown on hover;
- a legend under the panel while the layer is on: its name, the
  description, and what its colours mean. For a tint, fade or scale,
  that's the colour range from the lowest to the highest value present,
  with the `low` and `high` words at each end (`0 foundations`,
  `100 entry points`). If every value is the same, the boxes are pale
  and the legend says the value once. For a kind, it's every word with
  its colour. Keep the description short.

Only one layer is shown at a time; turning one on turns the other off.
The code's own lines (calls, imports…) keep whatever state you set.

| drawing | the records | how it is shown |
|---|---|---|
| `tint` | a number per node | pale to strong, by rank among the values present |
| `fade` | a number per node | the reverse: the lowest value is the strongest |
| `scale` | a number per node | two colours so both ends stand out: blue for the lowest, red for the highest |
| `kind` | a word per node | one colour for each word (up to eight). A closed box with no word of its own shows the words in it as stripes, each by its share |
| `mark` | any value | marks the node with a frame and a dot |
| `lines` | edges | lines, turned on and off like calls and imports |

A `lines` layer gets a row in the panel like the others. While it's on,
a selection shows only that layer's lines, in its colour and under its
name; the code's own lines come back when it's turned off. A closed
directory or file shows the strongest tint, the words inside it as
stripes, and any mark found inside it. Layers never move boxes: the layout ignores them.

A command without a slash is looked up next to lopan, then in `PATH`.

A project can add layers, not replace lopan's: one in `.lopan/layers`
with the same name as one in `lang/layers` is left out, and the
description of lopan's own says so. Otherwise a project you downloaded
could run a command of its own when you click `churn`.

## When it runs

Only on demand: a layer runs when you turn it on in the panel at the top
right (or name it with `--layer` on the command line), and again when the
project changes while it's on. The output of lopan's own layers is cached
in your cache directory (`~/.cache/lopan/…`), keyed by the index, the
command and the state of the repository, so reopening a project doesn't
run them again.

On a project on another machine, `churn`, `age`, `owner` and the project's own
layers are made there, where the files are, and so is their cache. The others
go by the index and are made here. The map can be used meanwhile
([remote.md](remote.md)). lopan has to be 0.11 or newer on both ends for that.

A project's own layer isn't cached: it may read what lopan doesn't know
of, such as a `coverage.info` that git ignores. An open window keeps what
it said until the project changes or is opened again, so after only such
data changed, open the project again.

```sh
lopan scan DIR --layer churn        # the index with one layer's records
lopan scan DIR --layers             # with all of them
lopan export DIR --layers           # the page, with them
```

In the index, the root records which layers exist (`a . layer:<name>
<drawing>`) and which have run (`a . layer-ran:<name> <records>`).

## The colours of a kind's words

A kind layer tells eight words apart. Left alone, lopan gives each word
its place in the legend and its colour by the order the words are met:
the same word can be blue on one map and green on the next. Whoever
makes the layer can say both, with one attribute of the root for each
word:

```
a  .  layer-colour:<name>:<word>  [<place> ]<colour>
```

```
a  .  layer-colour:plan:create   1 green
a  .  layer-colour:plan:destroy  4 red
```

- `<word>` is the value as the nodes have it, whole; it may hold
  spaces, commas or colons. Words are told apart by their first 39
  bytes.
- `<colour>` is one of `blue`, `amber`, `green`, `magenta`, `cyan`,
  `red`, `lime`, `violet`. These are the eight a kind layer paints with;
  each has lopan's own shade in the light and in the dark theme.
- `<place>` is a whole number from 1. The legend, and the stripes of a
  closed box, go by place, lowest first; two words with one place go by
  word. A line without a place comes after those that have one. Words no
  line names come last, in the order they are met.
- A colour that a line names stays that word's even while no node has
  the word: a word no line names gets the first colour no line names, so
  it is never painted as a word that just isn't there now. When every
  colour is named, the unnamed share them in turn.
- Only words that some node has are in the legend and the stripes.
- Still eight words: the named with the lowest places first, then the
  others; words past the eighth share the last one's colour.
- A word named twice keeps the line with the lowest place. A colour
  that isn't one of the eight, or a line on a node other than the root:
  as if the line wasn't there. None of this is an error.
- The lines may stand before or after the layer's own line. When they
  change, the colours follow with that index.
- Keep `:` out of a layer's name. If a key fits two layers (`a` and
  `a:b`), it is the longer name's.

A layer's command prints these lines itself, with its records; of the
root's attributes, only those for its own layer are taken. A source on
the other end of the remote protocol sends them in its index. With no
such lines, everything is as described above.

## The ones that come with lopan

They are ordinary commands, `lopan layer NAME`, that read an index:

| layer | drawing | what it says |
|---|---|---|
| `churn` | tint | how many of the last 5000 commits touched each file (per repository, when the project contains several) |
| `age` | fade | days since each file last changed, counted from the newest commit: strongest means just changed |
| `owner` | kind | who made the most commits to each file: the seven people with the most files, plus "others" |
| `level` | scale | where a file sits within its part of the project, 0 to 100: the steps below it divided by the steps below and above it. Every entry point is 100 and every foundation 0, however deep its part of the project goes. A definition gets one too, among those beside it (see below) |
| `steps` | scale | height above files that depend on nothing, across the whole project: 0 uses no other file, and a file is one above the highest file it uses. A definition, the same among those beside it |
| `cycle` | kind | files that depend on each other in a loop, directly or through others. Each cycle gets a word, and so a colour: its size and the file most of the others use |
| `coupling` | lines | files changed in the same commit three or more times with nothing in the code connecting them: links you wouldn't find by reading |

The ones that read git warn you when there isn't enough history (a
repository cloned with `--depth 1`). `level`, `steps`, `cycle` and
`coupling` only read the index and run inside lopan, without starting a
process.

`level`, `steps` and `cycle` follow calls, uses and imports between
files. A header that declares what a `.c` file defines doesn't count as
using it (that's a `declare` edge), but a header whose macro calls into
the `.c` file does.

Inside a file, `level` and `steps` also place each definition among the
ones beside it: the children of the same file, class or group. A call or
use counts once, where its two ends part ways. A method calling the one
next to it counts inside its class; a method calling a function next to
the class counts in the file, as the class calling the function. In the
3D view, an opened file's definitions stand at these heights.

## Writing one

Coverage from an lcov file, as a tint from 0 to 100, in a project's
`.lopan/`:

```sh
#!/bin/sh
# .lopan/coverage.sh: lines hit / lines found, per file, from coverage.info
awk -F: '
    /^SF:/ { file = $2 }
    /^LF:/ { found = $2 }
    /^LH:/ { if (found) printf "a\t%s\tcoverage\t%d\n", file, 100 * $2 / found }
' coverage.info
```

```
# .lopan/layers
coverage  tint  "Lines run by the tests, in percent."  low="untested" high="covered"  .lopan/coverage.sh
```

The index on stdin is there for layers that need it; this one doesn't.
Here's one that does, marking the largest files:

```sh
awk -F'\t' '$1 == "n" && $4 == "file" && $7 > 1000 { print "a\t" $2 "\tlong\t" $7 }'
```

(an `n` record is `n id parent kind hash line0 line1 name`).
