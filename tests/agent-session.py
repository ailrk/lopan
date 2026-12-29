#!/usr/bin/env python3
"""agent-session.py AGENT PROJECT: each message in the inbox says which of an agent's sessions it is of. This program is the agent: it runs
hooks and a server, clears its session, and begins another, while the server lives on. Prints what is wrong."""
import json, os, stat, subprocess, sys, time

agent, project = sys.argv[1:3]
state = os.environ["XDG_STATE_HOME"] + "/lopan"
wrong = []
env = dict({k: v for k, v in os.environ.items() if not k.startswith("CLAUDE")}, CLAUDE_CODE_SESSION_ID="first-1", CLAUDE_CONFIG_DIR=project + "/no-such")  # as Claude Code sets it, once, when it starts the server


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


def kept():
    """what is kept of the session: its id, name and state; the time is checked here"""
    at, of, turn = open(f"{sessions}/of-{os.getpid()}").read().rstrip("\n").rsplit("\t", 2)
    if turn != "0":
        wrong.append(f"no message from a map began that turn: {turn}")
    if abs(int(of) - time.time()) > 60:
        wrong.append(f"since when: {of}")
    return at.split("\t")


hook("UserPromptSubmit", "third-3", prompt="six", session_title="its name")
expect("with a prompt it works", kept(), ["third-3", "its name", "works"])
hook("Notification", "third-3", notification_type="permission_prompt", message="Claude needs your permission")
expect("it waits for a yes", kept(), ["third-3", "its name", "asks"])
hook("PostToolUse", "third-3", tool_name="Edit", tool_input={})
expect("... which it had, when the tool has run", kept(), ["third-3", "its name", "works"])
hook("Stop", "third-3", last_assistant_message="seven")
expect("at the end of its answer it rests", kept(), ["third-3", "its name", "rests"])
hook("PostToolUse", "third-3", tool_name="Bash", tool_input={}, agent_id="a1", agent_type="general-purpose")
hook("SubagentStop", "third-3", agent_id="a1", agent_type="")
expect("... whatever an agent of its own does", kept()[2], "rests")
hook("UserPromptSubmit", "third-3", prompt="eight", session_title="its name")
hook("SubagentStop", "third-3", agent_id="a1", agent_type="")
hook("SessionStart", "third-3", source="compact", session_title="its name")
expect("it works on when an agent of its own has ended, and when its context is made shorter", kept()[2], "works")
hook("Notification", "third-3", notification_type="idle_prompt", message="Claude is waiting for your input")
expect("it says that it waits for a prompt", kept()[2], "rests")
expect("... which is no news in the timeline", last("Claude is waiting for your input"), "no such line")
hook("SessionStart", "fourth-4", source="clear")
expect("cleared, it rests, and has no name", kept(), ["fourth-4", "", "rests"])
open(sessions + "/of-4194999", "w").write("gone\t\n")
hook("UserPromptSubmit", "second-2", prompt="four")
expect("those of agents that have ended go", sorted(os.listdir(sessions)), [f"of-{os.getpid()}"])


def who(text):
    """the kind and the sender of a message"""
    for name in os.listdir(state + "/inbox"):
        for line in open(os.path.join(state, "inbox", name)):
            f = line.rstrip("\n").split("\t")
            if len(f) == 5 and f[4] == text:
                return f[0], f[2]


hook("UserPromptSubmit", "fourth-4", prompt="typed", source="user")
hook("UserPromptSubmit", "fourth-4", prompt="a job has ended", source="system")
expect("what the user typed is theirs", who("typed"), ("prompt", "you"))
expect("a prompt the agent sent itself is the agent's", who("a job has ended"), ("say", "claude"))
begins = [
    "<task-notification>\n<task-id>b1</task-id>",
    '<agent-message from="a1">\ndone',
    'Another Claude session sent a message:\n<cross-session-message from="x">',
    '<cross-session-message from="x">',
    "[SYSTEM NOTIFICATION - NOT USER INPUT]\nended",
    "[Cross-session delivery notice] held",
    "[Cross-session idle notice] at rest",
]
for text in begins:  # without a source: by its beginning alone
    kept_as = text.replace("\n", "\\n")
    hook("UserPromptSubmit", "fourth-4", prompt=text)
    expect(f"sent by the agent itself: {kept_as}", who(kept_as), ("say", "claude"))
    hook("UserPromptSubmit", "fourth-4", prompt="what is this? " + text)
    expect(f"the user only quotes it: {kept_as}", who("what is this? " + kept_as), ("prompt", "you"))
hook("UserPromptSubmit", "fourth-4", prompt="Another Claude session sent a message: is that so?")
expect("a first line alone is no such beginning", who("Another Claude session sent a message: is that so?"), ("prompt", "you"))
hook("UserPromptSubmit", "fourth-4", prompt=begins[0] + " pasted", source="user")
expect("where the source is said, it alone decides", who(begins[0].replace("\n", "\\n") + " pasted"), ("prompt", "you"))
never = project + "-never-open"
os.makedirs(never, exist_ok=True)
said = json.dumps(dict(hook_event_name="SessionStart", source="startup", cwd=never, session_id="fifth-5"))
os.remove(f"{sessions}/of-{os.getpid()}")
subprocess.run([agent, "hook", "--from", "claude"], input=said, env=dict(env, CLAUDE_PID=str(os.getpid())), capture_output=True, text=True)
expect("where lopan was never open, what a session does is kept all the same", kept(), ["fifth-5", "", "rests"])
expect("... and nothing is passed on", [n for n in os.listdir(state + "/inbox") if "never-open" in n], [])
server.stdin.close()
server.wait(10)
print("\n".join(wrong), end="")
sys.exit(1 if wrong else 0)
