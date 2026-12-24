#!/usr/bin/env python3
"""Patch files without the game's own code in them. Some patches bring a routine of the game along, a little changed, in another place. In the files
that are shared, whatever is unchanged in such a copy is only named:  copy=<0 or 1>,EE,<where to>,<where from>,<how many words>.  With the game's
program, from the player's disc, unfold() makes the full patch file of it; fold() is the other way."""
import re
import struct

LEAST = 4  # words in a row, else they stay as they are
LINE = re.compile(r'patch=([01]),EE,([0-9A-Fa-f]{8}),word,([0-9A-Fa-f]{8})$')
COPY = re.compile(r'copy=([01]),EE,([0-9A-F]{8}),([0-9A-F]{8}),(\d+)$')


def words_of(elf):
    """{address: word} of the program's code and data."""
    phoff, = struct.unpack_from('<I', elf, 28)
    size, count = struct.unpack_from('<HH', elf, 42)
    out = {}
    for i in range(count):
        kind, offset, base, _, length = struct.unpack_from('<5I', elf, phoff + i * size)
        if kind == 1:
            out.update(zip(range(base, base + length // 4 * 4, 4), struct.unpack_from('<%dI' % (length // 4), elf, offset)))
    return out


def unfold(text, elf):
    words, out = words_of(elf), []
    for line in text.splitlines():
        found = COPY.match(line)
        if not found:
            out.append(line)
            continue
        to, source = int(found[2], 16), int(found[3], 16)
        out += ['patch=%s,EE,%08X,word,%08X' % (found[1], to + 4 * i, words[source + 4 * i]) for i in range(int(found[4]))]
    return '\n'.join(out) + '\n'


def fold(text, elf):
    words, lines, out, i = words_of(elf), text.splitlines(), [], 0
    index = {}
    for at in words:
        key = tuple(words.get(at + 4 * k) for k in range(LEAST))
        if None not in key and len(set(key)) > 1:
            index.setdefault(key, []).append(at)
    got = [LINE.match(line) for line in lines]
    while i < len(lines):
        run = i
        while run < len(lines) and got[run] and got[run][1] == got[i][1] and int(got[run][2], 16) == int(got[i][2], 16) + 4 * (run - i):
            run += 1
        values = [int(g[3], 16) for g in got[i:run]]
        best = (0, 0)
        for at in index.get(tuple(values[:LEAST]), ()) if len(values) >= LEAST else ():
            n = LEAST
            while n < len(values) and words.get(at + 4 * n) == values[n]:
                n += 1
            best = max(best, (n, at))
        if best[0]:
            out.append('copy=%s,EE,%s,%08X,%d' % (got[i][1], got[i][2].upper(), best[1], best[0]))
            i += best[0]
        else:
            out.append(lines[i])
            i += 1
    return '\n'.join(out) + '\n'
