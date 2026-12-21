# agents/: lopan for coding agents

Everything here is optional, and nothing else in lopan depends on it.
Delete the directory and the rest still builds and works. See
[../docs/agents.md](../docs/agents.md) for how to set it up.

| file | |
|---|---|
| `lopan_agent.c` | `lopan-agent`: `setup`/`remove`/`status` (edits your user config, nothing in any project), `mcp` (the map as MCP tools), `hook` (forwards an agent's events to the inbox) |
| `mcp.json` | only for teams that commit it: the MCP server as `.mcp.json` at the project root |
| `claude-code/settings.json` | the hooks `setup claude` adds, for reference |
| `copilot/lopan.json` | the hooks `setup copilot` writes, for reference |
| `AGENTS.md` | optional: a paragraph for a project's `AGENTS.md` |
