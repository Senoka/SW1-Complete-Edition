#!/usr/bin/env python3
"""Knows the two discs and takes out of them what the build needs. The disc images are only read.

  python discs.py look <image>...     one line each: SW1|, XL| or | and what the image is (the setup window asks this way)

A disc is known by its program, never by the name of the file. An image may be an .iso or a .chd; the game itself reads .iso files, so the
setup turns a .chd into one (plain). <data>/discs.txt holds one line for each disc: SW1=<path> and XL=<path>."""
import hashlib
import os
import re
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'engine', 'scripts'))
import chd  # noqa: E402  (the engine's readers of disc images)
import disc  # noqa: E402

# key, name, program, its SHA-1, size of the whole disc in bytes
GAMES = [
    ('SW1', 'Samurai Warriors', 'SLUS_208.78', 'afaa9aadd27a40375d0bee31dcdf7d75ee1b9b3f', 4352901120),
    ('XL', 'Samurai Warriors: Xtreme Legends', 'SLUS_210.80', 'a654ecb4d3028eefc901541d44de94fc61c14b9f', 4697882624),
]
REGIONS = {'SLUS': 'USA', 'SCUS': 'USA', 'SLES': 'European', 'SCES': 'European', 'SLPM': 'Japanese', 'SLPS': 'Japanese', 'SCPS': 'Japanese', 'SLKA': 'Korean',
           'SCKA': 'Korean', 'SLAJ': 'Asian', 'SCAJ': 'Asian'}
OTHERS = {'SLUS_214.62': 'Samurai Warriors 2', 'SLUS_215.85': 'Samurai Warriors 2: Empires', 'SLUS_217.26': 'Samurai Warriors 2: Xtreme Legends'}
PACKED = {'.cso', '.zso', '.zip', '.7z', '.rar', '.gz', '.bin', '.img', '.cue', '.nrg', '.mdf', '.mds'}


class Unpacked:
    """A .chd read like the .iso inside it."""

    def __init__(self, path):
        self.image, self.at = chd.ChdImage(path), 0
        self.size = self.image.total_sectors * disc.SECTOR

    def seek(self, to):
        self.at = to

    def read(self, count):
        first = self.at // disc.SECTOR
        data = self.image.read_sectors(first, (self.at + count + disc.SECTOR - 1) // disc.SECTOR - first)
        start = self.at - first * disc.SECTOR
        self.at += count
        return data[start:start + count]


def is_chd(path):
    return os.path.splitext(path)[1].lower() == '.chd'


def read(image, entry):
    _, _, sector, size = entry
    return disc.read_at(image, sector, 0, size)


def boot_program(image):
    """The program's name from SYSTEM.CNF and its bytes."""
    entry = image.find('SYSTEM.CNF')
    if entry is None:
        return None, None
    found = re.search(r'BOOT2\s*=\s*cdrom0?:\\*([^;\s]+)', read(image, entry).decode('latin-1'), re.I)
    if not found:
        return None, None
    name = found.group(1).upper()
    entry = image.find(name)
    return name, read(image, entry) if entry is not None else None


def look(path):
    """(key, text): the key of a disc that can be used or None, and what to tell the player."""
    if not os.path.isfile(path):
        return None, 'there is no such file'
    if os.path.splitext(path)[1].lower() in PACKED:
        return None, 'packed or in another form. It has to be an .iso or a .chd file'
    try:
        image = disc.Image(path, Unpacked(path) if is_chd(path) else None)
        size, whole = image.size, image.layers[0].sectors * disc.SECTOR
        if size < whole:
            return None, 'the image is not complete: %.2f of %.2f GB. Copy the disc again' % (size / 1e9, whole / 1e9)
        name, program = boot_program(image)
    except (Exception, SystemExit) as problem:
        return None, 'not a PlayStation 2 disc image, or a damaged one (%s)' % problem
    if not name:
        return None, 'not a PlayStation 2 game disc'
    if name == 'SLUS_210.80' and image.find('SLUS_208.78') is not None:
        return None, 'both games merged into one image. The two discs as they were are needed'
    for key, title, wanted, sha1, whole in GAMES:
        if name == wanted:
            if size < whole:
                return None, '%s, but the image is not complete: %.2f of %.2f GB. Copy the disc again' % (title, size / 1e9, whole / 1e9)
            if program is None or hashlib.sha1(program).hexdigest() != sha1:
                return None, '%s, but its program is not the one of the original disc (patched, or another edition). An unchanged copy is needed' % title
            return key, title
    region = REGIONS.get(name[:4])
    if name in OTHERS:
        return None, 'another game: %s' % OTHERS[name]
    if region and region != 'USA':
        return None, 'the %s version of a game (%s). Only the USA versions work' % (region, name)
    return None, 'another game (%s)' % name


def title_of(key):
    return next(g[1] for g in GAMES if g[0] == key)


def known(data):
    path = os.path.join(data, 'discs.txt')
    if not os.path.exists(path):
        return {}
    return dict(line.rstrip('\n').split('=', 1) for line in open(path, encoding='utf-8') if '=' in line)


def write(data, found):
    os.makedirs(data, exist_ok=True)
    with open(os.path.join(data, 'discs.txt'), 'w', encoding='utf-8', newline='\n') as out:
        for key, *_ in GAMES:
            if key in found:
                out.write('%s=%s\n' % (key, os.path.abspath(found[key]).replace('\\', '/')))


def plain(data, tool, part):
    """The .iso out of every .chd, in <data>/discs, and discs.txt with that instead. tool: the engine's chdunpack; part(done, all) hears how far
    it is. Answers with what went wrong, or nothing. An image that is there already is not unpacked again."""
    found, folder = known(data), os.path.join(data, 'discs')
    for number, (key, title, _, _, whole) in enumerate(GAMES):
        if key not in found or not is_chd(found[key]):
            continue
        iso = os.path.join(folder, title.replace(':', '') + ' (USA).iso')
        if not (os.path.exists(iso) and os.path.getsize(iso) == whole and look(iso)[0] == key):
            os.makedirs(folder, exist_ok=True)
            print('%s: unpacking the .chd file, %.1f GB' % (title, whole / 1e9), flush=True)
            said = ''
            work = subprocess.Popen([tool, found[key], iso], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding='utf-8', errors='replace', creationflags=0x08004000)
            for line in work.stdout:
                far = re.search(r'(\d+) %', line)
                if far:
                    part(number * 100 + int(far.group(1)), 100 * len(GAMES))
                else:
                    said = line.strip() or said
            if work.wait():
                return '%s could not be unpacked from its .chd file: %s.' % (title, said.rstrip('.'))
        found[key] = iso
    write(data, found)
    return ''


def file_of(path, name):
    image = disc.Image(path)
    entry = image.find(name)
    if entry is None:
        raise OSError('%s is not on the disc' % name)
    return read(image, entry)


def overlays(data):
    """The menus' programs in LDAT_NA.DNS (name in the file, bytes): each starts on a sector with a head of 0x80 bytes (MWo3, number, address, size of
    the code, of the data, ...). The game loads one whole, head and all, to its address, and that is the form the translator takes."""
    for at in range(0, len(data) - 0x80, 2048):
        if data[at:at + 4] == b'MWo3':
            number, base, code, more = struct.unpack_from('<4I', data, at + 4)
            image = data[at:at + 0x80 + code + more]
            name = data[at + 0x20:at + 0x40].split(b'\0')[0].decode('ascii')
            yield '%08X_%s%d.bin' % (base, name, number), image + b'\0' * (-len(image) % 4)


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    if len(sys.argv) < 3 or sys.argv[1] != 'look':
        sys.exit(__doc__)
    for path in sys.argv[2:]:
        print('%s|%s' % tuple(word or '' for word in look(path)), flush=True)
