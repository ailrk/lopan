## lopan

This project can be viewed as a map with lopan. If the `lopan` MCP tools
are available, use `find`, `describe`, `inside` and `mentions` to see how
the code fits together before reading files, and `say` to tell the user,
in a sentence, what you are doing and why at the important moments. When
the user asks to see something, `show` points their map at it.

Without the MCP tools, the same from a shell:

    lopan tell . --from <your name> "what you are doing and why"
    lopan tell . --from <your name> --at src/file.c:120 "about this place"
    lopan tell . --from <your name> --focus src/file.c#function
