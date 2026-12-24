"""224 soldiers and officers in a battle instead of 128, as pnach lines.

The game keeps 148 characters: 0..127 people, 128..147 horses and the like (person n is also soldier record n). Numbers are kept in bytes
with 255 for none, so up to 254 fit. This makes it 244: 0..223 people, 224..243 the rest. Moved, because they grow:
  CHARS    the character table (0x4DB0A0)          RECORDS  the soldier records (0x52D800)
  TARGETS  who is near each player (0x5E1FB0)      LISTS    the two drawing lists of a frame
  SOUND    the sound positions (0x69EC20): 0..147 were characters, 148..377 map objects;
                                                            the objects' numbers go up by 96, and so does everything behind them
The drawing slots (the on-screen patch: 128 people + 10 + 10 = 148) grow the same way to 244.
How many of the 224 a battle may use is a setting (FIELD: 0 the game's 128, 1 all): the record search stops at that number.
"""
import os
import struct
from graphics_code import SETTINGS, NOP, addiu, addu, beqz, i_type, j, ld, lui, lw, place, sd, sll, sw, word

P, REST = int(os.environ.get('MORE_PEOPLE', '224')), 20      # 128: a test build, everything moved but nothing larger
T = P + REST
UP = P - 128
CHARS, RECORDS, TARGETS, SOUND = 0x08000000, 0x08040000, 0x08050000, 0x0807EC20
LISTS, LIST_SIZE = 0x08100000, 0x400000
FIELD = SETTINGS + 0x24
CAVES = 0x06005300
A, B = 0x100000, 0x30E000

W = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class Game:
    def __init__(self, path):
        self.elf = open(path, 'rb').read()
        self.off = struct.unpack_from('<I', self.elf, struct.unpack_from('<I', self.elf, 28)[0] + 4)[0]

    def __getitem__(self, a):
        return struct.unpack_from('<I', self.elf, self.off + a - A)[0]


def refs(w, lo, hi):
    """(address of the lui, address of the low half, address named)"""
    out = []
    for a in range(A, B, 4):
        v = w[a]
        if v >> 26 != 15 or not (lo - 0x8000) >> 16 <= v & 0xFFFF <= (hi + 0x8000) >> 16:
            continue
        r, last = v >> 16 & 31, False
        for b in range(a + 4, min(a + 0x100, B), 4):
            u = w[b]
            op, s, t, d = u >> 26, u >> 21 & 31, u >> 16 & 31, u >> 11 & 31
            if s == r and op >= 8 and op not in (10, 11, 12, 14, 15, 16, 17, 18, 28):
                low = u & 0xFFFF
                at = ((v & 0xFFFF) << 16) + (low - 0x10000 if low & 0x8000 and op != 13 else low)
                if lo <= at < hi:
                    out.append((a, b, at))
            if (op in (8, 9, 10, 11, 12, 13, 14, 15, 0x18, 0x19, 0x20, 0x21, 0x23, 0x24, 0x25, 0x37, 0x1E) and t == r) or (op == 0 and d == r and u & 63 not in (8, 9)):
                break
            if last:
                break
            last = op == 0 and u & 63 == 8      # jr: the instruction behind it still belongs to it
    return out


def sections(w, screen):
    """w: the game's words. screen: the lines of the on-screen patch (128). Returns the changed on-screen lines and the lines of the new section."""
    new = {}

    def put(a, v):
        if new.get(a, v) != v:
            raise SystemExit('more_people: two values for %X' % a)
        new[a] = v

    def imm(a, old, value):
        """the low half of the instruction at a: old -> value"""
        if w[a] & 0xFFFF != old & 0xFFFF:
            raise SystemExit('more_people: %X holds %08X, not ...%04X' % (a, w[a], old & 0xFFFF))
        put(a, w[a] & 0xFFFF0000 | value & 0xFFFF)

    def move(lo, hi, to, least):
        found = refs(w, lo, hi)
        if len(found) < least:
            raise SystemExit('more_people: only %d users of %X' % (len(found), lo))
        for a, b, at in found:
            n = to(at)
            put(a, w[a] & 0xFFFF0000 | (n + 0x8000 >> 16 if w[b] >> 26 != 13 else n >> 16))
            put(b, w[b] & 0xFFFF0000 | n & 0xFFFF)

    # ---- characters and records
    move(0x4DB0A0, 0x4DB0A1, lambda a: CHARS, 5)
    move(0x52D800, 0x52D801, lambda a: RECORDS, 70)
    for a in range(A, B, 4):        # a number below 148: a character
        if w[a] >> 26 in (10, 11) and w[a] & 0xFFFF == 0x94 and a != 0x301C44:
            imm(a, 0x94, T)
    for a in (0x145674, 0x1457A4, 0x16A4F4, 0x16A520, 0x16A554, 0x16D244, 0x16D27C, 0x16D750, 0x16D790, 0x16D7C8, 0x16DDA4, 0x16DE00, 0x16E92C,
              0x16ECF8, 0x16ED58, 0x16F338):
        imm(a, 0x94, T)             # their count, and 148 as "nobody"
    for a in (0x1456D0, 0x2AED98):  # cleared by eights, the last four after the loop
        imm(a, 0x8C, T - 8)
    for a in (0x14566C, 0x14579C, 0x16E884, 0x16F26C,                                       # the number of people = the first of the rest
              0x145134, 0x1455AC, 0x1456B8, 0x1458B0, 0x1459F4, 0x14CF7C, 0x15B4A8, 0x15B4EC, 0x15B5A4, 0x15B758, 0x15B7AC, 0x169D4C, 0x19A6C4,
              0x1A42E4, 0x1A4430, 0x1A44AC, 0x1A44C0, 0x1A44D8, 0x1A4634, 0x1A49EC, 0x1A4E44, 0x1A4E60, 0x1A509C, 0x1A50B8, 0x1A520C, 0x1A5298,
              0x1A530C, 0x1A5434, 0x1A5450, 0x1A5468, 0x1A55B4, 0x1A588C, 0x1A58A8, 0x1A5A34, 0x1A6F9C, 0x1A701C, 0x1BD308, 0x1BD460,  # 128 as "no record"
              0x1943B8, 0x1A5D10, 0x1A7010, 0x1BDD64, 0x1EE968, 0x1EEA7C, 0x1EFCC0, 0x1EFD90, 0x230D58):                              # loops and tests over the people
        imm(a, 0x80, P)
    # ---- who is near each player: two lists of 8 bytes (people, the rest), then the two counts
    people, size = P * 8, P * 8 + REST * 8 + 8
    move(0x5E1FB0, 0x5E2900, lambda a: TARGETS + (a - 0x5E1FB0 if a < 0x5E2450 else a - 0x5E2450 + size - 8), 8)
    for a in (0x1EE8AC, 0x1EF65C, 0x1EFCC8, 0x1EFD10, 0x1EFE34):
        imm(a, 0x4A8, size)
    for a in (0x1EE8D0, 0x1EF6C0, 0x1EFBAC, 0x1EFD70):
        imm(a, 0x4A0, size - 8)
    for a in (0x1EE8E0, 0x1EF800, 0x1EFC1C, 0x1EFD74):
        imm(a, 0x4A4, size - 4)
    for a in (0x1EE9A8, 0x1EEAC0, 0x1EF7E0, 0x1EF820, 0x1EFA70, 0x1EFD40, 0x1EFDDC):
        imm(a, 0x400, people)
    for a in (0x1EE9A4, 0x1EEABC, 0x1EFD3C):
        imm(a, 0x404, people + 4)
    # ---- sound positions
    grown = UP * 0x60
    move(0x69EC20, 0x6A9338, lambda a: SOUND + a - 0x69EC20 + (grown if a >= 0x69EC20 + 0x94 * 0x60 else 0), 60)
    imm(0x2AF264, 0x81, P + 1)
    for a in (0x2AEDF0, 0x2AEFE4, 0x2B1490):
        imm(a, 0x94, 0x94 + UP)
    for a in range(0x2AE9C0, 0x2B1000, 4):
        v = w[a]
        if v >> 26 in (9, 10, 11) and v & 0xFFFF in (0x15C, 0x17A):
            imm(a, v & 0xFFFF, (v & 0xFFFF) + UP)
        elif v >> 26 == 13 and v & 0xFFFF in (0x8F00, 0xA670):
            imm(a, v & 0xFFFF, (v & 0xFFFF) + grown)
        elif v >> 26 in (35, 43) and v & 0xFFFF in (0xA710, 0xA714):    # from the block's start + 0x10000
            imm(a, v & 0xFFFF, (v & 0xFFFF) + grown)
    imm(0x2AF778, -0x15C, -0x15C - UP)
    for a in (0x21BBE4, 0x21EFB4, 0x21FCFC, 0x21FD5C, 0x21FD74, 0x2A7C5C, 0x2A7C94, 0x2A7CA8, 0x2A81F0, 0x2C7A64, 0x2C7BAC, 0x2C7BC0, 0x2C7F68):
        imm(a, 0x17A, 0x17A + UP)   # "no position" outside the sound code
    # ---- the frame's drawing lists: two of 512 KB (0x3935B0, 0x4135B0) with nothing that stops at the end. Far scenery (300 % in No's
    # story battle) ran over the second and into the game's own tables, a crash; more people need more as well. Now 4 MB each.
    imm(0x13D864, 0x39, LISTS >> 16)
    imm(0x13D87C, 0x35B0, 0)
    imm(0x13D884, 0x41, LISTS + LIST_SIZE >> 16)
    imm(0x13D88C, 0x35B0, 0)
    imm(0x13D890, 8, LIST_SIZE >> 16)
    if os.environ.get('MORE_PEOPLE_ALL'):   # test build: everyone in the battle counts as in view, the hardest load there is
        for a in (0x1EF358, 0x1EF4C0, 0x1EF630):
            put(a, addiu(2, 0, 5000))
        put(0x1EE93C, NOP)                  # people in rooms that are not shown
    # ---- the drawing slots
    slots = {0x80: P, 0x8A: P + 10, 0x93: T - 1, 0x94: T}
    keep = {0x23853C, 0x238A7C, 0x238ABC, 0x238550, 0x238A30, 0x238A90, 0x238AD0}       # the limit itself: the program sets it each frame
    last = 0x06104830 + (T - 1) * 0x50
    special = {0x23905C: lambda v: v & 0xFFFF0000 | last + 0x8000 >> 16, 0x239060: lambda v: v & 0xFFFF0000 | last & 0xFFFF,
               0x05E00014: lambda v: v & 0xFFFF0000 | 0x057F, 0x05E00050: lambda v: v & 0xFFFF0000 | 0x057F,       # the models' memory: up to 0x057FFFF0
               0x06000400: lambda v: v & 0xFFFF0000 | T * 0x3A0 >> 16, 0x06000404: lambda v: v & 0xFFFF0000 | T * 0x3A0 & 0xFFFF,
               0x06000420: lambda v: v & 0xFFFF0000 | (T - 1) * 0x3A0 >> 16, 0x06000424: lambda v: v & 0xFFFF0000 | (T - 1) * 0x3A0 & 0xFFFF}
    for a in (0x06007048, 0x06007078):      # health bars: 0x1100 each
        special[a] = lambda v: v & 0xFFFF0000 | P * 0x1100 >> 16
        special[a + 4] = lambda v: v & 0xFFFF0000 | P * 0x1100 & 0xFFFF
    known = {0x05E00014: 0x3C08037F, 0x05E00050: 0x3C0B037F, 0x06000400: 0x3C050002, 0x06000404: 0x34A51880, 0x06000420: 0x3C010002, 0x06000424: 0x342114E0,
             0x06007048: 0x3C050008, 0x0600704C: 0x34A58000, 0x06007078: 0x3C060008, 0x0600707C: 0x34C68000}
    more = (T - 148) * 4                    # a list of slots on the stack in 0x239720
    for a, old in ((0x239720, -0x310), (0x239B64, 0x310), (0x23983C, 0x300), (0x239900, 0x300), (0x239928, 0x300), (0x239948, 0x300)):
        special[a] = lambda v, old=old: v & 0xFFFF0000 | (old + (more if old > 0 else -more)) & 0xFFFF
        known[a] = (None, old & 0xFFFF)
    # which drawing slots push each other: one bit per slot, 64 in the slot's own entry and the rest 0x10000 further on (now three words there)
    K0, K1, S0, S2, S4, A0, V1 = 26, 27, 16, 18, 20, 4, 3
    far = lambda s: [lui(K0, 1), addu(K0, K0, s)] + [sd(0, 0x20 + 8 * i, K0) for i in range(3)]
    srl = lambda rd, rt, n: rt << 16 | rd << 11 | n << 6 | 2
    dsllv = lambda rd, rt, rs: rs << 21 | rt << 16 | rd << 11 | 0x14
    where = [srl(K0, S0, 6), beqz(K0, 5), NOP, sll(K0, K0, 3), lui(K1, 1), addu(K0, K0, K1), addiu(K0, K0, -8), addu(K0, K0, S4)]   # beqz lands on the last one
    caves = {0x157964: [sd(0, 0x20, S4)] + far(S4) + [j(0x15796C), NOP], 0x157B28: far(S4) + [j(0x158040), NOP],
             0x157B98: [sd(0, 0x20, S4)] + far(S4) + [j(0x157BA0), NOP], 0x15803C: [sd(0, 0x20, S4)] + far(S4) + [j(0x158044), NOP],
             0x239598: [sw(0, 0, S2), sd(0, 0x20, S2), lui(K0, 0x0610), i_type(13, K0, K0, 0x4830), S2 << 21 | K0 << 16 | K1 << 11 | 0x2B, i_type(5, K1, 0, 6), NOP] + far(S2) +
                       [beqz(17, 3), NOP, j(0x2395F8), NOP, j(0x2395A8), NOP],
             0x157EB4: [dsllv(A0, V1, S0)] + where + [ld(V1, 0x20, K0), j(0x157EBC), NOP],
             0x157FA4: where + [ld(V1, 0x20, K0), V1 << 21 | A0 << 16 | V1 << 11 | 0x25, sd(V1, 0x20, K0), j(0x157FB0), NOP]}
    if os.environ.get('MORE_PEOPLE_OLD_BITS'):     # test build with MORE_PEOPLE=128 only: the collision bits as they were
        caves = {}
    out, at, added = [], CAVES, []
    hooks = {}
    for a, words in caves.items():
        hooks[a] = j(at)
        added += place(at, words)
        at += 4 * len(words) + 12 & ~15
    if at > SETTINGS:
        raise SystemExit('more_people: the added code meets the settings')
    done = set()
    for line in screen:
        part = line.split(',')
        a, v = int(part[2], 16), int(part[4], 16)
        if a in hooks:
            v = hooks[a]
            done.add(a)
        elif a in special:
            k = known.get(a)
            if k is not None and (v != k if isinstance(k, int) else v & 0xFFFF != k[1]) or a in (0x23905C, 0x239060) and v & 0xFFFF not in (0x610, 0x7620):
                raise SystemExit('more_people: the on-screen patch has changed at %X' % a)
            v = special[a](v)
            done.add(a)
        elif A <= a < B and a not in keep and v >> 26 in (9, 10, 11) and v & 0xFFFF in slots:
            v = v & 0xFFFF0000 | slots[v & 0xFFFF]
        if a in new and a in done:
            raise SystemExit('more_people: %X is changed twice' % a)
        new.pop(a, None) if new.get(a) == v else None
        if a in new:
            raise SystemExit('more_people: %X: the on-screen patch says %08X, this one %08X' % (a, v, new[a]))
        out.append(word(a, v))
    if done != set(hooks) | set(special):
        raise SystemExit('more_people: not in the on-screen patch: ' + ' '.join('%X' % a for a in sorted((set(hooks) | set(special)) - done)))
    lines = [word(a, v) for a, v in sorted(new.items())] + added
    # ---- how many of them a battle may use, switched by FIELD (0: every value is the game's own)
    choice = [(a, 0x80, P) for a in (0x1A4484, 0x1A4E1C, 0x1A5074, 0x1A540C, 0x1A5864)]     # the search for a free record
    # A squad turns into soldiers when it is near a player and people + squad size stay within 128 (80 with two players).
    choice += [(0x1972CC, 0x80, P), (0x1972C4, 0x50, 0x50 * P // 128)]
    # "Near" is 5000 (3000) less 10 for each person already there; with more people allowed, 10 * 128 / P: as near at the most people as before.
    each = struct.unpack('<I', struct.pack('<f', 0.1 * 128 / P))[0]
    for hi, lo in ((0x19ACB8, 0x19ACC0), (0x19AC14, 0x19AC18)):
        choice += [(hi, 0x3DCC, each >> 16), (lo, 0xCCCD, each & 0xFFFF)]
    for a, old, value in choice:
        if w[a] & 0xFFFF != old or a in new:
            raise SystemExit('more_people: %X is not what the switch expects' % a)
        lines += ['patch=1,EE,E0010000,extended,0%07X' % FIELD, word(a, w[a])]
        lines += ['patch=1,EE,E0010001,extended,0%07X' % FIELD, word(a, w[a] & 0xFFFF0000 | value)]
    return out, lines
