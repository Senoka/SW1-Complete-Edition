"""Writes setup/patches/game.pnach, sections.txt and screen.txt: the patches that are translated into the combined game.

The display patches come from base.pnach. 16:9 is made switchable: the two constants of ElHecht's widescreen
patch depend on a word of ours (WIDE), and the HUD code has its own on/off word (HUD_ON). wide.txt sets both while widescreen is on.
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'setup'))
import copies

W = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'base.pnach')
PROGRAM = open(os.path.join(W, 'recompdata/cache/disc/SLUS_210.80'), 'rb').read()  # the setup puts it there from your disc
WIDE, HUD_ON = 0x000F3FF0, 0x000F3F08
HUD = 'Visuals\\16:9 Natural-Scale HUD\\100% (natural proportions) - Choose ONE'

sections, name = {}, None
for line in copies.unfold(open(SOURCE, encoding='utf-8').read(), PROGRAM).splitlines():
    line = line.strip()
    if line.startswith('['):
        name = line[1:-1]
        sections[name] = []
    elif name and line.startswith('patch='):
        sections[name].append(line)

out = ['gametitle=Samurai Warriors Xtreme Legends with Samurai Warriors loaded at startup', '']
wanted = []


def section(title, lines):
    if not lines:
        raise SystemExit('empty: ' + title)
    out.extend(['[%s]' % title] + lines + [''])
    wanted.append(title)


for title in ('Merged ISO\\Automatic import at startup', 'Merged ISO\\Fast import', 'Graphics\\Vertical-line fix', 'Graphics\\No interlacing'):
    section(title, sections[title])

# ElHecht's 16:9 for the game's camera. f30 = 1 (4:3) or 0.75 (16:9); the zoom constant 224 or 168.
section('Display\\Switchable wide picture', [
    'patch=1,EE,E0020001,extended,0%07X' % WIDE,
    'patch=1,EE,0013FA48,word,3C024328',
    'patch=1,EE,0013FC38,word,3C013F40',
    'patch=1,EE,E0020000,extended,0%07X' % WIDE,
    'patch=1,EE,0013FA48,word,3C024360',
    'patch=1,EE,0013FC38,word,3C013F80',
    'patch=1,EE,0013FC3C,word,4481F000',
    'patch=1,EE,0013FC40,word,461E6B43',
    'patch=1,EE,0013FC44,word,03E00008',
    'patch=1,EE,0013FC48,word,E46D02BC'])

# The HUD code, translated but off; its sizes and its on/off word are written while the game runs (wide.txt, set_hud_size).
settings = ('000F3F00', '000F3F04', '000F3F18', '000F3F1C')
hud = []
for line in sections[HUD]:
    address = line.split(',')[2].upper()
    if address in settings:
        continue
    if int(address, 16) == HUD_ON:
        line = 'patch=1,EE,%08X,word,00000000' % HUD_ON
        # off in the file, and never written by the plain list: see build.sh
    hud.append(line)

# The crowd: what the GRAPHICS page of the Options menu steers (graphics_code.py). Squads stay the game's own size until the player picks another.
# The user wants no gameplay mods for now, so eight bodyguards are only built when asked: SW_CROWD=onscreen,field,squads,guards.
# field: room for 224 people in a battle (more_people.py), used only when the player picks more than 128 on screen.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import graphics_code
section('Display\\Natural-scale HUD', graphics_code.hud_section(hud))
ON_SCREEN = os.environ.get('SW_ON_SCREEN', '128')
section('Display\\Graphics menu', graphics_code.settings_section() + graphics_code.options_section() + graphics_code.effects_section())
section('Start\\Straight to the title menu', graphics_code.start_section() + graphics_code.import_section())
section('Graphics\\Steady window light', graphics_code.window_light_section())
section('Battle\\Skip castles', graphics_code.castle_section())
section('Battle\\Scene of battle 129', graphics_code.scene_section())
section('Display\\Camera', graphics_code.camera_section())
section('Battle\\People behind walls', graphics_code.hidden_section())
section('Battle\\Turn lock', graphics_code.turn_section())
section('Battle\\Horse call', graphics_code.whistle_section())
section('Battle\\Mass battles', graphics_code.mass_section())
section('Sound\\Sound distance', graphics_code.sound_section())
section('Display\\Ally bars', graphics_code.bars_section())
section('Display\\Castle and treasure map', graphics_code.maps_section())
section('Battle\\KO morale', graphics_code.morale_section())
section('Battle\\Okuni in Kyoto', graphics_code.okuni_section())
# routines reached only through a table: the translator has to be told
entries = os.path.join(W, 'setup/entries.txt')
known = open(entries).read().split() if os.path.exists(entries) else []
with open(entries, 'a') as f:
    f.writelines('%x\n' % a for a in graphics_code.ENTRIES if '%x' % a not in known)
crowd = os.environ.get('SW_CROWD', 'onscreen,field,squads').split(',')
if 'onscreen' in crowd:
    limit = {'0023853C': 0x24040000 + int(ON_SCREEN) // 2, '00238A7C': 0x24040000 + int(ON_SCREEN) // 2, '00238ABC': 0x24040000 + int(ON_SCREEN) // 2,
             '00238550': 0x24030000 + int(ON_SCREEN), '00238A30': 0x24030000 + int(ON_SCREEN), '00238A90': 0x24030000 + int(ON_SCREEN), '00238AD0': 0x24030000 + int(ON_SCREEN)}
    lines = []
    for line in sections['Onscreen Limit - Choose ONE\\96 Onscreen']:
        address = line.split(',')[2].upper()
        if line.startswith('patch=0,'):
            continue  # clears memory once at the start: ours starts cleared
        if address in limit:
            line = 'patch=1,EE,%s,word,%08X' % (address, limit.pop(address))
        lines.append(line)
    assert not limit
    if 'field' in crowd:
        import more_people
        lines, more = more_people.sections(more_people.Game(os.path.join(W, 'recompdata/cache/disc/SLUS_210.80')), lines)
        section('Battle\\224 people in a battle', more)
    section('Battle\\Characters on screen', lines)
if 'squads' in crowd:
    section('Battle\\Squad size', graphics_code.squad_section(sections['Squad Size (Claude) - Choose ONE\\20 members per squad (leader included)']))
if 'guards' in crowd:
    section('Battle\\Eight bodyguards', sections['Battle\\Eight bodyguards'])

seen = {}
for line in out:  # our own words must not meet a patch's (a word written twice with one value is fine: patches share some)
    if line.startswith('patch=') and ',extended,' not in line:
        at, value = line.split(',')[2].upper(), line.split(',')[4]
        if int(at, 16) & ~0xFFF == 0x06005000 and at in seen:
            raise SystemExit('two patches write ' + at)
        seen[at] = value

for file, text in (('game.pnach', copies.fold('\n'.join(out) + '\n', PROGRAM)), ('sections.txt', '\n'.join(wanted) + '\n'),
                   ('screen.txt', '1 %08X 4 1\n1 %08X 4 1\n' % (WIDE, HUD_ON))):
    open(os.path.join(W, 'setup', 'patches', file), 'w', encoding='utf-8', newline='\n').write(text)
print('%d sections, %d patch lines' % (len(wanted), sum(l.startswith('patch=') for l in out)))
