"""Looks at files before they are shared: nothing private in them, and no piece of the games.

A folder says what to look for: private.txt, one word a line (names, addresses, folders of the PC), and games.txt, one folder a line with files
taken from the games' discs (their programs). Neither may be shared, so neither is in the repository."""
import os
import re
import struct

BINARY = {'.ico', '.png', '.jpg'}  # the pictures program/art/paint.py draws, and screenshots of the program


def tables():
    """Two tables of numbers that are in most programs, the games' and ours alike: CRC-32 and the powers of ten."""
    crc = []
    for n in range(256):
        for _ in range(8):
            n = n >> 1 ^ (0xEDB88320 if n & 1 else 0)
        crc.append(n)
    return struct.pack('<256I', *crc) + b'|' + struct.pack('<23d', *(float('1e%d' % n) for n in range(23)))


class Known:
    def __init__(self, folder):
        lines = lambda name: [w.strip() for w in open(os.path.join(folder, name), encoding='utf-8') if w.strip()]
        self.private, self.tables = lines('private.txt'), tables()
        self.chunks, self.words, self.texts = set(), set(), set()
        for there in lines('games.txt'):
            for name in sorted(os.listdir(there)):
                path = os.path.join(there, name)
                if not os.path.isfile(path):
                    continue
                data = open(path, 'rb').read()
                self.chunks.update(data[i:i + 16] for i in range(0, len(data) - 15, 16) if len(set(data[i:i + 16])) > 6)
                w = struct.unpack('<%dI' % (len(data) // 4), data[:len(data) // 4 * 4])
                self.words.update(w[i:i + 8] for i in range(0, len(w) - 7) if len(set(w[i:i + 8])) > 4)
                self.texts.update(t.decode('ascii') for t in re.findall(rb'[ -~]{24,}', data) if re.search(rb'[a-z]{3}.*[a-z]{3}', t))
        if not self.chunks or not self.private:
            raise SystemExit('nothing to compare with in ' + folder)

    def problems(self, name, data, compiled=False):
        """What must not be shared: a private word; 64 bytes in a row, 8 instructions written as numbers, or a longer text of a game."""
        low = data.lower()
        for word in self.private:
            for form in (word.encode(), word.encode('utf-16-le')):
                at = low.find(form.lower())
                if at >= 0:
                    yield 'private: %r' % data[max(0, at - 30):at + 50]
        kind = os.path.splitext(name)[1].lower()
        if not compiled and b'\0' in data and kind not in BINARY:
            yield 'not a text file'
        for at in range(16):
            together = 0
            for i in range(at, len(data) - 15, 16):
                together = together + 1 if data[i:i + 16] in self.chunks else 0
                if together >= 4 and data[i - 48:i + 16] not in self.tables:
                    yield '64 bytes of a game at %X: %s' % (i - 48, data[i - 48:i + 16].hex())
                    break
        if kind in BINARY:
            return
        if compiled:
            mine = {t.decode('ascii') for t in re.findall(rb'[ -~]{24,}', data)}
            for text in sorted(mine & self.texts)[:3]:
                yield 'text of a game: ' + text[:70]
            return
        text = data.decode('utf-8', 'replace')
        numbers = [int(n, 16) for n in re.findall(r'\b(?:0x)?([0-9A-Fa-f]{8})\b', text)]
        for i in range(len(numbers) - 7):
            if tuple(numbers[i:i + 8]) in self.words:
                yield 'eight instructions of a game, from %08X' % numbers[i]
                break
        for i in range(0, len(numbers) - 15, 2):  # a patch file: address, value, address, value
            if tuple(numbers[i + 1:i + 16:2]) in self.words:
                yield 'eight instructions of a game in a patch, at %08X' % numbers[i]
                break
        for line in self.texts:
            if line in text:
                yield 'text of a game: ' + line[:70]
                break
