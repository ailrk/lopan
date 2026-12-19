# Editing through the map

The map is not only for looking. A project can be changed by saying what
should happen to its nodes: move this function into that file, rename
this type, remove this file. An operation is one line of text; lopan works
out which files change, writes them, and hands back the operations that
undo it exactly.

The window sends these operations when you drag a place into another
(`m`, or Alt+drag), rename (`r`), remove (`Delete`) or make a file (`n`),
and keeps their undo (`u`). So can anything else: a script, an editor, an
agent.

```sh
lopan edit DIR move 'src/a.c#helper' '' src/b.c       # one operation, fields as arguments
lopan edit DIR - < operations                          # or many, one per line, on stdin
```

`lopan edit` prints the undo on stdout. Keep it, and `lopan edit DIR - <
undo` puts every byte back.

## The operations

One per line, fields separated by a tab, with `\\ \t \n \r` escaped as in
the index format. `id` is a node id from the index. `hash`, where there is
one, may be empty; when given, the operation is refused if the node's
content is no longer that version, so a tool acting on an old picture of
the code cannot damage a newer one.

```
move    <id>  <hash>  <into>  [<after>]
remove  <id>  [<hash>]
rename  <id>  <hash>  <name>
write   <id>  <hash>  <text>
insert  <into>  <after>  <text>
new     file  <path>  [<text>]
```

- **`move`** A definition (or any node inside a file) goes into the file
  or definition `into`: after its child `after` when given, else at the
  end. A file or directory goes into the directory `into`.
- **`remove`** A definition's lines, a file, or a directory with all in it.
- **`rename`** A definition: its name is replaced where it is defined and
  at every mention the index matched to it. A file or directory: renamed
  on disk.
- **`write`** Replaces the text of a node (a whole file, or the lines of a
  definition).
- **`insert`** New text in a file or definition, after its child `after`
  (empty: at the end).
- **`new`** A file; directories on the way are made.

The undo is written in four plain operations, which may also be sent:

```
put    <path>  <text>      a file with exactly this content
del    <path>              no such file (a directory left empty goes too)
mkdir  <path>
rmdir  <path>
```

## What it does not do

It works on text and on the index, and knows no language.

- Moving a definition moves its lines (with the comment above it). It
  does not add the import or include its new neighbours need, nor remove
  one that is now unused. After the move the map shows the edges as they
  now are.
- Moving or renaming a file or a directory rewrites the imports that
  name it, in the files that import it and in the files that moved.
  - A path in quotes (`#include "../base/x.h"`, `import './lib/util'`,
    `require`, a sourced script): one beside the importer is written
    again from where the importer now is; one from a root (`"base/x.h"`
    with `src/` searched) stays named from that root, and is left alone
    if the file left it.
  - A module name (`import App.Types`, `from pkg.util import f`,
    `import com.x.Y`): the dotted name is rewritten when the file is
    still under the same root. A name with a dot in it is then replaced
    wherever the project writes it out whole: in the module itself
    (`module App.Types where`), before a name used through it
    (`App.Types.area`), in a list of modules to build (a `.cabal` file),
    in a comment. `App.Types.Other` is left alone when there is such a
    file: it is a module of its own.
  - Not touched: a name the index did not take to mean a file of the
    project, a module nothing imports, a declaration that names the
    directory and not the file (`package com.x;`), and paths in build
    files.
- A rename is as good as the index: mentions are matched by name
  (frontends.md). A mention the index missed keeps the old name; a wrong
  match gets the new one. The undo is exact either way.
- Operations are applied one at a time, each on the project as the one
  before left it. If one is refused, those before it stay done; `lopan
  edit` still prints their undo.
