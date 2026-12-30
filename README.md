# OpenFlare

An open reimplementation of the engine of *ShadowFlare* (Denyusha, 1998-2002) for Linux and Windows.
Project page: <https://mbaliver.github.io/openflare/> (English, português).

With every OpenFlare option off it plays as the original does: the same draws of the random numbers, pictures and sounds,
compared tick by tick with the original program. It also plays online with the original, as host or as guest. On top of
that it brings wide screens, borderless full screen, configurable keys and other options.

OpenFlare contains **no game data** (the 3DS package has the game's icon, three seconds of its music and a picture of its two heroes, for the HOME Menu). You need your own copy of ShadowFlare for PC. The first episode was released as freeware, and it is enough; episodes 2 to 4 load and play too (on the 3DS only a few of their areas were tried, mostly in an emulator).

## Play

1. Download the archive for your system from the Releases page and unpack it.
2. Start `OpenFlare.exe` (Windows 10 or later, 64 bits) or `OpenFlare` (Linux, 64 bits, glibc 2.35 or later).
3. The first time, choose the folder that has `ShadowFlare.exe` in it. If you put OpenFlare inside that folder, it does not ask.

Your characters stay in the game's own `Save` folder, in the original's format, and open in both. Make a copy of that folder
before you start. If OpenFlare says it cannot write there (`C:\Program Files`), copy the whole game folder to a place of your own.

Settings are kept in `%APPDATA%\OpenFlare` on Windows and `~/.local/share/OpenFlare` on Linux. To choose another copy of the game,
delete `openflare-game.cfg` there. An `openflare.cfg` in that folder is read too (see `openflare.cfg.example`).

Up to v0.1.0 the project was called OpenSF. Settings and characters from then are taken over the first time you start this version.

Windows may warn that the program is not signed.

## Layout

```
src/core/            portable engine: plain C11 + stdio, no platform headers
src/platform/sdl3/   PC front-end (SDL3)
tools/               command-line inspectors
docs/formats.md      what is known about the data files
site/                the project page
```

## Build

```sh
cmake -S . -B build && cmake --build build
```

Needs CMake ≥ 3.20, a C11 compiler (GCC or Clang; on Windows, MinGW-w64) and SDL3 (≥ 3.4) for the game and the viewers.
`.github/workflows/build.yml` has the exact steps of both releases. From Linux, the Windows version:

```sh
cmake -S . -B build-win -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres \
  -DCMAKE_EXE_LINKER_FLAGS=-static -DSDL3_DIR=SDL3-VERSION/x86_64-w64-mingw32/lib/cmake/SDL3   # SDL's "mingw" package
```

`ctest --test-dir build` needs no game data. The comparison with the original is in `tools/difftest`.

## Tools

```sh
# summary of a pattern, animation, map object, audio bank, or scenario .Mct file
build/sfinfo "$SF/Character/ENEMY/00000000/Animation.Njp"
build/sfinfo -v FILE                    # every frame, animation, object, clip, or spawn

# browse frames: arrows, PgUp/PgDn, Up/Down = palette, S = shadow
build/sfview "$SF/Player/Male/Animation00.Njp" "$SF/Player/Male/Animation00.Sdw"

# contact sheet PNG of frames FIRST.. (COUNT of them)
build/sfview --sheet out.png FILE [FIRST [COUNT]]

# play a character: Left/Right animation, Q/E facing, Space pause, +/- speed
P="$SF/Player/Male/Animation00"
build/sfanim "$P.Caf" "$P.Njp" "$P.Sdw"
build/sfanim --strip out.png ANIM "$P.Caf" "$P.Njp" "$P.Sdw"   # all frames x 8 facings

# walk a map: arrows or mouse drag, Shift = fast, O = objects, J = walkability overlay
build/sfmap "$SF" 3rd_1-1
build/sfmap --png out.png "$SF" 3rd_1-1 8 [judge]    # whole map, 1/8 size
build/sfmap --crop out.png "$SF" 3rd_1-1 X Y W H [judge]

# the game (OpenFlare in the releases). Without arguments: the title screen, as a player starts it.
# With a game folder: straight into a Scenario/<id>/ (default 00000001) or map name
# The game's own keys (its manual): left-click move/attack, SHIFT+left-click attack in
# place, right-click the selected spell (F1-F8) or attack (F9), R walk/run, CTRL run,
# B mine, S status, I items, N map (arrows scroll, Enter recentres), SPACE companion
# Active/Inactive.
# OpenFlare extras: arrows move, F12 save, F10 mute, -/= BGM volume, V/[VOL] volume menu,
# F11 next BGM, PgUp/PgDn previous/next scenario, Home weapon layer, J nav, O objects,
# mouse wheel previous/next spell, Ctrl + wheel camera zoom (switch in ESC > OpenFlare Options).
# All of these can be rebound in ESC > Key Bindings.
build/sfplay "$SF" [00000001]
build/sfplay --fps 144 --lang lang/pt_BR.txt --config openflare.cfg.example "$SF" 00000001
build/sfplay --save "$SF/Save/0000.Ssv" "$SF"       # start from an original save
build/sfplay --female "$SF"                          # a new game as the female character
```

## Status

- [x] RCLIB-L decompression
- [x] Sprite/tile pattern files (`.Njp`, `.Sdw`): all 484 shipped files parse
- [x] Animations (`.Caf`): all 170 shipped files parse; `sfanim` plays them
- [x] Map ground (`.Map`, `.Lst`, `.Gnd`) incl. walkability: all 165 maps load; `sfmap` shows them
- [x] Map objects (`.Obl`): all 165 maps load and render with shadows, tinting and depth sort
- [x] Walkability navigation, A* pathfinding, and playable movement/combat mockup (`sfplay`)
- [x] Audio banks (`.Voc`): all 9 shipped BGM/SFX banks parse; `sfplay` plays looping BGM and combat SFX (`.Anm` map layer is unused in shipped data)
- [x] Scenario map control (`Scenario.Mct`): all 36 scenarios parse; `sfplay` loads real spawns, NPCs, scenario objects (`Character/OBJECT/*`), enemies, BGM, portals, hover tooltips, and an interactive volume menu
- [x] Extensible foundations in `src/core/`: sub-pixel high-FPS camera (`cam`), localization string table (`i18n`, e.g. `lang/pt_BR.txt`), anchor-based UI layout (`ui_layout`), and external config (`cfg`, `openflare.cfg.example`)
- [x] Scenario scripts (`Scenario.Scs`): all 36 parse and `sfinfo -v` prints them as source (all 76 commands named); a script interpreter (`src/core/scr.c`) runs them in `sfplay`: NPC conversations follow quest state, menus work, quest/save flags change, scripted item and gold drops appear, zones and scenario changes are script-driven
- [x] Scripted objects: chests open and drop their loot, `SETACTIVE` shows and hides objects, `[EXECFUNCTION]`, `[ONJUDGE]` and `[ENEMYDEAD]` blocks run, floating `MESSAGEBOX` labels
- [x] Shops with the real stock tables, engine buy/sell/repair prices, item instances (rolled attributes, durability, identified flag)
- [x] Chest and enemy loot from the real drop tables; gold drops
- [x] Combat with the enemies' own stat blocks: hit rolls, damage, experience, level-ups with class growth
- [x] Warp gate list, script sounds, floor-layer objects
- [x] Inventory as the game keeps it: 11 equipment slots, 9x4 backpack, 4x2 belt, gold piles; click gear to take it off, wheel or PageUp/PageDown to scroll
- [x] Saving (`F12`), for loaded and new characters: back to the `openflare*.Ssv` the game was started from, else to a new one, or to `--save-out FILE`; never over the original game's saves. Resume with `--save`
- [x] Enemy behaviour from `System/Game/Parameter/Control.aid`: waiting, wandering, chasing, retreating, melee attacks and stagger rolls
- [x] The game's own bottom bar: HP and MP tubes, level, a clickable potion belt with item icons, and ITEM opens the inventory
- [x] The game's item window (9x4 backpack, item icons, equipment over the silhouette) and speech balloons over the speaker, as in the original, that grow with the text
- [x] Original-style HUD touches: area name, enemy name tag, and the compass from `Player/Common/compasses.Njp`
- [x] ESC menu in the original's style (also opened by the bar's MENU): window or fullscreen, 4:3 / 16:10 / 16:9 / 21:9, window size, volumes, save and exit; remembered in `openflare-video.cfg`
- [x] Key Bindings page in the ESC menu: every hotkey, two inputs each (keys, wheel, horizontal wheel, mouse buttons 3-5, with Ctrl/Shift/Alt), clash warning, defaults; kept in `openflare-keys.cfg`
- [x] The game's STATUS window (`C` or the bar's STATUS) with the character's values
- [x] The game's trade window: a paged 9x9 grid of icons (wheel or PageUp/PageDown), name and price on hover
- [x] The warp gate's own window (paged list), the EXP gauge above the bar and the game's arrow cursor
- [x] Bowgun bolts and enemy missiles; spells for enemies and the player (right click, F1–F9 quick slots, MP)
- [x] The ten storage tabs; the companion (follows, fights, levels with the player's gear bonuses)
- [x] Scenario effects and traps (steam/flame jets, shooters)
- [x] Item database and tables (`Item.Ibn`, `Table.Tbd`): 2,860 items and 138 tables parse; `sfplay` has ground drops, an inventory panel and equipment that changes the player's sprite layers
- [x] Saved games (`Save/NNNN.Ssv`): the container, checksum and structure are decoded (validated on one real save); `sfplay --save FILE` starts in the save's scenario with its equipment and max HP
- [x] Elemental levels (the affinities), armor wear, the female character (`--female`)
- [x] Rain and full-screen pictures (the epilogue)
- [x] The automap (N): explored masks read and written in the game's format
- [x] The blackjack table behind `STARTCARDGAME` (unused by the shipped scripts; `--crop-card TICKS HITS` plays it)
- [x] OpenFlare's own options (ESC > OpenFlare Options), each marked by what it does in a network game: *soft* ones work, also with players of the original; *hard* ones only with "Hard Mods in Network Games" on (off by default) and the same hard ones on for every player; *solo* ones are off there
- [x] Network play with the original, both ways: a host and up to three guests (`docs/net-design.md`)
- [x] Chapters 2 to 4: all 209 maps load and play, compared with the original in 314 scenes, boss fights, scripted objects and chests among them
- [ ] Nobody has played the whole campaign from end to end yet
- [ ] 3DS front-end: in beta, branch `3ds` (tested on a New 2DS XL, also at the first model's clock and memory); not tried on a first model yet

## Ground rules

OpenFlare is written from an understanding of the file formats and of the
original engine's behaviour. Decompiler output is studied, never pasted.

## Licence

Copyright (C) 2026 [MBaliver](https://github.com/MBaliver). GPL-3.0, see `LICENSE`. The releases carry SDL3, under its own zlib licence. *ShadowFlare* and its data belong to their
owners; this project is not affiliated with them.

## 3DS (beta)

The package and how to install it: <https://mbaliver.github.io/openflare/3ds/>.

The game itself runs: the same source as on the PC, over a small stand-in for SDL (`src/platform/3ds/sdl3ds.c`), drawn by the GPU
(`gpu.c`), with the pictures unpacked as they are needed. The target is the first model (268 MHz, 80 MB asked of the system); a New one gets a faster clock
and keeps all of a map's files in memory. Measured on a New 2DS XL, in a field of 125 enemies: 59 pictures a second; at the
first model's clock and memory 28 to 30, 10 to 15 ms of drawing each, the worst ones 11 to 50 while a new animation is read
from the card.

Needs devkitPro with `3ds-dev`, and the SDL3 headers of the PC:

```
cmake -B build3ds -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/3DS.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build3ds                  # openflare.3dsx (the game), sf3ds.3dsx (a map viewer that shows costs)
TOOLS_3DS=DIR GAME=DIR sh tools/3ds-cia.sh   # openflare.cia, with makerom and bannertool from the first; GAME, a copy of ShadowFlare, gives its icon, music and banner (this needs PYCGFX=DIR too)
```

Copy your game's folder to `sdmc:/3ds/openflare/ShadowFlare`. Sound needs `sdmc:/3ds/dspfirm.cdc`. What a picture costs goes to
`sdmc:/3ds/openflare/log.txt`. An `args.txt` beside it is a command line for tests; `--first-model` in it gives a New model the
clock, the memory and the caches of the first one.

On the title's screens the bottom one has the buttons, the six games or the two characters to touch; or the D-pad (or the
circle pad) chooses, A or START is Enter, B goes back. The system's keyboard asks for the name, and for how much gold to take
off a pile. A game is always a single player's: there is no network yet.

The top screen shows the world, with its names and messages. The bottom one is a panel made of the game's own art: the bar with
HP and MP, the map around the player, experience, the windows' buttons, the eight spell slots with the plain attack, and the
belt. A touch uses what it is on: the companion's gauge makes it fight or wait, the crossed swords are the increased power, the
map opens the large one, which fills the screen while the game goes on: a finger drags it, *Centre* brings it back over the
player, SELECT or its cross shuts it. The landmine has a button on the map while there are any.
An open window has a page of its own there, made of the window's own pieces, whole and without scrolling: items, shops and
storages, status, magic, special items, missions, the menu, its options, the gate's list, the dyes, the card table and the help,
which lists these buttons. What an item, an element or a spell
is comes up on the top screen. A tap takes an item or puts it down, two taps wear, use, buy or sell it, a touch that rests only
reads it, and it can be dragged; R and a tap is the right click, which splits a pile of gold. A tap on a spell gives it a slot. A shop's shelf and the items are two pages: the plate with the
other's name, or L, turns them, and so does an item held on that plate. A spell is dragged to its quick slot.
What people say is there too, with a plate for each answer: a touch or the D-pad and A; the top screen marks who speaks. The
story's full pictures go down the top screen by themselves (up on the circle pad goes back to their beginning).

| | In the world | With a window open |
|---|---|---|
| Circle pad | walk | move an arrow freely over the page (a talk: choose the answer) |
| A | act on the nearest thing: attack, talk, use, pick up; a click at the arrow once the C stick has moved it | use or wear the item in the frame, press a plate; put down what the hand holds (a talk: go on, take the answer) |
| X | pick up the nearest item | take the item in the frame, or put it down |
| Y | the chosen spell (or attack) at the nearest enemy, or at the arrow | right click at the arrow |
| B | run / walk; closes the map | back |
| L | next spell | the other page or window (items and special items, status and magic) |
| D-pad (R held) | belt 1 to 4 (5 to 8) | a frame from cell to cell, slot to slot and button to button |
| Touch (R held) | the panel | left (right) click there |
| START (R held) | menu (help) | |
| SELECT (R held) | map (missions) | |
| R + X, Y, B | items, the other weapons, the power mode | |
| R + A, L | companion active / inactive, plain attack | |
| ZL, ZR (R held) | items, status (special items, magic) | |
| C stick | show and move the arrow, until the player walks | move the arrow |
