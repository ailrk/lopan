# Changes

The version is in `VERSION`; `lopan --version` prints it, between releases with the commit it was built from.

## Unreleased

- Several maps in one window: `Ctrl+T` opens one more in a tab, `Ctrl+Tab` goes to the next, `Ctrl+W` closes it. Each keeps its place, search,
  editor and history; those you don't see go on. An agent you let read one map can't read the others.
- Two maps side by side: drag a tab down over the map, to the half where you want it.
- What you choose on one of two maps side by side is lit on the other: a function in the code, and what it allocated in the running program's
  heap (this needs heappopotamus 0.7).
- The map as a ring: a button by the minimap turns one into the other. Directories are innermost, their files around them, what is in the
  files outside, as bars; all links cross in the middle. Nothing of what is in the boxes is shown, so a whole project is seen at once.
  Selection, search, layers, detail level, trail and the way back work as on the map ([docs/keys.md](docs/keys.md)).
- The panel of the selection has a button that shows it in the ring, or on the map.
- The minimap is round. Arcs over it say how far in you are, and the buttons stand around it: ring, 3D, panels, its size. It stays when the
  panels are hidden (`\`).
- A map that a program gave no size can be moved and zoomed.
- While a project is opened, or its detail level changed, the window goes on: messages from agents still come in.
- On the map of a running program or another live source, the lines of what you select come at once, where they took up to a second.
- "updated … c to see what changed" is said once on a map that changes all the time, and again when it was still for ten seconds. It stood
  over the map for as long as a program ran.
- Space can hold the program, too, where a map shows one that can be held (`pause` in the settings: `view`, as before, or `program`). The map is
  then of the very moment the program stands in, and a line says so until Space lets it go on. If it can't be held, lopan says why. For a program
  that ran before you opened it, lopan first tells you what holding it may do, and asks.
- A program can also halt by itself where its map offers conditions for that: lopan then pauses, goes to the place and says why.
- Several methods or functions you drop on another land behind it together, in the order they stood in. One did, and the rest went to the end
  of the class or file. If one of them was there already, nothing was moved.

## 0.11.1

0.11.0 with one mend. If you have 0.10.1 or 0.11.0, take this one.

- Closing a project, by `Ctrl+W` or by the menu, crashed the window. It goes back to the start screen again. This was so since 0.10.1, with
  a map of code and with one that another program draws.

## 0.11.0

Speaks protocol 3, as 0.10.0 does: programs that draw their own map need no update. lopan has a second program beside it now,
`lopan-code`: if you copy lopan by hand, to another machine too, copy the whole folder.

If you open folders that others gave you, take this one: opening one could run commands that its `.git/config` names.

### New

- You can write to an open Claude Code session from the map: `i`, and write. What you selected goes along, and the answer comes back beside
  the map. A message waits until the session has finished what it is doing, and can be taken back until then. This needs Claude Code 2.1.287
  or later, and `lopan-agent setup claude` once more: [docs/agents.md](docs/agents.md#writing-to-a-session-from-the-map).
- It can be any session that runs on your machine, whatever folder it works in, and from any map. If only one works in the map's folder, it
  is chosen by itself. From a map of something else than code,
  a message also lets the session read that map. A sentence beside the line says so, and a click on it takes that out.
- If Claude Code runs in the project's folder and isn't connected with lopan, `f` shows a card that connects it with one click, says what
  that changes in your Claude settings, and how to undo it. It can tell that on Linux; elsewhere the card comes with `i`.
- On a project on another machine you can write to the Claude Code sessions that run there, and they answer in your window. It needs
  `lopan-agent` 0.11 on that machine: copy lopan's whole folder there. If lopan doesn't find it, say where it is with the setting `remote.NAME.agent`
  ([docs/remote.md](docs/remote.md#agents-on-the-other-machine)).
- A message that still waits is delivered even if you close the window or the connection drops. Open the map again to see what waits, or to
  take it back.
- An agent can show you several places at once: the map goes to where all of them are in view and outlines them. `Esc` ends it, and a click
  on its line in the timeline brings them back. `lopan tell --focus` does it, too, with more than one `--at`.
- An agent can read a map of something else than code that you have open, such as a running program or a cluster, once you click Allow
  in its window. You see who asks, for what and why; a click on the sign at the foot of the window ends it. Without your yes the agent isn't
  told what the map is of ([docs/agents.md](docs/agents.md)). New tools: `maps` and `read`; `find`, `describe` and `inside` take a `map`.
- A program that draws its own map can say what may be done with it: open files in your editor, rename, move, remove, make new
  ([docs/remote.md](docs/remote.md), `files` and the `edit-` words). Only that is offered. Alt+drag no longer tries to move a box where
  nothing can be moved.
- A value that a program hides, such as a password in a row, can be shown in the panel: it is underlined with dots, and Enter or a click
  shows it while you are on it. `Esc`, or going elsewhere, hides it again.
- A search can find a row on a page, if the program that draws the map looks there: Enter opens the page on that row
  ([docs/remote.md](docs/remote.md)).
- On a map that a program draws, what the program found by your very words stands above names that only have their letters.
- On a project on another machine, the layers `churn`, `age` and `owner` work, and so do those the project brings in `.lopan/layers`. They are
  made there, while you go on using the map. The first three found nothing, as lopan looked for the files here. It has to be 0.11 on both ends.
- A program that draws its map, or a connection to another machine, that has owed an answer for over five seconds can be ended and started
  again: `F5` says what that does, a second `F5` does it. Only closing the window helped.

For programs that draw their own map, all of it optional: `MISSING` in the answer to `open`, the flag `lit`, and `shown` on a span
([docs/remote.md](docs/remote.md)).

### New: for coding agents

- Three new tools for agents, for what takes many searches otherwise: `callers` (who calls something, over several levels), `path_between` (how
  one place leads to another) and `unused` (what nothing calls or names any more). Every tool takes a plain name now,
  and `callers` several at once.
- An agent can ask what changed since it last asked: `inside` with `by` `changes`, for the code and for any map you let it read. The answer
  names the innermost places that are different, new, moved or gone.
- An agent that asks what is `inside` a place gets the largest first, by lines or by one of lopan's layers, in at most 40 rows. The last
  line says what is missing and how to go on. It got 200 rows in the map's order.
- Asked for a measure on such a map, `inside` shows for a box without a value the first one in it and where that is, as it does for code.
- `lopan-agent setup claude` adds hooks that tell when Claude Code starts and when it waits for you, and its hook after a tool now comes after any tool.
  Run it again if you set lopan up before.

### Changed

- Installed with nix on Linux, lopan is dark now if your desktop is, as it was always meant to be. To keep it light, press `,` and set
  `theme` to `light`, or start it with `--light` for once.
- What reads a folder of code is a program of its own now, `lopan-code`. The window, the commands and `lopan-agent` start it and ask it, for
  a folder on your machine as for one on another. It lies beside `lopan` in every package; if you copy lopan to another machine by hand,
  copy the whole folder: without `lopan-code` no folder of code opens, and `lopan-ts` and `lang/` read the languages. If `lopan-code` ends,
  the window stays, and `F5` starts it again. A big project takes about a fifth longer to open and to update after a save, and about as much
  memory as before: one of 46,000 files 6.5 GB to open and 10 GB at a save.
- `[` and `]` go through the places you were at the same way every time. You get back the box, the view, and the editor with its tab, page,
  row and panel; a click on a box counts as a place, too. After following a link to a box that first had to be fetched, `[` did not lead
  back. If a box is gone, you get what it was in, and lopan says so. Going back over a change of the detail level changes that back, too.
- A project opens at the detail level (`g`) you picked there last.
- What you selected stays outlined when you change the detail level: a function's file, or every place it is in on a map a program draws
  itself. Esc ends it.
- `g` also lists, pale, the levels such a map can't show this time, with what they need.
- With the editor open, a number or letter picks a line in the menu that `g` opens. Only a click did.
- In the panel a click anywhere on a row that holds others opens it, not only on its triangle. The row of tabs stands still while the tab you
  choose is in sight. A page you haven't touched stays at its top as it changes. A link to a page that has only just come opens that page.
- Every box you type into has a cursor: arrows, `Ctrl` with them for words, `Home` and `End`, `Shift` to select, `Ctrl+Z`, the mouse. `Ctrl+Backspace`
  removes a word; it removed everything. A paste goes in whole or not at all, and lopan says why not. It was cut at the box's end.
- In the editor's search, Left, Right, `Home` and `End` move in the words you typed. Up and Down go into the text, as before.
- A window that nobody touches draws nothing. It drew twice for every look at the disk, over two times a second.
- The timeline scrolls evenly, by where you are in it and not from message to message. What you opened stays open, and what you read stays
  where it is while new messages come in below; their number stands at the lower edge, and a click on it goes there. While you write,
  `Page Up` and `Page Down` scroll, too.
- A long message in the timeline opens with a click on `more`; it was cut at six lines. A name in it that is one place on the map is a link.
  Tables, lists and code in it are set as such.
- With a menu or a list open, only what lies on top lights up under the pointer, not what is behind it.
- What agents and `lopan tell` say reaches the window through `lopan-agent` now, which lies beside `lopan` in every package. If you copied `lopan`
  alone, copy the whole folder: without `lopan-agent` the window shows none of it.
- After a lost connection `F5` keeps your place on the map and the timeline. It showed the whole map again, and an empty timeline.
- What a coding agent says in the timeline is kept apart by its session, if you have several open on one project: what two of them read and
  run is no longer joined in one line. `lopan tell --session ID` names one in a script. [docs/agents.md](docs/agents.md)
- A layer that has the same number everywhere paints its boxes pale, and its legend says that number once. They all had the strongest colour.
- A saved file in a big project on another machine is on the map sooner, after about half the time with 12,000 files, and lopan needs
  less memory, there and here.
- On another machine, a program that reads a language ends after five minutes without a question, also while the window is paused.

### Fixed: your files

- Opening a project no longer runs commands that its own `.git/config` names. An unpacked archive or a shared
  folder brings that file along, and a clone can, in a folder that is a repository by itself. git runs filters, hooks, `core.fsmonitor`,
  `textconv` and others from it unasked. Filters in your own git configuration are used as before. A file that only
  the project's own filter could compare is not marked as changed.
- Ctrl+C, or a logout, in the middle of `lopan edit` no longer leaves half of the files changed: the edit is finished, its undo printed, and only
  then does it end.
- A file or folder that was closed to others after you renamed or moved it stays closed when you undo that. `u` gave it back the mode it had
  before.
- Undoing an edit of many files takes about as long as the edit: half a second for 1,500 files, where it was 19. A logout in the middle of it
  could leave part of them undone.
- What you did can still be undone after you change the detail level (`g`).
- When the connection to another machine's project was lost, `u` still undoes what you changed before, once `F5` has connected again. It said that
  there was nothing to undo. What was written to a file meanwhile is not written over: lopan says so. What was selected stays selected, too.
- A setting you change in the window is kept also if a stray carriage return stands in the settings file. It could be written into the
  line before it, or not be read.
- The list of recent projects can be read by you alone.

### Fixed: the map

- A very big project on another machine opens; tried with 46,000 files of C. The connection ended before the map came.
- More links on the map: a C file that is included into another sees the static functions of all headers there, and a Haskell module that
  exports itself exports all it defines. Their calls were missing.
- A function that is defined several times, once for each system for example, is no longer said to be used by nothing when it isn't known which
  one a call means. An agent's `mentions` lists these calls and the definitions; the panel says `not clear`, or `3+` where it knows
  of three uses, and `w` that it doesn't follow such a name.
- On a map that a program draws, "updated … c to see what changed" comes up only when something changed. It came, too, when boxes only opened
  or closed as you zoomed.
- The outermost box stays selected when the map changes. On a map a program draws itself, its selection could be lost at each update.
- Changing the detail level no longer marks every box as just changed, on another machine's project or a map a program draws itself.
- A closed box is coloured by all that is in it, on a map that a program draws, too. Something was left out if its id sorted before the box's.
- The text in a box is asked for again whenever its program says that the box changed. It could stay the old one, if the program gave the box no
  hash or the same one.
- A map exported (`x`) from a project on another machine, or from a map a program draws itself, has the texts of its files. They
  were empty.
- A search for a whole name goes to what is called that. A file whose name only begins with it could stand above it.
- After a search, `o` pressed right away opens the tab with what was found. For up to a second it could open another one and stay there.
- `w` between two places too many steps apart says how many there are; it said that there was no path.

### Fixed: the window and the commands

- The screen goes dark and locks by itself again while lopan is open. An open window kept it on.
- The list of shortcuts (`?`) is whole in a small window, and with large letters: it scrolls. Its ends were cut.
- Ctrl+Q, or any key or click with Shift, Ctrl or Alt, counts as you pressed it even if the window was busy just then. Ctrl+Q right after an
  edit of many files was lost.
- A second Ctrl+C in the terminal, or a second SIGTERM, ends lopan even if its window hangs. Only `kill -9` did.
- A window told to close in its first moments closes, also if the program that draws its map says nothing. It could stay open for good.
- On a system with a font for code and one for another script alone, such as Thai, names and buttons were rows of empty boxes. They are
  set in the font for code.
- A prompt that Claude Code sends itself, as when a job in the background has ended, no longer stands as `you` in the timeline.
- The line with an agent's steps is cut at its end, no longer in the middle of its first word.
- `lopan tell` says so when the place is not a directory; the message went nowhere.
- Ctrl+O on a desktop that has no dialog for folders says so, and what is missing. Nothing happened.
- Installed with nix, lopan didn't reach the desktop on Linux: Ctrl+O showed no dialog unless zenity was there, a dark desktop wasn't seen
  (above, under Changed), and fcitx wasn't asked under some Wayland desktops.

## 0.10.1

0.10.0 with one mend. If you use `w`, take this one.

- After `w`, which shows the path between two places, the window could hang for good and had to be killed. It happened when the names of two
  places on the path lay over each other: often if lopan's scale was one like 1.1, seldom at 1, 1.25, 1.5 or 2.

## 0.10.0

Speaks protocol 3, as 0.9.0 does: programs that draw their own map, and lopan on other machines, need no update.

### New

- **An editor for what another program's map has to say.** Select a box and press `o`: what 0.9.0 showed in a window over the map is
  read beside it now, so you see where you are while you read. It stands at the foot of the map; the buttons in its title put it
  at the right, or let it float. The place and the size you give it stay.
  - **Tabs**, one for each topic: a log, its events. The editor stays on the tab you are on as you go from box to box. A log opens
    at its end and follows it.
  - **A panel** beside the page says more about the line you are on, with links to follow and values to change. It can have tabs of its
    own, and rows that open to show what is in them.
  - What belongs together lights together: a field in the panel and its bytes on the page. It can also stand on a ground of its own, so
    that you see a struct's fields in its bytes.
  - `e` types a new value where the old one stands. If it is refused, a line in red says why, and what you typed stays so that you can
    put it right.
  - **Search**: `/` or `Ctrl+F` searches the page you are reading, and can show only the lines that match. If the program that draws
    the map can look through all of a table or a log, Enter does that when the page has no match. On the map, `/` is still the map's
    search.
  - Its title says what the box is and which boxes it is in. Click one to go there.
  - If the box goes from the map while you read, the text stays, under a line that says so. A box with nothing to read says that, too.
  - In a table every other row is paler. A wide one scrolls sideways, and the names of its columns stay on top.

  [docs/keys.md](docs/keys.md) has its keys. Tabs and the panel come from the program that draws the map: [docs/remote.md](docs/remote.md)
  says how. From one that doesn't have them yet, you read its pages, as before.
- **A long text opens at a size you can read**, at its beginning, or at the line you double-click, and the wheel reads on in it. At the
  end of a column it stops; turn it once more to go on in the next. It used to be shown whole, too small to read. `Ctrl` and the wheel zoom there; once you drag the map, the wheel zooms again.
- **`lopan sources`** lists the programs you open maps with: the version and the protocol of each, and whether it fits this lopan.
  `lopan --version` says the protocol, too.
- Where nothing leads to a place, its card says so: "used by: none found" on code, where names are matched and a use through a macro or
  a string isn't seen; "used by: not known from this map" on another program's map, or which box around it has the line.
  There the card also says what it counts: "depends on 2 boxes".
- A search on code that finds nothing says that names were looked through, and not the text in files.
- A program that draws its own map can add rows to the right-click menu for what can be copied: a path, an address, a command.
- For coding agents: `describe` marks what is a guess, as the window does with a dotted line, and says "none found" and what can be
  missed. `find` says which project it looked in.

### Changed

- **What changed can be told without its colour**: the box has a sign in its corner, + for new, - for removed, a triangle for a size that
  went up or down, a dot for a change in place. A removed box is dashed. The legend shows the signs.
- **Another program's map: a box's name is large, and the count and size behind it stand small below it.** From far away the name alone is
  shown. On a box that a layer has coloured, the small text is darker, on maps of code too.
- The icon is in the window's green now, with a drawing of its own for small sizes.
- A lopan built between two releases shows the last release and the commit: `0.9.0+a1b2c3d`.

### Fixed: your files

- When edits to several files, or their undo, failed half way and couldn't be taken back, what was done couldn't be undone, and the text
  of a removed file was lost. `lopan edit` prints the undo of what stays done, too.
- On a page whose rows come and go, `e` could change another row than the one the cursor had been on, if another program added or deleted
  one above it. The cursor stays on its row now, and if that is gone or was changed, `e` says so first.
- `Delete` and a move left out some of the places you had picked and still said "done": one inside another, a function when a file was picked
  too, or some of many. Of several functions of one name, they could refuse, or take another one with the same text.
- A Python file or folder renamed to something that can't be imported (`my-util.py`, `class.py`) had that name written into the files that
  use it, which then didn't run. lopan leaves those imports alone now, and says which files have them. The same for Haskell and Java.
- Python: a file with a relative import (`from .util import f`) wasn't updated when `util.py` was renamed or moved, and lopan didn't
  say so. It is now, and lopan names the files where the old name is left. Imports with two dots or more have their lines on the map.
- Python: `import util` became `import util2` when `util.py` was renamed, and the code below it, which says `util.f()`, didn't run any more.
  It is `import util2 as util` now, and `from pkg import util` is mended the same way. With two files of one name, the import of the
  other one could be changed.
- When a folder is renamed, moved or removed, files that git ignores stay behind in the old one. lopan says so now.
- A file or folder couldn't be renamed to a name with a space in it.
- A folder renamed or moved whose files couldn't be written in the new place left an empty folder there, and lopan said nothing was changed.
- A folder lost its sticky or setgid bit when it was renamed, or removed and brought back. The undo of an edit set a file's permissions
  back, too, though another program had changed them since.
- When many programs wrote to a project's inbox at the moment it was shortened, a few of their messages were lost.

### Fixed: the map

- On a map that another program draws, a box you selected stays selected when its name changes with what is in it (a size, a count).
  Before, the selection was gone at the next change.
- A file written while lopan was still reading other changes (a branch checked out, an agent writing many files) could stay on the map as it
  was until something else changed.
- The search didn't find `write_pack_file` when you typed `write pack`.
- `Backspace` at the start of a trail went back and forth between its first two steps. It goes on to where you were before.
- In a folder of more than 3,000 things, one that grew was drawn over its neighbours.
- In the 3D view a box could be drawn over one in front of it, and a click could pick the one hidden behind.
- On another program's map with very long ids, the selection could be lost or go to another box when the map changed.
- On a page with accents, Chinese or Japanese in a line, what followed was drawn too far to the right, and lit and clicked beside its place.
- The tip of a row in a card lay under other cards, and a long one ran out of the window.
- A message wider than the window was cut on both sides. You can read its beginning now.
- A project that couldn't be opened from the start screen: the window says why now. Before, only the terminal did, or nothing.
- Hebrew in code was drawn as signs for a missing letter.
- The small triangles that fold a card were empty boxes on a system with only the Liberation fonts.
- On a system with few fonts, names and messages could be set in the font for code, too wide for their places.
- Lists showed "." as the place of a thing at the top of the map.
- `w` showed a long path as if each step were a call, though at one of them the code only named a function and didn't call it. Such a
  step is dashed now and says "mentions", and the message counts them.
- A line you went to in a function with very long lines was too small to read. It opens at a size you can read, with the name in sight.
- In other languages than English, some words stayed English.
- The map follows every file in projects with more directories than files, as Java and Kotlin ones often have. A change in some of them was
  missed until you pressed F5.
- The text in a box stays when you change the detail level of a big project on another machine. It could turn into empty squares.

### Fixed: the exported page

- A new `#place` in the address of an open page did nothing until it was loaded again.
- A file without text (empty, or binary) had no name once you were near.
- In a wide window the small map lacked its lower part. The map vanished for a moment while the window was resized.
- Colours stood beside their words after a letter that isn't ASCII, and wide letters (Japanese, emoji) lay over what follows them.

### Fixed: in the browser

- Of a project with more than 6,000 files the page mapped the first 6,000 and didn't say so. It says now what is left out, for as long as the map
  stands, and leaves out files without text first: pictures, archives, compiled files.
- The first map somebody opens says what to do with it.

### Fixed: Windows

- `lopan-app.exe` opened a console window beside its own.
- An editor for the terminal, opened with `e`, had no window to be seen in.
- Without `sh`, no program that draws its own map could be opened, and the message didn't say why.

## 0.9.0

### Moving up from 0.7.0

- **Projects on another machine: update lopan there too.** This version speaks a new protocol, and doesn't talk to 0.7.0.
  It says so if the other end is older.
- **A program that draws its own map has to speak the new protocol too.** One made for 0.7.0 is refused, and told so:
  update it with lopan.
- **A program that draws its own map is opened with `--with`**: `lopan PLACE --with PROGRAM`, its arguments after `--`. It needs no
  settings any more. `NAME:PLACE` with `remote.NAME` in the settings still opens it, but lopan then takes it for a project on
  another machine, and offers layers and actions that are only for code.
- **`Ctrl+Q` quits.** `q` on the map doesn't any more.
- **A click on a line selects the place at its other end.** It used to only move the view there.
- **A project's own layer can't replace one of lopan's** (`churn`, `age` and so on). It is left out, and lopan says so. Give it
  another name.

### Security

- Opening `lopan HOST:DIR` could run commands hidden in HOST: a backtick, `$(...)` or `;` reached the shell. Completing the
  name of a folder somebody else had made was enough.
- A downloaded project could put its own command behind a layer such as `churn`, which then ran when you clicked it.
- The copy `lopan-agent` keeps of your settings could be read by other users of the machine.

### New

- **Trails.** Click from line to line, and each step stays on the map, numbered, and in a list at the top. `Backspace` goes a
  step back, `w` shows the whole trail, `T` hides everything else, `Esc` ends it.
- **Every link at once**: `L`, or "all at once" in the lines panel.
- **Pages**, on the map of a program that draws its own: `o` opens what a box has to show in a window over the map,
  page by page, with links, notes, and values you can change with `e`.
- A closed box shows a stripe for each kind of thing in it, when a layer has more than one. It used to show only the most common.
- Open boxes keep their names when you zoom out.
- The search can find what isn't on the map yet: a program that draws its own map and shows only what is in view can be asked
  for the rest. What it finds stands under the other hits, and `Enter` goes there.
- `Ctrl+V` searches for what you copied elsewhere. It also pastes into the boxes at the top.
- When a program that draws its own map ends, or the connection to another machine is gone, the window says so for as long as it
  is so, and `F5` starts it again. It also says when there is no answer.
- A search that finds nothing says so, and so does an edit that is refused.
- The translations are written anew in all five languages.
- New colours, light and dark: the pale green of a printed map. Cards and buttons have square corners and no shadows.
- A new icon: a luopan, the Chinese compass.
- Installed with Nix, lopan takes about 220 MB, down from about 1 GB.
- Projects with many languages open faster: a test project went from 6.1 s to 1.5 s.

### Fixed: your files

- An edit, or its undo, could write over a change another program had made to the same file in the meantime. It is now refused,
  and the file is named.
- An edit over several files that failed half way left some of them changed. Now lopan takes back what was done, and says so
  if it can't. The same goes for an undo.
- `Delete` could remove places you had picked earlier, instead of the one you had gone to since.
- Scripts stopped being executable when they were moved, renamed, or removed and brought back.
- A folder only you could open was open to others after a rename or a move, or when it was removed and brought back.
- A rename, a note or an open menu could end up on another function, if a file was saved while you typed.
- Two windows open on one project lost each other's pins.
- lopan's settings file keeps your comments, order and spacing when you change something in the window.

### Fixed: the map

- The selection, a path and a second place you picked stay when the project changes.
- Dragging the map goes on when it changes under the pointer.
- The window could crash when a project changed while the pointer was on a line that was cut off.
- `a` on a function that reaches much could crash the window in a big project, and made it crawl.
- A connection that failed before the map had come emptied the layout saved for that project.
- What you search for or go to is no longer hidden behind the panels.
- A comment at the end of a `#define` hid the definition after it.
- Long names in Chinese, Japanese and other scripts are no longer cut in the middle of a character.
- lopan starts on systems that don't overcommit memory, and doesn't hang when you quit while another machine has gone quiet.
- It no longer keeps a helper running for each language in the project.
- In the browser, the map was blank in Chromium on high-resolution screens.
- In the browser, when lopan stops for good the page says why. The map used to just stand still.
- Messages and other rounded boxes had a light or a dark line one pixel wide in them.
- With the pager open on a map that changes by itself, the boxes behind it lost their text for a moment at each update.
  A box keeps its text, and one whose text changed shows the old one until the new is there. The pager's own
  "reading…" no longer comes and goes with each update.
- A `nan` or `inf` in a saved layout broke the map for good.
- Long lines that wrap ran out of the box of a long block, over what stood below it.
- A name in Chinese or Japanese code is lit and clicked where it stands, not beyond its end.
- A project's own layer showed old values when only the data it reads had changed. It now runs anew each time you open the
  project, which takes its time if the layer is slow.
- In some languages the settings' names ran into their values, and the list of keys out of the window.
- The window closes at once while it is opening something on a machine that has gone quiet.
- Closing the window no longer waits for a program that doesn't end: it has two seconds.
- `G` where nothing can be grouped no longer throws away the groups kept for the project.
- An update that was lost on the way is no longer told as one.
- A remote with a name of one letter was taken for a Windows drive.
- An edit on another machine that was made, but whose answer was lost, was told as not made.
- When a machine has an older lopan, or its shell prints a greeting, the message says so and what to do.
- A label no longer runs on into the code after its comment, and ends at a Chinese or Japanese full stop.
- The rows of the lines panel stay where they are when a kind of line comes and goes.
- In follow mode, the selection's panel folded is as tall as its lines; it used to keep half the column, empty.

### Fixed: agents and messages

- `lopan-agent remove` took hooks of your own along if they mentioned lopan. It now takes out only what `setup` added.
- `lopan-agent setup` said "Done" when it couldn't read or write your settings. It now says what is wrong and changes nothing.
- Old messages came back, and moved the map, when a project's inbox grew past 1 MB.
- One very large message no longer ends the ones after it.
- An agent started in a folder inside the project points at the right places.
- So does `lopan tell` for a folder inside the project.

### For programs that draw their own map

- Protocol 3 ([docs/remote.md](docs/remote.md)). It doesn't talk to protocol 2. New: pages, cells, notes and links on a text, values
  that can be changed, warnings, arguments, a colour for each word of a layer, all links at once.
- A program that prints something of its own before an answer, sends a box without a place, or can't be started is told what
  is wrong.
- One that answers a question twice no longer stops the map for good.
- `find`: a program can say that it can be asked for what isn't on the map.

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
