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
# a table in the file that defines what it holds, with a macro before it, so that lopan doesn't know its name; what is called from outside; what calls itself
write("own.c", """static int in_table(int x) { return x; }
internal struct {
    int (*fn)(int);
} own[] = { { in_table } };
__attribute__((constructor)) static void at_start(void) { }
__attribute__((destructor(101))) static void at_end(void) { }
int again(int x) {
    return x ? again(x - 1) + again(x - 2) : 0;
}
int uses_again(void) { return again(1); }
""")
write("rs/lib.rs", "#[test]\nfn holds() { }\nfn no_test() { }\n")
# press_key leads to send_it only by a function that is given on, or by calls the long way round
write("ways.c", """void send_it(void) { }
void given_on(void) { send_it(); }
void step_b(void) { send_it(); }
void step_a(void) { step_b(); }
void later(void (*fn)(void));
void press_key(void) { later(given_on); step_a(); }
void only_given(void) { later(given_on); }
""")
# something outside the directory of both leads to both in fewer steps than what is in it
write("app/put_it.c", "void put_it(void) { }\nvoid take_it(void) { }\n")
write("app/loop.c", "void put_it(void);\nvoid take_it(void);\nvoid in_a(void) { put_it(); }\nvoid in_b(void) { take_it(); }\nvoid app_loop(void) { in_a(); in_b(); }\n")
write("checks/check.c", "void put_it(void);\nvoid take_it(void);\nvoid check_all(void) { put_it(); take_it(); }\n")
# the library stands before the caller's own directory in the map's order
write("a_lib/lib.c", "void lib_fn(void) { }\n")
write("near/own.c", "void near_fn(void) { }\n")
write("near/main.c", "void lib_fn(void);\nvoid near_fn(void);\nvoid calls_all(void) { lib_fn(); near_fn(); }\n")
# one function defined twice in a file, for two systems, and one that nobody calls
write("two.c", """#if A
static void either(void) { }
static void neither(void) { }
#else
static void only_there(void) { }
static void either(void) { only_there(); }
static void neither(void) { }
#endif
void calls_either(void) { either(); }
""")
# whose draw is called isn't known: neither is unused, nor what they call
write("shown/a.py", """class Tab:
    def __init__(self):
        self.x = 1
    def draw(self):
        rows()
    def never(self):
        pass

class Page:
    def draw(self):
        pass

def rows():
    pass

class Serve(Library):
    def do_get(self):
        answer()

def answer():
    pass
""")
write("shown/b.py", "def show(it):\n    it.draw()\n\nshow(None)\n")
write("ends.sh", "over() { :; }\nleft() { :; }\ntrap over EXIT\necho left\n")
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

got = ask("callers", place="again")
expect("it calls itself: said, but not as a caller", [got[0]] + rows(got), ["again calls itself at own.c:8 x2", "1 uses_again own.c:10"])
expect("a table without a name, in the file that defines it", rows(ask("callers", place="in_table")), ["1 (at the file's top) own.c:4"])
expect("called from outside, and by nothing here", [l.split(" by its name")[0] for l in ask("callers", place="at_start")], [
    "at_start in own.c may be called from outside the code: by the language itself, a library or a test runner.",
    "Nothing else here calls, uses or imports at_start"])
expect("what it calls, what is near it first", rows(ask("callers", place="calls_all", down=True)), ["1 near_fn near/main.c:3", "1 lib_fn near/main.c:3"])
got = ask("callers", place="top, alone other,nobody", depth=1)
expect("several names at once, each answered", [l.split(":")[0].split(" by its")[0] for l in got if l and not re.match(r"\d", l)], [
    "Callers of top, each once, at its nearest level", "Nothing here calls, uses or imports alone",
    "Nothing here calls, uses or imports other", "Nothing here is called nobody."])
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
expect("calls alone go before a function that is only given on, though it is further", ask("path_between", **{"from": "press_key", "to": "send_it"})[0],
       "press_key leads to send_it, the shortest way, 3 steps:")
expect("... which does if there is nothing else", ask("path_between", **{"from": "only_given", "to": "send_it"})[0],
       "only_given leads to send_it, the shortest way, 2 steps:")
expect("what leads to both, first in the directory that holds both", ask("path_between", **{"from": "put_it", "to": "take_it"})[1].split(":")[0],
       "The nearest place that leads to both is app_loop")
got = ask("path_between", **{"from": "put", "to": "low"})
expect("none, but one place leads to both: over a queue", got[1:], [
    "The nearest place that leads to both is loop: one may put something there that the other takes. To put:",
    "loop queue.c:5-8 next at line 6", "press queue.c:3 next at line 3", "put queue.c:2",
    "To low:", "loop queue.c:5-8 next at line 7", "take queue.c:4 next at line 4", "low low.c:1-3"])
got = ask("path_between", **{"from": "alone", "to": "quit"})
expect("none at all: where what leads there begins", got[1:], ["What leads to quit begins here, called by nothing that is known by name:", "main_end ends.c:3 1 step away"])

got = ask("unused")
expect("what nobody uses, also what only calls each other; not main, not what a table has", [l for l in got if ".c:" in l and re.search(r" (dead|ends|mid|os_.)\.c:", l)], [
    "alone dead.c:1-3 3 lines", "main_end ends.c:3 1 line", "other mid.c:6 1 line", "dead_a dead.c:5 1 line (named only by others of these)",
    "dead_b dead.c:6 1 line (named only by others of these)", "quit ends.c:2 1 line (named only by others of these)",
    "os_stop os_a.c:1 1 line (named only by others of these)", "os_stop os_b.c:1 1 line (named only by others of these)"])
expect("... nor what a table without a name has, nor what is called from outside", [l for l in got if re.search(r"in_table|at_start|at_end|holds", l)], [])
expect("... but the function beside the test", [l for l in got if "no_test" in l], ["no_test rs/lib.rs:3 1 line"])
expect("... nor one of two definitions in a file, as either may be meant; both if neither is used", [l for l in got if re.search(r" two\.c:", l)], [
    "calls_either two.c:9 1 line", "neither two.c:3 1 line", "neither two.c:7 1 line", "either two.c:2 1 line (named only by others of these)",
    "either two.c:6 1 line (named only by others of these)", "only_there two.c:5 1 line (named only by others of these)"])
write("uses_two.c", "void calls_either(void);\nint main(void) { calls_either(); return 0; }\n")
expect("... used once somebody calls it", [l for l in ask("unused", place="two.c") if "two.c:" in l], ["neither two.c:3 1 line", "neither two.c:7 1 line"])
got = ask("unused", place="shown")
expect("whose method is called isn't known: they are counted, and what they call is used; nor what the language calls", [got[0].split(";")[0]] + got[1:3], [
    "Of 6 functions nothing here calls or names 1", "never shown/a.py:6-7 2 lines",
    "2 more are named only where it isn't known what is meant, as in x.draw(): they may be used, and aren't listed."])
expect("what a shell script calls at its end is used", [l for l in ask("unused", place="ends.sh") if "ends.sh:" in l], ["left ends.sh:2 1 line"])
expect("... in one file", ask("unused", place="top.c"), ["Each of the 1 functions is called or named somewhere here."])

write("many.c", "void often(void) { }\nvoid seldom(void) { }\n" + "".join(f"void m{i}(void) {{ often(); }}\n" for i in range(60)) + "void s1(void) { seldom(); }\n")
got = ask("callers", place="often seldom", depth=1)
expect("... and many callers of one leave room for the next", (len(rows(got)), rows(got)[-1:], [l for l in got if "alone" in l]),
       (11, ["1 s1 many.c:63"], ["and 50 more: ask for often alone, from=11"]))
rest = rows(ask("callers", place="often", depth=1, **{"from": 11}))
expect("... which go on", (len(rest), set(rest) & set(rows(got))), (40, set()))

expect("describe takes a plain name", ask("describe", place="mid")[0], "fn mid")
expect("... and says that there are several", ask("describe", place="os_stop")[0], "os_stop is defined 2 times. This is the first; ask by id for another: os_b.c#os_stop")
expect("mentions, too", ask("mentions", place="mid")[-1], "top.c:2:24 call in top")
print("\n".join(wrong), end="")
sys.exit(1 if wrong else 0)
