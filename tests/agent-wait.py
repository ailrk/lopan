"""Claude Code's hook that waits for what the user writes in the window: this script plays Claude Code and the window.

    python3 -I tests/agent-wait.py dist/lopan-agent dist/lopan dist/lopan-app
"""
import glob, json, os, shutil, signal, subprocess, sys, tempfile, time

agent, lopan, app = map(os.path.abspath, sys.argv[1:4])
top = os.path.realpath(tempfile.mkdtemp(prefix="lopan-wait-"))
code, sessions = top + "/code", top + "/s/lopan/sessions"
os.makedirs(code)
open(code + "/a.c", "w").write("int main(void) { return 0; }\n")
env = dict(os.environ, XDG_STATE_HOME=top + "/s", XDG_CACHE_HOME=top + "/c", XDG_CONFIG_HOME=top + "/k",
           CLAUDE_CONFIG_DIR=top + "/claude")
for name in ("LOPAN_FROM", "CLAUDE_PID", "CLAUDE_CODE_SESSION_ID"):
    env.pop(name, None)
failed, number = 0, 100


def check(what, right):
    global failed
    failed += not right
    print("ok   " if right else "FAIL ", what, flush=True)


def until(what, wait=6.0):
    end = time.time() + wait
    while time.time() < end:
        got = what()
        if got:
            return got
        time.sleep(0.02)
    return what()


class Claude:
    """a program that sleeps stands for it: the hooks are told its number"""

    def __init__(self, session="one"):
        self.p, self.session, self.waits = subprocess.Popen(["sleep", "600"]), session, []
        self.env = dict(env, CLAUDE_PID=str(self.p.pid))

    def event(self, name, **more):
        return json.dumps(dict(more, hook_event_name=name, session_id=self.session, cwd=code)).encode()

    def tells(self, name, **more):
        return subprocess.run([agent, "hook", "--from", "claude"], input=self.event(name, **more), env=self.env,
                              stdout=subprocess.PIPE).stdout.decode()

    def waiter(self, name, **more):
        w = subprocess.Popen([agent, "hook", "--wait", "--from", "claude"], stdin=subprocess.PIPE, stderr=subprocess.PIPE, env=self.env)
        w.stdin.write(self.event(name, **more))
        w.stdin.close()
        self.waits.append(w)
        return w

    def about(self):
        for f in glob.glob(sessions + "/*.about"):
            line = open(f).read().rstrip("\n").split("\t")
            if len(line) > 9 and line[9] == str(self.p.pid):
                return f[:-6], line

    def end(self):
        for w in self.waits:
            if w.poll() is None:
                w.kill()
            w.wait()
        self.p.kill()
        self.p.wait()


def write(at, text, kind="write", n=None, place="", desk=""):
    global number
    number += n is None
    open(at + ".mail", "a").write(f"{kind}\t{int(time.time())}\t{n or number}\t{code}\t{desk}\t\t{place}\t{text}\t.\n")
    return n or number


def inbox(kind):
    return [l.split("\t") for f in glob.glob(top + "/s/lopan/inbox/*") if not f.endswith(".lock")
            for l in open(f).read().splitlines() if l.startswith(kind + "\t")]


def woke(w, wait=6.0):
    try:
        w.wait(wait)
    except subprocess.TimeoutExpired:
        return None
    return w.returncode, w.stderr.read().decode()


subprocess.run([lopan, "tell", code, "open"], env=env, stdout=subprocess.DEVNULL) # its inbox is there from now on

# one message: the waiter ends with it, and what it says comes back as a prompt that the window knows
c = Claude()
c.tells("SessionStart", source="startup")
first = c.waiter("SessionStart", source="startup")
at, line = until(c.about)
check("a session that starts is there to be written to, and rests", line[0] == "one" and line[4] == "rests" and line[8] == "1")
second = c.waiter("ConfigChange", source="user_settings")
check("a second waiter ends by itself, and says nothing", woke(second) == (0, "") and first.poll() is None)
n = write(at, "why\\nis this here?", place="a.c#main")
code_, said = woke(first) or (None, "")
check("a message wakes it", code_ == 2 and f'<channel source="lopan" number="{n}" place="a.c#main">\nwhy\nis this here?\n</channel>' in said)
check("the window hears that it was handed on", until(lambda: [m for m in inbox("got") if str(n) in " ".join(m)]))
wrapped = "<task-notification>\n<summary>Stop hook feedback</summary>\n</task-notification>\n<system-reminder>\nStop hook blocking error from command \"Stop\": " + said + "\n</system-reminder>"
notice = c.tells("UserPromptSubmit", prompt=wrapped)
check("the terminal is told in one line what was asked, and from where", notice and json.loads(notice) == {"systemMessage": "from lopan: why is this here?"})
prompt = inbox("prompt")
check("the prompt it becomes is the user's message, and nothing of the wrapping",
      prompt and prompt[-1][-1].startswith("<channel source=") and "feedback" not in prompt[-1][-1] and prompt[-1][-1].endswith("</channel>"))
other = Claude("another") # (whoever writes itself down looks which of the others are gone)
aside = other.waiter("SessionStart", source="startup")
until(other.about)
check("between two waiters the session is still there", c.about() and c.about()[0] == at and os.path.exists(at + ".mail"))
other.end()

# the next begins with the turn, and holds what comes until that ends
w = c.waiter("UserPromptSubmit", prompt=wrapped)
n = write(at, "the second")
time.sleep(1)
check("while the turn runs the next message waits", w.poll() is None)
c.tells("Stop", last_assistant_message="It is so.")
check("what it answered comes to the window", any("It is so." in m[-1] for m in inbox("say")))
got = woke(w)
check("then it is handed on, and the first not again", got and got[0] == 2 and "the second" in got[1] and "is this here" not in got[1])

# handed on, and no turn begins: the next waiter doesn't take the next message into the void
w = c.waiter("ConfigChange", source="user_settings")
n = write(at, "the third")
time.sleep(1)
check("as long as that one has begun no turn, none follows it", w.poll() is None)
write(at, "", kind="now", n=n)
got = woke(w)
check("but for one that the user sends all the same", got and got[0] == 2 and "the third" in got[1])

# two at the end of one turn, and the waiter that this end starts comes late: the second is not for it before the first has its turn
c.tells("UserPromptSubmit", prompt="x")
w = c.waiter("UserPromptSubmit", prompt="x")
n, m = write(at, "the fourth"), write(at, "the fifth")
c.tells("Stop", last_assistant_message="y")
got = woke(w)
w = c.waiter("Stop")
time.sleep(1)
check("of two that wait for a turn's end one is handed on", got and "the fourth" in got[1] and w.poll() is None)
c.tells("UserPromptSubmit", prompt="x")
c.tells("Stop", last_assistant_message="y")
got = woke(w)
check("and the other at the end of that one's", got and got[0] == 2 and "the fifth" in got[1])

# from the map of a window that was closed meanwhile
c.tells("UserPromptSubmit", prompt="x")
w = c.waiter("UserPromptSubmit", prompt="x")
write(at, "and here?", place="heap/a", desk="0123456789ab")
c.tells("Stop", last_assistant_message="y")
got = woke(w)
check("a message whose window is closed says that its map can't be read, and doesn't send for it", got and "and here?" in got[1]
      and "closed, or can't be reached now" in got[1] and "call lopan's maps" not in got[1])

# taken back while it is held
c.tells("UserPromptSubmit", prompt="typed in the terminal")
w = c.waiter("UserPromptSubmit", prompt="typed in the terminal")
n = write(at, "not this one")
write(at, "", kind="drop", n=n)
check("one taken back is dropped, and that is said", until(lambda: [m for m in inbox("dropped") if str(n) in " ".join(m)]) and w.poll() is None)
c.tells("Stop", last_assistant_message="Done.")
time.sleep(1)
check("and never handed on", w.poll() is None)

# /clear: the same mailbox, for the session of now
c.session = "two"
c.tells("SessionStart", source="clear")
check("after /clear it is the new session's", until(lambda: c.about()[1][0] == "two") and c.about()[0] == at and w.poll() is None)

# messages that come just as one waiter ends and the next begins: each once, in their order
sent, taken, waiters = [], [], [w]


def next_taken(wait):
    """by whichever waits: the number that it handed on"""
    end = time.time() + wait
    while time.time() < end:
        for one in list(waiters):
            if one.poll() is not None:
                waiters.remove(one)
                if one.returncode == 2:
                    return int(one.stderr.read().decode().split('number="')[1].split('"')[0])
        time.sleep(0.005)


for k in range(40):
    sent.append(write(at, f"race {k}"))
    if k % 3 == 0:
        sent.append(write(at, f"race {k} too"))
    while len(taken) < len(sent):
        one = next_taken(8)
        if not one:
            break
        taken.append(one)
        # its turn, and at its end another waiter beside the one that began with it, as Claude Code starts them
        waiters.append(c.waiter("UserPromptSubmit", prompt="x"))
        if k % 2:
            time.sleep(0.01 * (k % 7))
        c.tells("UserPromptSubmit", prompt="x")
        waiters.append(c.waiter("Stop"))
        c.tells("Stop", last_assistant_message="y")
until(lambda: len([o for o in waiters if o.poll() is None]) == 1)
waiters = [o for o in waiters if o.poll() is None]
check(f"one waiter is left ({len(waiters)})", len(waiters) == 1)
w = waiters[0]
check(f"none is lost and none comes twice where one waiter follows another (sent {len(sent)}, taken {len(taken)}, {len(set(taken))} of them different)", taken == sent)

# Claude ends without a word
c.p.send_signal(signal.SIGKILL)
c.p.wait()
check("when Claude is killed its waiter ends", woke(w) == (0, ""))
check("and the mailbox goes with it", not glob.glob(at + ".*"))
c.end()

# woken, and no turn begins, for whatever reason: the message stays in the window, which says that there is no sign of it
c = Claude("quiet")
c.tells("SessionStart", source="startup")
w = c.waiter("SessionStart", source="startup")
until(c.about)
script = "refresh; type i; key enter; type are you there; key enter; state; sh sleep 1; refresh; wait 5; state; wait 7; refresh; state"
out = subprocess.run([app, code, "--size", "1300x860", "--script", script], text=True, capture_output=True,
                     env=dict(env, SDL_VIDEODRIVER="offscreen")).stdout
waits = [l for l in out.splitlines() if l.startswith("chat_waits ")]
got = woke(w)
check(f"a wake that leads to no turn: the window keeps the message, and says so (got {waits})",
      got and "are you there" in got[1] and len(waits) == 3 and "on its way" in waits[1] and "no sign" in waits[2])
c.tells("SessionStart", source="startup")
w = c.waiter("Stop")
time.sleep(1)
check("and it isn't handed on a second time by itself", w.poll() is None)
c.end()

# open since before its hooks, so that nobody says what it does: it rests once its record hasn't grown for a while
record = top + "/record.jsonl"
open(record, "w").write("{}\n")
c = Claude("three")
w = c.waiter("ConfigChange", source="user_settings", transcript_path=record)
at, line = until(c.about)
check("of a session just at work nobody says that it rests", line[4] == "")
time.sleep(1)
check("... nor a moment later", c.about()[1][4] == "")
os.utime(record, (time.time() - 60, time.time() - 60))
check("but once its record is quiet it does", until(lambda: c.about()[1][4] == "rests"))
write(at, "hello")
got = woke(w)
check("and is written to", got and got[0] == 2 and "hello" in got[1])
c.end()

# for one question alone there is nobody to write to; and started with the flag it has another way
if os.path.exists("/proc/self/cmdline"):
    os.makedirs(top + "/bin")
    shutil.copy(os.path.realpath(shutil.which("bash") or "/bin/sh"), top + "/bin/claude")
    os.chmod(top + "/bin/claude", 0o755)
    for args, waits in ([], True), (["--x", "server:lopan"], False), (["-p", "a question"], False):
        c = Claude("four")
        c.p.kill()
        c.p.wait()
        c.p = subprocess.Popen([top + "/bin/claude", "-c", "read x; :", "claude"] + args, stdin=subprocess.PIPE)
        c.env["CLAUDE_PID"] = str(c.p.pid)
        time.sleep(0.2)
        w = c.waiter("SessionStart", source="startup")
        time.sleep(1)
        check(f"claude {' '.join(args)}: {'a waiter' if waits else 'none'}", c.p.poll() is None and (w.poll() is None) == waits)
        c.end()

shutil.rmtree(top)
sys.exit(failed != 0)
