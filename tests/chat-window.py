"""The line under the follow log: a message goes from the window to a session and its answer comes back. This script plays
the session; the hooks are lopan-agent's own.

    python3 -I tests/chat-window.py dist/lopan-agent dist/lopan dist/lopan-app [twice]

twice: the project is open in two maps of the window, each with a lopan-agent of its own. All is said and handed on once all the same.
"""
import json, os, subprocess, sys, tempfile, threading, time

agent, lopan, app = map(os.path.abspath, sys.argv[1:4])
twice = sys.argv[4:] == ["twice"]
top = os.path.realpath(tempfile.mkdtemp(prefix="lopan-chat-window-"))
code, failed, steps = top + "/code", 0, []
os.makedirs(code)
for n in "ab":
    open(f"{code}/{n}.c", "w").write(f"int half_{n}(int x) {{\n    return x / 2;\n}}\n")
env = {k: v for k, v in os.environ.items() if not k.startswith(("CLAUDE", "LOPAN_FROM"))}
env.update(XDG_STATE_HOME=top + "/s", XDG_CACHE_HOME=top + "/c", XDG_CONFIG_HOME=top + "/k", CLAUDE_CODE_SESSION_ID="one",
           CLAUDE_CONFIG_DIR=top + "/claude")  # not the user's own: lopan may be connected there, and takes another way then
subprocess.run([lopan, "tell", code, "for the inbox to be there"], env=env, check=True)
# a shell stands for the agent's process, which is the server's parent and the one the hooks name
p = subprocess.Popen(["sh", "-c", '"$0" mcp "$1"; :', agent, code], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env,
                     text=True)


def put(**m):
    p.stdin.write(json.dumps(dict(m, jsonrpc="2.0")) + "\n")
    p.stdin.flush()


def ask(method, params):
    put(id=1, method=method, params=params)
    return json.loads(p.stdout.readline())


def hook(event, **more):
    subprocess.run([agent, "hook", "--from", "claude"], text=True, capture_output=True, check=True,
                   env=dict(env, CLAUDE_PID=str(p.pid)),
                   input=json.dumps(dict(more, hook_event_name=event, cwd=code, session_id="one", session_title="halves")))


def do(fn):
    """in the window's script: this program does fn, and the window waits for it"""
    steps.append(fn)
    return f"sh sh {top}/step {len(steps) - 1}; refresh"


def work():
    for n, fn in enumerate(steps):
        while not os.path.exists(f"{top}/ask{n}"):
            time.sleep(0.02)
        fn()
        time.sleep(0.7)  # the server looks every 300 ms
        open(f"{top}/did{n}", "w").close()


def taken():
    m = json.loads(p.stdout.readline())["params"]
    got.append(m)
    hook("UserPromptSubmit", source="system", prompt='<channel source="lopan" number="{number}">\n'.format(**m["meta"]) +
         m["content"] + "\n</channel>")


def answered():
    ask("tools/call", {"name": "say", "arguments": {"text": "By `half_a`.", "answers": got[-1]["meta"]["number"]}})
    hook("Stop", last_assistant_message="It is halved by `half_a`, in a.c.\n\nNothing else does it.")


def show_other():
    ask("tools/call", {"name": "show", "arguments": {"place": "b.c"}})


got = []
open(top + "/step", "w").write(f"touch {top}/ask$1\nwhile [ ! -e {top}/did$1 ]; do sleep 0.02; done\n")
ask("initialize", {"protocolVersion": "2025-06-18", "clientInfo": {"name": "claude-code"}})
put(method="notifications/initialized")
hook("SessionStart", source="startup")
time.sleep(0.7)
script = "; ".join([f"tab {code}", "refresh", "tab 1"] * twice + [
    "refresh", "goto a.c", "type i", "state", "type ho halvs it?", "key home", "type w", "key shift+ctrl+end", "key end",
    "key ctrl+left", "key left", "key left", "type e", do(show_other), "key enter", "refresh", "state",
    do(taken), "type first", "key enter", "type second", "key enter", "refresh", "state",
    do(answered), "state",  # it rests: the first goes
    do(taken), "refresh", "state"])
threading.Thread(target=work, daemon=True).start()
r = subprocess.run([app, code, "--size", "1200x800", "--script", script], env=env, capture_output=True, text=True, timeout=120)
p.stdin.close()
p.wait(10)
more = p.stdout.read()
# what each `state` said: the lines of the chat
said = [[l for l in part.splitlines() if l.startswith(("chat_", "last ", "feed "))] for part in r.stdout.split("sessions ")[1:]]


def check(what, right):
    global failed
    failed += not right
    print("ok   " if right else "FAIL ", what, flush=True)


def waits(k):
    return [l[11:] for l in said[k] if l.startswith("chat_waits ")]


check("nothing was handed on twice", "claude/channel" not in more)
check("the window came to its end", len(said) == 5 and len(got) == 2)
if len(said) == 5 and len(got) == 2:
    check("i goes to the line, where only one session works on the project",
          "chat_menu 0" in said[0] and "chat_typing 1" in said[0] and "chat_to halves" in said[0])
    check("a session that has just begun is given the first message by itself", "chat_to halves" in said[1] and
          waits(1) == ["who halves it?: on its way"] and got[0]["content"] == "who halves it?")
    check("with what was selected, also when the agent points elsewhere meanwhile", got[0]["meta"]["place"] == "a.c")
    check("the next ones wait, in their order", waits(2) == ["first: waits: busy", "second: waits for the one before it"])
    check("when it has answered it gets the next", waits(3)[0] == "first: on its way" and got[1]["content"] == "first")
    check("and has it when it says so", waits(4) == ["second: waits: busy"] and "last prompt 1 0" in said[4])
else:
    print(r.stdout[-3000:], r.stderr[-1000:])
sys.exit(1 if failed else 0)
