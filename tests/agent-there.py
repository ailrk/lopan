"""A project on another machine, and the agents there: the window hears of them and writes to them by the lopan-agent of that
machine. The other machine is this one with folders of its own, reached by a script as by ssh; this script plays a session on
each. (A stand-in: no ssh, and one disk. What ssh does with a second login, this can't tell.)

    python3 -I tests/agent-there.py dist/lopan-agent dist/lopan dist/lopan-app dist/test-source
"""
import glob, json, os, signal, subprocess, sys, tempfile, threading, time

agent, lopan, app, source = map(os.path.abspath, sys.argv[1:5])
top = os.path.realpath(tempfile.mkdtemp(prefix="lopan-agent-there-"))
code, failed, steps = top + "/code", 0, []
os.makedirs(code)
os.makedirs(top + "/k/lopan")
for n in "ab":
    open(f"{code}/{n}.c", "w").write(f"int half_{n}(int x) {{\n    return x / 2;\n}}\n")
env = {k: v for k, v in os.environ.items() if not k.startswith(("CLAUDE", "LOPAN_FROM"))}
env.update(XDG_STATE_HOME=top + "/here", XDG_CACHE_HOME=top + "/c", XDG_CONFIG_HOME=top + "/k", HOME=top)
there = dict(env, XDG_STATE_HOME=top + "/there")
# the way there: it writes down who runs, so that the line can be cut; with `down` it is closed
open(top + "/way", "w").write(f"""#!/bin/sh
[ -e {top}/down ] && exit 255
echo "$$ $*" >> {top}/ran
XDG_STATE_HOME={top}/there exec "$@"
""")
os.chmod(top + "/way", 0o755)


def settings(*more):
    if not any(m.startswith("remote.box.lopan ") for m in more):
        more = (f"remote.box.lopan {lopan}", *more)
    lines = [f"remote.box {top}/way", *more]
    open(top + "/k/lopan/settings", "w").write("\n".join(lines) + "\n")


def check(what, right):
    global failed
    failed += not right
    print("ok   " if right else "FAIL ", what, flush=True)


def until(what, seconds=10):
    end = time.time() + seconds
    while not what() and time.time() < end:
        time.sleep(0.02)
    return what()


class Session:
    """one of Claude's with the channel, on that machine"""

    def __init__(self, machine, number, title, cwd):
        self.env, self.number, self.cwd = dict(machine, CLAUDE_CODE_SESSION_ID=number), number, cwd
        self.title, self.got = title, []
        subprocess.run([lopan, "tell", cwd, "for the inbox to be there"], env=self.env, check=True)
        self.p = subprocess.Popen(["sh", "-c", '"$0" mcp "$1"; :', agent, cwd], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, env=self.env, text=True)
        self.put(id=1, method="initialize", params={"protocolVersion": "2025-06-18", "clientInfo": {"name": "claude-code"}})
        self.p.stdout.readline()
        self.put(method="notifications/initialized")
        self.hook("SessionStart", source="startup")
        threading.Thread(target=self.read, daemon=True).start()

    def put(self, **m):
        self.p.stdin.write(json.dumps(dict(m, jsonrpc="2.0")) + "\n")
        self.p.stdin.flush()

    def read(self):
        for line in self.p.stdout:
            m = json.loads(line)
            if "params" in m:
                self.got.append(m["params"])

    def hook(self, event, **more):
        subprocess.run([agent, "hook", "--from", "claude"], text=True, capture_output=True, check=True,
                       env=dict(self.env, CLAUDE_PID=str(self.p.pid)),
                       input=json.dumps(dict(more, hook_event_name=event, cwd=self.cwd, session_id=self.number,
                                             session_title=self.title)))

    def begins(self, k):
        until(lambda: len(self.got) > k)
        m = self.got[k]
        self.hook("UserPromptSubmit", source="system",
                  prompt='<channel source="lopan" number="{number}">\n'.format(**m["meta"]) + m["content"] + "\n</channel>")

    def ends(self, says):
        self.hook("Stop", last_assistant_message=says)

    def close(self):
        self.p.stdin.close()
        self.p.wait(10)


def do(fn):
    """in the window's script: this program does fn, and the window waits for it"""
    steps.append(fn)
    return f"sh sh {top}/step {len(steps) - 1}; refresh"


def work(first):
    for n in range(first, len(steps)):
        until(lambda: os.path.exists(f"{top}/ask{n}"), 30)
        steps[n]()
        open(f"{top}/did{n}", "w").close()


done = 0


def window(place, *script):
    """what each `state` said"""
    global done
    threading.Thread(target=work, args=(done,), daemon=True).start()
    done = len(steps)
    r = subprocess.run([app, place, "--size", "1300x860", "--script", "; ".join(script)], env=env, capture_output=True,
                       text=True, timeout=120)
    keep = ("chat_", "start", "last ", "feed ", "toast", "reader", "sel_at")
    said = [[l for l in part.splitlines() if l.startswith(keep)] for part in ("\n" + r.stdout).split("\nuses ")[1:]]
    if not said:
        print(r.stdout[-2000:], r.stderr[-2000:])
    return said + [[]] * 9


def waits(state):
    return [l[11:] for l in state if l.startswith("chat_waits ")]


def one(state, word):
    return next((l[len(word) + 1:] for l in state if l.startswith(word + " ")), None)


def cut(which="lopan-agent serve"):
    """the line to the lopan-agent there dies, or each"""
    for l in open(top + "/ran").read().splitlines():
        pid, what = l.split(" ", 1)
        if what.endswith(which):
            try:
                os.kill(int(pid), signal.SIGKILL)
            except ProcessLookupError:
                pass


open(top + "/step", "w").write(f"touch {top}/ask$1\nwhile [ ! -e {top}/did$1 ]; do sleep 0.02; done\n")
settings()
name = os.uname().nodename
if name in ("", "localhost"):  # (says nothing: the window takes the name of the settings then)
    name = "box"
away = Session(there, "one", "over there", code)
home = Session(env, "one", "at home", top)  # (the same number: on another machine it is another session)
time.sleep(0.7)

s = window("box:" + code, "refresh", "type i", "state", "goto a.c", "type who halves it?", "key enter",
           do(lambda: (away.begins(0), time.sleep(0.7))), "state", "type and b?", "key enter", "refresh", "state",
           do(lambda: away.ends("By `half_a`.")), do(lambda: away.begins(1)), "state")
check(f"the one session in the map's folder there is chosen, and stands with its machine (got: {one(s[0], 'chat_there')})",
      one(s[0], "chat_to") == "over there" and one(s[0], "chat_there") == f"over there on {name}")
check("the message goes to it, with what was selected",
      away.got and away.got[0]["content"] == "who halves it?" and away.got[0]["meta"].get("place") == "a.c")
check("and nobody here gets it, though a session here has the same number", not home.got)
check(f"the next waits there while it works (got: {waits(s[2])})", waits(s[2]) == ["and b?: waits: busy"])
check("and comes when it has answered", len(away.got) == 2 and away.got[1]["content"] == "and b?" and not waits(s[3]))
check("nothing of it lies on this side", 
      not any(os.path.getsize(f) for f in glob.glob(top + "/here/lopan/sessions/*.mail")))

# the window goes, with one on its way: it is there when the map is opened again, and can be taken back
s = window("box:" + code, "refresh", "type i", "type later", "key enter", "type never", "key enter", "refresh", "state")
check(f"two wait (got: {waits(s[0])})", len(waits(s[0])) == 2)
until(lambda: not [l for l in subprocess.run(["ps", "-eo", "args"], capture_output=True, text=True).stdout.splitlines()
                   if top in l and l.endswith(" serve")])
check("with the window both ends are gone", "serve" not in "".join(
    l for l in subprocess.run(["ps", "-eww", "-o", "args"], capture_output=True, text=True).stdout.splitlines() if top in l))
s = window("box:" + code, "refresh", "type i", "state", "wait 3", "state")
check(f"opened again, the map shows what still waits (got: {waits(s[0])})",
      [w.split(":")[0] for w in waits(s[0])] == ["later", "never"])
at = [l.split()[1:] for l in s[1] if l.startswith("chat_drop_at")]
check(f"each with what takes it back ({len(at)})", len(at) == 2)
if len(at) == 2:
    s = window("box:" + code, "refresh", "type i", "wait 3", "state", "click " + " ".join(at[1]), "refresh", "sh sleep 1", "refresh",
               "state")
    check(f"and it can be taken back (got: {waits(s[0])}, then {waits(s[1])})", [w.split(":")[0] for w in waits(s[1])] == ["later"])
away.ends("Done.")
until(lambda: len(away.got) > 2)
check(f"what waited is handed on without a window, the one taken back is not (got: {[m['content'] for m in away.got[2:]]})",
      [m["content"] for m in away.got[2:]] == ["later"])
time.sleep(0.5)
check("and only that", len(away.got) == 3)
away.begins(2)

# the line dies: the session stays there, pale; what is written meanwhile goes when there is a line again, once; what was said
# meanwhile is there
s = window("box:" + code, "refresh", "type i", do(lambda: (open(top + "/down", "w").close(), cut(), time.sleep(0.3))), "state",
           "type are you there?", "key enter", "refresh", "state",
           do(lambda: (away.hook("Stop", last_assistant_message="Said meanwhile."), os.remove(top + "/down"), time.sleep(6))),
           do(lambda: away.begins(3)), "state")
check(f"a line that died is said, with the machine (got: {one(s[0], 'chat_there')})",
      one(s[0], "chat_there") == f"over there on {name}, no connection")
check(f"what is written waits for it (got: {waits(s[1])})", waits(s[1]) == [f"are you there?: waits: no connection to {name}"])
check("it comes back by itself, and the message arrives, once",
      one(s[2], "chat_there") == f"over there on {name}" and [m["content"] for m in away.got[3:]] == ["are you there?"])
away.ends("Yes.")

# the whole connection is gone, the map's too, and F5 brings it back: the conversation and what is half written stay, and the map
# where it was; what was written meanwhile goes then, once
s = window("box:" + code, "refresh", "goto a.c", "zoom 1.5", "wait 1", "type i", "type before", "key enter", do(lambda: away.begins(4)),
           do(lambda: away.ends("Heard.")), do(lambda: (open(top + "/down", "w").close(), cut("serve"), time.sleep(0.3))),
           "type and now?", "key enter", "type half a wo", "refresh", "wait 1", "state",
           do(lambda: os.remove(top + "/down")), "key f5", "refresh", do(lambda: away.begins(5)), "wait 1", "state")
check(f"written while all is gone, it goes with F5 (got: {waits(s[0])}, then {waits(s[1])})",
      len(waits(s[0])) == 1 and not waits(s[1]) and [m["content"] for m in away.got[4:]] == ["before", "and now?"])
kept = ("chat_to", "chat_text", "chat_typing", "chat_menu", "sel_at")
was, now = ([(k, one(x, k)) for k in kept] for x in s[:2])
check(f"the chat is as it was, with what is half written, and the map where it was (got: {was}, then {now})",
      was == now and ("chat_text", "half a wo") in was and one(s[0], "sel_at"))
check(f"and what was said stands there, with the user's own words (got: feed {one(s[0], 'feed')}, then {one(s[1], 'feed')})",
      one(s[0], "feed") == "2" and one(s[1], "feed") == "3" and one(s[1], "last").startswith("prompt"))
away.ends("Yes.")

# a map of something else there: an agent on that machine has to ask for it, and the question names its machine
open(top + "/shop.map", "w").write("lopan\t1\nn\t.\t\tdir\th0\t0\t0\tshop\nn\tdb\t.\tservice\th1\t1\t3\tdatabase\n")
settings("remote.box.lopan " + source, "remote.box.agent " + agent)


def asks(who, k):
    who.put(id=k, method="tools/call", params={"name": "maps", "arguments": {"why": "to help"}})


for who, line in (away, f"reader asked claude one \"over there\" on {name}"), (home, "reader asked claude one \"at home\""):
    n = window(f"box:{top}/shop.map", "refresh", do(lambda: threading.Timer(1, asks, (who, 50)).start()), "desk", "state")
    got = next((l for l in n[0] if l.startswith("reader")), None)
    check(f"an agent there and one here have to ask for a map of something else (got: {got})", got == line)
settings()

# nobody works there now: the card is about that machine. Without a lopan-agent there it says so, and what to do
away.close()
settings("remote.box.agent " + top + "/none")
n = window("box:" + code, "refresh", "type f", "state", "type i", "state", "key escape", "refresh", "state")
check(f"no lopan-agent there: f says nothing of it (got: {one(n[0], 'start')})", one(n[0], "start") == "none")
settings("remote.box.agent " + top + "/none")
home.close()
time.sleep(0.5)
n = window("box:" + code, "refresh", "type i", "state")
check(f"i says that there is none, and which machine (got: {one(n[0], 'start')}; {one(n[0], 'start_line')})",
      one(n[0], "start") == "no-line" and "no lopan-agent on box" in (one(n[0], "start_line") or ""))
open(top + "/old", "w").write("#!/bin/sh\necho 'lopan-agent: usage' >&2\nexit 2\n")
os.chmod(top + "/old", 0o755)
settings("remote.box.agent " + top + "/old")
n = window("box:" + code, "refresh", "type i", "state")
check(f"one of an older lopan (got: {one(n[0], 'start_line')})", "older" in (one(n[0], "start_line") or ""))
open(top + "/refused", "w").write("#!/bin/sh\ncase $* in *none-there*) echo 'Permission denied (stand-in).' >&2; exit 255;; esac\nexec \"$@\"\n".replace('\\"', '"'))
os.chmod(top + "/refused", 0o755)
settings("remote.box.agent none-there")
way = open(top + "/way").read()
os.replace(top + "/refused", top + "/way")
n = window("box:" + code, "refresh", "type i", "state")
said = one(n[0], "start_line") or ""
check(f"a command of the user's own that is refused: there never was a line, and what it said (got: {said})",
      "could not connect" in said and "Permission denied (stand-in)." in said)
check("and nothing of that is left behind", not glob.glob(top + "/here/lopan/way-*"))
open(top + "/way", "w").write(way)
settings("remote.box.agent no")
n = window("box:" + code, "refresh", "type i", "state")
check(f"none is wanted (got: {one(n[0], 'start_line')})", "switched off for box" in (one(n[0], "start_line") or ""))
settings()
n = window("box:" + code, "refresh", "agent-here unset runs", "type i", "state")
check(f"with one, the card offers to connect Claude Code there (got: {one(n[0], 'start')}, {one(n[0], 'start_there')})",
      one(n[0], "start") == "connect" and one(n[0], "start_there") == name)

# a name for this very computer: one way is enough, and it is the one that knows the folder
open(top + "/way", "w").write('#!/bin/sh\nexec "$@"\n')
near = Session(env, "two", "right here", code)
time.sleep(0.7)
n = window("box:" + code, "refresh", "type i", "state", "type hello", "key enter", do(lambda: near.begins(0)), "state")
check(f"another name for this computer: its session is there once, and without a machine (got: {n[0][:4]})",
      one(n[0], "chat_to") == "right here" and one(n[0], "chat_there") is None and [m["content"] for m in near.got] == ["hello"])
near.close()
sys.exit(1 if failed else 0)
