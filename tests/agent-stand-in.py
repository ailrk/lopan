#!/usr/bin/env python3
"""agent-stand-in.py serve: speaks as `lopan-agent serve` does (docs/agents-wire.md), for tests of the window's side alone. Its folder is
$STAND_IN: what lies there is what it knows, so that one that is started again goes on where the last was.

  news       lines of news, to be told as they come: written there by the test
  written    what it was given by `write`, a line each; a number that stands there is not written again
  sessions   the session lines, told anew when they change
  how        how it misbehaves, a word each: greets, deaf (reads and never answers), dies-at-write (once: takes the message, and ends without
             an answer), newer, slow (a big answer in small pieces)
  runs       its process number, a line for each start"""
import os, select, sys, time

top = os.environ["STAND_IN"]


def text(name):
    try:
        return open(f"{top}/{name}").read()
    except OSError:
        return ""


how = text("how").split()
with open(top + "/runs", "a") as f:
    f.write(f"{os.getpid()}\n")
out, inn, have = sys.stdout.buffer, sys.stdin.fileno(), b""


def say(word, body=""):
    body = body.encode()
    out.write(b"%s\t%d\n" % (word.encode(), len(body)))
    if "slow" in how and len(body) > 1000:
        for k in range(0, len(body), len(body) // 20):
            out.write(body[k:k + len(body) // 20])
            out.flush()
            time.sleep(0.05)
    else:
        out.write(body)
    out.flush()


def question(ms=None):
    """the next one, or None if none came within ms"""
    global have
    until = None if ms is None else time.time() + ms / 1000
    while True:
        head, nl, rest = have.partition(b"\n")
        if nl:
            word, size = head.split(b"\t")
            if len(rest) >= int(size):
                have = rest[int(size):]
                return word.decode(), rest[:int(size)].decode().split("\t")
        left = None if until is None else max(0, until - time.time())
        if not select.select([inn], [], [], left)[0]:
            return None
        more = os.read(inn, 65536)
        if not more:
            sys.exit(0)
        have += more


if "greets" in how:
    print("Welcome to this machine", flush=True)
sessions_told, waits = None, []
ahead = None
while True:
    word, f = ahead or question()
    ahead = None
    if "deaf" in how and word != "hello":
        continue
    if word == "hello":
        say("ok", f"{2 if 'newer' in how else 1}\tlopan-agent 0.11.0\tthe-box\tabcdef123456")
    elif word == "open":
        sessions_told = None
        say("ok", f"{len(text('news'))}\t{'0123456789ab' if f[3] == 'new' else f[3]}")
    elif word == "news":
        at, until = int(f[0]), time.time() + int(f[1]) / 1000
        while True:
            news, lines = text("news"), ""
            if len(news) > at and news.endswith("\n"):
                lines = news[at:]
            now = text("sessions")
            if now != sessions_told:
                sessions_told, lines = now, lines + "sessions\t0\n" + now
            left = until - time.time()
            if lines or left <= 0:
                break
            ahead = question(min(left * 1000, 20))
            if ahead:
                break
        say("ok", f"{len(news) if lines else at}\n{lines}")
    elif word == "write":
        known = any(l.split("\t")[1:3] == f[1:3] for l in text("written").splitlines())
        if not known:
            with open(top + "/written", "a") as w:
                w.write("\t".join(f) + "\n")
        if "dies-at-write" in how:
            os.remove(top + "/how")
            os._exit(1)
        say("no" if f[0] == "ended" else "ok", "ended" if f[0] == "ended" else "")
    elif word == "here":
        say("ok", "not\truns\tcopilot\t/state\t/claude\tlopan-agent")
    elif word == "quit":
        sys.exit(0)
    else:
        say("ok")
