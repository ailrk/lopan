#!/usr/bin/env python3
# imports.py MODULE.so...: what these side modules take from the module
# that opens them (the `env` functions, the GOT.func entries a pointer to a
# function needs, and the GOT.mem data, like stderr, they don't define
# themselves), one name a line. wasm/build.sh has the main
# module keep and export them: malloc, iswspace, ... that nothing of its own
# may use.
import sys

def leb(b, i):
    n = shift = 0
    while True:
        c = b[i]; i += 1
        n |= (c & 0x7f) << shift; shift += 7
        if not c & 0x80: return n, i

def name(b, i):
    n, i = leb(b, i)
    return b[i:i + n].decode(), i + n

asked = set()
for path in sys.argv[1:]:
    b = open(path, 'rb').read()
    i = 8                                   # magic, version
    mine, data = set(), set()
    while i < len(b):
        sec = b[i]; size, i = leb(b, i + 1); end = i + size
        if sec == 2:                        # imports
            count, i = leb(b, i)
            for _ in range(count):
                mod, i = name(b, i); field, i = name(b, i)
                kind = b[i]; i += 1
                if kind == 0: _, i = leb(b, i)                      # function: its type
                elif kind == 1: i += 1; flags, i = leb(b, i + 0); _, i = leb(b, i); i = i if not flags & 1 else leb(b, i)[1]
                elif kind == 2: flags, i = leb(b, i); _, i = leb(b, i); i = i if not flags & 1 else leb(b, i)[1]
                elif kind == 3: i += 2                              # global: type, mutability
                elif kind == 4: i += 1; _, i = leb(b, i)            # tag
                if (mod == 'env' and kind == 0) or mod == 'GOT.func': asked.add(field)
                if mod == 'GOT.mem': data.add(field)
        elif sec == 7:                      # exports: what it defines
            count, i = leb(b, i)
            for _ in range(count):
                field, i = name(b, i); i += 1; _, i = leb(b, i)
                mine.add(field)
        i = end
    asked |= data - mine
print('\n'.join(sorted(asked)))
