#!/usr/bin/env python3
"""Dresses the window and the game's icon in the games' own pictures and letters. They are read from the player's discs into <data>/art; none are in the download.

  python art.py <data>      what <data>/discs.txt names is looked into; a disc that was read already is left alone

Written there: PNG pictures, letters.txt (where each letter stands on its sheet), icon.ico, and <key>.txt for each disc that is done."""
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import discs  # noqa: E402

FORM = '3'  # another number here, and everything is read anew
# disc: its archive, where the program keeps the list of its files (first sector, sectors), and how many there are
ARCHIVES = {'SW1': ('LINKDATA.BNS', 0x325EB0, 1978), 'XL': ('LDAT_NA.BNS', 0x338EF0, 2634)}
# name: the file of the archive, where in it the picture begins, and the part that is wanted (left, top, right, bottom)
PICTURES = {
    'SW1': {'logo-sw1': (13, 0xA0, None)},
    'XL': {'logo-xl': (16, 0xB0, None), 'dusk': (16, 0x5DF70, None), 'scene': (35, 0x1430, None), 'officer': (7, 0xE0, None),
           'ink': (16, 0x1372D0, None), 'glow': (11, 0x20, None), 'panel': (28, 0x5F8A0, None), 'slot': (36, 0x69ED0, (0, 0, 16, 24)), 'lit': (36, 0x6B330, None),
           'on': (36, 0x5BB90, None), 'off': (36, 0x5C390, None), 'on-dim': (36, 0x64ED0, None), 'off-dim': (36, 0x656D0, None), 'sword': (4, 0, (977, 97, 998, 118)),
           'text': (0, 0, None), 'serif': (31, 0x1030, None), 'face': (19, 0x1D0, (6, 22, 63, 79))},
}
TEXT = [' !"#$%&\'()*+,-./', '0123456789:;<=>?', '@ABCDEFGHIJKLMNO', 'PQRSTUVWXYZ[\0]^_', '\0abcdefghijklmno', 'pqrstuvwxyz{|}~\0',
        'ÄÖÜäöüßÇÉçàâèéêë', 'îïôûùœ°ÀÂŒÈÊËÎÏÔ', 'ÙÛÌìÒòÑñÁáÍíÓóÚú', '¿¡']
SERIF = ['ABCDEFGHIJKLM', 'NOPQRSTUVWXYZ', 'abcdefghijklm', 'nopqrstuvwxyz', '0123456789+-=', "!?&/()<>,.'\0_"]


class Picture:
    """Four bytes a dot: red, green, blue, alpha (0 to 255)."""

    def __init__(self, width, height, dots):
        self.width, self.height, self.dots = width, height, dots

    def cut(self, left, top, right, bottom):
        rows = (self.dots[4 * (y * self.width + left):4 * (y * self.width + right)] for y in range(top, bottom))
        return Picture(right - left, bottom - top, b''.join(rows))

    def sized(self, width, height):
        """Smaller or larger, each dot the mean of what it covers (or in between its neighbours)."""
        out = bytearray()
        for y in range(height):
            for x in range(width):
                sums, whole = [0.0] * 4, 0.0
                for v, down in spread(y, height, self.height):
                    for u, across in spread(x, width, self.width):
                        at = 4 * (v * self.width + u)
                        for c in range(4):
                            sums[c] += self.dots[at + c] * down * across
                        whole += down * across
                out += bytes(min(255, int(s / whole + 0.5)) for s in sums)
        return Picture(width, height, bytes(out))

    def png(self):
        def part(kind, data):
            return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
        rows = b''.join(b'\0' + self.dots[4 * self.width * y:4 * self.width * (y + 1)] for y in range(self.height))
        return b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', self.width, self.height, 8, 6, 0, 0, 0)) + part(b'IDAT', zlib.compress(rows, 6)) + part(b'IEND', b'')


def spread(at, to, of):
    """Which dots of a row of `of` make up dot `at` of `to`, and how much of each."""
    step = of / to
    middle, reach = (at + 0.5) * step - 0.5, max(1.0, step)
    found = [(i, 1 - abs(i - middle) / reach) for i in range(max(0, int(middle - reach)), min(of, int(middle + reach) + 2)) if abs(i - middle) < reach]
    return found or [(min(of - 1, max(0, round(middle))), 1.0)]


def decode(data, at):
    """The picture (TIM2) at `at`: with a table of colours, as all of these are."""
    if data[at:at + 4] != b'TIM2':
        raise ValueError('no picture')
    at += 128 if data[at + 5] == 1 else 16
    _, table, size, head, _, _, _, kind, form, width, height = struct.unpack_from('<IIIHHBBBBHH', data, at)
    if form not in (4, 5) or kind & 63 != 3 or not (0 < width <= 1024 and 0 < height <= 1024):
        raise ValueError('another kind of picture')
    dots = data[at + head:at + head + (width * height >> (form == 4))]
    colours = data[at + head + size:at + head + size + table]
    if form == 4:
        both = bytearray(2 * len(dots))
        both[0::2], both[1::2] = dots.translate(bytes(i & 15 for i in range(256))), dots.translate(bytes(i >> 4 for i in range(256)))
        dots = bytes(both)
    order = [(i & ~0x18) | (i & 8) << 1 | (i & 16) >> 1 for i in range(256)] if form == 5 and not kind & 128 else range(256)
    out = bytearray(4 * width * height)
    for c in range(4):
        one = [colours[4 * i + c] if 4 * i + c < len(colours) else 0 for i in order]
        out[c::4] = dots.translate(bytes(min(255, v * 2) for v in one) if c == 3 else bytes(one))  # 128 is all of it on the PlayStation 2
    return Picture(width, height, bytes(out))


def letters(picture, rows, wide, high, inner):
    """Where each letter stands: (letter, left, top, width, height), as narrow as its light dots are."""
    for r, row in enumerate(rows):
        for c, letter in enumerate(row):
            if letter in ' \0':
                continue
            def light(x, y):
                at = 4 * (y * picture.width + x)
                return picture.dots[at + 3] > 40 and picture.dots[at] > 90
            across, down = range(c * wide, min(picture.width, c * wide + inner)), range(r * high, min(picture.height, r * high + high))
            lit = [x for x in across if any(light(x, y) for y in down)]
            groups = []  # a dot of the neighbour can reach into the letter's place
            for x in lit:
                if groups and x - groups[-1][-1] < 4:
                    groups[-1].append(x)
                else:
                    groups.append([x])
            lit = max(groups, key=len) if groups else []
            if lit:
                yield letter, lit[0], r * high, lit[-1] - lit[0] + 1, high


def without_frames(picture):
    """The letters for writing a name stand in blue frames: only the letters stay."""
    dots = bytearray(picture.dots)
    for at in range(0, len(dots), 4):
        if dots[at + 2] > dots[at] + 30:
            dots[at:at + 4] = b'\0\0\0\0'
    return Picture(picture.width, picture.height, bytes(dots))


def icon(picture):
    """An .ico with the sizes Windows asks for."""
    images = []
    for size in (16, 24, 32, 48, 64, 256):
        p = picture.sized(size, size)
        if size == 256:
            images.append((size, p.png()))
            continue
        rows = []
        for y in reversed(range(size)):
            row = bytearray(p.dots[4 * size * y:4 * size * (y + 1)])
            row[0::4], row[2::4] = row[2::4], row[0::4]
            rows.append(bytes(row))
        images.append((size, struct.pack('<IiiHHIIiiII', 40, size, 2 * size, 1, 32, 0, 0, 0, 0, 0, 0) + b''.join(rows) + b'\0' * ((size + 31) // 32 * 4 * size)))
    at, head, body = 6 + 16 * len(images), struct.pack('<HHH', 0, 1, len(images)), b''
    for size, data in images:
        head += struct.pack('<BBBBHHII', size & 255, size & 255, 0, 0, 1, 32, len(data), at + len(body))
        body += data
    return head + body


def put(folder, name, data):
    with open(os.path.join(folder, name + '.new'), 'wb') as out:
        out.write(data)
    os.replace(os.path.join(folder, name + '.new'), os.path.join(folder, name))


def read_disc(folder, key, path):
    image = discs.disc.Image(path, discs.Unpacked(path) if discs.is_chd(path) else None)
    name, program = discs.boot_program(image)
    archive, table, count = ARCHIVES[key]
    if name != next(g[2] for g in discs.GAMES if g[0] == key):
        raise ValueError('another disc')
    start = None
    for i in range(struct.unpack_from('<H', program, 44)[0]):
        kind, offset, address, _, size = struct.unpack_from('<5I', program, struct.unpack_from('<I', program, 28)[0] + 32 * i)
        if kind == 1 and address <= table < address + size:
            start = offset + table - address
    listed, first = struct.unpack_from('<%dI' % (2 * count), program, start), image.find(archive)[2]
    files = {}
    for title, (number, at, part) in PICTURES[key].items():
        if number not in files:
            files[number] = image.read(first + listed[2 * number], listed[2 * number + 1])
        picture = decode(files[number], at)
        if part:
            picture = picture.cut(*part)
        if title == 'face':
            put(folder, 'icon.ico', icon(picture))
            picture = picture.sized(64, 64)
        if title == 'serif':
            picture = without_frames(picture)
        put(folder, title + '.png', picture.png())
        files[title] = picture
    if key == 'XL':
        lines = ['%s %d %d %d %d %d' % (sheet, ord(one[0]), *one[1:]) for sheet, rows, wide, high, inner in (('text', TEXT, 16, 20, 16), ('serif', SERIF, 28, 28, 26))
                 for one in letters(files[sheet], rows, wide, high, inner)]
        put(folder, 'letters.txt', '\n'.join(lines).encode('ascii') + b'\n')
    put(folder, key + '.txt', FORM.encode())


def main(data):
    """Answers with what went wrong, or nothing. The window has a plain look for a disc that could not be read."""
    folder, wrong = os.path.join(data, 'art'), []
    for key, path in discs.known(data).items():
        done = os.path.join(folder, key + '.txt')
        if key not in ARCHIVES or not os.path.exists(path) or (os.path.exists(done) and open(done).read() == FORM):
            continue
        try:
            os.makedirs(folder, exist_ok=True)
            read_disc(folder, key, path)
        except (Exception, SystemExit) as problem:
            wrong.append('the pictures of %s could not be read (%s)' % (discs.title_of(key), problem))
    return '; '.join(wrong)


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    sys.exit(main(sys.argv[1]) or 0)
