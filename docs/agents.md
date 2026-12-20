# lopan and coding agents

A coding agent (Claude Code, GitHub Copilot, or any other) can work with
lopan in two directions:

- **It asks the map.** What is defined where, what calls what, what a file
  holds: the questions it would otherwise answer by reading files.
- **It tells you.** What it is doing and why, shown in lopan's timeline in
  follow mode (`f`) beside the changes as they land, with places a click
  away. When you ask it to show you something, your map goes there.

All of this goes through two generic pieces: the inbox
([inbox.md](inbox.md), anything can write to it with `lopan tell`) and
`lopan-agent`, which is in `agents/` and can be left out.

## What works with which agent

| | how | Claude Code | GitHub Copilot | others |
|---|---|---|---|---|
| file changes in the timeline | lopan watches the files | yes | yes | yes |
| asking the map; `say`, `show` | MCP (`lopan-agent mcp`) | yes | yes (VS Code, CLI) | any with MCP |
| the same without MCP | `lopan tell` from a shell | yes | yes | any that runs commands |
| your prompts in the timeline | hooks (`lopan-agent hook`) | yes | yes (CLI) | where it has hooks |
| every reply in the timeline | hooks | yes | no: its stop event carries no text; it narrates with `say` | where hooks carry it |

## Setting it up

`lopan-agent` must be on your `PATH` (`just build` puts it in `dist/`;
`nix build` in `result/bin/`).

**MCP, for Claude Code and Copilot alike.** Copy `agents/mcp.json` to the
project root as `.mcp.json`:

```json
{ "mcpServers": { "lopan": { "type": "stdio", "command": "lopan-agent", "args": ["mcp"] } } }
```

Claude Code reads it (or: `claude mcp add lopan -- lopan-agent mcp`).
GitHub Copilot reads `.mcp.json` too: in VS Code as a workspace MCP server,
in Copilot CLI after the folder is trusted (or `~/.copilot/mcp-config.json`
for every project, same format). The agent starts `lopan-agent` itself, in
the project; there is no server to run.

**Hooks for Claude Code.** Merge `agents/claude-code/settings.json` into
`.claude/settings.json` (this project) or `~/.claude/settings.json` (all of
them). Your prompts and Claude's replies then appear in the timeline.

**Hooks for GitHub Copilot CLI.** Copy `agents/copilot/lopan.json` to
`.github/hooks/lopan.json` (or `~/.copilot/hooks/`). Your prompts appear in
the timeline; Copilot's own words come through `say`.

**Telling it to.** Add `agents/AGENTS.md` to the project's `AGENTS.md`
(both read it; Copilot also reads `.github/copilot-instructions.md`). The
MCP server also tells the agent how to use it when it connects.

## Whether an agent may move your map

`show` (or `lopan tell --focus`) asks the map to go to a place. The setting
`agents` (the `,` panel) decides:

- `move` (the default): it goes there;
- `follow`: only while you are following;
- `show`: never; the timeline says what it wanted to show, a click away.

## The tools

| tool | arguments | gives |
|---|---|---|
| `find` | `query`, `kind` | places by name (or path): kind, name, file:lines, id |
| `describe` | `place` | what it is, and what it depends on and what uses it, the most first |
| `inside` | `place` (none: the project) | what is in a directory, file or definition |
| `mentions` | `place` | every place its name is written: file:line:column |
| `say` | `text`, `place` | a message in the user's timeline |
| `show` | `place`, `why` | the user's map goes to the place (as the settings allow) |

A place is a node id (`src/a.c#main`), `path:line`, or a path. The server
keeps the project's index in memory and up to date as files change, at no
cost while nothing does.

## Other agents

An agent with MCP needs only the `.mcp.json` entry, in its own config file.
An agent that runs shell commands can use `lopan tell`. A harness with
hooks can pipe its events to `lopan-agent hook`. It recognises Claude
Code's and Copilot CLI's events, and anything else can write the inbox
directly ([inbox.md](inbox.md)).
