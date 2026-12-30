"""What the user writes in the window to one of two sessions that are open at once: this script plays both and the window.

    python3 -I tests/agent-chat.py dist/lopan-agent dist/lopan
"""
import glob, json, os, select, shutil, stat, subprocess, sys, tempfile, time

agent, lopan = map(os.path.abspath, sys.argv[1:3])
top = os.path.realpath(tempfile.mkdtemp(prefix="lopan-chat-"))
work, code = top + "/work", top + "/work/code"
os.makedirs(code + "/src")
open(code + "/src/a.c", "w").write("int main(void) {\n    return 0;\n}\n")
env = dict(os.environ, XDG_STATE_HOME=top + "/s", XDG_CACHE_HOME=top + "/c", XDG_CONFIG_HOME=top + "/k")
env.pop("LOPAN_FROM", None)
env["CLAUDE_CONFIG_DIR"] = top + "/claude"
sessions, failed = top + "/s/lopan/sessions", 0


def check(what, right):
    global failed
    failed += not right
    print("ok   " if right else "FAIL ", what, flush=True)


class Agent:
    """a shell stands for the agent's process: the server's parent, by whose number the hook says what the session does"""

    def __init__(self, session, client="claude-code", place=code):
        self.p = subprocess.Popen(["sh", "-c", '"$0" mcp "$1"; :', agent, place], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, env=dict(env, CLAUDE_CODE_SESSION_ID=session))
        self.read, self.number = b"", 1
        self.hello = self.ask("initialize", {"protocolVersion": "2025-06-18", "clientInfo": {"name": client}})

    def put(self, m):
        self.p.stdin.write((json.dumps(dict(m, jsonrpc="2.0")) + "\n").encode())
        self.p.stdin.flush()

    def get(self, wait=2.0):
        end = time.time() + wait
        while b"\n" not in self.read:
            if not select.select([self.p.stdout], [], [], max(0, end - time.time()))[0]:
                return None
            more = os.read(self.p.stdout.fileno(), 65536)
            if not more:
                return None
            self.read += more
        line, self.read = self.read.split(b"\n", 1)
        return json.loads(line)

    def ask(self, method, params):
        self.number += 1
        self.put({"id": self.number, "method": method, "params": params})
        return self.get(20)

    def does(self, state, since, session="one", name=""):
        os.makedirs(sessions, 0o700, exist_ok=True)
        path = f"{sessions}/of-{self.p.pid}"
        open(path + ".new", "w").write(f"{session}\t{name}\t{state}\t{since}\n")
        os.rename(path + ".new", path)

    def end(self):
        self.p.stdin.close()
        self.p.wait(10)


def box(session):
    for f in glob.glob(sessions + "/*.about"):
        if open(f).read().split("\t")[0] == session:
            return f[:-6]


def about(at):
    return open(at + ".about").read().rstrip("\n").split("\t")


def write(at, number, place, text, root=code, kind="write", desk="", pas=""):
    open(at + ".mail", "a").write(f"{kind}\t{int(time.time())}\t{number}\t{root}\t{desk}\t{pas}\t{place}\t{text}\t.\n")


def hooked(who, event, **more):
    """an event as Claude Code tells it to its hook; what the hook says to the agent"""
    ev = dict({"hook_event_name": event, "cwd": code, "session_id": "one"}, **more)
    return subprocess.run([agent, "hook", "--from", "claude"], input=json.dumps(ev), text=True, capture_output=True,
                          env=dict(env, CLAUDE_PID=str(who.p.pid)), check=True).stdout


def say(who, **args):
    return who.ask("tools/call", {"name": "say", "arguments": args})["result"]["content"][0]["text"]


def inbox(root):
    """its lines, but for the time"""
    out = []
    for f in glob.glob(f"{top}/s/lopan/inbox/{os.path.basename(root)}-*"):
        for line in open(f):
            kind, when, rest = line.rstrip("\n").split("\t", 2)
            out.append((kind, *when.split(" ")[1:], *rest.split("\t")))
    return out


def came(m):
    return m and (m.get("method"), m["params"]["content"], m["params"]["meta"])


TO = "notifications/claude/channel"
# the windows that are open: one on the code, one on the folder it is in
heap = top + "/s/lopan/remote/heap-0123456789ab"  # and one on something else, whose root is lopan's own folder
os.makedirs(heap)
for root in (code, work, heap):
    subprocess.run([lopan, "tell", root, "a line, for the inbox to be there"], env=env, check=True)
a, b, c = Agent("one"), Agent("two"), Agent("three", "copilot")
check("claude is offered the way in, and told of it",
      TO.split("/", 1)[1] in json.dumps(a.hello) and "answers" in a.hello["result"]["instructions"])
C = box("three")
check("another agent is not; it says that it runs, and has no mail",
      TO.split("/", 1)[1] not in json.dumps(c.hello["result"]["capabilities"]) and C and about(C)[8] == "0" and not os.path.exists(C + ".mail"))
check("each says of which process it is", about(box("one"))[8:] == ["1", str(a.p.pid)] and about(C)[9] == str(c.p.pid))
A, B = box("one"), box("two")
check("each session has a mailbox of its own", A and B and A != B)
for s in (a, b):
    s.put({"method": "notifications/initialized"})

write(A, 1, "src/a.c#main", "why?")
check("nothing is handed on while nobody says what the session does", a.get(1) is None and about(A)[4] == "")
a.does("works", 10)
check("nor while it works", a.get(1) is None and about(A)[4:6] == ["works", "10"])
a.does("asks", 11)
check("nor while it waits for a yes", a.get(1) is None and about(A)[4] == "asks")
a.does("rests", 12)
check("it is when the session rests, with its place and its number",
      came(a.get()) == (TO, "why?", {"number": "1", "place": "src/a.c#main"}))
check("the window hears that it was", ("got", "one", "1", "claude", "", "") in inbox(code))
write(A, 2, "", "and this?")
check("the next waits till that turn has ended", a.get(1) is None)
a.does("works", 13)
time.sleep(0.5)
a.does("rests", 14)
check("and then comes", came(a.get()) == (TO, "and this?", {"number": "2"}))
write(A, 3, "", "quick")
a.does("rests", 15)
check("also when it ended between two looks", came(a.get()) == (TO, "quick", {"number": "3"}))

b.does("rests", 20, "two")
write(B, 4, "", 'two\\nlines, a "quote" and ü')
check("what is for the second goes to it, whole", came(b.get()) == (TO, 'two\nlines, a "quote" and ü', {"number": "4"}))
check("and not to the first", a.get(1) is None)

a.does("works", 16)
time.sleep(0.5)
write(A, 7, "", "drop the table")
write(A, 8, "", "stop")
a.get(0.5)
write(A, 7, "", "", kind="drop")
write(A, 8, "", "", kind="now")
check("one that is held can be sent all the same", came(a.get()) == (TO, "stop", {"number": "8"}))
a.does("rests", 17)
check("one that was taken back is not handed on, and the window hears it",
      a.get(1) is None and ("dropped", "one", "7", "claude", "", "") in inbox(code))
hook = {"hook_event_name": "UserPromptSubmit", "cwd": code, "session_id": "one", "source": "system",
        "prompt": '<channel source="lopan" number="8">\nstop\n</channel>'}
subprocess.run([agent, "hook", "--from", "claude"], input=json.dumps(hook), text=True, capture_output=True,
               env=dict(env, CLAUDE_PID=str(a.p.pid)), check=True)
check("the hook tells it as the user's, whatever the agent calls it",
      ("prompt", "one", "you", "", hook["prompt"].replace("\n", "\\n")) in inbox(code))
a.does("works", 18)
time.sleep(0.5)

said = a.ask("tools/call", {"name": "say", "arguments": {"text": "so that it ends", "answers": "1", "place": "src/a.c"}})
check("an answer has the number of its message", said["result"]["content"][0]["text"] == "Said."
      and ("say", "one", "1", "claude", "src/a.c", "so that it ends") in inbox(code))
a.ask("tools/call", {"name": "say", "arguments": {"message": "under another name", "answers": "1"}})
check("also when its words came as `message`", ("say", "one", "1", "claude", "", "under another name") in inbox(code))
said = a.ask("tools/call", {"name": "say", "arguments": {"sentence": "lost"}})
check("a refusal names what is missing", "`text`" in said["result"]["content"][0]["text"])
b.ask("tools/call", {"name": "say", "arguments": {"text": "not mine", "answers": 1}})
check("a number nobody gave this session is no answer", ("say", "two", "claude", "", "not mine") in inbox(code))

# from the window on the folder around: it names places from there, and hears the answer
a.does("rests", 30)
write(A, 5, "code/src/a.c#main", "from outside", work)
check("a place of another window's map is said as the session knows it",
      came(a.get()) == (TO, "from outside", {"number": "5", "place": "src/a.c#main"}))
a.ask("tools/call", {"name": "say", "arguments": {"text": "heard", "answers": "5", "place": "src/a.c"}})
check("the answer goes to the window that asked, with the place as that names it",
      ("say", "one", "5", "claude", "code/src/a.c", "heard") in inbox(work) and not any("heard" in m for m in inbox(code)))

# one that was just opened, where nobody has typed yet. As lopan 0.10 set the hooks up, which don't tell of a start
new = Agent("new-1")
check("without hooks nobody knows what it does", about(box("new-1"))[4] == "" and "Answer with the say tool" in new.hello["result"]["instructions"])
new.end()
hooks = {e: [{"hooks": [{"type": "command", "command": "lopan-agent hook --from claude"}]}] for e in ("UserPromptSubmit", "Stop", "PostToolUse")}
os.makedirs(env["CLAUDE_CONFIG_DIR"])
json.dump({"hooks": hooks}, open(env["CLAUDE_CONFIG_DIR"] + "/settings.json", "w"))
new = Agent("new-2")
N = box("new-2")
check("with them it rests till one says otherwise", about(N)[4] == "rests" and "comes to their window by itself" in new.hello["result"]["instructions"])
new.put({"method": "notifications/initialized"})
write(N, 70, "", "hello")
check("and can be written to", came(new.get()) == (TO, "hello", {"number": "70"}))
hooked(new, "UserPromptSubmit", session_id="new-2", prompt="hello")
time.sleep(0.8)
check("it works as soon as a prompt was told", about(N)[4] == "works")
new.end()
json.dump({"hooks": hooks, "disableAllHooks": True}, open(env["CLAUDE_CONFIG_DIR"] + "/settings.json", "w"))
new = Agent("new-3")
check("hooks that are switched off tell nothing", about(box("new-3"))[4] == "")
new.end()

# from a map of something else: its places are ids, and all that this turn says goes there
a.does("rests", 31)
write(A, 50, "heap/arena-2", "why does it grow?", heap, desk="-")
check("a place of a map of something else comes as it is", came(a.get()) ==
      (TO, "why does it grow?", {"number": "50", "place": "heap/arena-2"}))
told = hooked(a, "UserPromptSubmit", prompt='<channel source="lopan" place="heap/arena-2" number="50">\nwhy does it grow?\n</channel>')
check("its window hears that the session has it, the code's doesn't",
      any(m[0] == "prompt" and 'number="50"' in m[-1] for m in inbox(heap)) and not any('number="50"' in m[-1] for m in inbox(code)))
check("and the agent isn't told that the user looks at the code", told == "")
say(a, text="looking at the free lists")
check("what it says without a number goes there, too", ("say", "one", "claude", "", "looking at the free lists") in inbox(heap))
hooked(a, "PostToolUse", tool_name="Read", tool_input={"file_path": code + "/src/a.c"})
check("what it reads of the code is told where that is shown",
      any(m[0] == "act" for m in inbox(code)) and not any(m[0] == "act" for m in inbox(heap)))
hooked(a, "Stop", last_assistant_message="it is a leak")
hooked(a, "UserPromptSubmit", prompt="<task-notification>\n<task-id>7</task-id>")
hooked(a, "Stop", last_assistant_message="and the long run says so, too")
said = [m[-1] for m in inbox(heap)]
check("its last words go there, also those of a job of its own that ends later",
      "it is a leak" in said and "and the long run says so, too" in said and not any("leak" in m[-1] for m in inbox(code)))
hooked(a, "UserPromptSubmit", prompt="and now the parser")
hooked(a, "Stop", last_assistant_message="the parser is done")
say(a, text="nobody asked from a map")
check("till the user prompts it in its terminal", {"the parser is done", "nobody asked from a map"} <= {m[-1] for m in inbox(code)}
      and "the parser is done" not in [m[-1] for m in inbox(heap)])
time.sleep(0.5)
write(A, 51, "", "again", heap, desk="0123456789ab")
m = a.get()
check("the map has the name that the tools take", m and m["params"]["meta"].get("map") == "012345")
check("one that waited longer than its window stood says that the map can't be read",
      "closed, or can't be reached now" in m["params"]["meta"].get("note", ""))
check("an answer to a window that is closed isn't said to be seen", "closed the window" in say(a, text="lost", answers="51")
      and not any(m[-1] == "lost" for m in inbox(heap)))

a.does("rests", 40, "one-cleared", "the inbox")
time.sleep(0.8)
check("after a /clear the mailbox is the same, under the new id and its name", about(A)[:2] == ["one-cleared", "the inbox"])
write(A, 6, "", "still you?")
check("and still leads there", came(a.get()) == (TO, "still you?", {"number": "6"}))
check("it goes on answering meanwhile", a.ask("ping", {})["result"] == {})
hooked(a, "Stop", last_assistant_message="written by the hook, not by this test")
if os.name == "posix":
    check("all of it for the user's eyes alone", stat.S_IMODE(os.stat(sessions).st_mode) == 0o700
          and all(stat.S_IMODE(os.stat(f).st_mode) == 0o600 for f in glob.glob(sessions + "/*.about") + glob.glob(sessions + "/*.mail")
                  + [f"{sessions}/of-{a.p.pid}"]))
a.end()
check("a session that ends takes its mailbox along", not glob.glob(A + "*"))
b.end()
c.end()
shutil.rmtree(top)
sys.exit(failed != 0)
