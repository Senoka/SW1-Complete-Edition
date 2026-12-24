#!/usr/bin/env python3
"""The programs of the console's two vector processors, taken from your disc.

  python vector_programs.py read <extracted folder> <list> <game folder>    writes <game folder>/vu1 and vu0, what setup.py compiles
  python vector_programs.py list <extracted folder> <list> <game folder>    the other way: describes the programs in the game folder

The game puts these programs together while it runs, so the translator cannot find them in it; the runner notes each one it meets, and
one that was not compiled beforehand is slow at first. The list holds, for every program met while testing, which bytes of which file of
the disc belong where in the processor's memory. It holds nothing of the programs themselves."""
import glob
import os
import sys

SIZE = {'vu1': 16384, 'vu0': 4096}


def files_of(folder):
    names = sorted(n for n in os.listdir(folder) if n.upper().endswith('.BIN') or n.upper().startswith('SLUS_'))
    return {n: open(os.path.join(folder, n), 'rb').read() for n in names}


def read(folder, path, game):
    files, unit, written, there = files_of(folder), None, 0, 0
    stamp = 1700000000  # the translator goes by the age of the files: the order of the list, the same on every PC
    for line in open(path, encoding='ascii'):
        part = line.split('#', 1)[0].split()
        if not part:
            continue
        if part[0] in SIZE:
            unit = part[0]
            os.makedirs(os.path.join(game, unit), exist_ok=True)
            continue
        memory = bytearray(SIZE[unit])
        for piece in part[1:]:
            name, source, to, count = piece.split(':')
            source, to, count = int(source, 16), int(to, 16), int(count, 16)
            data = files[name][source:source + count]
            if len(data) != count:
                sys.exit('%s is shorter than expected' % name)
            memory[to:to + count] = data
        out = os.path.join(game, unit, part[0] + '.bin')
        stamp += 1
        if os.path.exists(out) and open(out, 'rb').read() == memory:
            there += 1
        else:
            open(out, 'wb').write(memory)
            written += 1
        os.utime(out, (stamp, stamp))
    print('vector programs: %d written, %d there already' % (written, there))


def describe(folder, path, game):
    files = files_of(folder)
    index = {}
    for name, data in files.items():
        for i in range(0, len(data) - 15, 8):
            key = data[i:i + 16]
            if key.strip(b'\0'):
                index.setdefault(key, []).append((name, i))
    out = ['# The programs of the vector processors: see vector_programs.py. <file of the disc>:<place in it>:<place in the memory>:<bytes>, hexadecimal.']
    for unit in SIZE:
        out.append(unit)
        for program in sorted(glob.glob(os.path.join(game, unit, '*.bin')), key=lambda p: (os.path.getmtime(p), p)):
            memory, at, pieces = open(program, 'rb').read(), 0, []
            while at < len(memory):
                if not memory[at:at + 8].strip(b'\0'):
                    at += 8
                    continue
                best = (0, '', 0)
                for name, i in index.get(memory[at:at + 16], []):
                    count = 16
                    data = files[name]
                    while at + count < len(memory) and data[i + count:i + count + 8] == memory[at + count:at + count + 8]:
                        count += 8
                    if count > best[0]:
                        best = (count, name, i)
                if not best[0]:
                    sys.exit('%s: the bytes at %X are not on the disc' % (program, at))
                pieces.append('%s:%X:%X:%X' % (best[1], best[2], at, best[0]))
                at += best[0]
            out.append(' '.join([os.path.splitext(os.path.basename(program))[0]] + pieces))
    open(path, 'w', encoding='ascii', newline='\n').write('\n'.join(out) + '\n')
    print('%s: %d programs' % (os.path.basename(path), len(out) - 1 - len(SIZE)))


if __name__ == '__main__':
    if len(sys.argv) != 5 or sys.argv[1] not in ('read', 'list'):
        sys.exit(__doc__)
    (read if sys.argv[1] == 'read' else describe)(*sys.argv[2:])
