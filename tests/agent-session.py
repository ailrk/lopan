#!/usr/bin/env python3
"""agent-session.py AGENT PROJECT: each message in the inbox says which of an agent's sessions it is of. This program is the agent: it runs
hooks and a server, clears its session, and begins another, while the server lives on. Prints what is wrong."""
import json, os, stat, subprocess, sys

agent, project = sys.argv[1:3]
state = os.environ["XDG_STATE_HOME"] + "/lopan"
wrong = []
env = dict({k: v for k, v in os.environ.items() if not k.startswith("CLAUDE")}, CLAUDE_CODE_SESSION_ID="first-1")  # as Claude Code sets it, once, when it starts the server


def hook(event, session, by_shell=False, **more):
    said = json.dumps(dict(hook_event_name=event, cwd=project, session_id=session, **more))
    run = f"'{agent}' hook --from claude; true" if by_shell else [agent, "hook", "--from", "claude"]
    own = dict(env, CLAUDE_CODE_SESSION_ID=session, CLAUDE_PID=str(os.getpid()))
    return subprocess.run(run, input=said, env=own, shell=by_shell, capture_output=True, text=True).stdout


server = subprocess.Popen([agent, "mcp", project], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)


def say(text):
    ask = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": "say", "arguments": {"text": text}}}
    server.stdin.write(json.dumps(ask) + "\n")
    server.stdin.flush()
    server.stdout.readline()


def last(text):
    """whose the message is, by its line in the inbox"""
    for name in os.listdir(state + "/inbox"):
        for line in open(os.path.join(state, "inbox", name)):
            f = line.rstrip("\n").split("\t")
            if len(f) == 5 and f[4] == text:
                return f[1].partition(" ")[2]
    return "no such line"


def expect(what, is_so, want):
    if is_so != want:
        wrong.append(f"{what}: {is_so!r}, not {want!r}")


say("before any prompt")
expect("before any hook, the session the server was started in", last("before any prompt"), "first-1")
told = hook("UserPromptSubmit", "first-1", prompt="one", session_title="a name")
expect("a prompt's", last("one"), "first-1")
expect("the agent is told its session, for `lopan tell`", "--from claude --session first-1 " in told, True)
hook("UserPromptSubmit", "second-2", by_shell=True, prompt="two", session_title="a\tname\n")
hook("Stop", "second-2", last_assistant_message="an answer")
hook("PostToolUse", "second-2", tool_name="Read", tool_input={"file_path": project + "/x.c"})
say("after it was cleared")
expect("after /clear, a prompt's", last("two"), "second-2")
expect("... an answer's", last("an answer"), "second-2")
expect("... what it reads", last("reading x.c"), "second-2")
expect("... and what the server says, which was started before", last("after it was cleared"), "second-2")
told = hook("UserPromptSubmit", "x; rm -rf /", prompt="three")
expect("an id that is none goes into no command", "rm -rf" in told or "--session" in told, False)
expect("... and is no session", last("three"), "")
said = json.dumps(dict(prompt="five", cwd=project, sessionId="other-5"))
subprocess.run([agent, "hook", "--from", "copilot"], input=said, env=env, capture_output=True, text=True)
expect("an agent that writes it sessionId", last("five"), "other-5")
sessions = state + "/sessions"
expect("for its owner alone", [stat.S_IMODE(os.stat(p).st_mode) for p in (sessions, f"{sessions}/of-{os.getpid()}")], [0o700, 0o600])
open(sessions + "/of-4194999", "w").write("gone\t\n")
hook("UserPromptSubmit", "second-2", prompt="four")
expect("those of agents that have ended go", sorted(os.listdir(sessions)), [f"of-{os.getpid()}"])
server.stdin.close()
server.wait(10)
print("\n".join(wrong), end="")
sys.exit(1 if wrong else 0)
