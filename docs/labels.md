# Labels and labellers

A label is a sentence saying what a file or a directory is for. On the map
it is what you read before you can read the code: under a region's name
when it is closed, beside it when it is open.

Labels are optional. They are made by a *labeller*, which lopan runs:

```sh
lopan label DIR                               # the built-in one
lopan label DIR --with tools/label-claude.sh  # an LLM, through the `claude` command
lopan label DIR --with ./my-labeller          # yours
```

`$LOPAN_LABELLER` names the default command. Labels are kept in
`.lopan/labels` inside the project when it has a `.lopan` directory (make
one to share labels and layout with the project), else under
`~/.local/state/lopan/`.

## What lopan does, and what a labeller does

lopan decides what needs a label: every file with text, every group
(`lopan group`) and every directory that has none written for its current
content hash. So after a change only
what changed is asked again, and a labeller never needs to remember
anything. It asks for the files first, then the groups, then the directories, so
that a directory can be named from its files' labels. A group's job lists
its members; its label is where a labeller says what the part is for,
which `lopan group` itself cannot. It keeps only answers to
what it asked, for the version it asked about.

A labeller turns jobs into labels. It can be an LLM behind a script, a
model of another kind, or a few rules; lopan does not care.

## The interface

The command is run by `sh` in the project directory. It reads jobs on
stdin:

```
@job src/base/base_arena.c
hash 5f2c9a0e...
kind file
name base_arena.c
head Linear allocator over one big virtual reservation ...
has fn ArenaAlloc
has fn ArenaPush

@job src/base
hash 90ab...
kind dir
name base
has file base_arena.c: Linear allocator over one big reservation
has file base_string.c
```

`head` is the start of the file's text on one line. `has` lines list what
is directly inside, with labels where there are some.

It answers on stdout with one `l` record per label, fields separated by
tabs, the id and hash exactly as given:

```
l	src/base/base_arena.c	5f2c9a0e...	Linear allocator over one big reservation
```

It may answer only some jobs. Anything else it prints is ignored.

## The built-in labeller: `head`

No model: the first sentence of the comment a file starts with, when it
starts with one. Directories get nothing. It is there so labels work with
nothing installed, and as the smallest example of the interface.
