#!/usr/bin/env python3
"""agent-changes.py AGENT FOLDER: what `inside` says of what changed since the agent last asked. Makes a project in FOLDER (which must not be
there). Prints what is wrong."""
import json, os, re, subprocess, sys, time

agent, project = sys.argv[1:3]
wrong = []


def write(path, text):
    path = os.path.join(project, path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "w").write(text)


def ask(tool="inside", **arguments):
    told = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": tool, "arguments": arguments}}
    server.stdin.write(json.dumps(told) + "\n")
    server.stdin.flush()
    return json.loads(server.stdout.readline())["result"]["content"][0]["text"].splitlines()


def changes(**arguments):
    """the first line without the time, and of each row the first four words that say what and where"""
    rows = ask(by="changes", **arguments)
    return [re.sub(r", \d+ \w+ ago", "", rows[0])] + [" ".join(r.split()) for r in rows[1:]]


def expect(what, is_so, want):
    if is_so != want:
        wrong.append(f"{what}: {is_so!r}, not {want!r}")


write("src/a.c", "int one(void) {\n    return 1;\n}\nint two(void) {\n    return 2;\n}\n")
write("src/b.c", "int three(void) { return 3; }\n")
write("doc/note.txt", "a\n")
write("doc/old.txt", "to go\n")
server = subprocess.Popen([agent, "mcp", project], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

expect("the first time nothing has changed", changes(), ["Since you first looked at this map: nothing changed."])
write("src/a.c", "int up;\n\n\n\nint one(void) {\n    return 1;\n}\nint two(void) {\n    return 22;\n}\nint four(void) { return 4; }\n")
expect("a function changed, one came, and one that only slid down isn't told", changes(), [
    "Since you last asked: 2 new, 1 different.",
    "new fn four id src/a.c#four lines 11-11",
    "different fn two id src/a.c#two lines 8-10",
    "new var up id src/a.c#up lines 1-1"])
expect("told once", changes(), ["Since you last asked: nothing changed."])

write("net/deep/x.c", "int x(void) { return 9; }\n")
write("net/y.c", "int y(void) { return 8; }\n")
os.rename(project + "/src/b.c", project + "/src/c.c")
os.remove(project + "/doc/old.txt")
expect("a new directory is one row, a moved file too, and what is gone is said", changes(), [
    "Since you last asked: 1 new, 1 gone, 1 moved.",
    "new dir net (2 inside)",
    "moved file c.c id src/c.c was src/b.c (1 inside)",
    "gone file old.txt id doc/old.txt"])

write("net/y.c", "int y(void) { return 80; }\n")
write("doc/note.txt", "b\n")
expect("asked for a place, only that", changes(place="net"), ["Since you last asked: 1 different in net.", "different fn y id net/y.c#y lines 1-1"])
expect("... and the rest is still to be told", changes()[1:], ["different file note.txt id doc/note.txt"])

write("new/deep/a.txt", "a\n")
expect("a new place in a new one, asked for by itself", changes(place="new/deep"), ["Since you last asked: 1 new in new/deep.", "new dir deep id new/deep (1 inside)"])
os.remove(project + "/new/deep/a.txt")
expect("... and what goes from it then", changes(), ["Since you last asked: 1 gone.", "gone dir deep id new/deep"])
write("new/deep/b.txt", "b\n")
changes(place="new/deep")
write("new/c.txt", "c\n")
expect("... what held it is still new to who asks for all", changes(), ["Since you last asked: 1 new.", "new dir new (2 inside)"])

for i in range(100):
    write(f"many/f{i:03}.txt", f"{i}\n")
changes()
for i in range(100):
    write(f"many/f{i:03}.txt", f"{i} again\n")
rows = changes()
expect("40 rows and how to go on", (len(rows), rows[0], rows[-1]), (42, "Since you last asked: 100 different.", "and 60 more; go on with from=41"))
write("many/f000.txt", "once more\n")
rows = changes(**{"from": 41})
expect("... in the same answer, whatever changed since", (rows[1].split()[4], rows[-1]), ("many/f040.txt", "and 20 more; go on with from=81"))
expect("... and what did is told next", changes()[1:], ["different file f000.txt id many/f000.txt"])
expect("from another place's answer it can't go on", "ask without from" in ask(by="changes", place="src", **{"from": 2})[0], True)
expect("a place that isn't there", ask(by="changes", place="nowhere")[0].startswith("No place nowhere"), True)
expect("any other question counts as a look the first time only", ask("find", query="two") != [], True)
server.stdin.close()
server.wait()
print("\n".join(wrong), end="")
sys.exit(1 if wrong else 0)
