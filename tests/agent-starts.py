#!/usr/bin/env python3
"""agent-starts.py LOPAN-AGENT: what `lopan-agent mcp` starts, and what is left of it. Agents start it in any folder only to hear whether
it answers, and may kill it. Prints `ok ...` or `FAIL ...`, a line each; exit code 1 if anything failed."""
import json, os, signal, subprocess, sys, tempfile, time

agent = os.path.abspath(sys.argv[1])
failed = 0


def check(name, good):
    global failed
    failed += not good
    print(("ok    " if good else "FAIL  ") + name)


def programs():
    """pid -> (its parent, its command), of those that run. (-ww: else a Mac's ps cuts a line at 79 characters, and a long path with it)"""
    out = {}
    for line in subprocess.run(["ps", "-A", "-ww", "-o", "pid=,ppid=,stat=,args="], capture_output=True, text=True).stdout.splitlines():
        pid, parent, stat, *args = line.split(None, 3)
        if stat[:1] != "Z":
            out[int(pid)] = (int(parent), args[0] if args else "")
    return out


def readers(of):
    return [p for p, (parent, args) in programs().items() if parent == of and "lopan-code" in args]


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
    check("it answers, and nothing is read for that", b"instructions" in answers[0] and b'"describe"' in answers[1] and not readers(p.pid))
    say(p, find)
    check("the first question has the project read", b"a.c" in p.stdout.readline() and len(readers(p.pid)) == 1)
    left = readers(p.pid)
    p.stdin.close()
    p.wait(10)
    check("told to end, it leaves none behind", left and until(lambda: not set(left) & set(programs())))

    # in the midst of a reading: its git gives no answer
    with open(bin_ + "/git", "w") as f:
        f.write(f"#!/bin/sh\necho $$ >> '{top}/asked'\nexec sleep 30\n")
    os.chmod(bin_ + "/git", 0o755)
    p = start(dict(env, PATH=bin_ + ":" + env["PATH"]))
    say(p, *HELLO, find)
    until(lambda: os.path.exists(top + "/asked"))
    left = readers(p.pid)
    p.send_signal(signal.SIGKILL)
    p.wait()
    check("killed in the midst of a reading, it leaves none behind", left and until(lambda: not set(left) & set(programs()), 6))
    for pid in left + [int(x) for x in open(top + "/asked").read().split()]:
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
    ran = subprocess.run(["ps", "-A", "-ww", "-o", "ppid=,args="], capture_output=True, text=True).stdout
    reads = any(l.split()[0] == str(p.pid) and "lopan-code" in l for l in ran.splitlines() if l.split())
    p.kill()
    json.dump([os.getcwd(), os.listdir("."), reads], open({top + "/get"!r}, "w"))
    print("lopan:\\n  Scope: User config (available in all your projects)\\n  Type: stdio\\n  Command: {agent}\\n  Args: mcp\\n  Environment:\\n")
""")
    os.chmod(bin_ + "/claude", 0o755)
    os.makedirs(home + "/.claude")
    done = subprocess.run([agent, "setup", "claude"], cwd=code, env=dict(env, LOPAN_AGENT_CLAUDE=bin_ + "/claude"), stdout=subprocess.DEVNULL)
    where, inside, reads = json.load(open(top + "/get")) if os.path.exists(top + "/get") else ("", ["?"], True)
    check(f"setup has claude look from an empty folder ({where})", done.returncode == 0 and where.startswith(home) and not inside)
    check("and nothing is read for that", not reads)
sys.exit(failed != 0)
