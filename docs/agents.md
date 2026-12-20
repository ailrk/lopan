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

**The usual way: once, for every project, nothing in any of them.**

    lopan-agent setup claude      # or: setup copilot
    lopan-agent status            # what is set up
    lopan-agent remove claude     # undo it

`setup` writes only to your own configuration:

| | Claude Code | GitHub Copilot CLI |
|---|---|---|
| the MCP server | `claude mcp add --scope user` (Claude's own command) | `~/.copilot/mcp-config.json` |
| the hooks | `~/.claude/settings.json` | `~/.copilot/hooks/lopan.json` |

It adds its entries next to yours and leaves the rest as it was; the file
as it was before is kept beside it (`.before-lopan`). `--dry-run` shows
what it would do. `remove` takes out only what `setup` added.

Nothing is written to a project, and nothing happens in one lopan does not
have open: the hooks then do nothing at all, and `say` and `show` tell the
agent that nobody is watching. The messages themselves live in your state
directory ([inbox.md](inbox.md)), never in the project.

You don't need an `AGENTS.md` either: ask the agent to use lopan when you
want it ("show me what calls Pack_Stats on the map"). The tools describe
themselves.

**For a team that wants it in the repository.** Commit `agents/mcp.json`
as `.mcp.json` at the project root (Claude Code and Copilot both read it);
everyone then needs `lopan-agent` on their `PATH`. Hooks are better kept
personal (`setup`). `agents/AGENTS.md` is a paragraph for the project's
`AGENTS.md` if you want agents to narrate their work unasked.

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
