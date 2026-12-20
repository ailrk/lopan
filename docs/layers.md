# Layers

The map shows where things are and what touches what. A layer shows
something else on the same map: how often each file changes, which files
use each other in a ring, who owns what, what a test run covered. lopan
does not know what a layer means. It knows four ways to draw one.

## What a layer is

A command. It gets the index on stdin ([format.md](format.md)), runs in
the project's directory (so it can ask git, or read a file a tool left
there), and prints records of the same format under its own name:

```
a  <node>  <layer>  <value>            something about a node
e  <layer>  <src>  <dst>  [<count>]    a line between two nodes
```

A line that starts with `!` is for the person looking, not for the map:
it is shown once, when the layer is switched on (`! no coverage.info
here: run the tests first`).

Fields are separated by tabs. Nodes are named by id, as in the index.
Anything else it prints, and records under another name, are ignored. An
exit code other than 0 means it failed, and nothing is taken.

## The table

`lang/layers` beside lopan names the layers; a project adds its own in
`.lopan/layers`. One line each:

```
name  drawing  ["a line on what it shows"]  [low="…"] [high="…"]  command...
```

That line is all a layer needs to say to get the standard interface:

- a row in the panel, with the line in quotes shown while the pointer is
  on it;
- a legend under the panel while the layer is on: its name, the line in
  quotes, and what its colours mean. For a tint, fade or scale that is
  the run of colours with the lowest and the highest value there is,
  each with the words given as `low` and `high` (`0 foundations`, `100
  entry points`). For a kind it is every word with its colour. Keep the
  line short.

One layer is shown at a time: switching one on switches the other off.
The lines of the code itself (calls, imports…) stay as they are set.

| drawing | the records | how it is shown |
|---|---|---|
| `tint` | a number per node | pale to strong, by rank among the values there are |
| `fade` | a number per node | the same the other way round: the lowest is the strongest |
| `scale` | a number per node | two colours, so both ends stand out: blue for the lowest, red for the highest |
| `kind` | a word per node | one colour for each word (up to eight) |
| `mark` | any value | the node is marked: a frame and a dot |
| `lines` | edges | lines, switched on and off like calls and imports |

A `lines` layer has its row among the layers like the others. While it
is on, a selection shows that layer's lines only, in the layer's colour
and under its name; the code's own lines come back when it is off. A
directory or file that is closed shows the strongest tint, the commonest
word and any mark of what is inside it. A layer never moves a box: the layout does not look at
what layers add.

A command without a slash is looked for next to lopan, then in `PATH`. A
layer in `.lopan/layers` with the name of one in `lang/layers` replaces
it.

## When it runs

Not until asked: a layer runs when it is switched on in the panel at the
top right (or named with `--layer` on the command line), and again when
the project changes while it is on. Its answer is kept in the user's
cache (`~/.cache/lopan/…`), by the index, the command and the state of
the repository, so a project opened again does not pay for it twice.

```sh
lopan scan DIR --layer churn        # the index with one layer's records
lopan scan DIR --layers             # with all of them
lopan export DIR --layers           # the page, with them
```

In the index the root says which layers there are (`a . layer:<name>
<drawing>`) and which have run (`a . layer-ran:<name> <records>`).

## The ones that come with lopan

They are commands like any other, `lopan layer NAME`, reading an index:

| layer | drawing | what it says |
|---|---|---|
| `churn` | tint | in how many of the last 5000 commits each file changed (of each repository, when the project holds several) |
| `age` | fade | days since each file last changed, counted from the newest commit: strong is just changed |
| `owner` | kind | who changed each file in the most commits: the seven names with the most files, and "others" |
| `level` | scale | where a file stands in its own part of the project, 0 to 100: the steps below it over the steps below and above it. Every entry point is 100 and every foundation 0, however deep the part it belongs to |
| `steps` | scale | how far above what depends on nothing, counted across the whole project: 0 uses no other file, a file is one above the highest it uses |
| `cycle` | kind | files that use each other in a ring, directly or through others. Each ring is a word and so a colour: its size and the file in it most of the others use |
| `coupling` | lines | files that changed in the same commits three times or more and that nothing in the code ties together: what you would not find by reading |

The ones that read git say so when there is too little history to go by
(a repository cloned with `--depth 1`). `level`, `steps`, `cycle` and `coupling`
read only the index and are run inside lopan, without a process.

`level`, `steps` and `cycle` follow calls, uses and imports between files. A
header that declares what a `.c` file defines is not using it (that is a
`declare` edge), but a header whose macro calls into the `.c` file is.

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

The index on stdin is there for a layer that needs it; this one does
not. One that does, the largest files as a mark:

```sh
awk -F'\t' '$1 == "n" && $4 == "file" && $7 > 1000 { print "a\t" $2 "\tlong\t" $7 }'
```

(an `n` record is `n id parent kind hash line0 line1 name`).
