"""lopan-agent serve: this script plays the window, and the agents on the other side (docs/agents-wire.md).

    python3 -I tests/agent-serve.py dist/lopan-agent dist/lopan
"""
import glob, json, os, select, shutil, signal, subprocess, sys, tempfile, threading, time

agent, lopan = map(os.path.abspath, sys.argv[1:3])
top = os.path.realpath(tempfile.mkdtemp(prefix="lopan-serve-"))
code = top + "/code"
os.makedirs(code + "/src")
open(code + "/src/a.c", "w").write("int main(void) {\n    return 0;\n}\n")
env = dict(os.environ, XDG_STATE_HOME=top + "/s", XDG_CACHE_HOME=top + "/c", XDG_CONFIG_HOME=top + "/k", HOME=top)
for k in ("LOPAN_FROM", "COPILOT_HOME"):
    env.pop(k, None)
env["CLAUDE_CONFIG_DIR"] = top + "/claude"
env["LOPAN_AGENT_CLAUDE"] = top + "/fake-claude"
open(top + "/fake-claude", "w").write("#!/bin/sh\n[ \"$1\" != --version ] || { echo '2.1.331 (Claude Code)'; exit 0; }\nexit 1\n")
os.chmod(top + "/fake-claude", 0o755)
os.makedirs(top + "/claude")
os.makedirs(top + "/bin")  # (a Copilot is there; nobody starts it)
open(top + "/bin/copilot", "w").write("#!/bin/sh\nexit 1\n")
os.chmod(top + "/bin/copilot", 0o755)
env["PATH"] = top + "/bin:" + env["PATH"]
hook = {"hooks": [{"type": "command", "command": agent + " hook --from claude"}]}
json.dump({"hooks": {"UserPromptSubmit": [hook], "Stop": [hook]}}, open(top + "/claude/settings.json", "w"))
sessions, maps, failed = top + "/s/lopan/sessions", top + "/s/lopan/maps", 0


def check(what, right):
    global failed
    failed += not right
    print("ok   " if right else "FAIL ", what, flush=True)


def escaped(s):
    return str(s).replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n").replace("\r", "\\r")


def plain(s):
    out, i = "", 0
    while i < len(s):
        if s[i] == "\\" and i + 1 < len(s):
            out += {"t": "\t", "n": "\n", "r": "\r"}.get(s[i + 1], s[i + 1])
            i += 2
        else:
            out += s[i]
            i += 1
    return out


class Serve:
    def __init__(self, *args):
        self.p = subprocess.Popen([agent, "serve", *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env)
        self.read, self.at = b"", "0"

    def put(self, word, *fields):
        body = "\t".join(map(escaped, fields)).encode()
        self.p.stdin.write(f"{word}\t{len(body)}\n".encode() + body)
        self.p.stdin.flush()

    def get(self, wait=30.0):
        """word and body; None: it ended, or said nothing"""
        end, need = time.time() + wait, None
        while True:
            if need is None and b"\n" in self.read:
                head, self.read = self.read.split(b"\n", 1)
                word, size = head.decode().split("\t")
                need = int(size)
            if need is not None and len(self.read) >= need:
                body, self.read = self.read[:need], self.read[need:]
                self.size = need
                return word, body.decode()
            if not select.select([self.p.stdout], [], [], max(0, end - time.time()))[0]:
                return None
            more = os.read(self.p.stdout.fileno(), 1 << 20)
            if not more:
                return None
            self.read += more

    def ask(self, word, *fields):
        self.put(word, *fields)
        got = self.get()
        return got and (got[0], [plain(f) for f in got[1].split("\t")])

    def open(self, root, files="1", desk="", readers="", folders=code):
        word, f = self.ask("open", root, files, folders, desk, readers)
        self.at, self.desk = f[0], f[1]
        return self.desk

    def took(self, got):
        self.at, rest = got[1].split("\n", 1)
        return [[plain(f) for f in l.split("\t")] for l in rest.splitlines()]

    def news(self, ms=0, flags=""):
        self.put("news", self.at, ms, flags)
        return self.took(self.get())

    def until(self, kind, wait=8.0):
        """the news up to one of that kind"""
        got, end = [], time.time() + wait
        while time.time() < end:
            got += self.news(500)
            if any(l[0] == kind for l in got):
                break
        return got


class Agent:
    """a shell stands for the agent's process"""

    def __init__(self, session, client="claude-code"):
        self.p = subprocess.Popen(["sh", "-c", '"$0" mcp "$1"; :', agent, code], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  env=env)
        self.number = 0
        self.session = session
        self.does("rests")
        self.call("initialize", {"protocolVersion": "2025-06-18", "clientInfo": {"name": client}})
        self.put("notifications/initialized", {})

    def put(self, method, params, **more):
        self.p.stdin.write((json.dumps(dict(more, jsonrpc="2.0", method=method, params=params)) + "\n").encode())
        self.p.stdin.flush()

    def call(self, method, params):
        self.number += 1
        self.put(method, params, id=self.number)
        return self.answer()

    def answer(self):
        while True:
            m = json.loads(self.p.stdout.readline())
            if m.get("id") == self.number:
                return m

    def tool(self, name, **args):
        """asks, and doesn't wait: the answer is for `answered`"""
        self.number += 1
        self.put("tools/call", {"name": name, "arguments": args}, id=self.number)

    def answered(self):
        return json.dumps(self.answer())

    def does(self, state):
        os.makedirs(sessions, 0o700, exist_ok=True)
        path = f"{sessions}/of-{self.p.pid}"
        open(path + ".new", "w").write(f"{self.session}\ta name\t{state}\t{int(time.time())}\n")
        os.rename(path + ".new", path)

    def end(self):
        self.p.stdin.close()
        self.p.wait(10)


def tell(kind, text, number=0):
    open(inbox, "a").write(f"{kind}\t{int(time.time())} one {number}\tme\t\t{text}\n")


def lines(news, kind):
    return [l for l in news if l[0] == kind]


# who it is, and the first news
w = Serve()
word, who = w.ask("hello", 1)
check("it says its protocol, itself, its machine and an id", word == "ok" and who[0] == "1" and who[1].startswith("lopan-agent ")
      and who[2] and len(who[3]) == 12)
x = Serve()
check("the id is the same for each window", x.ask("hello", 1)[1][3] == who[3])
check("nothing is to be had before a map is open", w.ask("news", 0, 0, "")[0] == "no")
check("a word that it doesn't know is no fault", w.ask("dance")[0] == "no" and w.ask("hello", 1)[0] == "ok")
check("files on that machine have no desk", w.open(code) == "")
[inbox] = [f for f in glob.glob(top + "/s/lopan/inbox/*") if not f.endswith(".lock")]
first = w.news()
check("the first news has the lists, also when they are empty", [l[0] for l in first] == ["sessions", "waiting"])

# held, until there is something
t = time.time()
check("news with nothing new come when the time is up", w.news(600) == [] and 0.5 < time.time() - t < 3)
threading.Timer(0.5, tell, ("say", "made it\\tso\\nand so")).start()
t = time.time()
got = w.news(20000)
check("and as soon as there is something", time.time() - t < 5 and lines(got, "msg")
      and lines(got, "msg")[0][1] == "say" and lines(got, "msg")[0][3:] == ["me", "one", "", "", "made it\tso\nand so"])
t = time.time()
w.put("news", w.at, 20000, "")
time.sleep(0.4)
w.put("hello", 1)
one, two = w.get(), w.get()
check("another question ends the wait, and the answers keep their order", time.time() - t < 5 and one[1].startswith(w.at + "\n")
      and two[1].startswith("1\t"))

# a session, and a message for it
a = Agent("one")
got = w.until("sessions")
row = (lines(got, "session") or [[""] * 11])[0]
check("a session that begins is told of", row[2:6] == ["one", "a name", "claude", code] and row[7] == "rests" and "belongs" in row[10])
box = row[1]
a.does("works")
got = w.until("sessions")
check("and what it does", lines(got, "session")[0][7] == "works")
check("the list comes only when it has changed", not lines(w.news(1500), "sessions"))
can = row[9] == "yes"
check("it can be written to", can)
check("a message is taken", w.ask("write", box, 7, "write", "src/a.c", "why\nso?", "")[0] == "ok")
check("sent again as its answer was lost it is taken, and stands there once",
      w.ask("write", box, 7, "write", "src/a.c", "why\nso?", "")[0] == "ok" and open(f"{sessions}/{box}.mail").read().count("why") == 1)
got = w.until("waiting")
check("it waits while the session works", [l[1:3] + l[4:] for l in lines(got, "wait")] == [[box, "7", "src/a.c", "why\nso?"]])
v = Serve()
v.open(code)
check("a window that opens this map later sees it wait", [l[2] for l in lines(v.news(), "wait")] == ["7"])
v.open(top)
check("one with another map doesn't", not lines(v.news(), "wait"))
v.p.stdin.close()
a.does("rests")
got = w.until("waiting")
check("then it is handed on, and waits no more", any(l[1] == "got" and l[5] == "7" for l in lines(got, "msg")) and not lines(got, "wait"))
a.does("works")
w.ask("write", box, 8, "write", "", "never mind", "")
w.until("waiting")
w.ask("write", box, 8, "drop", "", "", "")
got = w.until("waiting")
check("one that is taken back waits no more, and that is said", any(l[1] == "dropped" and l[5] == "8" for l in lines(got, "msg"))
      and not lines(got, "wait"))
check("nobody is written to who isn't there", w.ask("write", "0123456789ab", 9, "write", "", "x", "") == ("no", ["ended"])
      and w.ask("write", "../../x", 9, "write", "", "x", "") == ("no", ["ended"]))
check("a kind that there isn't is refused", w.ask("write", box, 9, "shout", "", "x", "")[0] == "no")

# more than goes into one answer
for k in range(9):
    tell("say", f"{k}" + "x" * 60000)
said, sizes = [], []
for _ in range(12):
    said += [l[-1][0] for l in lines(w.news(), "msg")]
    sizes.append(w.size)
check("much of it comes in parts, in its order, none twice", said == list("012345678") and max(sizes) <= 256 * 1024 and sizes[0] > 60000)
tell("say", "after")
at = w.at
check("and the next goes on from there", [l[-1] for l in lines(w.news(), "msg")] == ["after"])
tell("say", "once")
w.put("news", w.at, 0, "")
w.put("news", w.at, 0, "now")  # (asked before the first was answered, so from the same place)
check("two questions at once: what is said comes with one of them", [l[-1] for l in lines(w.took(w.get()) + w.took(w.get()), "msg")] == ["once"])
v = Serve()
v.open(code)
v.at = at
check("after a lost line FROM says where to go on", [l[-1] for l in lines(v.news(), "msg")] == ["after", "once"])
for k in range(30):
    subprocess.run([lopan, "tell", code, "y" * 60000], env=env, stdout=subprocess.DEVNULL)
v.at = at
check("what was cut from the inbox meanwhile is said to be missing", v.news()[0] == ["cut"])
v.p.stdin.close()
check("it ends when the window does", v.p.wait(10) == 0)

# an agent's question about a map that isn't of files here
m = Serve("4")
desk = m.open("heap:7", "", "new", folders="")
check("such a map has a desk", len(desk) == 12 and os.path.exists(f"{maps}/{desk}.lock"))
m.news()
a.tool("maps")
got = lines(m.until("ask"), "ask")
keys = dict(l.split("\t", 1) for l in got[0][2].splitlines()) if got else {}
check("the question comes as it lies there", keys.get("tool") == "maps" and keys.get("session") == "one" and len(keys.get("reader", "")) == 12)
check("the answer is taken", m.ask("answer", got[0][1], "ok", "a1", "ff", "a heap, 3 things\nand\tmore")[0] == "ok")
check("and reaches the agent", "a heap, 3 things" in a.answered())
check("no answer is written elsewhere", m.ask("answer", "../../../../x", "ok", "0", "0", "x")[0] == "no" and
      m.ask("answer", got[0][1], "perhaps", "0", "0", "x")[0] == "no")
check("nor one for a map without a desk", w.ask("answer", "0123456789ab", "ok", "0", "0", "x")[0] == "no")

# that a message was handed on is said before the question that shows its PASS
a.does("rests")
time.sleep(0.8)
b = lines(m.until("sessions"), "session") or lines(w.news(), "session")
m.ask("write", box, 20, "now", "heap/a", "and here?", "abcdefabcdef")
time.sleep(1)
a.tool("maps")
time.sleep(1)
got = m.news()
order = [l[0] + ":" + (l[1] if l[0] == "msg" else "") for l in got]
check("`got` stands before the question that shows its PASS", "msg:got" in order and "ask:" in order and order.index("msg:got") < order.index("ask:")
      and "pass\tabcdefabcdef" in lines(got, "ask")[0][2])
reader = keys["reader"]

# a yes taken back while an answer lies there
question = lines(got, "ask")[0][1]
ran = subprocess.run(["ps", "-A", "-o", "pid=,ppid="], capture_output=True, text=True).stdout
child = next(int(l.split()[0]) for l in ran.splitlines() if l.split()[1] == str(a.p.pid))
os.kill(child, signal.SIGSTOP)
m.ask("answer", question, "ok", "1", "2", "secret things")
lies = os.path.exists(f"{maps}/{desk}.a-{question}")
m.ask("forget", "ffffffffffff")
still = os.path.exists(f"{maps}/{desk}.a-{question}")
m.ask("forget", reader)
check("forget takes away what that one hasn't fetched, and no other's", lies and still and not os.path.exists(f"{maps}/{desk}.a-{question}"))
os.kill(child, signal.SIGCONT)

# the line is cut, and the one over there doesn't know: the window comes back and wants the same desk
t = time.time()
n = Serve()
again = n.open("heap:7", "", desk, reader, folders="")
check("the desk is had again, from one that has it still", again == desk and time.time() - t < 4)
check("and that one ends", m.p.wait(5) == 0 and os.path.exists(f"{maps}/{desk}.lock") and not os.path.exists(f"{maps}/{desk}.take"))
n.news()
a.answered()
a.tool("maps")
got = lines(n.until("ask"), "ask")
check("questions come there from then on", got)
n.ask("answer", got[0][1], "no", "0", "0", "")
check("and answers go from there", "allow" in a.answered())
o = Serve()
o.open("heap:8", "", "new", reader, folders="")
a.end()
check("the end of one that a window only knew from before is told, too", ["gone", reader] in o.until("gone"))
o.p.stdin.close()
o.p.wait(10)
got = n.until("gone")
check("an asker from before that ends is told of", ["gone", reader] in got)
got = n.news(3000) if not lines(got, "sessions") else got
check("and its session is gone, too", lines(got, "sessions") and not lines(got, "session"))
n.p.kill()
n.p.wait()
n = Serve()
check("after a crash the desk is had again, too", n.open("heap:7", "", desk, folders="") == desk)
check("one by a name that leads elsewhere is not", n.open("heap:7", "", "../../../abc", folders="") == "")
n.ask("open", "heap:7", "", "", "new", "")
n.put("quit")
check("quit ends it, and its desk", n.p.wait(5) == 0 and not glob.glob(maps + "/*.lock.*") and
      not [f for f in glob.glob(maps + "/*") if "/r-" not in f])

# a line that died without a word
q = Serve("2")
q.open(code)
t = time.time()
check("one that hears nothing ends by itself", q.p.wait(10) == 0 and 1.5 < time.time() - t < 6)
q = Serve("2")
q.open(code)
q.at = at
for _ in range(40):
    q.put("news", "0", 0, "")
time.sleep(0.5)
busy = q.p.poll() is None
check("also while it is stuck in writing, as nobody reads", busy and q.p.wait(10) == 0)

# setup, and what the card says before it
word, f = w.ask("here", code)
check("what is there, and in which folders", word == "ok" and f[0] in ("not", "yes") and f[2] == "copilot" and f[3] == top + "/s/lopan" and f[4] == top + "/claude"
      and "lopan-agent" in f[5])
check("only an agent it knows is set up", w.ask("setup", "rm -rf")[0] == "no" and w.ask("setup", "claude", "wet")[0] == "no")
before = open(top + "/claude/settings.json").read()
t = time.time()
check("setup only begins", w.ask("setup", "claude", "dry")[0] == "ok" and time.time() - t < 0.5)
check("and says later how it ended; a dry one writes nothing", lines(w.until("setup"), "setup") == [["setup", "claude", "0"]]
      and open(top + "/claude/settings.json").read() == before)
w.ask("setup", "claude")
time.sleep(0.5)
w.p.stdin.close()
w.p.wait(10)
time.sleep(6)
done = open(top + "/claude/settings.json").read()
check("a real one goes on to its end when the window closes", "hook --wait --from claude" in done and done.endswith("\n\n"))
x.p.stdin.close()
x.p.wait(10)
shutil.rmtree(top)
sys.exit(failed != 0)
