# Changes

The version is in `VERSION`; `lopan --version` prints it.

## Unreleased

- Fixed: with the pager open on a map that changes by itself, every box
  behind it lost its text for a moment at each update and got it back: a
  flicker every second or so. The text of a file that did not change now
  stays through an update.
- Fixed: a `nan` or `inf` in a saved layout broke the map for good. Such
  a box counts as none: that thing is placed anew, the rest stay.
- Fixed: a label no longer runs on into the code after its comment, and
  ends at a Chinese or Japanese full stop.

- `lopan-agent setup` leaves settings it can't read, write or make sense
  of alone, and says so; it used to say "Done". It works from a folder
  with spaces or quotes in its name, and run again sets an old path
  right. `lopan-agent remove` finds its hooks under any event.
- An agent started in a folder inside the project points at the right
  places; and what lopan-agent writes is always UTF-8.
- An inbox that is cut as it grows no longer says old messages again,
  nor moves the map by them. A message of any size is cut to 64 KB, and
  no longer ends the ones after it.
- A project can add layers in `.lopan/layers`, but no longer replace one
  of lopan's own: a project from elsewhere could put its own command
  behind `churn`. One of the same name is left out, and the description
  of lopan's own says so.

- The rows of the lines panel stay where they are: a type of line the
  map has had keeps its row, grey, while the map has none of it. On a
  map that changes by itself the rows used to come and go, and what was
  under the pointer with them.
- Fixed: the tip of a layer's row was drawn under a source's open card;
  a layer's description in its legend was cut after five lines; and a
  big number at an end of a legend was written `2e+06`.
- The note of an update on a source's map no longer says "0 files
  read": only a map of code is made of files.
- Fixed: a connection that ended before the map had come emptied the
  layout kept for that project. The window now says that the project
  could not be opened; if a later update doesn't come, the map stays and
  is asked for again.
- Fixed: `lopan-agent remove claude` took the user's own hooks along
  when they shared an entry with lopan's or had its name in them. It
  takes out only the hooks setup added.
- Fixed: the copy lopan-agent keeps of your settings before changing
  them could be read by others on the machine; it is as private as the
  file it copies.

- What the window holds of the map (the selection, a second place
  picked, a path shown, a name being typed for something, an open menu,
  text picked out, what is under the pointer) is held by what it is, and
  found again in one place whenever the map changes. Four faults of one
  day had the same root: each was a thing still held by its number in
  the map before. Now a second place picked with Shift and a path shown
  stay through a change; text picked out stays if its text did; a search
  being typed is made again; and where something has to be let go (it is
  gone, a box was in the hand) a word says so.
- Two functions of one name: if another of that name is added above the
  one selected, the selection stays on the one it was (told by its
  content). A rename or a menu open on it, when both changed at once and
  nothing tells them apart, is closed with a word, not guessed.
- Fixed: with the pointer resting at the end of a line that is cut, a
  change of the project could crash the window: the card of the rest of
  the line was read from a node of the map before.
- Fixed: an undo wrote over what another program had written to the file
  since the edit, and said "undone". The undo carries what its edit left
  (`put` and `del` take a last field for it) and is refused if the file
  is no longer that; redo likewise. An undo over several files is all of
  them or none, and a refused one stays to be tried again.
- Fixed: on a project on another machine, a second edit sent before the
  next refresh was refused as "changed by something else", when it was
  the first edit that changed it. The lopan there looks again after each
  edit it makes.
- Fixed: a value typed in the pager was written to whatever cell was
  under the cursor at Enter. If a row came or went above it while the
  value was typed, the value went into another row, and the note said
  "done". The cell is now the one `e` was pressed on: the typing follows
  it if it moved, and ends unwritten, with a note, if it changed or went.
- Fixed: a rename, a note or a new file's name typed in the box at the
  top, and an open menu, were about a node by its number; a new index
  arriving meanwhile (a file saved elsewhere) made them about another
  node. Renaming `yak` while a function was added above it renamed that
  function. They now stay with the place they were opened on, or close
  if it is gone.
- Fixed: an executable was one no more after a move, a rename, or a
  removal and its undo (755 became 644). A file written in the place of
  another keeps its mode, and the undo's `put` carries it.
- Fixed: an edit wrote over what another program had written to the same
  file since the map last looked, and said "done". Every file is read
  again just before the writing; if one changed, nothing is written and
  the file is named. A file that can't be read is refused too: removing
  one used to succeed, with an empty file as its undo.
- Fixed: an edit over several files that failed at one of them (a
  read-only file) left the others changed, with nothing to undo. What
  was written is put back, and the edit is refused as a whole.
- Fixed: a program started from lopan, or from a source built on its OS
  layer, could keep the end of a pipe meant for another program started
  at the same moment by another thread; the read from that one then never
  ended. Pipes are close-on-exec from the moment they are made, and an
  editor started from the window keeps none of lopan's open files.
- Every link of the map at once: `L`, or "all at once" in the lines
  panel, draws all the links faintly under the selection's own, a closed
  box standing for what is in it. A source asks for it by type with
  `a . all-links:TYPE` on the root (`all-links:*` for every type); the
  protocol's number stays 3. Those lines count when a map is opened and
  when its grain changes; in between the window follows them only until
  the reader presses `L`, whose choice then holds.
- A source with grains is told what the window shows just before a change
  of grain, when that changed since it was last told: one that cuts its
  map around the selection used to get a selection a second old, or none.

## 0.8.3

- A source that prints a line of its own on stdout before an answer is
  told so, with the line; it used to get "not a directory".
- Fixed: a source that gave a text billions of columns hung the window.
- Fixed: a long name that isn't in Latin letters was cut in the middle
  of a character in the trail's list and tags (and in the path's, the
  menu's and a toast's), and ended in a broken sign.
- Fixed: in `lopan HOST:DIR`, what stood before the colon was read by
  the shell, so a name with a backtick, `$(...)` or `;` in it ran
  commands, and one starting with `-` was an option to ssh. A folder with
  such a name, its name completed by the shell, was enough. The name now
  reaches ssh as one word, and one that starts with a dash is refused.
  A folder or file that is there under a name with a colon is opened as
  what it is, not looked for on another machine.
- Fixed: a window, `lopan serve` and lopan-agent each kept one frontend
  running for every language in the project, from the moment it was
  opened (thirty for a project of thirty languages, idle for days). One
  now starts at the first change of a file in its language, and is ended
  when it was not asked for five minutes. The first save in a language
  takes about 60 ms longer; opening is as fast as it was.

## 0.8.2

- Fixed: a map that changes while it is dragged stopped following the
  pointer at each update, until the button was pressed again; on a
  source that changes every second it could hardly be panned.
- The card of what a source counts starts under its title (it is often
  tall, and looked at now and then); a click on the title opens it, and
  that is remembered.
- Whoever makes a kind layer can say the place and the colour of each of
  its words: `a . layer-colour:NAME:WORD [PLACE ]COLOUR`, a line of the
  root for each word, with one of eight colour names. A layer's command
  prints them; a source sends them in its index (the protocol's number
  stays 3: a window that doesn't know them leaves them alone). The
  legend lists only the words some node has.

## 0.8.1

- What is gone to (search, "Go to", Enter, the first fit) is set in the
  part of the window the cards leave free, not under the stats or the
  layers; a card that folds or grows moves nothing.
- On the map of a source (`--with PROGRAM`), what is only for code is not
  offered: the layers that come with lopan, the editor, copying a
  location, renaming, moving, new files, removing, labels and groups.
  Their keys say so. A source's own layers stay.
- A search that finds nothing says so; an edit that is refused always
  says something; on a map that changes by itself, "updated in" no longer
  wipes the answer to a key just pressed.
- The settings file stays as you wrote it: a change from the window edits
  the one line of its key and leaves comments, order, spacing and unknown
  keys alone (it used to write the whole file again). A link to the file
  stays a link, the file keeps its mode, and one that can't be written is
  said so.
- A trail: a link taken from the selection (its line, its arrow at the
  window's edge, a name in the code, a row of used by / depends on)
  selects its other end, and the step stays on the map, numbered, with
  the link taken. Backspace goes a step back, a click on an earlier step
  returns to it, `w` shows all of it, Esc ends it. A link to an earlier
  step closes a ring and keeps every step. The steps are listed across
  the top, each a click away. `T`, or "only" at the end of that list,
  hides the other links of the place and leaves the trail alone. (A click
  on a line used to fly to its other end and leave the selection where
  it was.)
- An open box keeps its name when seen from far: the biggest boxes are
  named first, and a name is left out only when it would run into
  another name (it used to go whenever it would cover a box inside). A
  name in the way is passed along the top edge; a closed box's own name
  moves below one that hangs over it.
- A layer of kinds on a closed box that holds more than one word: a
  stripe for each, in the legend's order, as wide as its share and never
  too thin to see. It was painted in the one word most had, so one
  destroy among many creates was not seen until the box opened.
- A source that places every box and sends a node without one is told
  which node, on the map and on stderr; its layout was given up in silence.
- Fixed: a comment at the end of a `#define`'s line put that definition
  inside the next one, so its name led elsewhere.
- Fixed: `a` (all links) on a name used nearly everywhere showed fewer
  users than its direct links did.

## 0.8.0

- Remote protocol 3: fewer questions, and one way to say things about
  text. Protocol 3 doesn't talk to protocol 2: both ends need 0.8.0.
  - What is said about a piece of text is a span, in the text's own
    record: its colour, the cell it belongs to, a note, where it leads,
    whether it can be changed. Pages are asked through `files`; `page`,
    and the `r` and `c` records after a page, are gone.
  - Came into sight and went out of it are kinds of the two marks a
    delta has (`node ID shown`, `drop ID hidden`).
  - A refresh carries flags: `paused` (was the questions `pause` and
    `resume`) and `all` (was `touch`, which the window never sent to a
    source elsewhere: F5 now reaches it).
  - The two ends say which protocol they speak before anything is
    opened (`hello`); one that speaks another is refused in plain words.
    `open` answers four fields; a source warns of what it lacks itself
    (`warn`), shown as a note on the map.
  - Arguments for a source come after `--` on the command line and are
    fields of `open`, each whole.
- `lopan PLACE --with PROGRAM`: a source is named by its own program, on
  the PATH or by path. `HOST:path` is always a machine. No settings are
  needed for a source on this machine.
- A place that could not be opened says why where the command was typed,
  not only in the window.
- Fixed: a long path in the list of recent projects ran out of the start
  screen; it is cut at its start now.
- `o` opens the pager on the selection and closes it; in the pager `q`
  closes it (it used to quit lopan).
- A first word that is neither a directory nor a command says so, in
  place of "which files?"; `--with` is in `lopan --help`.
- The shortcuts (`?`) list the pager's keys, Enter and zoom, and are set
  in columns when the window is too short for one.
- Quitting is `Ctrl+Q` only: a stray `q` on the map no longer closes
  lopan.
- The small map keeps under the lines and layers in a short window, and
  steps aside where they leave it no room.
- The Unfold button shows its key, `o`.
- Installed with Nix, lopan is about 220 MiB with everything it needs,
  from about 1 GiB: its SDL is built for the window only, without sound
  servers, the tray, or a file dialog made of GTK.
- Fixed: names of places off screen were drawn over the notes at the
  bottom of the window.
- A cell a source says can be changed is given a new value from the
  pager: `e`, the value, Enter. It is an edit like any other: `u` undoes
  it.
- The page shown in the pager is read again whenever something changed,
  and a link on a page can lead to a page of a big node.
- How big a text leaf's box is, is part of the format (docs/format.md),
  and docs/remote.md says what a source can rely on: a source that
  places its own boxes needs nothing but the two documents.
- Fixed: copying a node's text stopped at 16 000 bytes, and so did the
  pins saved with a project.
- Fixed: the pager reached past the window's edge when a page made it
  wider.
- Inside: the pager's page is a module of its own with unit tests;
  scripts, input and the app's loop are in named parts.

## 0.7.1

- Pages: a source can say a node has more than its box holds
  (`a ID pages N`). A button by the selected box unfolds it into a window
  over the map, read page by page and dragged by its title. While open,
  it follows the selection. Clicked, it has the keys: arrows or h j k l
  move a cursor, Page Up and Page Down or Ctrl+P and Ctrl+N turn the
  page, digits and Enter go to one; `[` `]` still go back and forth
  through what was looked at. Text is selected with a drag or a double click and
  copied with Ctrl+C.
- A page can carry links (`r` records), which lead to their node, and
  cells (`c` records): bits of text that are one thing, such as a byte's
  hex digits and its character, lit together under the cursor, with a
  note at the foot of the window. See `docs/remote.md`.
- Fixed: rows and boxes that show a remote file no longer go blank while
  a change to it is fetched (a live heap flickered).
- Fixed: the lines that use the selection were marked over the lines to
  them.
- Fixed: a source's stats card went under the small map; it stops above
  it now and its rows scroll.
- Fixed: a box with no text lost its name when seen close up.
- Fixed: a container's name too long for its strip was drawn over its
  first child's.
- Fixed: on the web, the map was blank in Chromium on a HiDPI screen.
- Memory on Linux and macOS is reserved without access until used, so
  lopan starts on systems that don't overcommit.
- lopan-ts starts faster with large query files: Lean in 0.3 s (was
  2.4), a cold scan of the test project in 1.5 s (6.1).
- Fixed: quitting while a remote source had gone quiet waited forever.

## 0.7.0

- Remote protocol 2: one way to do each thing, and fewer round trips. A
  look for changes is one question (`refresh`, carrying what is in
  sight); files come with their colours and changes, any number in one
  question, only what changed in the index comes after a change (`index-delta`).
  Over a slow link, zooming through a large map went from 26 s to under
  5 s. Protocol 2 doesn't talk to 0.6.0: both machines need 0.7.0.
- The window never waits on the network: looking for changes, and the
  files a frame lacks, are asked on another thread (drawn as grey lines
  until they come).
- The other end doesn't have to be lopan. A source describes itself in
  its answer to `open`: it can place every box itself, build only what is
  in sight, offer its own grains, keep its connection as a session,
  and say things into the log. See `docs/remote.md`; heappopotamus, a map of a
  program's memory, is the first such source.
- A source's stats panel: a card of rows (a name, a value, a small line
  chart of the last minute), left of the lines and layers.
- Kinds of change: a source can say what kind of change a box had (new,
  removed, written, busy, grew, shrank), each lit in its own colour for its
  own time, with a legend of the kinds in use. Busy lights a box without
  counting as a change.
- Space pauses the map, to read it while things move: no changes,
  messages or following until Space again, then all at once. A source that
  builds what is in sight is still told the view, so zooming in works.
- A layer's colour on code moves to its border once the code's lines
  show, so the code keeps its own background.
- Fixed: on macOS a script's refresh missed a change the file watch told
  of a moment late.
- Fixed: the window left its project open when it quit (a remote's
  connection was never told to end).
- Tests: a golden file of what the window asks of a source, each way a
  source can be.

## 0.6.0

- Projects on another machine: `lopan NAME:path` opens one through ssh,
  tssh, `docker exec -i` or anything else that joins a stdin and a stdout
  to it. lopan runs there (`lopan serve`) and does the work next to the
  files; the window asks for the index, the files you open, their
  colours and changes, and sends edits. Each remote is a name in the
  settings (`remote.NAME`, `remote.NAME.lopan`, `remote.NAME.editor`); a
  name with no settings is a host for ssh. See `docs/remote.md`.
- A left drag pans by default, on code too. The setting `left select`
  makes a left drag on code pick text instead.
- 3D: `level` and `steps` place definitions too, among the ones beside
  them, so an opened file's blocks stand at their own heights.
- Fixed: laying out again from a saved layout moved boxes by a hundredth.
- Fixed: a group inside a group was hashed from its inner group's old
  hash, so its label stopped matching once read back.
- Fixed: a rename stopped at 256 files; deep nesting and many kinds of
  nodes were cut off quietly. None of these has a limit now.
- Fixed: a broken line in a saved layout no longer stops the window. The
  core says what is wrong and carries on instead of ending the program.
- Sorting is stable everywhere, so lopan gives the same output on every
  system (Windows had differed on one-line definitions).
- The start screen shows the version.
- Tests: golden files of lopan's whole output (and of the remote
  protocol), property tests (layout, refresh, file order, edit and undo,
  damaged and round-tripped indexes, lopan-ts on broken source, remote
  projects), and CI on Linux, macOS and Windows, with the sanitizers and a
  weekly deep search.
- The source is in one folder, `src/`; file names say the part.

## 0.5.0

- macOS and Windows: lopan builds and runs there (Windows tested under
  Wine so far). The OS layer has a Windows part (`os_windows.c`) and
  watches files with FSEvents on macOS and ReadDirectoryChangesW on
  Windows. Without nix, `just build` builds the grammars from source
  (`tools/grammars.sh`, `lang/grammars`). The flake builds on Apple
  silicon too.
- `#match?` in queries no longer needs the system's regex library.
- Memory an arena gave back really goes back to the system: it was asked
  for at an address the system does not take.
- `nix build .#windows`: the Windows programs, cross-built, to run with Wine.
- The selection's "depends on" and "used by" lists start folded; opened,
  they stay open (the setting `info`).
- Shorter text in the window: mode chips, toasts, settings, shortcuts.
- Web: lopan downloads and starts while the project's files are read, and
  the grammars come as soon as the file list says which; the list is one
  GitHub request, not two; files are read 32 at a time. The fonts are cut
  down to what code is written in: 500 KB less to download.

## 0.4.1

- Web: grammars that write to `stderr` (Swift) load. Before, one failing
  grammar stopped every grammar loaded after it, and the page crashed.
- Web: a grammar that can't be loaded leaves its files as plain text.
- Web: a page that embeds lopan can talk to the map: `Module.lopanTell`
  sends a message or moves the map, and the events `lopan-select` and
  `lopan-places` report the selection and every place on the map.
- The home page: shorter text, and the top part fills the first screen.

## 0.4.0

Changed:

- The detail level of single lines is gone; a level of files takes its
  place (`g`, then `f`; `--grain file`).
- A left drag on code picks text instead of panning, and Ctrl+C (Cmd+C)
  copies it. Off the code it still
  pans; the setting `left pan` brings back a left drag that always pans.
  The middle mouse button pans from anywhere.

Seeing the code:

- A detail level of interfaces (`g`, then `i`; `--grain interface`):
  each function shown as its doc comment and prototype (cut where its
  body opens), with how much of its body is left out. In each file, what
  other files can use comes first, with a bar; what is private to it
  follows, pale.
- A detail level of files: each file one box with its whole text, the
  lines running between files. A long file set in several columns has an
  arrow at the end of each column ("line 413 at the top") and at the top
  of the next ("from line 412"), pointing the way; a click goes there at
  the same zoom.
- A 3D view (the cube button by the corner one): the map tilts, places
  stand up as blocks as tall as the tint layer that is on says (level,
  steps, churn, age...), and the selection's lines arch over the map from
  block to block. Zoomed in far enough to read, it lies flat again.
- Long lines: shown whole by default, up to 300 columns, and wrapped past
  that; or cut at 100 with the rest on a card, or wrapped at 100 (the
  `lines` setting). Before, anything past 100 columns was not shown at all.
- Chinese, Japanese and Korean in code take two columns each, as in a
  terminal, instead of running into each other.
- `s` pins a place, `p` lists the pins.

The map:

- With `a` (everything reached), what is reached only through something
  else has a dashed, lighter line, and comes dimmed after the direct ones
  in the panel.
- Lines are drawn with soft edges, so a thin line looks the same width
  wherever it falls.
- The minimap shows the layers that are on; what changed stays orange.
- A button in the corner hides every panel; on a touch screen, flick to
  pan, hold for the menu, tap with two fingers to zoom out.
- The settings show how much the cache and the saved state take.

Languages:

- Standard ML (`.sml`, `.sig`, `.fun`) and WebAssembly text (`.wat`,
  `.wast`); in the matching tests like the rest.
- The web app reads every language the desktop does. Each grammar is a
  module of its own, fetched only when a project has that language: the
  page itself went from 15 MB of WebAssembly to 2.4 MB (600 KB compressed).

Big projects:

- The whole Linux tree (97,000 files, 4.7 million places) opens in the
  window in about 90 seconds, in about 8.3 GB (the agent: 6.9 GB); a
  subsystem such as `net/` in seconds. Names are kept once, a mention is
  24 bytes, a file's text is read when it is shown, and `lopan scan`
  streams its index.
- `LOPAN_MEM=1` says where a scan's time and memory go.

Elsewhere:

- lopan's page on GitHub Pages is the web app, with the docs under it;
  `site/` is gone.

## 0.3.0

Finding your way:

- Selecting something marks its exact uses in the code: in its own text,
  the names it depends on; in the code that uses it, the line that does.
  Blue lines end at that line.
- `j` and `k` step through every use of the selection in the project.
- The panel lists the lines of code under each place it names; click one to
  go there. "… N more" unfolds the rest of a list.
- Places off screen get an arrow at the edge of the window.
- Hover a name for a card with its definition; every mention of it in view
  lights up.

Matching:

- Every language is held to the same tests (`tests/matching.sh`): an
  import is followed, a name defined inside a function stays there, a
  parameter hides a definition of the same name, a private definition is
  not seen from another file, a name defined twice is not guessed at.
- Privacy is read in 19 languages: `export`, `pub`, export lists,
  `provide`, `_names`, lowercase Go names, `private`, `defn-`, `defp`,
  `Local`, an OCaml `.mli`.
- Included text (`#include`, a sourced script) counts as part of the file
  that includes it; declared modules (`package`, `defmodule`) can be
  imported.
- A match picked out of several of the same name is marked as a guess: a
  faint dotted line under it.

Changes and agents:

- What isn't committed shows in the code as a diff: new and changed lines
  in green, a red line where lines were taken out. Hover the margin for the
  old lines against the new.
- The follow log reads a little markdown, and shows what an agent is
  reading, searching and running as one quiet line that opens step by step.
- With a prompt, an agent is asked to narrate its work on the map.
- The log and the selection's panel keep fixed heights; drag the gap
  between them to set the split. Both fold away, and both scroll by the
  wheel or by dragging their bar.

Elsewhere:

- The window in five more languages: 简体中文, Español, Français, 日本語,
  Deutsch.
- A home page (`site/`), published to GitHub Pages with the web app under
  `app/`; `just all` builds everything.
- A logo, also the window's and the desktop's icon.
- `--version` on every program, from one `VERSION` file.
