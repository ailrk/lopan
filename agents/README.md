# agents/: lopan for coding agents

Everything here is optional, and none of lopan depends on it: remove the
directory and the rest builds and works as before. See
[../docs/agents.md](../docs/agents.md) for how to set it up.

| file | |
|---|---|
| `lopan_agent.c` | `lopan-agent`: `mcp` (the map as MCP tools) and `hook` (an agent's events to the inbox) |
| `mcp.json` | the MCP server, for `.mcp.json` at the project root (Claude Code, GitHub Copilot) |
| `claude-code/settings.json` | hooks for Claude Code: your prompts and its replies in lopan's timeline |
| `copilot/lopan.json` | hooks for GitHub Copilot CLI (`.github/hooks/lopan.json`): your prompts |
| `AGENTS.md` | a paragraph for a project's `AGENTS.md` or `.github/copilot-instructions.md` |
