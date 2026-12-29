# Editing through the map

The map isn't only for looking. You can change a project by saying what
should happen to its nodes: move this function into that file, rename this
type, delete this file. Each operation is one line of text. lopan works
out which files are affected, writes them, and gives back the operations
that undo the change exactly.

The window sends these operations when you drag something somewhere else
(`m`, or Alt+drag), rename (`r`), remove (`Delete`) or create a file
(`n`), and keeps the undo for `u`. Any other program can send them too: a
script, an editor, an agent.

```sh
lopan edit DIR move 'src/a.c#helper' '' src/b.c       # one operation, fields as arguments
lopan edit DIR - < operations                          # several, one per line, on stdin
```

`lopan edit` prints the undo on stdout. Save it, and
`lopan edit DIR - < undo` puts every byte back.

An operation is done whole or not at all: if a file can't be written, those
before it are put back. If one can't be put back either (a full disk, a
folder that was closed meanwhile), the refusal names it, and the answer
still has an undo, for just the part that stays done. The window keeps it
for `u`; `lopan edit` prints it.

## Operations

One per line, tab-separated, with `\\ \t \n \r` escaped as in the index
format. `id` is a node id from the index. `hash`, where it appears, may be
empty. If it's given and the node's content no longer matches it, the
operation is refused, so a tool working from an outdated view of the code
can't damage newer changes.

```
move    <id>  <hash>  <into>  [<after>]
remove  <id>  [<hash>]
rename  <id>  <hash>  <name>
write   <id>  <hash>  <text>
insert  <into>  <after>  <text>
new     file  <path>  [<text>]
```

- **`move`** A definition (or anything inside a file) moves into the file
  or definition `into`, after its child `after` if given, otherwise at the
  end. A file or directory moves into the directory `into`.
- **`remove`** Deletes a definition's lines, a file, or a directory and
  everything the map shows in it.
- **`rename`** For a definition, the name is replaced where it's defined
  and at every mention the index matched to it. A file or directory is
  renamed on disk.
- **`write`** Replaces the text of a node (a whole file, or the lines of a
  definition).
- **`insert`** Adds text to a file or definition, after its child `after`
  (empty: at the end).
- **`new`** Creates a file, along with any missing directories.

What the map doesn't show (files git ignores, links) is never touched. If
a directory that is moved, renamed or removed has any, they stay in the old
one, and the answer's message says so.

The undo uses four low-level operations, which you can also send
directly:

```
put    <path>  <text>  [<mode>  [<now>  [<other>]]]   a file with exactly this content
del    <path>  [<now>  [<other>]]                     remove the file (a directory left empty goes too)
mkdir  <path>  [<mode>  [<other>]]                    a directory, if it isn't there
rmdir  <path>
```

Several of these, a line each and each of a path of its own, can be one
`edit` ([remote.md](remote.md), `edit-many`): all are done or none, and
their undo is one.

`<mode>` says who may read, write and run the file, in octal (`755`):
the nine permission bits and no others (a directory's may have the sticky
and the group bit too: `1777`, `2770`). Without it an existing file
keeps its own and a new one gets the usual. The undo carries it if the
operation changed it or removed the file, so a script removed and brought
back still runs; and a file moved or renamed keeps the mode it had. A directory the same: one only you may enter stays
so when it is renamed, or removed and brought back.

`<now>` says what must be at the path at this moment for the operation
to be done: the hash of the file's bytes, or `-` for no file. If the disk
says otherwise, nothing is written and the refusal names the file. The
undo an operation answers with carries it, as what that operation left
there: so an undo is not done over what another program wrote since,
and neither is the redo after it. Without it (an undo saved from an
older lopan, or written by hand) nothing is checked.

`<other>` is in the undo of a move or a rename: the file or directory that this one
comes back from, or goes back to. If you closed it to others since, it
stays closed: a file gets the mode the other has at that moment, a directory
no more than both allow.

The lines of one undo belong together. The window does all of them or
none: if one is refused, those done before it are taken back. A refused
undo stays to be tried again. `lopan edit DIR -` runs its lines one at a
time, as for any operations (below).

## Limitations

Editing works on text and on the index; it doesn't understand any
language.

- Moving a definition moves its lines (with the comment above it). It
  doesn't add the imports or includes it needs in its new file, or remove
  ones that are no longer used. After the move, the map shows the edges as
  they now are.
- Moving or renaming a file or directory rewrites the imports that refer
  to it, both in the files that import it and in the files that moved.
  - Quoted paths (`#include "../base/x.h"`, `import './lib/util'`,
    `require`, a sourced script): a relative path is rewritten from the
    importer's new location. A path from a root (`"base/x.h"` with `src/`
    on the search path) stays relative to that root, and is left alone if
    the file moved out of it.
  - Module names (`import App.Types`, `from pkg.util import f`,
    `import com.x.Y`): the dotted name is rewritten if the file is still
    under the same root. A dotted name is then replaced wherever the
    project spells it out in full: in the module itself
    (`module App.Types where`), as a qualifier (`App.Types.area`), in a
    list of modules to build (a `.cabal` file), in comments.
    `App.Types.Other` is left alone if that file exists, since it's a
    separate module.
  - Python's relative imports (`from .util import f`, `from ..core import
    util`) are rewritten from the importer's new location, with as many dots
    as it takes. One that no dots can reach any more stays as it is, and the
    message names its file.
  - In Python the file goes on calling a module what it did: `import util`
    becomes `import util2 as util`, and `from pkg import util` becomes
    `from pkg import util2 as util`; back again, the `as` goes. Where one
    line can't say it (`from pkg import a, util`, and util is in another
    package now) it stays, and the message names the file.
  - A name the language can't import (`my-util.py`, `class.py`; Python,
    Haskell and Java) is written nowhere: the file is renamed, the imports
    stay as they are, and the message names the files that have them.
  - Left untouched: names the index didn't resolve to a project file,
    modules nothing imports, declarations that name the directory rather
    than the file (`package com.x;`), and paths in build files.
- A rename is only as good as the index: mentions are matched by name
  (see lopan-code's docs/frontends.md). A mention the index missed keeps the old name, and a
  wrong match gets the new one. Either way, the undo is exact.
- Operations run one at a time, each on the result of the one before. If
  one is refused, the earlier ones stay applied, and `lopan edit` still
  prints their undo.
- One operation is all of its files or none. If a file can't be written
  part way (it is read-only, the disk is full), the files written before
  it are put back as they were and the operation is refused. Should the
  putting back fail too, the message names the files that are not as
  they were.
- Just before it writes, lopan reads every file the operation touches
  again. If one is no longer what the map was made of (another program
  wrote it since the last look), nothing is written, the message names
  the file, and the map looks again: ask once more. A file that can't be
  read is refused the same way, not taken for empty. This closes most of
  the gap, not all of it: between that reading and the writing a moment
  remains in which another program's change would still be written over.
  The undo, which was read at the same moment, has what was there.
