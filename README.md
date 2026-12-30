# Monster House Recomp

*Monster House* (GameCube, 2006) as a native program for Windows and Linux: the game's code
translated to C by [gcn-recomp](https://github.com/ethannicholas/gcn-recomp) and compiled,
with widescreen, mouse aim, a settings menu and more on top.

## How to play

1. Download `MonsterHouseRecomp-…-Windows-x64.zip` from
   [Releases](https://github.com/LilSunshineGames/Monster-House-Recomp/releases) and unzip it.
2. Start `MonsterHouseRecomp.exe` and choose your own disc image: the US GameCube version
   (GK5E78), as `.iso` or `.ciso`. Dolphin converts `.rvz` to `.iso`.
3. It makes the game out of your disc, with a compiler that it brings along. That takes 2 to 15
   minutes, once. From then on, the same program starts the game.

Windows may warn about a program it does not know: More info, Run anyway.

**There is no game here.** This repository has no code, art, sound or other data from the disc.
The game is built from your own copy of the US GameCube version, and what comes out contains the
game, so it is for you alone: please do not share it or ask for it.

A fan project, with no connection to Sony Pictures, THQ, Artificial Mind & Movement or Nintendo.

## State

Early, but playable. Every chapter's starting points load and can be played from the level
select. Nobody has reported a play-through from start to end yet, so expect bugs.

## What it adds

- Widescreen up to 21:9, with nothing missing at the sides and the HUD at the edges
- Up to 8 times the original resolution, and a field of view setting
- Mouse and keyboard, with strafing that uses the game's own lock-on steps
- Xbox, PlayStation, Switch and GameCube controllers, and hundreds of others; with several
  connected, the one you pick up plays
- The game's button icons show what you play with: your keys and mouse buttons, or your
  controller's own, by your own bindings; where the game wants the stick turned round and round,
  tapping left and right does it on a keyboard
- A controller that is not known: put its line in a `gamecontrollerdb.txt` beside `settings.txt`
- Free aim with a crosshair, up and down too (experimental, off by default)
- Controllers, with a Switch Pro Controller's buttons by their labels
- The logos at the start skipped
- A menu for all of it: Esc on the keyboard, - on a Switch Pro Controller, Back or Share on others
- Level select, for testing, under Debug

## Building it from the source

This is for working on it; to play, see the top. You need:

- Your own disc image of the US version (GK5E78), as `.iso` or `.ciso`. Dolphin converts `.rvz`
  to `.iso`.
- Git, CMake 3.20 or later, Ninja, Python 3 and a C++20 compiler
- On Linux, the development packages of OpenGL and SDL2, 2.24 or later. On Ubuntu 24.04 or
  Debian 12 (Ubuntu 22.04's SDL2 is too old), everything is
  `sudo apt install git cmake ninja-build python3 g++ libsdl2-dev libgl-dev`

Then:

    git clone --recursive https://github.com/LilSunshineGames/Monster-House-Recomp
    cd Monster-House-Recomp

### For Windows, from Linux or WSL

    python3 -m pip install ziglang==0.17.1
    tools/build-windows.sh /path/to/monsterhouse.iso

This makes `dist/monsterhouse.exe`. Copy `dist` where you like, put the disc image in its `rom`
folder and run it. Building with Visual Studio on Windows itself has not been tried.

### For Linux

    cmake -S . -B build -G Ninja -DGAME_ISO=/path/to/monsterhouse.iso
    cmake --build build --target monsterhouse
    build/monsterhouse /path/to/monsterhouse.iso

The first configure patches the toolkit (`patches/gcn-recomp.patch`). Settings go in
`settings.txt` and saves in `saves`, in the folder it is run from.

## Controls

| | Mouse and keyboard | GameCube |
|---|---|---|
| Move | W A S D | Control Stick |
| Turn, look | Mouse | Control Stick, C Stick |
| Shoot | Left click, Space | A |
| Lock on, look, open | Right click, F | X |
| Swing | V | R |
| Turn round | Middle click, Q | Z |
| B, Y | E, R | B, Y |
| Crouch | Left Ctrl | L |
| Pause | Enter | Start |
| Settings | Esc, F1 | |
| Full screen | F11, Alt+Enter | |

Everything can be changed under Settings > Controls. Strafing is there too, under Moving and
aiming; until it is on, A and D turn.

After a jump with the level select nothing is written to the save file until the game is started
again.

## Reporting a bug

Say where it was: Settings > Debug > Show where I am puts the chapter and rooms on the screen.
After a crash, add `data/monsterhouse.log`. If the sound breaks up, add
`data/saves/sound_log.txt`. Do not attach anything from the disc.

## What is where

- `src/prompts.cpp`: the game's button icons as keys, mouse buttons and other controllers' buttons
- `src/controllers.cpp`: which button is which on controllers SDL does not know, from the
  community's list by `tools/update_controllers.py`
- `src/monsterhouse.cpp`: this game's own additions, called from `recomp/patches.txt` or, for
  code that the game loads with its levels, found by its instructions
- `src/levels.inc`: the starting points for the level select
- `recomp/`: which functions the toolkit replaces, and the instructions patched
- `analysis/symbols.txt`: where the functions are, from
  [decomp-toolkit](https://github.com/encounter/decomp-toolkit)
- `setup/`, `tools/make_release.py`: the program for Windows that people download, and what packages
  it; `recomplauncher.json` tells [RecompLauncher](https://recomplauncher.com) how to use it
- `patches/gcn-recomp.patch`: changes to the toolkit. The main ones:
  - `interp.cpp`: an interpreter for the code in the level files, which is moved as it is loaded
    and cannot be translated ahead of time
  - `threads.cpp`, `mmu.cpp`: page faults and `tlbie` the way this game uses them
  - `render_gl.cpp`, `xf.cpp`: widescreen, the HUD, six bits of alpha in an RGBA6 frame (this
    game's shadows need it), and the 448 lines the game shows
  - `menu.*`, `overlay*`, `settings.*`, `mouse_look.*`: the settings menu and the controls
  - `dsp.cpp`, `audio.cpp`, `platform.cpp`: sound without pops, and even timing on Windows

## Thanks and licenses

[gcn-recomp](https://github.com/ethannicholas/gcn-recomp) by Ethan Nicholas does the hard part.
The code here is under the MIT license (`LICENSE`); see `THIRD_PARTY.md` for the rest.
Much of it was written with Claude, an AI model.
