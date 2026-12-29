#!/usr/bin/env python3
"""agent-inside.py AGENT FOLDER: what `inside` answers: the largest first, short, and what is missing. Makes a project in FOLDER (which must
not be there). Prints what is wrong."""
import json, os, re, subprocess, sys

agent, project = sys.argv[1:3]
wrong = []


def write(path, text):
    path = os.path.join(project, path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "w").write(text)


def inside(**arguments):
    ask = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": "inside", "arguments": arguments}}
    said = subprocess.run([agent, "mcp", project], input=json.dumps(ask) + "\n", capture_output=True, text=True).stdout
    return json.loads(said)["result"]["content"][0]["text"].splitlines()


def expect(what, is_so, want):
    if is_so != want:
        wrong.append(f"{what}: {is_so!r}, not {want!r}")


for i in range(1, 101):  # f001 has 1 line, f100 has 100
    write(f"many/f{i:03}.txt", "x\n" * i)
for i in range(60):
    write(f"long/{'n' * 150}{i:02}.txt", "x\n")
write("c/low.c", "int low(void) { return 1; }\n")
write("c/top.c", '#include "low.c"\nint top(void) { return low(); }\n')
write(".lopan/layers", 'mine tint "The project\'s own." touch ran\n')

all_of_it = inside()
expect("the directory with the most lines first", all_of_it[1].split()[:2], ["dir", "many"])
rows = inside(place="many")
expect("how much is inside", rows[0], "dir many: 100 inside, 5050 lines; most lines first")
expect("40 rows, the largest first", [re.search(r"f\d+", r).group() for r in rows[1:-1]], [f"f{i:03}" for i in range(100, 60, -1)])
expect("what is missing", rows[-1], "and 60 more, together 1830 of the 5050 lines; go on with from=41")
seen, start = [], 1
while start:
    rows = inside(place="many", **{"from": start})
    seen += [r for r in rows if r.startswith("  ")]
    more = re.search(r"from=(\d+)$", rows[-1])
    start = int(more.group(1)) if more else 0
expect("going on, each is told once", (len(seen), len(set(seen))), (100, 100))
expect("past the end", inside(place="many", **{"from": 101})[1:], ["There is no number 101: the last is 100."])
expect("a place given as `path`", inside(path="many")[0], "dir many: 100 inside, 5050 lines; most lines first")
rows = inside(place="long")
expect("4 KB at most", len("\n".join(rows)) <= 4096 and 5 < len(rows) < 40, True)
expect("... and what is missing, then too", rows[-1].startswith(f"and {60 - (len(rows) - 2)} more"), True)
rows = inside(place="c", by="level")
expect("by a layer, the highest first", [r.split()[1] for r in rows[1:]], ["top.c", "low.c"])
rows = inside(by="level")
expect("a directory has the highest in it, and says where", "level 100 (in it: c/top.c)" in rows[1], True)
expect("... one without has none, last", rows[-1].count("no level known"), 1)
expect("no such measure", inside(by="weight")[0].startswith("Nothing is measured by weight here. There is: lines, "), True)
expect("... and there are those of the history, one that was asked for among them", inside(by="churn")[0] != "" and all(f", {name}" in inside(by="weight")[0] for name in ("churn", "age", "owner", "level", "steps", "cycle")), True)
expect("a project's own command is not run for an agent", "only the user can ask" in inside(by="mine")[0] and not os.path.exists(project + "/ran"), True)
print("\n".join(wrong), end="")
sys.exit(1 if wrong else 0)
