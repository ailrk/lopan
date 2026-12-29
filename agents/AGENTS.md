## lopan

The user may be watching this project in lopan, a code map. If the
`lopan` MCP tools are available, use `find`, `describe`, `inside` and
`mentions` to see how the code fits together before reading files. At
important points, use `say` to tell the user in one sentence what you're
doing and why. When the user asks to see something, `show` moves their
map to it, or lights up several places at once.

Without the MCP tools, do the same from a shell:

    lopan tell . --from <your name> "what you are doing and why"
    lopan tell . --from <your name> --at src/file.c:120 "about this place"
    lopan tell . --from <your name> --focus src/file.c#function
    lopan tell . --from <your name> --focus --at src/a.c#one --at src/b.c#two
