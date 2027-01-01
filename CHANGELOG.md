# Changelog

What each version of Samurai Warriors Complete Edition brought, the newest first. Downloads are on the [releases page](https://github.com/Senoka/SW1-Complete-Edition/releases).

## [1.3.11](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.11), 2027-01-01

### Changed

- **Much less graphics memory**, which should help cards with 2 GB and graphics built into the processor. In the title menu it went from about 720 to 320 MB at 640 x 224, and from about 720 to 520 MB at 2560 x 896; a large battle with effects at 1920 x 672 from about 980 to 580 MB.
- **Less work for the graphics card**, most of all at high resolutions: at 2560 x 896 about 40 % less in the menus and in a battle without effects. The games send the images of a menu anew for every picture; what nobody reads is left out now.
- **Less memory of the PC reserved:** about 1.15 instead of 1.6 GB in the title menu at 2560 x 896, 1 instead of 1.4 GB at 640 x 224. How much of it is in use at a time changes from start to start.
- The picture is the same as before. All numbers are from one PC with an NVIDIA card; on others they will differ.

### Good to know

- Quick saves (F5) from 1.3.9 and 1.3.10 still load.

## [1.3.10](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.10), 2026-12-31

### Changed

- **RESOLUTION shows what the game really draws:** 640 x 224 (as on the PlayStation 2), 1280 x 448, 1920 x 672 or 2560 x 896. It used to say 480p, 720p, 1080p and 4K, which was too much: the game draws 224 rows and shows each of them twice. The picture itself is the same as before.
- **Select + Start no longer opens the quick menu.** F1 and the Guide (Xbox/PS) button still do. Select also reaches the game at once now, before up to 0.3 seconds late.

## [1.3.9](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.9), 2026-12-31

### Added

- **EXIT** on the title menu, under IMPORT: closes the game. The word is made from the game's own letters.

### Fixed

- After switching rows very quickly on the title menu, OPTIONS > SETTINGS could open with BATTLE chosen instead of DIFFICULTY (1.3.8).

### Good to know

- Quick saves (F5) from older versions can't be loaded. Saves on the memory card are not affected.

## [1.3.8](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.8), 2026-12-31

### Added

- **KO MORALE** (OPTIONS > SETTINGS > BATTLE, 1x at first): how much morale your army gets for every 50 KOs, 1x to 5x or Max. 1x is the original game: a tenth of one morale step. Max fills the morale at once. It counts for every officer on your side who reaches 50 KOs, as in the original.

### Changed

- **The settings are sorted.** GRAPHICS opens with four names: CAMERA, DETAIL, EFFECTS and SYSTEM. SETTINGS has BATTLE and MAP AND SOUND under the game's own rows. Cross opens one, Triangle goes back, L1/R1 go on to the next one.
- RIGHT STICK, INVERT CAMERA and CENTER CAMERA moved from SETTINGS to GRAPHICS > CAMERA.
- DEFAULT sets only the page you are on.
- Triangle on the BATTLE and MAP AND SOUND pages keeps your changes, as in GRAPHICS.

### Good to know

- Quick saves (F5) from older versions can't be loaded. Saves on the memory card are not affected.

## [1.3.7](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.7), 2026-12-31

### Added

- **FPS COUNTER** (OPTIONS > GRAPHICS, off at first): the pictures you really get a second, at the bottom of the screen. With FPS UNLOCK on it counts the pictures in between too. In battle it also shows the speed of the game, so you can tell the two apart.

## [1.3.6](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.6), 2026-12-31

### Fixed

- **No more flickering coloured bars with FPS UNLOCK on.** Since 1.3.4, red, green or black bands could flash across the screen when the life bar or name of someone just left the picture. Thanks to Noireys for the video and the log (issue 4).

## [1.3.5](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.5), 2026-12-31

### Added

- **CASTLE MAP** (OPTIONS > SETTINGS, off at first): the map of a castle shows every room from the start. Your explored rooms are kept apart: turn it off and the map is as you explored it.
- **TREASURE MAP** (OPTIONS > SETTINGS, off at first): chests are on the small map and the pause map of a castle, traps on the small map. Traps show in the rooms that are on the map, so turn on CASTLE MAP too to see them all. On open battlefields the game marks no chests.
- Thanks to Basndar for the idea.

### Good to know

- Quick saves (F5) from older versions can't be loaded. Saves on the memory card are not affected.

## [1.3.4](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.4), 2026-12-30

### Fixed

- **Cleaner text and life bars in widescreen.** Letters are evenly spaced and complete, and the thin stray lines under the life bars and between letters are gone. It shows most at HUD SIZE 75 and 50 %. Thanks for the report on GitHub (issue 3).

### Changed

- **Less work for the graphics card** in menus (about a quarter less) and during musou attacks (about an eighth less), measured on one PC.

## [1.3.3](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.3), 2026-12-30

### Added

- **Okuni's own scenes in Dance of Kyoto (Keiji).** Her entrance and her retreat, with her lines, were finished on the disc but switched off. They play now, after her dance and her talk with Keiji. Thanks to Sachi for asking.

### Good to know

- Quick saves (F5) from older versions can't be loaded. Saves on the memory card are not affected.

## [1.3.2](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.2), 2026-12-30

### Fixed

- **Menus and the character selection are sharp.** Above 480p their fine rows were in the wrong places: stripes over faces, letters and the 3D figure. Thanks for the report on GitHub (issue 3).

### Changed

- **A new player starts at a RESOLUTION that fits the screen:** 720p on small screens, 1080p on others (before: 480p, as on the PlayStation 2). One you chose yourself stays. 4K is still a choice in GRAPHICS.
- RecompLauncher has *Fits your screen* for it. A game added before keeps the resolution it had there.

## [1.3.1](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3.1), 2026-12-30

### Changed

- **The launcher** is one title screen now, in the game's own pictures and letters: Yukimura and the logo, the bar from OPTIONS for how far the setup is, and a row of buttons: PLAY, FULL SCREEN, DISCS, SAVES, HELP and CREATE DESKTOP SHORTCUT. Everything is read from your own discs, so the window is plain until it has them; none of it is in the download.
- **The icon** of the game and of its desktop shortcut is a face from the game.
- FULL SCREEN in the launcher can be switched by screen readers too.

The game itself is the same as in 1.3, and quick saves (F5) of 1.3 still load.

## [1.3](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.3), 2026-12-30

### New

Everything here starts on the original. The new rows are in the game's own OPTIONS and in RecompLauncher.

In SETTINGS:

- **MASS BATTLES:** any number of squads may join the same fight. The original stops at 8 in one place. The difference shows at the busiest spots of a battle.
- **HORSE CALL** can also be up on the D-pad (PAD). That direction no longer walks then.
- **SOUNDS AT ONCE:** in the original, about half of all sounds in a big fight cut off another one that is still playing. Now they can play to their end.
- **SOUND DISTANCE:** you hear a battle from two, three or four times as far away, from the next battle on.
- **ALLY BARS:** your own soldiers have life bars like the enemy's.

In GRAPHICS:

- **TEXTURE FILTER:** clearer, calmer ground in the distance.
- **SHADOW REACH:** shadows are drawn farther away. Needs SHADOWS on the effects page.
- **RENDERER:** DirectX or Vulkan, from the next start. If the game runs badly or does not start, try the other one (`renderer = vulkan` in `recompdata\saves\keys.ini`).
- **EXCLUSIVE:** full screen sets the monitor itself, to the highest rate that suits the game.
- **FPS UNLOCK** can be limited: LOW is 120, MEDIUM is 180, HIGH is as many as your screen shows.

### Known

- EXCLUSIVE has not been tried on a real monitor yet. If the picture stays away, press F11, or write `exclusive = off` into `keys.ini`.
- Not tested: AMD and Intel graphics cards, HORSE CALL with a real controller, the bow on horseback, really old PCs, more than 124 people in view, FPS UNLOCK on a real screen above 60 Hz.

Quick saves (F5) of older versions do not load in this one.

## [1.2.9](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.2.9), 2026-12-30

### New

- **HORSE CALL** (OPTIONS > SETTINGS, off at first): press L3 (X on the keyboard) and your horse runs to you. Hold L3 and you also walk to it and get on. The horse of your saddle comes, else the one you rode last, else a plain, slower one. Inside castles nothing happens, because the original game allows no horses there.
- **SETTINGS scrolls now**, so every row is easy to read.

### Known

- Not tested: HORSE CALL with a real controller and on steep hills, the bow on horseback, AMD and Intel graphics cards, really old PCs, more than 124 people in view, FPS UNLOCK on a real screen above 60 Hz.

Quick saves (F5) of older versions do not load in this one.

## [1.2.8](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.2.8), 2026-12-29

### Fixed

- **Aiming with the bow:** the right stick (RIGHT STICK in SETTINGS) no longer moves the view away from the aiming ring. You aim with the left stick, as in the original.
- **CAMERA HEIGHT** no longer disturbs aiming either. Set high, it had pushed the ring out of the picture.

### Changed

- **Right stick camera: up now looks up, and down looks down.** Before, it was the other way round. If you liked that better, turn on the new **INVERT CAMERA** in OPTIONS > SETTINGS. The game's own setting for the bow camera is separate and stays as it is.

Thanks to Sachi for the report and the video.

### Known

- Not tested: the bow on horseback, AMD and Intel graphics cards, really old PCs, more than 124 people in view, FPS UNLOCK on a real screen above 60 Hz.

Quick saves (F5) of 1.2.7 still work, older ones do not.

## [1.2.7](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.2.7), 2026-12-29

### Fixed

- **Quick Load (F8) works.** Before, every quick save was refused with "The newest quick save cannot be used". Now F5 saves and F8 puts you back exactly where you were.
  - Quick saves made with 1.2.6 or older can't be loaded: they hold the old program and could freeze the game. The game now says so. Press F5 to make a new one. Saves on the memory card are not affected.
- **Xbox buttons** no longer have pink, orange, blue or green specks from the PlayStation symbols.

Thanks to the player who reported both. The same report named missing voices, speckled portraits and boxes in the middle of the screen: those were fixed in 1.2.3. If you still see one of them in this version, please tell us.

### Known

- Not tested: AMD and Intel graphics cards, really old PCs, riding, more than 124 people in view, FPS UNLOCK on a real screen above 60 Hz.

Quick saves (F5) of older versions do not work in this one.

## [1.2.6](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.2.6), 2026-12-28

### Faster

- **Big crowds take less time to draw.** The heaviest work for each soldier now runs as native PC code, more of the drawing is shared between processor cores, and soldiers' color tables are no longer loaded again and again. The battles themselves play exactly as before.

Time for one picture in a crowd with 124 people in view (60 fps needs 16.7 ms or less):

| | 1.2.5 | 1.2.6 |
|---|---|---|
| Fast processor cores | 19.4 ms | 13.9 ms |
| Slow processor cores | 21.1 ms | 16.6 ms |
| With effects (preset 3) | 17.2 ms | 13.7 ms |

Measured on one PC with a GeForce RTX 5080, with TROOP DETAIL on ULTRA; "slow" means that PC's efficiency cores only. With a lower TROOP DETAIL the gain was smaller in our test (14.7 to 14.1 ms). Your numbers will differ.

- **Less work for the graphics card** in crowds: from 1.4 to 0.3 ms a picture at 1x resolution, and from 2.7 to between 1.4 and 1.9 ms at 4x in most runs.

### Known

- The very first start after an update may be slow for a second when a battle begins. We saw this once and don't know the cause yet.
- Not tested: AMD and Intel graphics cards, really old PCs, riding, more than 124 people in view, FPS UNLOCK on a real screen above 60 Hz.

Quick saves (F5) of older versions do not work in this one.

## [1.2.5](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.2.5), 2026-12-28

### New

- **IMPORT** on the title menu: brings in the saves you have from PCSX2 or a real PlayStation 2, of both games.
  - It lists what it finds by itself: PCSX2's memory cards (folder cards too), USB drives, Downloads and the desktop. **OTHER FILE** lets you choose a file yourself.
  - It reads whole memory cards (`.ps2`, `.bin`, `.mc2` and others), save folders, `.psu`, `.max`, `.xps`, `.sps` and `.psv`. Not CodeBreaker's `.cbs`, and only saves of the American games.
  - A save of Xtreme Legends goes into the next free of the five places. Yours are never overwritten, and your card is backed up before anything is written.
  - With a save of the first Samurai Warriors, the game asks whether to make a new Xtreme Legends save with its characters, weapons and items.
  - How to get a save off a real console is in the [README](https://github.com/Senoka/SW1-Complete-Edition#your-old-saves).

### Fixed

- **FPS UNLOCK** now reaches the rate of your screen. In 1.2.4 every picture in between cost nearly as much as a whole one, so a PC could get slower with it instead of smoother. Now they cost very little. (GeForce RTX 5080, set to 144: a steady 144 in crowds, castles and with two players, the game at full speed.)
- With a high **TROOP DISTANCE**, soldiers no longer hang in the air past the end of the land. To see them farther away, raise **VIEW DISTANCE** too.

### Gone for now

- **DLSS and FSR** (UPSCALING). In our tests they cost more time on the graphics card than they saved. The update removes their files, and the download is about a third smaller. **RESOLUTION** and **ANTI ALIASING** are still there.

### Known

- IMPORT was tested with memory cards and files on the PC, not yet with a save straight from a real console or with a real USB drive. If yours is not found or not read, please tell us.
- FPS UNLOCK was not tested on a real screen above 60 Hz, while riding, or with AMD and Intel graphics cards.

Quick saves (F5) of older versions do not work in this one.

## [1.2.4](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.2.4), 2026-12-26

### New

- **RIGHT STICK** (OPTIONS, SETTINGS): the right stick moves the camera around you and up and down, slow, normal or fast. Off at first, as in the original.
- **FPS UNLOCK** (OPTIONS, GRAPHICS): the game moves in 60 steps a second. On, it draws the pictures between those steps too, as many as your screen shows (75, 120, 144, 240). Speed, timing and fights stay exactly the same. A PC that cannot make them all makes fewer; the game itself comes first. Off at first. On a screen of 60 there is more only with V SYNC off.

### Faster on the graphics card

- Most of the picture is now drawn by the part of the graphics card made for triangles. In open battle that takes about a quarter to a half of the time it took before (GeForce RTX 5080: 1.6 to 0.4 ms a picture at the lowest resolution, 2.5 to 1.4 ms at the highest). Castles gain little. Slower cards should notice it most; if you have one, please tell us.
- The setup prepares all of the new programs, so nothing has to be made while you play.
- It needs about 250 MB more memory on the graphics card.
- This is new and was tested on an NVIDIA card only. If something looks wrong since this version, close the game, write `card_drawing = off` as a line of its own into `recompdata\saves\keys.ini`, and the game draws as in 1.2.3. Please tell us, with the name of your graphics card.

### Known

- With FPS UNLOCK, a weapon that turns very far within one step can look thin for a single in-between picture. Colours and fades still change 60 times a second.
- Riding was not tested with the two new settings, and FPS UNLOCK not on a real screen above 60 Hz.

Quick saves (F5) of older versions do not work in this one.

## [1.2.3](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.2.3), 2026-12-26

### Fixed

- **Battle display in widescreen:** boxes such as the enemy's life bar, the mission line and army messages could end up in the middle of the screen, most of all with HUD SIZE at 75 % or 50 %. Every part now stays at its own edge, at every size, also with two players.
- **Heads of talking officers** no longer get wrong colours while they speak in battle.
- **Names and health bars over people** are centred over them again.
- **Lost voice lines:** now and then an officer's line stayed silent. The console's sound chip answered the game a moment too late, and the game took a voice that had just begun for one that was over. In our test 11 of 94 voices were lost before, none now.

### Slower PCs

- The help for slower PCs from 1.2.2 (soldiers far away are drawn simpler until the PC keeps up) now also steps in when the graphics card is what falls behind. Before, it only looked at the processor.
- The log now says what made a slow moment slow: the game, the drawing, the graphics card, or waiting for the drive or Windows. If the game slows down for you or the sound stops for a moment, please send it: that is still being looked into.

## [1.2.2](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.2.2), 2026-12-25

### Faster

- **Huge squads:** with SQUAD SIZE on HUGE, a crowd of more than a hundred soldiers could slow the whole game down. The soldiers' triangles are now made ready by several processor threads at once instead of one after the other. The same crowd on the test PC, without a speed limit: about 90 pictures a second, 68 before. Big battles and crowded castles gain too. (For processors with 6 threads or more.)
- **A safety net for slower PCs:** when the PC still cannot keep up with a crowd, soldiers far away are drawn simpler by themselves until it can, instead of the game going into slow motion. This also happens with TROOP DETAIL on ULTRA. A PC that keeps up sees no difference. With only eight slow processor cores the same crowd now runs at 58 to 60 pictures a second, 21 to 36 before.

## [1.2.1](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.2.1), 2026-12-24

### Fixed

- **Slowdown in crowded castles:** version 1.2 fixed the first seconds of Goemon Ishikawa's first stage, but a few steps on, with about a hundred guards in view, it still fell to around 50 pictures a second at the highest settings. It now stays at 60. One processor thread had too much to do; a second one now shares its work, also with DLSS and FSR.
- **Big battles** gain from the same change, on slower processors too.

If a battle is still slow on your PC, lower **TROOP DETAIL** on the first GRAPHICS page: HIGH and MEDIUM already help a lot.

## [1.2](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.2), 2026-12-24

This version is about speed, above all in castles, in big battles and on slower PCs.

### Faster

- **Castles:** guards behind walls were drawn in full although nobody could see them. They are left out until they come into view. At the start of Goemon Ishikawa's first stage a picture took 35 ms, now 10 (60 pictures a second need 16.7).
- **Big battles:** more of the drawing is spread over the processor's cores.
- **TROOP DETAIL**, new on the first GRAPHICS page: soldiers far away can be drawn simpler. ULTRA is the original look, and the start; MEDIUM is hard to tell from it, LOW is the fastest. The battles themselves stay exactly the same.
- **Quicker start, no stutter from shaders:** all shaders are ready before the game begins. They come with the download, and the setup prepares them for your graphics card.
- **Nothing is compiled while you play:** a few pieces of the game's code were still made ready during play, one of them with a pause of two seconds in a castle. All of it is now part of the setup.

## [1.1.1](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.1.1), 2026-12-24

### Fixed

- The game compiles a few small pieces of its code while it runs. When two of them started in the same millisecond, one could take away the other's files, and that piece then ran slower for the rest of the session.

## [1.1](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.1), 2026-12-24

### New

All of it is in the game's own **OPTIONS**, under **GRAPHICS**, and in RecompLauncher.

- **UPSCALING: NVIDIA DLSS 4.5 or AMD FSR.** Draws battles as fine as your screen, without jagged edges, whatever RESOLUTION says. The gauges and texts stay as they are. DLSS needs a GeForce RTX card, FSR any card with Direct3D 12. Off at first.
- **ANTI ALIASING:** FXAA or TAA, on the second page. It takes the place of SMOOTH EDGES.
- **V SYNC** can be switched off.
- **BUTTONS:** the game shows the buttons of an Xbox or a PlayStation controller. AUTO goes by the one you have plugged in.

### Fixed

- With Windows scaling above 100 % the game was drawn too small and then stretched by Windows, for example 1080p on a 4K screen at 200 %. It now uses every dot of the screen.

### Good to know

- Upscaling works in battles. It switches itself off when two players share the screen.
- Tested on one PC with a GeForce RTX 5080. Reports from AMD, Intel and older RTX cards are very welcome.
- The download is larger than before because of the files for DLSS and FSR.

## [1.0](https://github.com/Senoka/SW1-Complete-Edition/releases/tag/v1.0), 2026-12-24

The first release: Samurai Warriors and Xtreme Legends as one native Windows game, made on your PC from your own discs. Up to 224 soldiers on screen, squads of 10 or 20, 16:9 and up to 4K, a wider field of view, a higher camera, more view distance, 21 graphics effects, SKIP CASTLES, TURN LOCK off, and L1 to center the camera at any time.
