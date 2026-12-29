#!/usr/bin/env python3
"""edit-ends.py LOPAN FOLDER: a signal that ends lopan in the middle of an edit (a logout sends one to every program) leaves no half of it:
`lopan serve` and `lopan edit` finish what they have begun, and then end. Makes projects in FOLDER (which must not be there)."""
import os, shutil, signal, subprocess, sys, time

lopan, folder = sys.argv[1:3]
wrong, caught = [], 0
FILES = 600


def make():
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder + "/src")
    open(folder + "/src/a.c", "w").write("int shared(int x) {\n    return x;\n}\n")
    for i in range(FILES):
        open(f"{folder}/src/u{i}.c", "w").write(f"int user{i}(int x) {{\n    return shared(x) + {i};\n}}\n")


def renamed():
    names = os.listdir(folder + "/src")
    new = 0
    for n in names:
        try:
            new += "renamed(" in open(f"{folder}/src/{n}").read()
        except FileNotFoundError:  # (one that is just taking another's place)
            pass
    return new, len(names)


def ask(p, word, body):
    p.stdin.write(f"{word}\t{len(body)}\n".encode() + body.encode())
    p.stdin.flush()


def read(p):
    head = p.stdout.readline().decode().split("\t")
    return head[0], p.stdout.read(int(head[1])).decode()


for sig in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT):
    for wait in (0.005, 0.03, 0.06):
        make()
        p = subprocess.Popen([lopan, "serve"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        ask(p, "open", folder + "\t")
        read(p)
        ask(p, "edit", "rename\tsrc/a.c#shared\t\trenamed")
        until = time.time() + 5
        while wait and renamed()[0] == 0 and time.time() < until:
            pass  # (it has begun to write)
        begun = renamed()[0]
        p.send_signal(sig)
        said = read(p)
        since = time.time()
        end = p.wait(20)
        new, all_files = renamed()
        caught += 0 < begun < FILES + 1
        if (new, all_files) != (FILES + 1, FILES + 1) or not said[1].startswith("1") or end != -sig or time.time() - since > 5:
            wrong.append(f"serve, {sig.name}: {new} of {all_files} renamed (begun: {begun}), said {said[1][:20]!r}, ended {end}")
    make()
    p = subprocess.Popen([lopan, "edit", folder, "rename", "src/a.c#shared", "", "renamed"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    until = time.time() + 5
    while renamed()[0] == 0 and time.time() < until:
        pass
    p.send_signal(sig)
    out, err = p.communicate(timeout=20)
    new, all_files = renamed()
    if (new, all_files) != (FILES + 1, FILES + 1) or out.count("\n") < FILES or p.returncode != -sig:
        wrong.append(f"edit, {sig.name}: {new} of {all_files} renamed, {out.count(chr(10))} lines of undo, ended {p.returncode} {err[:80]}")
if not caught:
    wrong.append("no signal came in the middle of an edit: nothing was tried")
print("\n".join(wrong), end="")
sys.exit(1 if wrong else 0)
