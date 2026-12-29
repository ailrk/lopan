#!/usr/bin/env python3
"""layers.py LOPAN-CODE DIR --layer NAME... | --layers: the index of the project in DIR with these layers, or with all it offers, asked of
`lopan-code serve` as a window asks it for a user (docs/remote.md). As `lopan scan --layer`: a layer that isn't there, or fails, is said on
stderr and ends it; among all it is only said."""
import subprocess, sys, time

code, folder, *rest = sys.argv[1:]
every = rest == ["--layers"]
if not every and (len(rest) % 2 or set(rest[::2]) != {"--layer"}):
    sys.exit(__doc__)
wanted = rest[1::2]
p = subprocess.Popen([code, "serve"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)


def field(b):
    return b.replace(b"\\", b"\\\\").replace(b"\t", b"\\t").replace(b"\n", b"\\n").replace(b"\r", b"\\r")


def ask(word, *fields):
    body = b"\t".join(field(f.encode(errors="surrogateescape")) for f in fields)
    p.stdin.write(b"%s\t%d\n%s" % (word.encode(), len(body), body))
    p.stdin.flush()
    head = p.stdout.readline().split(b"\t")
    if len(head) < 2:
        sys.exit("layers.py: lopan-code ended")
    said = p.stdout.read(int(head[1])).decode(errors="surrogateescape")
    if head[0] != b"ok" and word != "layer":
        sys.exit(f"layers.py: {word}: {said}")
    return head[0] == b"ok", said


def index():
    return ask("index-delta")[1].split("\n")[1:]  # (without the line on which version it is)


def on_root(lines, what):
    return [f[2][len(what) :] for f in (l.split("\t") for l in lines) if f[:2] == ["a", "."] and f[2].startswith(what)]


def refused(why):
    print(why, file=sys.stderr)
    if not every:
        sys.exit(1)


ask("open", folder, "")
ask("refresh")
if every:
    wanted = on_root(index(), "layer-ask:")
wait = []
for name in wanted:
    there, why = ask("layer", name, "1", "user")
    if there:
        wait.append(name)
    else:
        refused(why)
end = time.monotonic() + 30
while True:
    said = ask("refresh")[1]
    lines = index()
    for name in [n for n in wait if any(f"layer {n} failed" in l or ("failed" in l and l.endswith("\t" + n)) for l in said.split("\n"))]:
        wait.remove(name)
        refused(f"layer {name} failed")
    if set(wait) <= set(on_root(lines, "layer:")):
        break
    if time.monotonic() > end:
        sys.exit(f"layers.py: not there after 30 s: {', '.join(wait)}")
    time.sleep(0.05)
p.stdin.close()
sys.stdout.buffer.write("\n".join(lines).encode(errors="surrogateescape"))
