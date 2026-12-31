#!/usr/bin/env python3
"""maps-apart.py APP SOURCE: what one does on a map changes no other map of the window, without a screen.

Two maps are open. On one of them every key there is and every button in sight is pressed, one after another. After each the other
map has to look as before, point for point, and to say the same of itself (`apart` in src/app_script.c). It is done with either
of the two, side by side, and with the other one in a tab behind. SOURCE is tests/test-source.c, built.

What may change another map is written down in MAY, with the reason: the window's own settings, and nothing else."""
import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile

APP, SOURCE = (os.path.abspath(p) for p in sys.argv[1:3])

# action: why it may change what stands on the other map
MAY = {
    "type t": "light and dark are the window's",
    "button 11 0": "the setting language",
    "button 11 1": "the setting theme",
    "button 11 5": "the setting lines",
    "button 11 6": "the setting left",
}
# ... and only where the right one of two is worked on: the log and the chat are the window's, are about that one, and stand on the left
TALK = {"type f": "its log comes", "type i": "the line to write in", "button 11 3": "the same as f"}


def may(how, scene, act):
    return act in MAY or (how == "right" and (scene == "log" or act in TALK))


KEYS = [f"type {c}" for c in "/ m r n u o g G l 0 + - ? \\ , h s p [ ] w j k a e x t T L c".split()] + ["key space"]
KEYS += [f"key {k}" for k in "escape enter backspace delete tab up down left right home end pageup pagedown f2 f5".split()]
KEYS += [f"key ctrl+{c}" for c in "c v z y p f o".split()]
KEYS += ["type f", "type i"]  # (last, as what they open stays)
# (not pressed: F, the whole screen; Ctrl+Q and Ctrl+W, which close; Ctrl+T and Ctrl+Tab, which are the window's)

# what is open on the map when the buttons are pressed
SCENES = {
    "map": "fit",
    "selected": "goto {node}",
    "editor": "goto {node}; type o; wait 1",
    "search": "goto {node}; type /; type {word}",
    "search in the editor": "goto {node}; type o; wait 1; type /; type {word}",
    "settings": "type ,",
    "grains": "type g",
    "pins": "goto {node}; type s; type p",
    "history": "goto {node}; goto {other}; type h",
    "trail": "goto {node}; step {next}",
    "menu": "goto {node}; type n",
    "help": "type ?",
    "log": "type f; type i",
    "ring": "goto {node}; button {ring} 0; wait 1",
}


def hot(name):
    """the number that `button` knows a kind of button by, from the list in src/view.c: one more in it changes those after it"""
    with open("src/view.c", encoding="utf-8") as f:
        kinds = re.findall(r"^    (Hot_\w+)(?: = 1)?,", f.read(), re.M)
    return kinds.index(f"Hot_{name}") + 1


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def maps(t):
    """a project of code, and a map that a program draws, with all that such a one can have"""
    write(f"{t}/shop/a.c", "int one(void) { return 1; }\nint two(void) { return one() + one(); }\n")
    write(f"{t}/shop/b/b.c", "int two(void);\nint three(void) {\n    int long_name = two();\n    return long_name * two();\n}\n")
    git = ["git", "-C", f"{t}/shop", "-c", "user.name=t", "-c", "user.email=t"]
    for args in (["init", "-q"], ["add", "."], ["commit", "-qm", "one"]):
        subprocess.run(git + args, check=True)
    write(f"{t}/shop/a.c", "int one(void) { return 11; }\nint two(void) { return one() + one(); }\n")
    lines = """n|.||dir||0|0|post
n|front|.|dir||0|0|front
n|front/desk|front|file||1|3|desk
n|front/till|front|file||1|1|till
n|back|.|dir||0|0|back
n|back/sort|back|file||1|2|sort
e|call|front/desk|front/till|1|name
e|call|front/till|back/sort|1|name
e|post|back/sort|front/desk|1|name
a|front/desk|tabs|text\\t2\\t\\tpanel find
a|front/desk|copy:name|the desk
t|front/desk|take a letter\\nask what it costs\\n|1\\t1\\t4\\t4\\tw1\\tthe word\\t\\te:w1\\n||1|text
t|front/desk|give it to the back\\n|||2|text
t|front/desk|about a word\\n|||1|text|panel|w1
stat|heap|used|10 MB|0.3|front/desk
stat|heap|free|3 MB|0.1
"""
    write(f"{t}/post.map", lines.replace("|", "\t"))


FACTS = {
    "code": {"node": "a.c#two", "other": "b/b.c#three", "next": "a.c#one", "word": "one"},
    "made": {"node": "front/desk", "other": "back/sort", "next": "front/till", "word": "letter"},
}


def run(t, script, setting="", more=None):
    env = {k: v for k, v in os.environ.items() if k not in ("LANG", "LC_MESSAGES", "CLAUDE_CODE_SESSION_ID", "CLAUDE_PID")}
    write(f"{t}/settings", setting)
    env.update(XDG_CACHE_HOME=f"{t}/cache", XDG_STATE_HOME=f"{t}/state", XDG_CONFIG_HOME=f"{t}/config", LOPAN_SETTINGS=f"{t}/settings",
               LC_ALL="C", LOPAN_EDITOR="true {file}", **(more or {}))
    r = subprocess.run([APP, f"{t}/shop", "--size", "1500x860", "--script", script], env=env, cwd=t, text=True, capture_output=True,
                       timeout=300, check=False)
    return r.stdout.splitlines(), r


def begin(t, on, how):
    """the two maps, `on` the one that is worked on"""
    both = f"tab --with={SOURCE}\t{t}/post.map; "
    its, other = (1, 2) if on == "code" else (2, 1)
    if how == "behind":
        return both + f"tab {its}; "
    if how == "left":
        return both + f"tab {its}; beside {other}; "
    return both + f"tab {other}; beside {its}; tab 2; "  # (they stand in the row as they do in the window)


def one_by_one(t, on, how, scene, actions):
    """each action in the scene, and what it changed; those that could not be done in one go are done alone"""
    ready = "key escape; key escape; key escape; page close; " + SCENES[scene].format(ring=hot("Ring"), **FACTS[on]) + "; "
    step = "{ready}apart keep; {act}; apart same @{act}@; {again}"
    script = begin(t, on, how)
    # (what turns the map into the ring turns it back, too: of two in a row one is done in the ring)
    for act in [a for a in actions for _ in range(2 if scene == "ring" else 1)]:
        script += step.format(ready=ready, act=act, again=f"{act}; " if act.startswith("button") or act == "type f" else "")
    said, r = run(t, script)
    if r.returncode < 0 or r.returncode > 1:
        print(f"FAIL  apart: the window ended ({r.returncode}): {r.stderr[-400:]}")
        return actions, {}
    changed, missed = {}, []
    for line in said:
        if line.startswith("@"):
            _, act, what = line.split("@", 2)
            changed.setdefault(act, what.strip(": "))
        elif line.startswith("missed "):
            act = "button " + line.split(" ", 1)[1]
            if f"pressed {act[7:]}" not in said and act not in missed:
                missed.append(act)
    return missed, changed


def one_scene(on, how, scene):
    """what the actions in it changed, how many were done, and which kinds of buttons there were"""
    with tempfile.TemporaryDirectory() as t:
        t = os.path.realpath(t)
        maps(t)
        said, _ = run(t, begin(t, on, how) + SCENES[scene].format(ring=hot("Ring"), **FACTS[on]) + "; buttons")
        buttons = [line for line in said if line.startswith("button ")]
        # (of many alike the first three; of the settings each)
        buttons = [b for b in buttons if int(b.split()[2]) < 3 or b.split()[1] == "11"]
        todo = (KEYS if scene in ("map", "selected", "editor", "ring") else []) + buttons
        found, done, missed = {}, 0, []
        while todo:
            missed, changed = one_by_one(t, on, how, scene, todo)
            done += len(todo) - len(missed)
            for act, what in changed.items():
                if not may(how, scene, act):
                    found[act] = what
            if len(missed) == len(todo):
                break
            todo = missed
        return on, how, scene, found, done, missed, {b.split()[1] for b in buttons}


def begins():
    """A new map begins as the last thing was set, on whichever map. One that is open keeps what the user set there; and what is set
    is the same after lopan was closed"""
    with tempfile.TemporaryDirectory() as t:
        t = os.path.realpath(t)
        maps(t)
        seen = "fit; wait 1; state; "
        said, _ = run(t, f"set minimap off; tab --with={SOURCE}\t{t}/post.map; {seen}set view 3d; set minimap small; {seen}"
                         f"tab 1; {seen}tab {t}/shop/b; {seen}")
        with open(f"{t}/settings", encoding="utf-8") as kept:
            later, _ = run(t, seen, kept.read())
        # f isn't kept so: it is for the map it was pressed on, and what a start begins with only the settings say
        said_f, _ = run(t, f"{seen}type f; {seen}tab {t}/shop/b; {seen}tab 1; {seen}")
        with open(f"{t}/settings", encoding="utf-8") as kept:
            wrote = [line for line in kept if line.startswith("follow")]
        follows, log = [], False
        for line in said_f:
            if line.startswith("feed_h "):  # (the log is there while it follows)
                log = True
            elif line.startswith("camera "):  # (each state has one, after its log)
                follows.append(log)
                log = False
        if follows != [False, True, False, True] or wrote:
            print(f"FAIL  apart: f is for its own map, not for a new one or the settings: {follows}, {wrote}")
            return 1
        looks = []
        for line in said + later:
            if line.startswith("tilt_asked "):
                looks.append(["flat" if line.split()[1] == "0" else "3d", "no minimap"])
            elif line.startswith("minimap "):
                looks[-1][1] = "minimap"
        got = [", ".join(look) for look in looks]
        want = ["flat, no minimap", "3d, minimap", "flat, no minimap", "3d, minimap", "3d, minimap"]
        if got == want:
            return 0
        print(f"FAIL  apart: how a new map begins, and that an open one stays so: {got}, not {want}")
        return 1


def handed_on():
    """What one map wants of another goes by way of the window, and arrives at that one alone: the answer to an agent that asks for
    a map behind, and a click in the log on a change of the map beside"""
    answer, entry = hot("ReaderAnswer"), hot("Log")  # (the first of the answers is No)
    bad = 0
    with tempfile.TemporaryDirectory() as t:
        t = os.path.realpath(t)
        maps(t)
        two = f"tab --with={SOURCE}\t{t}/post.map; "
        said, _ = run(t, f"{two}reader claude|own|its own|why; tab 1; reader claude|s1|name|why; tab 2; button {answer} 0; wait 2; "
                         f"wait 2; button {answer} 0; state; tab 1; state; tabs")
        got = [line for line in said if line.startswith(("reader ", "* ", "pressed", "missed"))]
        want = [f"pressed {answer} 0"] * 2 + ['reader no claude own "its own"', 'reader no claude s1 "name"', "* shop"]
        if got != want:
            print(f"FAIL  apart: a No reaches the map that was asked for, and no other: {got}, not {want}")
            bad += 1
        write(f"{t}/later.c", "int two(void);\nint three(void) {\n    int long_name = two();\n    return long_name + two();\n}\n")
        said, _ = run(t, f"{two}beside 1; type f; goto front; tab 2; type f; sh cp {t}/later.c {t}/shop/b/b.c; refresh; wait 1; "
                         f"goto a.c; tab 1; tabs; button {entry} 0; tabs; print; tab 1; print")
        got = [line for line in said if line.strip()]
        want = ["* post.map", "shop", f"pressed {entry} 0", "post.map", "* shop", "b/b.c#three", "front"]
        if got != want:
            print(f"FAIL  apart: a click in the log leads to the map that it is about: {got}, not {want}")
            bad += 1
    return bad


def no_holds():
    """What is clicked on a map for another one is done at once, also while its program is slow to answer: a No to an agent above all,
    the leave that stands beside the chat's line, and a click in the log"""
    answer, entry = hot("ReaderAnswer"), hot("Log")
    bad = 0
    busy = "goto front/desk; type o; turns 0.1; goto back/sort; type o; turns 0.1; "
    with tempfile.TemporaryDirectory() as t:
        t = os.path.realpath(t)
        maps(t)
        late = {"TEST_SOURCE_LATE": "1500"}
        two = f"tab --with={SOURCE}\t{t}/post.map; tab 1; reader claude|s1|name|why; tab 2; worker window; turns 1.5; "
        for name, before in (("", ""), ("with a full queue, ", "key f5; " * 80)):
            said, _ = run(t, f"{two}{busy}{before}button {answer} 0; tab 1; state; tab 2; turns 9; tab 1; state", more=late)
            got = [line for line in said if line.startswith(("reader ", "pressed", "missed"))]
            want = [f"pressed {answer} 0"] + ['reader no claude s1 "name"'] * 2
            if got != want:
                print(f"FAIL  apart: a No holds from the click on, {name}the map in front busy: {got}, not {want}")
                bad += 1
        said, _ = run(t, f"{two}{busy}button {answer} 1; button {answer} 0; tab 1; state", more=late)
        got = [line for line in said if line.startswith(("reader ", "pressed", "missed"))]
        want = [f"pressed {answer} 1", f"missed {answer} 0", 'reader yes claude s1 "name"']
        if got != want:
            print(f"FAIL  apart: an Allow is seen at once, the map in front busy: {got}, not {want}")
            bad += 1
        write(f"{t}/later.c", "int two(void);\nint three(void) {\n    int long_name = two();\n    return long_name + two();\n}\n")
        said, _ = run(t, f"tab --with={SOURCE}\t{t}/post.map; beside 1; type f; goto front; tab 2; type f; "
                         f"sh cp {t}/later.c {t}/shop/b/b.c; refresh; wait 1; goto a.c; tab 1; worker window; "
                         f"key f5; turns 0.1; key f5; turns 0.1; button {entry} 0; tabs", more=late)
        got = [line for line in said if line.strip()]
        want = [f"pressed {entry} 0", "post.map", "* shop"]
        if got != want:
            print(f"FAIL  apart: a click in the log leads to its map at once, the map in front busy: {got}, not {want}")
            bad += 1
    return bad


def main():
    bad, done, kinds, told = begins() + handed_on() + no_holds(), 0, set(), set()
    ways = [(on, how, scene) for on in FACTS for how in ("left", "right", "behind") for scene in SCENES]
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        for on, how, scene, found, count, missed, there in pool.map(lambda w: one_scene(*w), ways):
            done += count
            kinds |= there
            bad += len(found)
            for act, what in found.items():
                if (act, how) not in told:
                    print(f"FAIL  apart: worked on {on}, {how}, with {scene}: {act}: {what}")
                told.add((act, how))
            if missed:
                print(f"      apart: {on}, {how}, {scene}: gone before they were pressed: {', '.join(missed)}")
    print(f"{done} keys and buttons pressed, {len(kinds)} kinds of buttons: {bad} changed another map")
    return 1 if bad or done < 1000 else 0


if __name__ == "__main__":
    sys.exit(main())
