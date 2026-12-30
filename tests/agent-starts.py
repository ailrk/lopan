#!/usr/bin/env python3
"""agent-starts.py LOPAN-AGENT: what `lopan-agent mcp` starts, and what is left of it. Agents start it in any folder only to hear whether
it answers, and may kill it. Prints `ok ...` or `FAIL ...`, a line each; exit code 1 if anything failed."""
import json, os, shutil, signal, subprocess, sys, tempfile, time

# (no `ps` is asked: a Mac's leaves columns empty that it may not know. Whoever reads the project writes its number down itself)
agent = os.path.abspath(sys.argv[1])
failed = 0


def check(name, good, saw=""):
    """saw: what a failure prints, so that one run elsewhere tells why"""
    global failed
    failed += not good
    print(f"ok    {name}" if good else f"FAIL  {name} (saw: {saw})")


def runs(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    try:  # (one that has ended and that nobody has asked about yet; only Linux says so here)
        return open(f"/proc/{pid}/stat").read().rpartition(")")[2].split()[0] != "Z"
    except OSError:
        return True


def numbers(path):
    return [int(x) for x in open(path).read().split()] if os.path.exists(path) else []


def until(what, seconds=10):
    end = time.time() + seconds
    while not what() and time.time() < end:
        time.sleep(0.05)
    return what()


HELLO = [
    {"id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "claude-code", "version": "1"}}},
    {"method": "notifications/initialized"},
    {"id": 2, "method": "tools/list"},
]


def say(p, *what):
    for w in what:
        p.stdin.write((json.dumps(dict(w, jsonrpc="2.0")) + "\n").encode())
    p.stdin.flush()


with tempfile.TemporaryDirectory() as top:
    top = os.path.realpath(top)
    home, code, bin_ = top + "/home", top + "/p", top + "/bin"
    for d in (home, code + "/.git", bin_):
        os.makedirs(d)
    # a lopan-agent with a lopan-code beside it that writes down its number, and then is the real one
    beside, real, began = top + "/beside", os.path.dirname(agent), top + "/began"
    os.makedirs(beside)
    shutil.copy2(agent, beside)
    os.symlink(real + "/lang", beside + "/lang")
    with open(beside + "/lopan-code", "w") as f:
        f.write(f"#!/bin/sh\necho $$ >> '{began}'\nexec '{real}/lopan-code' \"$@\"\n")
    os.chmod(beside + "/lopan-code", 0o755)
    agent = beside + "/" + os.path.basename(agent)
    with open(code + "/a.c", "w") as f:
        f.write("int alone(void) { return 1; }\n")
    env = {k: v for k, v in os.environ.items() if not k.startswith(("CLAUDE", "COPILOT", "LOPAN_FROM", "LOPAN_AGENT", "XDG"))}
    env.update(HOME=home, XDG_STATE_HOME=home + "/state", XDG_CACHE_HOME=home + "/cache", XDG_CONFIG_HOME=home + "/config")

    def start(env=env):
        return subprocess.Popen([agent, "mcp"], cwd=code, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env)

    find = {"id": 3, "method": "tools/call", "params": {"name": "find", "arguments": {"query": "alone"}}}
    p = start()
    say(p, *HELLO)
    answers = [p.stdout.readline(), p.stdout.readline()]
    time.sleep(1)
    check("it answers, and nothing is read for that", b"instructions" in answers[0] and b'"describe"' in answers[1] and not numbers(began),
          f"{answers}, readers {numbers(began)}")
    say(p, find)
    found, left = p.stdout.readline(), numbers(began)
    check("the first question has the project read", b"a.c" in found and len(left) == 1 and runs(left[0]), f"{found}, readers {left}")
    p.stdin.close()
    p.wait(10)
    check("told to end, it leaves none behind", left and until(lambda: not any(map(runs, left))),
          f"readers {left}, of them run {[x for x in left if runs(x)]}")

    # in the midst of a reading: its git gives no answer
    with open(bin_ + "/git", "w") as f:
        f.write(f"#!/bin/sh\necho $$ >> '{top}/asked'\nexec sleep 30\n")
    os.chmod(bin_ + "/git", 0o755)
    p = start(dict(env, PATH=bin_ + ":" + env["PATH"]))
    say(p, *HELLO, find)
    until(lambda: numbers(top + "/asked"))
    left = numbers(began)[len(left):]
    p.send_signal(signal.SIGKILL)
    p.wait()
    check("killed in the midst of a reading, it leaves none behind", left and until(lambda: not any(map(runs, left)), 6),
          f"readers {left}, of them run {[x for x in left if runs(x)]}, git {numbers(top + '/asked')}")
    for pid in left + numbers(top + "/asked"):
        try:
            os.kill(pid, signal.SIGKILL)
        except OSError:
            pass
    os.remove(bin_ + "/git")

    # setup, with a stand-in for claude that starts the server to see whether it answers, as Claude Code does
    with open(bin_ + "/claude", "w") as f:
        f.write(f"""#!{sys.executable} -I
import json, os, subprocess, sys, time
a = sys.argv[1:]
if a[:1] == ["--version"]: print("2.1.331 (Claude Code)")
if a[:2] == ["mcp", "get"]:
    p = subprocess.Popen([{agent!r}, "mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    p.stdin.write(b'{{"jsonrpc":"2.0","id":1,"method":"initialize","params":{{}}}}\\n'); p.stdin.flush(); p.stdout.readline(); time.sleep(.5)
    p.kill()
    json.dump([os.getcwd(), os.listdir(".")], open({top + "/get"!r}, "w"))
    print("lopan:\\n  Scope: User config (available in all your projects)\\n  Type: stdio\\n  Command: {agent}\\n  Args: mcp\\n  Environment:\\n")
""")
    os.chmod(bin_ + "/claude", 0o755)
    os.makedirs(home + "/.claude")
    before = numbers(began)
    done = subprocess.run([agent, "setup", "claude"], cwd=code, env=dict(env, LOPAN_AGENT_CLAUDE=bin_ + "/claude"), stdout=subprocess.DEVNULL)
    where, inside = json.load(open(top + "/get")) if os.path.exists(top + "/get") else ("", ["?"])
    check("setup has claude look from an empty folder", done.returncode == 0 and where.startswith(home) and not inside,
          f"exit {done.returncode}, from {where!r}, in it {inside}")
    check("and nothing is read for that", where and numbers(began) == before, f"readers {numbers(began)[len(before):]}")
sys.exit(failed != 0)
