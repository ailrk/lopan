#!/usr/bin/env python3
"""maps-source.py: that a map in a window knows of no other one, by how the source is written (tests/maps-apart.py tries it out).

A View reaches another one in none of these ways: a function that takes two, or hands one out; a field that holds one, but for the one
that a drawing is of (`v`); a static that both write. And the window calls no function with something of two maps."""
import pathlib
import re
import sys

SRC = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "src")
VIEW = r"\bView(?: const)? \*(?: ?const )?"
# where a View comes from: made, or given back by what sorts, draws or looks something up for it
FROM = re.compile(r"PushStruct\(arena, View\)|\(View \*\)ctx|ctx|user|f->v")


def code(path):
    """without comments and texts, the lines kept"""
    def blank(m):
        return re.sub(r"[^\n]", " ", m.group(0))
    return re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"', blank, path.read_text(encoding="utf-8"), flags=re.S)


def found_in_views(text):
    for m in re.finditer(r"\w+\(([^(){};]*)\)\s*[;{]", text):
        if len(re.findall(VIEW, m.group(1))) > 1:
            yield m.start(), "a function that takes two maps"
    for m in re.finditer(rf"^(?:internal |static )*{VIEW}(\w+)\(", text, flags=re.M):
        if m.group(1) not in ("View_Make", "View_MakeIn"):
            yield m.start(), "a function that hands out a map"
    for m in re.finditer(rf"^\s+{VIEW}(\w+[^;=,(){{}}]*)(?:= ([^;]*))?;", text, flags=re.M):
        if m.group(2) is None and m.group(1).strip() != "v":
            yield m.start(1), "a field that holds a map"
        elif m.group(2) is not None and not FROM.fullmatch(m.group(2).strip()):
            yield m.start(1), "a map got from somewhere"
    for m in re.finditer(r"^\s*(?:internal )?static (?!.*\bconst\b)[^(\n]*[;=]", text, flags=re.M):
        yield m.start(), "a static that maps share"


def found_in_window(text):
    for m in re.finditer(r"[^;{}]*;", text):
        maps = set(re.findall(r"([\w.>\[\]-]+)->view\b", m.group(0)))
        # (one of two, whichever there is, is one)
        if len(maps) > 1 and "?" not in m.group(0):
            yield m.end() - 1, "something of two maps at once: " + ", ".join(sorted(maps))


def main():
    bad = looked = 0
    for path in sorted(SRC.iterdir()):
        views, window = re.fullmatch(r"view.*\.[ch]", path.name), re.fullmatch(r"app_.*\.c", path.name)
        if not views and not window:
            continue
        looked += 1
        text = code(path)
        for at, what in found_in_views(text) if views else found_in_window(text):
            print(f"FAIL  {path}:{text.count(chr(10), 0, at) + 1}: {what}")
            bad += 1
    print(f"maps-source: {looked} files, {bad} ways from one map to another")
    return 1 if bad or looked < 30 else 0


if __name__ == "__main__":
    sys.exit(main())
