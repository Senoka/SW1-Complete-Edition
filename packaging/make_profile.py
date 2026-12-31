#!/usr/bin/env python3
"""Writes recomplauncher.json, the file RecompLauncher (https://recomplauncher.com) reads to set the game up and to show its settings.

  python packaging/make_profile.py

The settings are lines of <data>/saves/keys.ini, the same ones the game's own GRAPHICS and SETTINGS pages change: a new option there has to come
in here too. Rules: https://github.com/elripalda/RecompLauncher/blob/main/docs/DEVELOPERS.md"""
import json
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROGRAM = 'Samurai Warriors Complete Edition.exe'
LEVELS = ['Off', 'Low', 'Medium', 'High', 'Ultra']
steps = lambda *names: list(zip(names, range(len(names))))
STEPS = {1: steps('Off', 'On'), 2: steps('Off', 'Low', 'High'), 3: steps('Off', 'Low', 'Medium', 'High'), 4: steps(*LEVELS)}
percent = [('Original' if n == 100 else '%d%%' % n, n) for n in (100, 140, 200, 260, 300, 400)]

# name in the launcher, line in keys.ini, choices (label, value; the first is the default unless said), help, default
GAME = [
    ('Soldiers', 'on_screen', [(str(n), n) for n in (24, 48, 64, 96, 128, 160, 192, 224)], 'Soldiers on screen at once, originally about 24. Above 128 more of them join the battle too.', 128),
    ('Squad Size', 'squad_size', [('Original', 'original'), ('10', 10), ('20', 20)], 'Soldiers in each squad, from the next battle on.', None),
    ('Skip Castles', 'skip_castles', STEPS[1], 'On: a stage is won once its battlefield is. The castle after it is left out and counts as done.', None),
    ('Turn Lock', 'turn_lock', [('On', 1), ('Off', 0)], 'Off: your attacks go where you point the stick, for the whole swing.', None),
    ('Center Camera', 'center_camera', STEPS[1], 'On: L1 turns the camera behind you whatever you do, not only while you stand and guard.', None),
    ('Right Stick Camera', 'right_stick', [('Off', 'off'), ('Slow', 'slow'), ('Normal', 'normal'), ('Fast', 'fast')], 'The right stick moves the camera around you.', None),
    ('Invert Camera', 'invert_camera', [('Off', 0), ('On', 1)], 'On: push the right stick up to look down.', None),
    ('Horse Call', 'horse_call', [('Off', 0), ('L3', 1), ('D-Pad Up', 2)], 'Calls your horse. Hold the button to get on. With D-Pad Up, that direction no longer walks.', None),
    ('Mass Battles', 'mass_battles', STEPS[1], 'On: any number of squads may join the same fight. The original stops at 8 in one place.', None),
    ('KO Morale', 'ko_morale', [('1x, original', 1), ('2x', 2), ('3x', 3), ('4x', 4), ('5x', 5), ('Max', 6)], 'How much morale every 50 KOs give your army. Max fills it.', None),
    ('Sounds at Once', 'sounds_at_once', steps('Original', 'More', 'Many more', 'Most'), 'More keeps big fights from cutting each other\'s sounds off.', None),
    ('Sound Distance', 'sound_distance', [('Original', 1), ('2x', 2), ('3x', 3), ('4x', 4)], 'From how far away you hear a battle, from the next battle on.', None),
    ('Ally Life Bars', 'ally_bars', STEPS[1], 'On: your own soldiers have life bars like the enemy.', None),
    ('Castle Map', 'castle_map', STEPS[1], 'On: the map of a castle shows every room from the start.', None),
    ('Treasure Map', 'treasure_map', STEPS[1], 'On: chests are on the map of a castle, and the traps of the rooms it shows.', None)]
PICTURE = [
    ('Picture Shape', 'widescreen', [('16:9', 'on'), ('4:3', 'off')], '16:9 shows more at the sides. Nothing is stretched.', None),
    ('Resolution', 'scale', [('Fits your screen', 'auto'), ('640 x 224, as on PlayStation 2', 1), ('1280 x 448', 2), ('1920 x 672', 3), ('2560 x 896', 4)], 'What the game draws before it fills your screen. Fits your screen: 1280 x 448 on small screens, 1920 x 672 on others.', None),
    ('Texture Filter', 'texture_filter', steps('Original', 'Low (2x)', 'Medium (4x)', 'High (8x)', 'Ultra (16x)'), 'Clear ground in the distance.', None),
    ('Exclusive Full Screen', 'exclusive', STEPS[1], 'On: full screen sets the monitor itself, to the highest rate that suits the game.', None),
    ('V-Sync', 'v_sync', [('On', 'on'), ('Off', 'off')], 'On: no torn pictures. Off: a little quicker.', None),
    ('FPS Unlock', 'fps_unlock', [('Off', 0), ('120', 120), ('180', 180), ('As many as your screen shows', 1)], 'More pictures than the game\'s own 60 a second. The game keeps its speed.', None),
    ('FPS Counter', 'fps_counter', STEPS[1], 'On: the pictures you really get a second are on the screen, in battle also the game\'s speed.', None),
    ('Renderer', 'renderer', [('DirectX', 0), ('Vulkan', 1)], 'If the game runs badly or does not start, try the other one.', None),
    ('Buttons', 'buttons', [('The controller you use', 'auto'), ('PlayStation', 'playstation'), ('Xbox', 'xbox')], 'Which controller\'s buttons the game shows.', None),
    ('Field of View', 'field_of_view', [('Original', 30)] + [('%d degrees' % n, v) for n, v in ((61, 34), (67, 38), (74, 44), (81, 48), (88, 54), (95, 60))], 'How wide you see in battle, from side to side in 16:9. The original is 54 degrees.', None),
    ('Camera Height', 'camera_height', [('Original', 0), ('A little higher', 9), ('Higher', 18), ('High', 30), ('Highest', 45)], 'How high the camera is in battle.', None),
    ('View Distance', 'view_distance', percent, 'How far you see.', None),
    ('Troop Distance', 'soldier_distance', percent, 'How far away soldiers appear, but never past where the land ends: raise View Distance too.', None),
    ('Shadow Reach', 'shadow_distance', steps('Normal', 'Large', 'Huge'), 'How far away shadows are drawn, when they are on.', None),
    ('HUD Size', 'hud_size', [('Large', 100), ('Medium', 75), ('Small', 50)], 'Size of the gauges and the map, in 16:9.', None)]
EFFECTS = [  # last field: Off, Low, Medium, High, Ultra (runtime/include/ps2/effects.hpp, kPreset); none for a matter of taste
    ('Shadows', 'shadows', STEPS[4], 'Real shadows of people, trees and walls.', (0, 1, 2, 3, 4)),
    ('Lighting', 'lighting', STEPS[2], 'Sunlight that shapes people and ground.', (0, 1, 1, 2, 2)),
    ('Metal', 'metal', STEPS[2], 'Armor and weapons shine like real metal.', (0, 0, 1, 2, 2)),
    ('Skin and Hair', 'skin', STEPS[2], 'Light sinks into skin and glides along hair.', (0, 0, 1, 2, 2)),
    ('Sun Height', 'sun_angle', steps('High', 'Medium', 'Low'), 'Low makes long shadows.', (0, 0, 1, 1, 1)),
    ('Soft Shade', 'depth_shade', STEPS[3], 'Soft shade in corners and under feet.', (0, 1, 2, 2, 3)),
    ('Sun Shafts', 'sun_shafts', STEPS[2], 'Beams of light from the sun.', (0, 0, 1, 1, 2)),
    ('Cloud Shadows', 'cloud_shadows', STEPS[2], 'Shadows of clouds drift over the land.', (0, 0, 1, 1, 1)),
    ('Glow', 'glow', STEPS[3], 'Bright things shine: sparks, fire, blades.', (0, 1, 1, 2, 2)),
    ('Depth of Field', 'focus_blur', STEPS[3], 'What is far away gets soft, as in a film.', (0, 0, 0, 1, 2)),
    ('Mist', 'haze', STEPS[2], 'Mist in the distance and over low ground.', (0, 0, 1, 1, 1)),
    ('Wet Ground', 'wet_ground', STEPS[2], 'In the rain, wet ground mirrors the battle.', (0, 0, 0, 1, 2)),
    ('Weather', 'weather', steps('Off', 'Petals', 'Leaves', 'Dust', 'Fireflies', 'Rain', 'Snow'), 'Only outside, in addition to the weather of the stage.', None),
    ('Motion Blur', 'motion_blur', STEPS[2], 'Fast camera turns get smooth.', (0, 0, 0, 1, 1)),
    ('Colors', 'colours', steps('Normal', 'Vivid', 'Warm', 'Cold', 'Film', 'Painted', 'Mono'), 'The mood of the picture.', (0, 0, 1, 1, 1)),
    ('Brightness', 'gamma', steps('Normal', 'Low', 'Medium', 'High', 'Ultra'), 'Makes dark battlefields easier to see.', None),
    ('Anti-aliasing', 'smooth_edges', steps('Off', 'FXAA', 'TAA'), 'No more stairs on slanting edges. TAA is finer.', (0, 1, 1, 1, 1)),
    ('Sharpness', 'sharpen', STEPS[3], 'Brings out the detail of the picture.', (0, 1, 1, 2, 2)),
    ('Vignette', 'dark_corners', STEPS[2], 'The corners of the picture get darker.', (0, 0, 1, 1, 1)),
    ('Film Grain', 'film_grain', STEPS[2], 'Fine grain, as on film.', (0, 0, 0, 0, 1)),
    ('Lens Fringe', 'lens_fringe', STEPS[1], 'Slight color edges, as from a lens.', (0, 0, 0, 0, 0))]


def setting(group, label, key, choices, help_, default=None, **more):
    return {'id': key, 'label': label, 'group': group, 'help': help_, 'choices': [{'label': name, 'set': {key: str(value)}} for name, value in choices],
            'defaults': {key: str(choices[0][1] if default is None else default)}, **more}


settings = [setting('Game', *row) for row in GAME]
settings.append({'id': 'window', 'label': 'Window', 'group': 'Picture', 'in': 'args', 'help': 'F11 switches while you play. Big Picture mode is always full screen.',
                 'choices': [{'label': 'Window', 'args': []}, {'label': 'Full screen', 'args': ['--fullscreen']}]})
settings += [setting('Picture', *row) for row in PICTURE]
preset = [row for row in EFFECTS if row[4]]
settings.append({'id': 'effects', 'label': 'Effects', 'group': 'Effects', 'help': 'Shadows, light, metal, glow and more, all at once. Off is the original look. Advanced options have them one by one.',
                 'choices': [{'label': name, 'set': {row[1]: str(row[4][n]) for row in preset}} for n, name in enumerate(LEVELS)], 'defaults': {row[1]: '0' for row in preset}})
settings += [setting('Effects', *row[:4], advanced=True) for row in EFFECTS]


def disc(number, name, serial, more):
    return {'id': 'disc%d' % number, 'role': 'disc', 'label': 'Disc %d: %s (.iso or .chd), USA, %s' % (number, name, serial), 'help': more,
            'formats': [{'type': 'file', 'extensions': ['iso', 'chd']}], 'check': {'ids': [serial]}}


profile = {
    '$schema': 'https://recomplauncher.com/schema/recomplauncher.json',
    'format': 1,
    'name': 'Samurai Warriors Complete Edition',
    'repo': 'Senoka/SW1-Complete-Edition',
    'inputs': [disc(1, 'Samurai Warriors', 'SLUS-20878', 'The first game. Its characters, stages and stories come from this disc.'),
               disc(2, 'Samurai Warriors: Xtreme Legends', 'SLUS-21080', 'The expansion, which the game runs from.')],
    'prepare': {'program': [PROGRAM], 'args': ['--prepare', '--sw1={input:disc1}', '--xl={input:disc2}'], 'label': 'Making the game from your discs',
                'done': ['{data}/game/ps2run.exe', '{data}/game/made.txt']},
    'start': {'program': [PROGRAM], 'args': ['--play', '--sw1={input:disc1}', '--xl={input:disc2}']},
    'saves': ['{data}/saves/swce.ps2', '{data}/saves/keys.ini'],
    'config': [{'id': 'main', 'format': 'ini', 'file': [{'path': '{data}/saves/keys.ini'}]}],
    'settings': settings,
    'folders': {'saves': [{'path': '{data}/saves'}], 'logs': [{'path': '{data}/saves/logs'}]},
    'actions': [{'id': 'saves', 'label': 'Open Saves Folder', 'help': 'Your memory card, quick saves and settings.', 'open': 'saves'},
                {'id': 'logs', 'label': 'Open Logs Folder', 'help': 'For a report when something goes wrong.', 'open': 'logs'}],
    'exit_codes': {'20': 'One of your disc images is not where it was. Pick it again on the game\'s page.', '21': 'The game is not made yet. Press Set Up Again on the game\'s page.'},
    'looks': {'allowed': False, 'reason': 'The game has its own: Effects, here and on the second GRAPHICS page of its options.'},
    'system': {'windows': {'version': '10'},
               'minimum': {'os': 'Windows 10 or 11 (64-bit)', 'gpu': 'A graphics card with Direct3D 12 or Vulkan', 'ram': '8 GB', 'storage': '2 GB of free space besides the discs'},
               'notes': 'The setup makes the game to match your processor; newer ones (Intel since 2013, AMD since 2015) are the fastest. On an older PC, keep Soldiers, Squad Size and Effects low.'}}


def lines(value, indent=0):
    """JSON with short things on one line."""
    flat = json.dumps(value, ensure_ascii=False)
    if len(flat) + indent <= 150 or not isinstance(value, (dict, list)):
        return flat
    pad = ' ' * (indent + 2)
    inner = [json.dumps(k) + ': ' + lines(v, indent + 2) for k, v in value.items()] if isinstance(value, dict) else [lines(v, indent + 2) for v in value]
    return ('{' if isinstance(value, dict) else '[') + '\n' + ',\n'.join(pad + i for i in inner) + '\n' + ' ' * indent + ('}' if isinstance(value, dict) else ']')


with open(os.path.join(ROOT, 'recomplauncher.json'), 'w', encoding='utf-8', newline='\n') as out:
    out.write(lines(profile) + '\n')
print('recomplauncher.json: %d settings' % len(settings))
