# Recomp Thunder — a native PC port of Rolling Thunder (static recompilation)

A static recompilation of Namco's arcade game *Rolling Thunder* (1986, Namco System 86) into
native C, with an SDL3 front end. The three programs on the original board — two Motorola 6809s
and a Hitachi HD63701 sound/input MCU — are disassembled by tracing tools and translated to C
instruction by instruction, then run together on a re-implementation of the board's video and
sound hardware.

**This repository contains no Namco code or data.** You need your own dump of the arcade ROMs
(MAME set `rthunder`, rev 3). The recompiled C (`build/`), the disassembly listings and any
built executables are derived from those ROMs and are deliberately excluded (see `.gitignore`).

## Status

- Boots, plays and sounds like the arcade game (YM2151 music, CUS30 wavetable, 63701X voice).
- Smooth frame pacing locked to the display (60 / 120 Hz), with adaptive audio resampling.
- Deterministic: every session records `input_log.txt`, which replays frame-exactly headless.
- Every recompiled 6809 instruction is cross-checked against an independent interpreter
  (`runtime/difftest6809.c`).
- True 16:9 widescreen (F5): the extra columns and sprites are drawn by re-running the game's own
  drawing code on a copy of the CPU, so game logic and timing are untouched. The title's control
  room is widened band by band (also on the splash screens between areas), a level's end walls
  at both ends are moved out to the 16:9 edges with the gap filled from the wall beside them, text screens are pillarboxed, the status display is spread to the edges, and the player's shots reach the
  16:9 edges (the one widescreen-only gameplay change). 4:3 mode is frame-exact to the arcade.
- In-game settings menu (Esc / F1, or Start + Select on a gamepad) in the arcade's own font:
  display mode, every DIP switch (mapped from the game's test screen, plus the board's hidden
  invincibility switch), and remappable keyboard
  and gamepad controls, saved to settings.ini.
- Planned: mod hooks.

## How it works

1. `tools/dis6809.py`, `tools/dis6301.py` trace the code from the reset/interrupt vectors,
   resolve ~160 jump tables (including tables of tables), and model the MCU BIOS's task block
   to resolve its handler calls.
2. `tools/gen6809.py`, `tools/gen6301.py` emit one `case` per original instruction inside a
   dispatch loop per CPU. The original stack, jump tables and interrupt returns therefore behave
   exactly as on the board, and every instruction is a point where a CPU can yield.
3. `runtime/` provides the CPU helpers (flags, interrupts, HD63701 timer — following MAME's
   cores), the board (`machine.c`), video (`video.c`), audio (`sound.cpp`) and the SDL3 front end.
   The CPUs run interleaved in 4-cycle slices because the two 6809s synchronise through shared
   RAM with very little slack.

## Building

Requires Python 3, a C/C++ compiler, SDL3 and [ymfm](https://github.com/aaronsgiles/ymfm).

```sh
ROMS="path/to/rthunder"            # your own ROM dump
python3 tools/gen6809.py cpu1 "$ROMS" build
python3 tools/gen6809.py cpu2 "$ROMS" build
python3 tools/gen6301.py "$ROMS" build
```

Windows build, cross-compiled with MinGW-w64 (SDL3 MinGW dev package):

```sh
CC=x86_64-w64-mingw32-gcc CXX=x86_64-w64-mingw32-g++
SDL=<SDL3>/x86_64-w64-mingw32 Y=<ymfm>/src
$CC -O1 -Iruntime -c build/cpu1_rec.c build/cpu2_rec.c build/mcu_rec.c   # large; ~1 min each
$CC -O2 -Iruntime -c runtime/machine.c runtime/video.c runtime/romset.c
$CC -O2 -Iruntime -I$SDL/include -c runtime/main_sdl.c runtime/menu.c runtime/crt.c runtime/launcher.c
x86_64-w64-mingw32-windres -Iruntime runtime/app.rc app.o
$CXX -O2 -std=c++17 -I$Y -Iruntime -c runtime/sound.cpp $Y/ymfm_opm.cpp
$CXX -o RecompThunder.exe main_sdl.o menu.o crt.o launcher.o romset.o app.o machine.o video.o sound.o ymfm_opm.o cpu1_rec.o cpu2_rec.o mcu_rec.o \
     -L$SDL/lib -lSDL3 -lole32 -luuid -lshell32 -lcomctl32 -lgdi32 -mwindows -static-libgcc -static-libstdc++
```

The launcher asks for your ROMs when the game starts: a folder, or a zip such as MAME's `rthunder.zip`.
Chips are recognised by their contents, so file names don't matter; it must be revision 3. The place is
remembered, and a `roms` folder or `rthunder.zip` next to the executable is found by itself. A path given
as the first argument skips the launcher. The launcher's picture and
the icon are our own (`tools/launcher_art.py`).

`runtime/headless.c` builds the same machine without a window for testing: it writes
frames and audio and can replay an `input_log.txt`.

## Controls

Arrows move · Z / Left Ctrl shoot · X / Left Alt jump · 5 coin · 1/2 start · P pause · F3 reset ·
F4 arcade / square pixels · F5 16:9 / 4:3 · F11 fullscreen · F6 CRT filter · F12 screenshot · Esc or F1 settings menu. Gamepads are supported.

## Credits and licences

- This project: BSD-3-Clause, © mistajista (`LICENSE`).
- Made by mistajista (ideas, direction, play-testing) together with Claude, Anthropic's AI (code and artwork).
- Hardware behaviour follows MAME's BSD-3-Clause sources — see `third_party/MAME-NOTICE.txt`.
- YM2151 emulation: ymfm by Aaron Giles (BSD-3-Clause) — `third_party/ymfm-LICENSE.txt`.
- SDL3 (zlib licence) — `third_party/SDL3-LICENSE.txt`.
- *Rolling Thunder* is © Namco (now Bandai Namco). This project is not affiliated with or endorsed by
  them and includes none of their code, graphics or audio.
