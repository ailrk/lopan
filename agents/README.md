# agents/: lopan for coding agents

Everything here is optional, and none of lopan depends on it: remove the
directory and the rest builds and works as before. See
[../docs/agents.md](../docs/agents.md) for how to set it up.

| file | |
|---|---|
| `lopan_agent.c` | `lopan-agent`: `setup`/`remove`/`status` (in your own configuration, nothing in any project), `mcp` (the map as MCP tools), `hook` (an agent's events to the inbox) |
| `mcp.json` | only for teams that commit it: the MCP server as `.mcp.json` at the project root |
| `claude-code/settings.json` | the hooks `setup claude` adds, to read |
| `copilot/lopan.json` | the hooks `setup copilot` writes, to read |
| `AGENTS.md` | optional: a paragraph for a project's `AGENTS.md` |
