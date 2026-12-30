# Keys and mouse

`?` in the window lists the keys too.

| | |
|---|---|
| drag, wheel | pan, zoom. The middle button pans from anywhere, over panels too, without picking anything |
| drag on code | pans, like anywhere on the map. To pick text out of the code instead (and copy it with `Ctrl+C`, Cmd+C on a Mac), set `left` to `select` in the settings (`,`) |
| the ring button (by the minimap) | the same map as a ring: directories innermost, their files around them, and in each file's place what is in it, as bars, the longer the more there is of it. All links run across the middle, those of the selection in their colours. Selecting, searching, layers, the detail level and the trail work as on the map. Double-click, `Enter` or "Show it on the map" goes back to the map and on to the place; `[` brings the ring back. Boxes are moved on the map only, and 3D is the map's |
| the cube button (by the minimap) | the map at a slant, in 3D: places stand up as blocks, as tall as the active tint layer says (level, steps, churn, age…), and the selection's lines arch from block to block. Zoomed in to read, the map lies flat again. Remembered |
| click | select: lines go to what it depends on (warm colours) and to what uses it (cool colours). Once you're zoomed in far enough to read code, the exact names are marked too: inside the selection, each name it depends on; in the code that uses it, the line that uses it, which is where the blue line ends. Places off screen get an arrow at the edge of the window, which you can click. The panel lists the lines of code under each place it names; click one to go to it |
| click a line | follow it: the other end is selected, and the step stays on the map, numbered, with the line you took (a trail). A blue one lands on the line that uses what you came from. Keep clicking to trace a long chain; the steps are listed at the top, each a click away |
| `Backspace` | one step back on the trail; without a trail, back in the history (Shift+Backspace: forward). `w` shows all of the trail, `Esc` ends it |
| `L` | every link of the map at once, faint, under the selection's own; again, only the selection's. Also a row of the lines panel |
| `T` | the trail alone: the other links of the place are hidden. Again, or "only" at the end of the list of steps, brings them back |
| `j` · `k` | the next or previous place in the project that uses the selection, line by line |
| click a blue name in the code | jump to its definition, as a step of the trail |
| hover the bar beside changed lines | what was there in the last commit (red) and what is there now (green). Lines not yet committed are tinted green, with a bar in the margin; a thin red line marks where lines were taken out |
| hover a blue name | a card with its definition, plus the comment above it; every mention of it in view lights up. A faint dotted line under a name means the match is a guess: other definitions share that name |
| double-click | zoom to it. A text too long to be read whole opens in the column you clicked, with that line in sight; one whose columns are too narrow to aim at, or reached by Enter or a search, opens at its beginning. The wheel then reads on. At the end of a column it stops, and a new turn of it goes on in the next; Ctrl and the wheel zoom. Once you move the map yourself, the wheel zooms again |
| `/` | search. A source that has more than the map shows is asked too, if it can be: what it finds stands under the hits, and Enter brings it onto the map. Where that has your words as you typed them, it stands above the names that only have their letters. |
| `Ctrl+V` | search for what was copied (Cmd+V on a Mac): opens the search with it, or pastes it into the box that is open |
| `0` | zoom out to the whole map |
| `c` | next changed place: since the map opened, or else since the last commit |
| `i` | write to a Claude Code session, under the log; if there is none, how to begin ([agents.md](agents.md#writing-to-a-session-from-the-map)). While you write, `Page Up` and `Page Down` scroll the log |
| `f` | follow mode: the map jumps to each change as it is saved, and a log of changes runs under the search box (newest at the bottom; click an entry to go there). Where Claude Code runs in the folder and isn't connected yet, a card offers it |
| `Space` | pause: the map stays as it is so you can read it, with no changes, messages or following until you press it again. What came meanwhile arrives then. With `pause` set to `program` in the settings (`,`; there only where a map shows a program that can be held) the program stands still as long |
| `F5` | look for changes now. If the program behind the map has ended, or the connection to another machine is gone, start it again |
| `e` | open the selection in your editor |
| `o` | on the map of another program (`--with`): open the selection's pages in the editor. A box that has pages shows a button for it. The editor follows the selection; see below |
| `m`, then drag | move something: a function into another file, a file into another directory. Drop it where it already was and only the map changes |
| Shift+click | select several places; they move and get removed together |
| `r` · `Delete` · `n` | rename the selection (everywhere it is used) · remove it · new file next to it |
| `u` | undo |
| `a` | show everything the selection reaches and everything that reaches it, following lines as far as they go. Useful for asking what a change could break. Press again for direct links only |
| right click | a context menu: go to, open in editor, path from the selection, everything it reaches, copy location (`file:line`), name, text or id, rename, move, new file, remove. It also shows what the active layers say about the place. On empty map: search, detail level, redo the layout, export, settings |
| the minimap (bottom right) | the whole map, small, with a frame around what the window shows: click or drag there to go there. The five arcs over it say how far in you are zoomed, on the map and in the ring: the first is all of it, the last as near as it goes. The button with two corners changes its size: small, big, hidden (remembered) |
| the panels button (by the minimap), or `\` | hide every panel but the minimap; again to bring them back (remembered) |
| `,` then `lines` | long lines: shown whole (the default: the box as wide as the longest line, up to 300 columns; longer lines, like minified JSON, wrap at 300), cut at 100 (a `›` at the edge; hover there for the whole line), or wrapped at 100 |
| on a touch screen | drag to pan, and flick to let it glide; pinch to zoom; tap to select; tap with two fingers to zoom out; hold a finger still for the menu |
| the ▾ on the selection's panel | fold its lists down to one line of counts (remembered). When the lists don't fit, the wheel scrolls them, or drag the bar on the right (or click its track to jump). "… N more" unfolds the rest of a list |
| the ▴ on the follow log | fold it up to its title (remembered). The log scrolls with the wheel, or by its bar. Away from its end it stays where you read, and says at its lower edge how much is new; a click there goes to the newest. While following, the log and the selection's panel keep fixed heights and scroll inside (the wheel, or drag the bar on the right); drag the gap between them to change the split (remembered). A folded one leaves the other the whole height |
| click an agent's grey line in the log | open it: every step it took (reading, searching, running), each a click from its place |
| `,` | settings: theme, detail level, editor, interface scale, where the cache and state live |
| `s`, `p` | pin the selection (again to unpin); list all pins. A pin can carry a note (right click, "Pin with a note"). Pins show at every zoom level and on the minimap, and are saved with the project |
| `h` | history: the places you looked at, as a list |
| `[` `]` | back and forward through the places you were at: the box, the view, and what the editor showed of it. A change of the grain (`g`) is gone back over, too |
| `w` | with two places selected (click one, Shift+click the other): the path from one to the other, call by call. A dashed step is no call: there the name only stands in the code, and the step says "mentions" |
| `g` | detail level: files (each whole, links between files), interfaces (each function as its doc comment and signature), definitions, or blocks inside them. A program that draws its own map has its own; those it can't show this time are pale, with what they need. A project opens at the one you picked there last, and what you selected stays outlined where it is in the new one, until you select something else or press Esc |
| `G` | group: split long files and big flat directories into parts, based on what connects to what (again to remove the groups) |
| `l` | label files and directories with the labeller |
| `x` | write the map as an HTML page (`map.html` in the project) |
| `t` | light / dark |
| `?` | all shortcuts |
| `Esc` | let go of the selection |
| `Ctrl+T` | one more map in this window, in a tab. The row of tabs is there from the second map on: a click shows a map, a drag moves its tab, the × or the middle button closes it |
| drag a tab down over the map | let go of on the left or the right half, it stands there beside the map you saw. The line between the two can be dragged; a right click on a tab swaps or parts them |
| `Ctrl+Tab` · `Ctrl+Shift+Tab` | the next map, the one before |
| `Ctrl+W` · `Ctrl+Q` | close the project, and its tab · quit. If you are writing something there that isn't sent or saved, lopan says so first, and closes at the second press |

## In the editor (`o`)

| | |
|---|---|
| arrows, or `h` `j` `k` `l` | move the cursor. After the wheel they go on from what you see |
| `Tab` · `Shift+Tab` | the next tab, the one before |
| `Page Up` · `Page Down` | turn the page; or type its number and press Enter |
| `Enter` | go into the panel, to its first link or value; there Enter follows the link or changes the value, and `Esc` comes back. Without a panel: follow the link you are on. On something hidden, underlined with dots: show it in the panel, till `Esc` or till you go elsewhere |
| `e` | change a value that can be changed |
| drag, double click | select text; `Ctrl+C` copies it |
| `/` or `Ctrl+F` | search the page you are reading. Small letters find capitals too (a to z; é finds only é); a capital finds only itself. Enter goes to the next match, Shift+Enter to the one before. The search stays from page to page, tab to tab and box to box; `Esc` ends it. From the map, `Ctrl+F` opens it |
| `Enter`, `Ctrl+Enter` | in the search, on a tab its program can look through as a whole: Enter where nothing on the page matches, Ctrl+Enter also where something does, shows what there is in all of it. `Esc` goes back to where you were |
| `n` · `N` | in the text: the next match, the one before |
| `Ctrl+L` | show only the matching lines and their headings |
| Shift and the wheel, or a sideways one | move a text that is wider than its room; or drag the bar at its foot |
| a name in the title | go to that box; `…` lists those there is no room for. `Alt+↑` goes one box out, at last to the outermost |
| the three buttons in the title | put the editor at the foot of the map, at its right, or floating; a floating one is dragged by its title. Drag its edges, and the panel's, to size them: they stay so |
| in the panel: `Tab` · `Shift+Tab` | its next tab, the one before, where it has tabs |
| in the panel: `Space`, or a click on the triangle | open a row that holds others, or close it |
| `\` | close the panel, or open it |
| `o` or `q` | close the editor |
