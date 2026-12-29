#!/usr/bin/env python3
"""agent-calls.py AGENT FOLDER: who calls a thing over several levels, how one place leads to another, what nobody uses, and names as people
write them. Makes a project in FOLDER (which must not be there). Prints what is wrong."""
import json, os, re, subprocess, sys

agent, project = sys.argv[1:3]
wrong = []


def write(path, text):
    path = os.path.join(project, path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "w").write(text)


def ask(tool, **arguments):
    told = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": tool, "arguments": arguments}}
    said = subprocess.run([agent, "mcp", project], input=json.dumps(told) + "\n", capture_output=True, text=True).stdout
    return [" ".join(l.split()) for l in json.loads(said)["result"]["content"][0]["text"].splitlines()]


def rows(answer):
    return [l for l in answer if re.match(r"\d (?!more at )", l)]


def expect(what, is_so, want):
    if is_so != want:
        wrong.append(f"{what}: {is_so!r}, not {want!r}")


write("low.c", "int low(int x) {\n    return x;\n}\n")
write("mid.c", """int low(int x);
int mid(void) {
    return low(1) +
           low(2);
}
int other(void) { return low(3); }
""")
write("top.c", """int mid(void);
int top(void) { return mid(); }
typedef int (*Fn)(void);
static Fn const table[] = { top };
""")
# a queue: `ask` puts something there that `take` finds, and only `loop` leads to both
write("queue.c", """int low(int x);
void put(int x) {}
void press(void) { put(1); }
void take(void) { low(4); }
void loop(void) {
    press();
    take();
}
int main(void) { loop(); }
""")
# one name for each of two systems, and nothing says which is meant
write("os_a.c", "void os_stop(void) { }\n")
write("os_b.c", "void os_stop(void) { }\n")
write("ends.c", "void os_stop(void);\nvoid quit(void) { os_stop(); }\nvoid main_end(void) { quit(); }\n")
write("dead.c", "int alone(void) {\n    return 1;\n}\nstatic int dead_b(void);\nstatic int dead_a(void) { return dead_b(); }\nstatic int dead_b(void) { return dead_a(); }\n")
write("hs/Data/Bag.hs", "module Data.Bag where\nbag = 1\n")
write("hs/Uses.hs", "module Uses where\nimport Data.Bag\nuses = bag\n")
write("hs/Far.hs", "module Far where\nimport Uses\nfar = uses\n")

got = ask("callers", place="low")
expect("the callers of a plain name, the direct ones first, and whom the others call", rows(got), [
    "1 mid mid.c:3 x2", "1 other mid.c:6", "1 take queue.c:4", "2 loop queue.c:7 -> take", "2 top top.c:2 -> mid"])
expect("... and that there are more", got[-1], "2 more at level 3: depth=3")
expect("... only the direct ones", rows(ask("callers", place="low()", depth=1)), ["1 mid mid.c:3 x2", "1 other mid.c:6", "1 take queue.c:4"])
expect("... up to a table at a file's top", rows(ask("callers", place="low", depth=5))[-1], "3 table top.c:4 -> top")
expect("what it calls, the other way", rows(ask("callers", place="top", down=True)), ["1 mid top.c:2", "2 low mid.c:3 x2 from mid"])
expect("nobody calls it", ask("callers", place="alone")[0].startswith("Nothing here calls, uses or imports alone"), True)

got = ask("callers", place="os_stop")
expect("a name with two definitions: they are taken together", got[0].startswith("os_stop is defined 2 times, taken together: os_a.c:1, os_b.c:1"), True)
expect("... and no caller is a maybe, as either was asked for", rows(got), ["1 quit ends.c:2", "2 main_end ends.c:3 -> quit"])
expect("... of one alone it is", rows(ask("callers", place="os_a.c#os_stop", depth=1)), ["1 quit ends.c:2 (maybe: several definitions have that name)"])
expect("which files import a module, and through whom", rows(ask("callers", place="Data.Bag")), ["1 hs/Uses.hs:3", "2 hs/Far.hs:3 -> hs/Uses.hs"])
expect("a name nobody has", ask("callers", place="lowe")[0], "Nothing here is called lowe.")
expect("... with what is called alike", ask("callers", place="ide") [0], "Nothing here is called ide.")
expect("... or begins so", ask("callers", place="oth")[0], "Nothing here is called oth. There is: mid.c#other")

expect("a way", ask("path_between", **{"from": "top", "to": "low"}), [
    "top leads to low, the shortest way, 2 steps:", "top top.c:2 next at line 2", "mid mid.c:2-5 next at line 3", "low low.c:1-3"])
expect("... the other way round", ask("path_between", **{"from": "low", "to": "top"})[0],
       "low doesn't lead to top by calls. The other way round it does: top leads to low, the shortest way, 2 steps:")
got = ask("path_between", **{"from": "put", "to": "low"})
expect("none, but one place leads to both: over a queue", got[1:], [
    "The nearest place that leads to both is loop: one may put something there that the other takes. To put:",
    "loop queue.c:5-8 next at line 6", "press queue.c:3 next at line 3", "put queue.c:2",
    "To low:", "loop queue.c:5-8 next at line 7", "take queue.c:4 next at line 4", "low low.c:1-3"])
got = ask("path_between", **{"from": "alone", "to": "quit"})
expect("none at all: where what leads there begins", got[1:], ["What leads to quit begins here, called by nothing that is known by name:", "main_end ends.c:3 1 step away"])

got = ask("unused")
expect("what nobody uses, also what only calls each other; not main, not what a table has", [l for l in got if ".c:" in l], [
    "alone dead.c:1-3 3 lines", "main_end ends.c:3 1 line", "other mid.c:6 1 line", "dead_a dead.c:5 1 line (named only by others of these)",
    "dead_b dead.c:6 1 line (named only by others of these)", "quit ends.c:2 1 line (named only by others of these)",
    "os_stop os_a.c:1 1 line (named only by others of these)", "os_stop os_b.c:1 1 line (named only by others of these)"])
expect("... in one file", ask("unused", place="top.c"), ["Each of the 1 functions is called or named somewhere here."])

expect("describe takes a plain name", ask("describe", place="mid")[0], "fn mid")
expect("... and says that there are several", ask("describe", place="os_stop")[0], "os_stop is defined 2 times. This is the first; ask by id for another: os_b.c#os_stop")
expect("mentions, too", ask("mentions", place="mid")[-1], "top.c:2:24 call in top")
print("\n".join(wrong), end="")
sys.exit(1 if wrong else 0)
