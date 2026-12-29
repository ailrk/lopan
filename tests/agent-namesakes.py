#!/usr/bin/env python3
"""agent-namesakes.py AGENT FOLDER: what `mentions` and `describe` answer of a function that is defined several times, once for each
system, say. Makes a project in FOLDER (which must not be there). Prints what is wrong."""
import json, os, subprocess, sys

agent, project = sys.argv[1:3]
os.makedirs(project + "/far")
for path, text in {
    "posix.c": "int stop(int x) { return x; }\nint only(void) { return 1; }\nint lone(void) { return 0; }\nstatic int own(void) { return 2; }\n",
    "windows.c": "int stop(int x) { return x + 1; }\n",
    "far/wasm.c": "int stop(int x) { return x + 2; }\nint near(void) { return stop(1); }\nint by(void) { return near(); }\n",
    "far/other.c": "int near(void) { return 4; }\n",
    "use.c": "int one(void) { return stop(1) + only(); }\nint two(void) { return stop(2); }\n",
    "own.c": "static int own(void) { return 3; }\nint three(void) { return own(); }\n",
    "stop.py": "def stop():\n    pass\n\n\nstop()\n",
    "many/a.c": "int often(void) { return 1; }\n",
    "many/b.c": "int often(void) { return 2; }\n",
    "many/c.c": "int all(void) {\n    return 0\n" + "        + often()\n" * 130 + "        ;\n}\n",
}.items():
    os.makedirs(os.path.dirname(os.path.join(project, path)), exist_ok=True)
    open(os.path.join(project, path), "w").write(text)


def ask(tool, place):
    line = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": tool, "arguments": {"place": place}}}
    said = subprocess.run([agent, "mcp", project], input=json.dumps(line) + "\n", capture_output=True, text=True).stdout
    return json.loads(said)["result"]["content"][0]["text"].rstrip("\n").split("\n")


def expect(what, got, want):
    if got != want:
        print(f"{what}: {got!r}, not {want!r}")


unclear = "2 places write stop where it isn't clear which definition is meant, this or another:"
calls = ["use.c:1:24  in one", "use.c:2:24  in two"]
expect("called, and it isn't clear which", ask("mentions", "posix.c#stop"), [
    unclear, *calls, "stop is defined 2 times more:", "  far/wasm.c#stop  (1 mention matched to it)", "  windows.c#stop"])
expect("one with a mention of its own, too", ask("mentions", "far/wasm.c#stop"), [
    "far/wasm.c:2:25  call  in near", "", unclear.replace("places", "more places"), *calls,
    "stop is defined 2 times more:", "  posix.c#stop", "  windows.c#stop"])
expect("one definition, as before", ask("mentions", "posix.c#only"), ["use.c:1:34  call  in one"])
expect("nothing, where that is true", ask("mentions", "posix.c#lone"),
       ["Nothing mentions posix.c#lone (that the index could match by name)."])
expect("one that only its file sees is nobody else's", ask("mentions", "posix.c#own"),
       ["Nothing mentions posix.c#own (that the index could match by name)."])
expect("nothing of its own, but of others", ask("mentions", "far/other.c#near"),
       ["No mention of near was matched to this one.", "near is defined 1 time more:", "  far/wasm.c#near  (1 mention matched to it)"])
lines = ask("mentions", "many/a.c#often")
expect("of very many the first hundred, and how many", (len(lines), lines[0].split()[0], lines[101]), (104, "130", "... 130 in all"))
used = [l for l in ask("describe", "posix.c#stop") if l.startswith("used by") or "unclear" in l]
expect("describe doesn't say none", used, [
    "used by (not clear: its name, or that of something in it, is written where another definition may be meant; see mentions):"])
expect("nor of its file", [l[:20] for l in ask("describe", "windows.c") if l.startswith("used by")], ["used by (not clear: "])
