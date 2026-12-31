# Samurai Warriors Complete Edition

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

Samurai Warriors and Samurai Warriors: Xtreme Legends (PlayStation 2, 2004) as one native Windows game. No emulator: the games' own code is
translated to C++ on your PC and compiled there, from your own discs.

**No part of the games is in here.** You need your own copies of **both** games, USA versions, as `.iso` or `.chd` files:

| Disc | Serial |
|---|---|
| Samurai Warriors | SLUS-20878 |
| Samurai Warriors: Xtreme Legends | SLUS-21080 |

## How to install

### [Download the newest version](../../releases/latest) (about 105 MB)

What is new in each version: [changelog](CHANGELOG.md)

Take the file that ends in **Windows-x64.zip**. Everything the setup needs is in it; it does not use the internet.

1. Unpack the zip into a folder of its own (right-click it, **Extract All**).
2. Start **Samurai Warriors Complete Edition**. If Windows asks because the file is from the internet: *More info*, then *Run anyway*.
3. Drop your two disc images, or the folder they are in, onto the window.
4. Press **SET UP**. Your PC makes the game from your discs, once. That takes about 1 to 10 minutes.
5. Press **PLAY**.

Nothing is installed into Windows and no administrator rights are needed. To remove everything, delete the folder (your saves are in
`recompdata\saves`). For an update, close the game, unpack the new zip over the old folder, start the program and press **UPDATE**;
your saves and settings stay.

**With RecompLauncher:** the same download works with [RecompLauncher](https://recomplauncher.com). It asks for your two discs, makes the
game, starts it, and has the settings on the game's page.

**What you need:** Windows 10 or 11 (64-bit), a graphics card with Direct3D 12 or Vulkan, 8 GB of memory, 2 GB of free space besides the
discs. The setup makes the game to match your processor; newer ones (Intel since 2013, AMD since 2015) are the fastest. Discs from other
regions do not work, and neither does an image with both games merged. A `.chd` is unpacked once, which takes about 5 GB more for each.

## What is new

The rest of the game plays as it did on the PlayStation 2. These are in the game's own **OPTIONS**, under **GRAPHICS** (CAMERA, DETAIL, EFFECTS, SYSTEM) and **SETTINGS** (BATTLE, MAP AND SOUND), except where it says so.
L1/R1 (LB/RB) go from one page to the next:

- **One game:** the first game is loaded into Xtreme Legends by itself at the start: every character, story and stage from one menu. It starts right at the
  title menu.
- **Bigger battles:** up to 224 soldiers on screen, squads of 10 or 20.
- **TROOP DETAIL:** soldiers far away can be drawn simpler, for slower PCs. Starts at Ultra, the original look. When a crowd is too much for the PC, soldiers far away are drawn simpler
  by themselves until it keeps up again.
- **Picture:** true 16:9, drawn at up to 2560 x 896 and shown at your screen's full size (it starts at 1280 x 448 or 1920 x 672, as your screen is), more view distance, a wider field of view, a higher camera, three HUD sizes.
- **TROOP DISTANCE:** soldiers appear from farther away, up to where the land ends. To see them farther still, raise **VIEW DISTANCE** too.
- **FPS UNLOCK:** the game moves in 60 steps a second. On: it draws the pictures between them too, as many as your screen shows (75, 120, 144, 240). Everything
  keeps its speed. A PC that cannot make them all makes fewer, and one with no room for any stays at 60 by itself. A screen of 60
  shows more only without V SYNC.
- **FPS COUNTER:** shows the pictures you really get a second, in battle also the speed of the game.
- **EXIT** on the title menu closes the game.
- **V SYNC** on or off, and **ANTI ALIASING** (FXAA or TAA, under EFFECTS).
- **BUTTONS:** the game shows the buttons of an Xbox or a PlayStation controller, by itself the one you use.
- **Effects:** 21 of them, under EFFECTS: shadows, lighting, metal, skin and hair, sun shafts, glow, depth of field, weather and more. All off
  is the original look.
- **SKIP CASTLES:** a stage that goes on inside a castle is won with its battlefield half, and counts as done.
- **KO MORALE:** every 50 KOs raise the morale of your army, 1x to 5x as much as in the original, or all the way.
- **TURN LOCK:** off lets you turn your attacks for the whole swing.
- **CENTER CAMERA:** L1 turns the camera behind you at any time.
- **RIGHT STICK:** moves the camera around you, slow, normal or fast. Off as in the original.
- **INVERT CAMERA:** push the right stick up to look down instead of up.
- **HORSE CALL:** L3 or up on the D-pad calls your horse, hold it to get on. Not inside castles, as in the original.
- **MASS BATTLES:** any number of squads may join the same fight.
- **SOUNDS AT ONCE** and **SOUND DISTANCE:** sounds no longer cut each other off, and you hear a battle from farther away.
- **ALLY BARS:** your own soldiers have life bars too.
- **CASTLE MAP:** the map of a castle shows every room from the start.
- **TREASURE MAP:** chests are on the map of a castle, and the traps of the rooms it shows.
- **IMPORT:** on the title menu, brings in the saves you have from PCSX2 or a real PlayStation 2. See below.

## Your old saves

Choose **IMPORT** on the title menu. It lists the saves of both games that it finds, newest first; choose one to copy it, then **DONE**.

- **From PCSX2:** they are listed by themselves if PCSX2 is in one of its usual folders. PCSX2's folder cards work too. Not listed? **OTHER FILE** lets you
  choose the memory card yourself (`Mcd001.ps2` or alike).
- **From a real PlayStation 2:** bring the save to the PC first. Either copy it onto a USB drive on the console (uLaunchELF does it; the folder as it is, or a
  `.psu` file), or read the whole memory card with an adapter on the PC. Then plug in the drive, and it is listed; for a file, **OTHER FILE**.
- **Kinds of files:** whole memory cards (`.ps2`, `.bin`, `.mc2` and others, with or without check bytes), single saves (`.psu`, `.max`, `.xps`, `.sps`, `.psv`),
  and save folders. Not CodeBreaker's `.cbs`. Only saves of the American games, like the discs.
- **Xtreme Legends:** goes into the next free of the five places. Yours are never overwritten.
- **The first Samurai Warriors:** the game asks whether to make a new save with its characters, weapons and items. Say YES and choose a place.

Your files are only read. This game's own card is kept as a copy beside it before anything is written.

## Keys

A game controller works at once. On the keyboard: **W A S D** moves, the mouse buttons are Square and Triangle, **E** Circle, **Space** Cross,
**Esc** Start, **Tab** Select.

**F1** menu with all keys · **F5** quick save · **F8** quick load · **F9** report a problem · **F11** full screen. Everything can be changed in
`recompdata\saves\keys.ini`.

## When something goes wrong

- **The setup stops:** press **Try again**; what is done already is kept. **Open the log** shows what happened.
- **"Its program is not the one of the original disc":** the image was patched before. An unchanged copy of the disc is needed.
- **The game does not start:** update the driver of your graphics card.
- **Windows blocks it and offers no *Run anyway*:** that is Smart App Control of Windows 11, which refuses every program without a paid
  signature, so also the one your PC has just made.
- **It is slow on an older PC:** lower *Troop Detail*, *Soldiers*, *Resolution* and the effects on the GRAPHICS pages.
- **People, ground or texts look wrong since 1.2.4:** close the game, write `card_drawing = off` as a line of its own into
  `recompdata\saves\keys.ini`, and please tell us your graphics card. The game then draws as in 1.2.3.

Still wrong? [Tell us here](../../issues/new/choose); the form asks for what is needed. This is young software that has been played on few
PCs so far, so "everything works" is worth a report too, above all with AMD or Intel graphics. It has not been tried on Linux.

## For the curious

| Folder | What is in it |
|---|---|
| `program/` | The window and starter (C#, WPF), and the script that draws its pictures |
| `setup/` | `setup.py` makes the game: it reads the discs, puts this edition's changes into the program (`patches/`), has it translated, and compiles it |
| `engine/` | The recompiler and the runtime, [ps2-native-recomp](https://github.com/exoteric33/ps2-native-recomp) with the changes made here |
| `gamecode/` | Where the changes to the game's own code come from; `make_pnach.py` writes `setup/patches/game.pnach` |
| `packaging/` | `make_release.py` packs the zip |

To pack it yourself: Windows, [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), CMake, Ninja, Python and Git for Windows. In Git Bash run
`engine/scripts/setup.sh --native-only` and `engine/scripts/fetch_dxc.sh`, then `python packaging/make_release.py` (it says what it wants).

## Credits and licence

See [CREDITS.md](CREDITS.md). MIT, see [LICENSE](LICENSE).

A fan project, not connected with or endorsed by KOEI TECMO or Sony. Samurai Warriors is a trademark of KOEI TECMO; PlayStation is a trademark
of Sony Interactive Entertainment. Please buy the games.
