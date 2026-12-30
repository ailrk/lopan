#!/usr/bin/env python3
"""The way from the window to Copilot CLI: the extension that `lopan-agent setup copilot` writes, run by node, with a stand-in for
Copilot, which this script plays. Copilot itself isn't started: whether it does what its documentation says, this can't tell.

    python3 -I tests/agent-copilot.py dist/lopan-agent dist/lopan
"""
import fcntl, glob, json, os, re, select, shutil, subprocess, sys, tempfile, time

agent, lopan = map(os.path.abspath, sys.argv[1:3])
top = os.path.realpath(tempfile.mkdtemp(prefix="lopan-copilot-"))
code, home = top + "/code", top + "/copilot"
heap = top + "/s/lopan/remote/heap-0123456789ab"  # the root of a map of something else is lopan's own folder
os.makedirs(code)
os.makedirs(heap)
env = dict({k: v for k, v in os.environ.items() if not k.startswith(("CLAUDE", "COPILOT", "LOPAN"))}, HOME=top,
           XDG_STATE_HOME=top + "/s", XDG_CACHE_HOME=top + "/c", XDG_CONFIG_HOME=top + "/k", COPILOT_HOME=home,
           PATH=os.path.dirname(agent) + os.pathsep + os.environ["PATH"])
sessions, extension, failed = top + "/s/lopan/sessions", home + "/extensions/lopan/extension.mjs", 0


def check(what, right):
    global failed
    failed += not right
    print("ok   " if right else "FAIL ", what, flush=True)


def until(is_so, wait=5.0):
    end = time.time() + wait
    while not (got := is_so()) and time.time() < end:
        time.sleep(0.02)
    return got


def run(*args, **more):
    return subprocess.run([agent, *args], env=env, capture_output=True, text=True, **more)


# as the CLI's bootstrap has it: the SDK is found by its name. This one sends what it is told on stdout, a line each, and takes
# the session's events on stdin
sdk = home + "/node_modules/@github/copilot-sdk"
os.makedirs(sdk)
open(sdk + "/package.json", "w").write('{"name": "@github/copilot-sdk", "type": "module", "exports": {"./extension": "./extension.js"}}')
open(sdk + "/extension.js", "w").write("""
import { createInterface } from "node:readline";
export async function joinSession(config) {
    const on = [];
    const lines = createInterface({ input: process.stdin });
    lines.on("line", (line) => on.forEach((f) => f(JSON.parse(line))));
    lines.on("close", () => process.exit(0));
    return {
        sessionId: process.env.SESSION_ID,
        on: (f) => on.push(f),
        send: async (options) => {
            process.stdout.write(JSON.stringify(options) + "\\n");
            if (options.prompt.includes("refuse this")) throw new Error("no");
            return "id";
        },
    };
}
""")


class Extension:
    """the extension, started for a session as the CLI does; this script is the CLI"""

    def __init__(self, session):
        self.p = subprocess.Popen(["node", extension], stdin=subprocess.PIPE, stdout=subprocess.PIPE, cwd=code,
                                  env=dict(env, SESSION_ID=session, COPILOT_EXTENSION_PARENT_PID=str(os.getpid())))
        self.read = b""

    def tell(self, kind, agent_id=None, **data):
        self.p.stdin.write((json.dumps({"type": kind, "data": data, **({"agentId": agent_id} if agent_id else {})}) + "\n").encode())
        self.p.stdin.flush()

    def sent(self, wait=3.0):
        end = time.time() + wait
        while b"\n" not in self.read:
            if not select.select([self.p.stdout], [], [], max(0, end - time.time()))[0]:
                return None
            self.read += os.read(self.p.stdout.fileno(), 65536)
        line, self.read = self.read.split(b"\n", 1)
        return json.loads(line)


def box(session):
    """its mailbox, once its extension has one"""
    for f in glob.glob(sessions + "/*.about"):
        about = open(f).read().rstrip("\n").split("\t")
        if about[0] == session and about[8:9] == ["1"]:
            return f[:-6]


def about(at):
    return open(at + ".about").read().rstrip("\n").split("\t")


def write(at, number, place, text, desk):
    open(at + ".mail", "a").write(f"write\t{int(time.time())}\t{number}\t{heap}\t{desk}\t\t{place}\t{text}\t.\n")


def inbox(root):
    """the lines that came there, but for the time"""
    return [re.sub(r"\t\d+ ?", "\t", line.rstrip("\n"), count=1) for f in glob.glob(f"{top}/s/lopan/inbox/{os.path.basename(root)}-*") for line in open(f)]


def said(root, kind, *words):
    """how many lines of that kind there have all the words"""
    return sum(line.startswith(kind + "\t") and all(w in line for w in words) for line in inbox(root))


for root in (code, heap):
    subprocess.run([lopan, "tell", root, "a line, for the inbox to be there"], env=env, check=True)
told = run("setup", "copilot")
check("setup writes the extension, and says that it hasn't been tried", os.path.isfile(extension) and "not tried" in told.stdout)
check("status knows it", "messages from the window on" in run("status").stdout)

server = subprocess.Popen([agent, "mcp", code], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env)


def ask(method, params, number=[0]):
    number[0] += 1
    server.stdin.write((json.dumps({"jsonrpc": "2.0", "id": number[0], "method": method, "params": params}) + "\n").encode())
    server.stdin.flush()
    return json.loads(server.stdout.readline())


hello = ask("initialize", {"protocolVersion": "2025-06-18", "clientInfo": {"name": "github-copilot-cli"}})
check("its server tells it of such messages", "<channel" in hello["result"]["instructions"])
one = Extension("s-one")
A = until(lambda: box("s-one"))
check("its session can be written to, and rests", bool(A) and about(A)[2] == "copilot" and about(A)[4] == "rests"
      and about(A)[9] == str(os.getpid()) and about(A)[6] == code)

os.makedirs(top + "/s/lopan/maps", mode=0o700, exist_ok=True)
window = open(top + "/s/lopan/maps/0123456789ab.lock", "w") # (as the window that shows that map holds it)
fcntl.flock(window, fcntl.LOCK_EX)
write(A, 50, 'a "b" <c>', "why does it grow?", "0123456789ab")
got = one.sent()
check("a message is sent, wrapped as the window knows it, with its number as the turn's", got == {
    "prompt": '<channel source="lopan" number="50" place="a &#34;b&#34; &#60;c&#62;" map="012345">\nwhy does it grow?\n</channel>',
    "displayPrompt": "why does it grow?", "clientTurnId": "lopan-50"})
check("the window hears that it was handed on", until(lambda: said(heap, "got", "50")))
one.tell("user.message", content=got["prompt"], clientTurnId="lopan-50")
check("and that the session has it", until(lambda: said(heap, "prompt", 'number="50"', "why does it grow?")))
run("hook", "--from", "copilot", input=json.dumps({"sessionId": "s-one", "cwd": code, "prompt": got["prompt"]}))
check("once, though a hook tells of it, too", said(heap, "prompt") + said(code, "prompt") == 1)
check("it works", until(lambda: about(A)[4] == "works"))
one.tell("permission.requested")
check("it waits for a yes", until(lambda: about(A)[4] == "asks"))
one.tell("permission.completed")

write(A, 51, "", "and then?", "-")
check("while it works the next one waits", one.sent(1.0) is None)
window.close()
lost = ask("tools/call", {"name": "say", "arguments": {"text": "looking"}})
check("what it says is for the map that was written from: its window is closed", "closed the window" in json.dumps(lost))
one.tell("assistant.message", content="an agent of its own", agent_id="x")
one.tell("assistant.message", content="it is a leak")
one.tell("assistant.message", content="")
one.tell("session.idle")
check("the last words of the turn go there", until(lambda: said(heap, "say", "it is a leak"))
      and not said(heap, "say", "of its own") + said(code, "say", "of its own"))
got = one.sent()
check("then the next one is sent", got and got["clientTurnId"] == "lopan-51" and "map=" not in got["prompt"])
one.tell("user.message", content="next", clientTurnId="lopan-51")
until(lambda: open(f"{sessions}/of-{os.getpid()}").read().endswith("\t51\n"))
ask("tools/call", {"name": "say", "arguments": {"text": "looking again"}})
check("what it says without a number goes there", said(heap, "say", "looking again"))
one.tell("user.message", content="typed")
until(lambda: open(f"{sessions}/of-{os.getpid()}").read().endswith("\t0\n"))
ask("tools/call", {"name": "say", "arguments": {"text": "by its turn"}, "_meta": {"com.github.copilot/turnId": "lopan-51"}})
check("also by the turn's name alone, which comes with the call", said(heap, "say", "by its turn"))
one.tell("user.message", content="next", clientTurnId="lopan-51")
one.tell("user.message", content="a job has ended", source="system")
one.tell("assistant.message", content="the job says so, too")
one.tell("session.idle")
check("what it begins by itself is still of that map", until(lambda: said(heap, "say", "the job says so, too")))
one.tell("user.message", content="now the parser")
one.tell("assistant.message", content="the parser is done")
one.tell("session.title_changed", title="the parser")
one.tell("session.idle")
check("till the user types in its terminal", until(lambda: said(code, "say", "the parser is done")))
check("it has the name the user knows it by", until(lambda: about(A)[1] == "the parser"))

write(A, 52, "", "refuse this", "-")
got = one.sent()
time.sleep(0.5)
check("one that isn't taken is not said to be", bool(got) and not said(heap, "got", "52"))
write(A, 53, "", "and this?", "-")
got = one.sent()
check("the one after it is sent all the same", got and got["clientTurnId"] == "lopan-53")

one.p.stdin.close()
one.p.wait(10)
check("the session ends, and its mailbox with it", until(lambda: not glob.glob(A + "*")))
two = Extension("s-two")
check("after a /clear there is another", until(lambda: box("s-two")))
two.p.kill()
two.p.wait()
check("also when it is killed", until(lambda: not box("s-two")))
server.stdin.close()
server.wait(10)

run("remove", "copilot")
check("remove takes it away", not os.path.exists(extension))
open(extension, "w").write("// mine\n")
check("one of the user's own by that name stays", run("setup", "copilot").returncode == 1 and run("remove", "copilot").returncode == 0
      and open(extension).read() == "// mine\n")
shutil.rmtree(top)
sys.exit(failed != 0)
