#!/usr/bin/env python3
"""agent-way.py DRIVER: the window's end of the line to lopan-agent (tests/agent-way.c) against one that answers as `lopan-agent serve` does
(agent-stand-in.py), and against those that don't. Prints `ok ...` or `FAIL ...`, a line each."""
import os, signal, subprocess, sys, tempfile, time

driver, here = os.path.abspath(sys.argv[1]), os.path.dirname(os.path.abspath(__file__))
failed = 0
top = os.path.realpath(tempfile.mkdtemp(prefix="lopan-way-"))
one = "one\ts-1\tcart\tclaude\t/tmp/p\t60\trests\t5\tyes\tbelongs\n"


def check(name, good, said=""):
    global failed
    failed += not good
    print(("ok    " if good else "FAIL  ") + name + ("" if good else f" (got: {said!r})"), flush=True)


def program(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    os.chmod(path, 0o755)


class Try:
    """a machine `box`, reached by a command of the user's own, with programs of its own"""

    def __init__(self, name, how="", lopan="", agent=None, via="env"):
        self.dir = d = f"{top}/{name}"
        os.makedirs(d + "/in")
        for file, text in ("how", how), ("news", ""), ("sessions", "session\t" + one):
            open(f"{d}/in/{file}", "w").write(text)
        self.serve = f"{d}/far/lopan-agent"
        program(self.serve, f"#!/bin/sh\nSTAND_IN='{d}/in' exec {sys.executable} -I '{here}/agent-stand-in.py' \"$@\" 2>> '{d}/in/err'\n")
        with open(d + "/settings", "w") as f:
            f.write(f"remote.box {via}\n")
            if lopan:
                f.write(f"remote.box.lopan {lopan}\n")
            if agent != "":
                f.write(f"remote.box.agent {agent or self.serve}\n")
        env = dict(os.environ, HOME=d, XDG_CONFIG_HOME=d + "/k", XDG_STATE_HOME=d + "/s", LOPAN_SETTINGS=d + "/settings")
        self.p = subprocess.Popen([driver, "box", "desk"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=env)

    def do(self, *lines):
        self.p.stdin.write("\n".join(lines) + "\n")
        self.p.stdin.flush()
        return self

    def end(self):
        out = self.p.communicate(timeout=60)[0]
        return out

    def file(self, name):
        try:
            return open(f"{self.dir}/in/{name}").read()
        except OSError:
            return ""

    def add(self, name, text):
        with open(f"{self.dir}/in/{name}", "a") as f:
            f.write(text)

    def until(self, what, seconds=10):
        end = time.time() + seconds
        while not what() and time.time() < end:
            time.sleep(0.02)
        return what()


def runs(pid):
    try:
        os.kill(int(pid), 0)
        return True
    except OSError:
        return False


t = Try("plain").do("until on", "wait 600")
t.until(lambda: t.file("runs"))
time.sleep(0.5)
t.add("news", "msg\tsay\t3\tclaude\ts-1\t0\t\tthe cart is mended\n")
said = t.do("wait 500", "write one 7 look here", "wait 500", "here", "wait 300", "write ended 8 too late", "wait 300").end()
check("a line: who is there, and its sessions", "on lopan-agent 0.11.0 the-box abcdef123456" in said and "sessions 1 and 0: one=rests" in said, said)
check("what is said comes while `news` is held", "msg say from claude session s-1 number 0: the cart is mended" in said, said)
check("a message arrives while `news` is held", t.file("written").startswith("one\t7\twrite\t\tlook here"), t.file("written"))
check("how it is with Claude Code there, and that there is a Copilot", "here not runs copilot" in said, said)
check("one for a session that has ended comes back", "refused 8 ended" in said, said)
check("closed, the other end ends, too", t.until(lambda: not runs(t.file("runs").split()[0])))

t = Try("dies", "dies-at-write").do("until on", "wait 600", "write one 7 once", "wait 300")
time.sleep(1.1)
t.add("news", "msg\tsay\t3\tclaude\ts-1\t0\t\tmeanwhile\n")
said = t.do("wait 2500", "write one 9 after", "wait 400").end()
check("a line that ends is found again by itself", "off gone" in said and said.count("on lopan-agent") == 2, said)
check("what was said meanwhile comes then, once", said.count("meanwhile") == 1, said)
check("a message whose answer was lost is there once, and in its order", [l.split("\t")[1] for l in t.file("written").splitlines()] == ["7", "9"], t.file("written"))

t = Try("killed").do("until on", "wait 600")
t.until(lambda: t.file("runs"))
time.sleep(0.4)
os.kill(int(t.file("runs").split()[0]), signal.SIGSTOP)
said = t.do("write one 7 to nobody", "wait 4500").end()
check("a line that is dead without a word is given up, and the message goes by the next", "off gone" in said and t.file("written").count("to nobody") == 1, said)
check("and nothing waits for it", "held up" not in said, said)

t = Try("slow", "slow")
t.add("news", "")
t.do("until on", "wait 600")
t.until(lambda: t.file("runs"))
time.sleep(0.4)
t.add("news", "".join(f"msg\tsay\t3\tclaude\ts-1\t0\t\tline {k} {'x' * 900}\n" for k in range(200)))
said = t.do("wait 2500").end()
check("a long answer in pieces is whole, and holds nothing up", said.count("msg say") == 200 and "held up" not in said, said[-300:])

old = f"{top}/old/bin/lopan-agent"
program(old, "#!/bin/sh\necho usage >&2\nexit 2\n")
check("one of before 0.11 is told apart", "state older" in Try("older", agent=old).do("until older").end())
check("a newer one, too", "state newer" in Try("newer", "newer").do("until newer").end())
check("none there", "state none" in Try("none", agent="/nowhere/lopan-agent").do("until none").end())
check("a shell that greets is no answer", "state gone" in Try("greets", "greets").do("until gone").end())
check("`no` in the settings: none is started", "state off" in Try("off", agent="no").do("wait 300").end())

far = f"{top}/beside/far"
program(far + "/lopan", "#!/bin/sh\nexit 1\n")
t = Try("beside", agent="", lopan=far + "/lopan")
check("the lopan-agent beside remote.NAME.lopan is taken", "on lopan-agent" in t.do("until on").end())
path = f"PATH={top}/path/far:{os.environ['PATH']}"
t = Try("path", agent="", lopan="/nowhere/lopan", via=f"env '{path}'")
check("and if there is none, the one on the PATH there", "on lopan-agent" in t.do("until on").end())
t = Try("source", agent="", lopan="/usr/bin/heappopotamus", via=f"env 'PATH={top}/source/far:{os.environ['PATH']}'")
check("where another source stands in the settings, the PATH", "on lopan-agent" in t.do("until on").end())

subprocess.run(["rm", "-rf", top])
sys.exit(failed != 0)
