# Labels and labellers

A label is a one-sentence summary of what a file or directory is for. On
the map you read it before you get close enough to read code: under a
region's name when it's closed, next to it when it's open.

Labels are optional. They come from a *labeller*, a command lopan runs:

```sh
lopan label DIR                               # the built-in labeller
lopan label DIR --with tools/label-claude.sh  # an LLM, through the `claude` command
lopan label DIR --with ./my-labeller          # your own
```

`$LOPAN_LABELLER` sets the default command. Labels are saved in
`.lopan/labels` inside the project if it has a `.lopan` directory (create
one to share labels and layout with everyone working on the project),
otherwise under `~/.local/state/lopan/`.

## Who does what

lopan decides what needs a label: every text file, every group
(`lopan group`) and every directory that has no label for its current
content hash. So after a change, only the changed parts are asked about
again, and a labeller never has to keep track of anything.

Files are asked about first, then groups, then directories, so a
directory's label can be based on its files' labels. A group's job lists
its members; its label is where a labeller can say what the group is for,
which `lopan group` can't work out on its own. lopan only keeps answers to
jobs it asked for, and only for the version it asked about.

The labeller turns jobs into labels. It can be an LLM behind a script,
some other kind of model, or a handful of rules; lopan doesn't care which.

## The interface

The command runs under `sh` in the project directory and reads jobs on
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

`head` is the beginning of the file's text, on one line. `has` lines list
the direct children, with their labels where they have one.

It answers on stdout with one `l` record per label, tab-separated, with
the id and hash exactly as given:

```
l	src/base/base_arena.c	5f2c9a0e...	Linear allocator over one big reservation
```

It can answer only some of the jobs. Anything else it prints is ignored.

## The built-in labeller: `head`

No model involved: it takes the first sentence of the comment a file
starts with, if there is one. Directories get no label. It exists so that
labels work with nothing extra installed, and as the simplest example of
the interface.
