"""The game code behind the Graphics menu (view distance, soldier distance, soldiers on screen, squad size), as pnach lines.

The program writes the settings (runtime/src/system.cpp, apply_graphics) and this code reads them. All words are at SETTINGS:
  +00 marker   +08 members of a big squad (10, 20)   +0C big squads in this battle: 0 the game's own, 1 big
  +10 view distance in force, percent   +14 soldier distance in force   +18 squads of this battle are made   +1C the battle was seen
  +20 the fog must be worked out again   +30 castles are skipped
  +34 the player's attacks follow the stick   +38 an attack has a camera of its own   +40, +50 the test for walls (runtime/camera.cpp)
"""
CODE, SETTINGS, MARKER = 0x06005000, 0x06005800, 0x53584758
AT, V0, V1, A0, A2, A3, T4, K0, SP, RA = 1, 2, 3, 4, 6, 7, 12, 26, 29, 31


def i_type(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | imm & 0xFFFF


lui = lambda rt, imm: i_type(15, 0, rt, imm)
addiu = lambda rt, rs, imm: i_type(9, rs, rt, imm)
lw = lambda rt, off, rs: i_type(35, rs, rt, off)
sw = lambda rt, off, rs: i_type(43, rs, rt, off)
ld = lambda rt, off, rs: i_type(55, rs, rt, off)
sd = lambda rt, off, rs: i_type(63, rs, rt, off)
lbu = lambda rt, off, rs: i_type(36, rs, rt, off)
slti = lambda rt, rs, imm: i_type(10, rs, rt, imm)
beqz = lambda rs, words: i_type(4, rs, 0, words)
bne = lambda rs, rt, words: i_type(5, rs, rt, words)
sll = lambda rd, rt, n: rt << 16 | rd << 11 | n << 6
addu = lambda rd, rs, rt: rs << 21 | rt << 16 | rd << 11 | 0x21
j = lambda to: 2 << 26 | to >> 2 & 0x3FFFFFF
jal = lambda to: 3 << 26 | to >> 2 & 0x3FFFFFF
JR_RA, NOP = 0x03E00008, 0
HI, LO = SETTINGS >> 16, SETTINGS & 0xFFFF


def word(address, value):
    return 'patch=1,EE,%08X,word,%08X' % (address, value)


def place(address, words):
    return [word(address + 4 * i, w) for i, w in enumerate(words)]


def settings_section():
    """The marker (the other words start as 0 and must not be written here: the switched numbers depend on +0C), and the fog refresh: hooked where the battle's sky and fog are updated each frame (the call of 2A9E30)."""
    refresh = [addiu(SP, SP, -0x20), sd(RA, 0, SP), jal(0x2A9E30), NOP,
               lui(V1, HI), lw(V0, LO + 0x20, V1), beqz(V0, 4), NOP,
               sw(0, LO + 0x20, V1), jal(0x2A8590), NOP,
               ld(RA, 0, SP), JR_RA, addiu(SP, SP, 0x20)]
    return place(CODE, refresh) + [word(0x002AD624, jal(CODE)), word(SETTINGS, MARKER)]


def squad_section(lines):
    """The user's squad patch, switched by the word at +0C. lines: its pnach lines; originals: read from the game by the caller."""
    make, wedge, single = CODE + 0x100, CODE + 0x180, CODE + 0x200
    # The end of the routine that sets up a battle's units. First the game's own squad table is put back
    # if a battle before this one left the copy in place; then, for big squads, the patch makes its copy with the chosen size.
    stub = [lui(K0, HI), addiu(AT, 0, 1), sw(AT, LO + 0x18, K0),
            lui(AT, 0x0602), lw(K0, -0x77C0, 28), bne(K0, AT, 4), NOP, lw(K0, 0x1000, AT), sw(K0, -0x77C0, 28), NOP,
            lui(K0, HI), lw(K0, LO + 0x0C, K0), beqz(K0, 3), NOP,
            j(0x06002000), NOP,
            ld(RA, 0x10, SP), j(0x0018BA80), NOP]
    # Two formations: past the fifth member the patch's table differs from what the game reads there.
    b = [lui(A3, HI), lw(A3, LO + 0x0C, A3), beqz(A3, 3), NOP, j(0x06003050), NOP,
         sll(A3, A2, 2), addu(A2, A3, A2), sll(A2, A2, 3), sll(V1, V1, 3), lui(A0, 0x34), addiu(A0, A0, 0x5AC0), addu(A0, A0, A2),
         j(0x001A6800), addu(A2, V1, A0)]
    d = [lui(A3, HI), lw(A3, LO + 0x0C, A3), beqz(A3, 3), NOP, j(0x060030F0), NOP,
         sll(A0, V1, 3), lui(V1, 0x34), addiu(V1, V1, 0x5AC0), addu(V1, V1, A0), j(0x001A6800), addiu(A2, V1, 0x50)]
    hooks = {0x0018BA78: j(make), 0x001A6750: j(wedge), 0x001A67C8: j(single)}
    # the size of a big squad: a number in the patch, a setting here (the first word is a branch's delay slot; t4 is loaded anew each time)
    size = {0x060020CC: lui(T4, HI), 0x060020D0: lw(T4, LO + 8, T4)}
    # numbers that differ between the game and the patch: the health a squad can start with, the headcount limits of a map cell
    numbers = {0x00199018: 0x3C03454D, 0x0019901C: 0x3463A000, 0x00192300: 0x2412000C, 0x00192308: 0x2402001B, 0x00192340: 0x2412000C, 0x00192348: 0x24020024}
    out, native, big = [], [], []
    for line in lines:
        part = line.split(',')
        address = int(part[2], 16)
        if address in numbers:
            native += ['patch=1,EE,E0010000,extended,0%07X' % (SETTINGS + 0x0C), word(address, numbers.pop(address))]
            big += ['patch=1,EE,E0010001,extended,0%07X' % (SETTINGS + 0x0C), line]
        elif address in hooks:
            out.append(word(address, hooks.pop(address)))
        elif address in size:
            out.append(word(address, size.pop(address)))
        else:
            out.append(line)
    if numbers or hooks or size:
        raise SystemExit('the squad patch has changed: %s' % (numbers or hooks or size))
    return out + place(make, stub) + place(wedge, b) + place(single, d) + native + big


MENU = 0x06005A00


def options_section():
    """The four routines that the tables of the Options overlay point to (runtime/src/options_page.cpp), 16 bytes each, then "store a1 at a0",
    then what they share: system call 0xA0 gives a list of calls (routine, a0 to a3, t0 to t3, four on the stack; 64 bytes each), made one by one."""
    S0, T9 = 16, 25
    sq = lambda rt, off, rs: i_type(31, rs, rt, off)
    lq = lambda rt, off, rs: i_type(30, rs, rt, off)
    shared, SYSCALL, JALR_T9 = MENU + 0x50, 0x0000000C, 0x0320F809
    out = []
    for kind in range(4):
        out += place(MENU + 16 * kind, [addiu(5, 0, kind), j(shared), NOP])
    out += place(MENU + 0x40, [JR_RA, sw(5, 0, 4)])
    body = [addiu(SP, SP, -0x40), sd(RA, 0x20, SP), sq(S0, 0x30, SP), addiu(V1, 0, 0xA0), SYSCALL, NOP, addu(S0, V0, 0)]
    loop = len(body)
    body += [lw(T9, 0, S0), beqz(T9, 0), NOP]
    leave = loop + 1
    for n in range(4):
        body += [lw(V0, 0x24 + 4 * n, S0), sd(V0, 8 * n, SP)]
    body += [lw(A0 + n, 4 + 4 * n, S0) for n in range(8)]
    body += [JALR_T9, NOP]
    body += [beqz(0, loop - len(body) - 1), addiu(S0, S0, 0x40)]
    body[leave] = beqz(T9, len(body) - leave - 1)
    body += [ld(RA, 0x20, SP), lq(S0, 0x30, SP), JR_RA, addiu(SP, SP, 0x40)]
    return out + place(shared, body)


MARKS = 0x06005C00


def effects_section():
    """Tells the effects (runtime/effects.cpp) where a battle's drawing is: system calls 0xA1 and 0xA2 before and after the people are drawn
    (1EB640), 0xA3 when all but the HUD is (1D7F90). Both routines are hooked at their first two instructions, since a battle calls them through a table."""
    call = lambda n: [addiu(V1, 0, n), 0x0000000C, NOP]
    begin, end = [addiu(SP, SP, -0x10), sd(RA, 0, SP)], [ld(RA, 0, SP), JR_RA, addiu(SP, SP, 0x10)]
    people = begin + call(0xA1) + [jal(MARKS + 0x40), NOP] + call(0xA2) + end
    routine = [addiu(SP, SP, -0x10), j(0x001EB648), sd(RA, 0, SP)]
    hud = call(0xA3) + [addiu(SP, SP, -0x10), j(0x001D7F98), lui(AT, 0x5A)]
    return (place(MARKS, people) + place(MARKS + 0x40, routine) + place(MARKS + 0x80, hud) +
            place(0x001EB640, [j(MARKS), NOP]) + place(0x001D7F90, [j(MARKS + 0x80), NOP]))


ENTRIES = [MENU, MENU + 0x10, MENU + 0x20, MENU + 0x30, MENU + 0x40]

START = 0x06005D00


def start_section():
    """From switching on straight to the title menu (FIGHT). The program's list of stages is in 1FF600: 12 Koei logo, 13 Dolby, 14 Omega Force,
    15 opening movie, 16 title menu, 17 and 18 demo battles. The saves are read before it (250BA0)."""
    lhu = lambda rt, off, rs: i_type(37, rs, rt, off)
    lbu = lambda rt, off, rs: i_type(36, rs, rt, off)
    sb = lambda rt, off, rs: i_type(40, rs, rt, off)
    ori = lambda rt, rs, imm: i_type(13, rs, rt, imm)
    A1, S0 = 5, 16
    # In place of the first logo: the opening movie counts as seen, as after watching it (the Vault may list it).
    seen = [lui(AT, 0x50), lbu(V0, 0x1328, AT), ori(V0, V0, 4), JR_RA, sb(V0, 0x1328, AT)]
    # Where the list of saves would open (s0: the loader; +48 five places: 0 empty, 2 a save): one save and nothing else is taken
    # by itself. Several saves, a damaged one, or any button held: the list, as ever.
    pick = [addu(A1, 0, 0), addu(A2, 0, 0), addu(A0, 0, 0), addiu(A3, 0, 5),
            sll(V0, A0, 2), addu(V0, V0, S0), lw(V0, 0x48, V0), beqz(V0, 4), NOP,
            addiu(A1, A1, 1), addu(A2, A0, 0), addu(V1, V0, 0),
            addiu(A0, A0, 1), bne(A0, A3, -10), NOP,
            addiu(V0, 0, 1), bne(A1, V0, 14), NOP,
            addiu(V0, 0, 2), bne(V1, V0, 11), NOP,
            lui(AT, 0x37), lhu(V0, -0x2C48, AT), bne(V0, 0, 7), NOP,
            jal(0x250510), addu(A0, A2, 0),
            addiu(V0, 0, 1), sw(V0, 0x7C, S0), j(0x251E5C), NOP,
            jal(0x2504E0), NOP, j(0x251E18), NOP]
    return place(START, seen) + place(START + 0x40, pick) + [
        word(0x001FF660, jal(START)),
        word(0x001FF674, 0x24110010),    # after stage 12: 16
        word(0x001FF628, 0x24100011),    # the title left alone goes to the demo battles,
        word(0x001FF718, 0x24100011),    # never to the opening movie
        word(0x00251E10, j(START + 0x40)),
        word(0x002519AC, 0x10400072)]    # no save: EASY is not asked (the game's own difficulty stays; it is in OPTIONS)


def window_light_section():
    """The light at a castle's open windows (289CB0). The game makes it 0.8 + 0.2 * |sin(2 * frames)|: two radians a frame, which strobes, all
    windows together. Held at the average of that wave: as bright as before, but steady."""
    return [word(0x00289E60, 0x3C023F6D), word(0x00289E64, 0x3443651A), word(0x00289E6C, 0x3C020000), word(0x00289E74, 0x34420000)]

CASTLE, ENDINGS = 0x06005E00, 0x06005F00


def assemble(at, code):
    """Words with places: a string names the place it stands at, and a tuple (branch or j, registers..., name) goes there."""
    places, words = {}, []
    for part in code:
        if isinstance(part, str): places[part] = len(words)
        else: words.append(part)
    for n, part in enumerate(words):
        if isinstance(part, tuple):
            to = places[part[-1]]
            words[n] = j(at + 4 * to) if part[0] is j else part[0](*part[1:-1], to - n - 1)
    return words


def castle_section():
    """SKIP CASTLES. A stage's script ends the battle with an outcome (178570): 2 is a victory, 5 "it goes on inside the castle", which the table
    at 345000 turns into the results 0 and 7. With the option on (SETTINGS + 30) a 7 becomes the 0: from there on everything is the game's own
    end of a won battle. Only a battlefield's script gives that outcome; Survival's floors use another one (9).
    Five of the fifteen castles end a tale: their victory first gives the ending's number (command 2A, 1784F0: the scene that follows, and what the
    save remembers of the endings seen). That command is carried out here with the same number, by scenario; two of them have another one for an
    officer the player made (character 13 and up, as 162210 tells them)."""
    A1 = 5
    code = [lui(V1, HI), lw(V1, LO + 0x30, V1), (beqz, V1, 'result'), NOP,
            addiu(A1, 0, 7), (bne, A2, A1, 'result'), NOP,
            addu(A2, 0, 0), lui(AT, 0x52), lw(V1, 0x1210, AT), lui(A0, ENDINGS >> 16), addiu(A0, A0, ENDINGS & 0xFFFF),
            'line', lw(A1, 0, A0), (beqz, A1, 'result'), NOP, (bne, A1, V1, 'next'), NOP,
            lui(AT, 0x53), lbu(V1, 0xD6C2 - 0x10000, AT), slti(V1, V1, 0x13), (bne, V1, 0, 'known'), NOP, addiu(A0, A0, 4),
            'known', addiu(SP, SP, -0x10), sd(RA, 0, SP), jal(0x001784F0), addiu(A0, A0, 4),
            ld(RA, 0, SP), addiu(SP, SP, 0x10), addu(A2, 0, 0),
            'result', lui(AT, 0x52), JR_RA, sw(A2, 0x1430, AT),
            'next', (j, 'line'), addiu(A0, A0, 12)]   # (a jump, no branch: the recompiler looks behind a branch too, and there is nothing)
    words = assemble(CASTLE, code)
    endings = {0x11: (0x02, 0x02), 0x58: (0x0D, 0x35), 0x66: (0x22, 0x22), 0x7B: (0x25, 0x25), 0x81: (0x0D, 0x35)}   # (the game's officer, the player's own)
    table = [w for scenario, two in endings.items() for w in (scenario, two[0] << 16 | 0x2A, two[1] << 16 | 0x2A)] + [0]
    return place(CASTLE, words) + place(ENDINGS, table) + place(0x00178638, [j(CASTLE), NOP])


def scene_section():
    """The opening scene of battle 129 (the castle of scenario 26, tale 5's third stage) with English voices. The disc has the first 96 bytes of the first game's
    scenes wiped, and the game puts them back after it has read a scene in (1FAA10); in this one they hold the number the reader counts to, so it
    never ends (1FB4E8). Battle 133 has the same scene unharmed (all other bytes are equal): its place on the disc, and nothing to put back."""
    table, repairs, first = 0x00338EF0, 0x0031E670, 0xC20
    return [word(table + 8 * (first + 129), 308972), word(repairs + 4 * 129, 0xF75)]


CAMERA = 0x06006000


def camera_section():
    """The camera behind the player (runtime/camera.cpp). 163990 moves it and hands it over with 1681D0 (at 163BD8; s0 the player's record, s1 the
    character, a0 the camera): system call 0xA4 before that, 0xA5 for each test for walls (160720) it asks for, 0xA6 after it. 163C00 says whether an
    attack has a camera of its own: kept at SETTINGS + 38."""
    S0, S1, A1, SYSCALL, NO_F12 = 16, 17, 5, 0x0000000C, 0x44806000
    lifted = SETTINGS + 0x40
    code = [addiu(SP, SP, -0x20), sd(RA, 0, SP), sw(A0, 0x10, SP), addu(A1, S0, 0), addu(A2, S1, 0), addiu(V1, 0, 0xA4), SYSCALL, NOP,
            'test', (beqz, V0, 'show'), NOP, lw(A0, 0x10, SP), lw(A0, 0x3C, A0), lui(A1, lifted >> 16), addiu(A1, A1, lifted & 0xFFFF), addiu(A2, A1, 0x10),
            jal(0x00160720), NO_F12, addu(A0, V0, 0), addiu(V1, 0, 0xA5), SYSCALL, NOP, (j, 'test'), NOP,
            'show', jal(0x001681D0), lw(A0, 0x10, SP), addiu(V1, 0, 0xA6), SYSCALL, NOP, ld(RA, 0, SP), JR_RA, addiu(SP, SP, 0x20)]
    own = [addiu(SP, SP, -0x10), sd(RA, 0, SP), jal(0x00163C00), NOP, lui(V1, HI), sw(V0, LO + 0x38, V1), ld(RA, 0, SP), JR_RA, addiu(SP, SP, 0x10)]
    return place(CAMERA, assemble(CAMERA, code)) + place(CAMERA + 0x100, own) + [word(0x00163BD8, jal(CAMERA)), word(0x00163AB8, jal(CAMERA + 0x100))]


HIDDEN, HIDDEN_TABLE = 0x06006400, 0x06006800


def hidden_section():
    """People behind walls (runtime/hidden.cpp). 239720 draws the people of a view one by one; at 239884 it leaves out the ones with flag 4 of +221. Now
    also the ones with a 4 in our table, a byte for each character (a0 its number, s2 its record)."""
    S2 = 18
    or_ = lambda rd, rs, rt: rs << 21 | rt << 16 | rd << 11 | 0x25
    andi = lambda rt, rs, imm: i_type(12, rs, rt, imm)
    code = [addu(V1, V1, A0), lbu(V1, HIDDEN_TABLE & 0xFFFF, V1), lbu(V0, 0x221, S2), or_(V0, V0, V1), j(0x0023988C), andi(V0, V0, 4)]
    return place(HIDDEN, code) + [word(0x00239884, j(HIDDEN)), word(0x00239888, lui(V1, HIDDEN_TABLE >> 16))]


def turn_section():
    """TURN LOCK. How an attack turns is worked out each step at 14DBC0, for everybody: an ordinary one goes where the stick points until its wind-up
    is over (+11 of the move's 32 bytes) and is fixed from there on; some charges turn to an enemy within 250 first (+228, +22C); the hits that
    follow those (flag 4 of the move's second word) to whom they struck. With SETTINGS + 34, a player's attack goes where the stick points (+2D8, 2 pi:
    not held) as long as it lasts. Not held, on horseback (800 of the first word), for stances that do not turn (100) and from move B0 on (falls,
    dashes, clashes) all is as ever. (s1 the character, s2 its number: the players come first, gp - 77A4 of them.)"""
    S1, S2, GP, A1 = 17, 18, 28, 5
    slt = lambda rd, rs, rt: rs << 21 | rt << 16 | rd << 11 | 0x2A
    ori = lambda rt, rs, imm: i_type(13, rs, rt, imm)
    andi = lambda rt, rs, imm: i_type(12, rs, rt, imm)
    lhu = lambda rt, off, rs: i_type(37, rs, rt, off)
    beq = lambda rs, rt, words: i_type(4, rs, rt, words)
    at = CAMERA + 0x140
    code = [lui(V1, HI), lw(V1, LO + 0x34, V1), (beqz, V1, 'game'), NOP,
            lw(V1, -0x77A4, GP), slt(V1, S2, V1), (beqz, V1, 'game'), NOP,
            lw(V0, 0x2D8, S1), lui(V1, 0x40C9), ori(V1, V1, 0x0FDB), (beq, V0, V1, 'game'), NOP,
            lhu(V0, 0x1B0, S1), slti(V0, V0, 0xB0), (beqz, V0, 'game'), NOP,
            lw(A1, 0x1D0, S1), lw(V0, 0, A1), lw(A0, 4, A1), andi(V1, V0, 0x800), (bne, V1, 0, 'game'), NOP,
            andi(V1, V0, 0x100), (beqz, V1, 'stick'), NOP, andi(V1, A0, 4), (beqz, V1, 'game'), NOP,
            'stick', j(0x0014DDB8), NOP,
            'game', lw(A1, 0x1D0, S1), j(0x0014DBC8), lw(A0, 4, A1)]
    return place(at, assemble(at, code)) + [word(0x0014DBC0, j(at)), word(0x0014DBC4, NOP)]


# The routines behind the wrappers whose place was guessed from the middle of what they had drawn; each wrapper names its mode twice, 16 bytes apart.
HUD_PARTS = {0x000F141C: 1, 0x000F15CC: 2, 0x000F177C: 3, 0x000F1854: 4, 0x000F192C: 5, 0x000F1A04: 6, 0x000F1ADC: 7, 0x000F1BB4: 8}


def hud_section(lines):
    """The natural-scale HUD in widescreen (the user's patch, lines: its pnach lines). Its wrappers around the routines that draw the HUD, its settings and
    what it does at the end of a frame (0F0724) stay; the two routines that move what was drawn (0F0000 for the main list, 0F0388 for the layers) are
    system calls 0xA7 and 0xA8 now (runtime/hud_place.cpp). The parts have a number there, in the mode word from bit 8 on."""
    SYSCALL, A3 = 0x0000000C, 7
    out = []
    for line in lines:
        at, value = int(line.split(',')[2], 16), int(line.split(',')[4], 16)
        if 0x000F0000 <= at < 0x000F0724 or 0x000F0760 <= at < 0x000F1008:
            continue
        for first, number in HUD_PARTS.items():
            if at in (first, first + 0x10):
                assert value & 0xFFFFFF0F == 0x2405000B, line
                line = word(at, value | number << 8)
        out.append(line)
    return out + (place(0x000F0000, [addu(A3, SP, 0), addiu(V1, 0, 0xA7), SYSCALL, JR_RA, NOP]) +
                  place(0x000F0388, [addu(A3, SP, 0), addiu(V1, 0, 0xA8), SYSCALL, JR_RA, NOP]))
