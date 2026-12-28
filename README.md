# Recomp Thunder — a native PC port of Rolling Thunder (static recompilation)

A static recompilation of Namco's arcade game *Rolling Thunder* (1986, Namco System 86) into
native C, with an SDL3 front end. The three programs on the original board — two Motorola 6809s
and a Hitachi HD63701 sound/input MCU — are disassembled by tracing tools and translated to C
instruction by instruction, then run together on a re-implementation of the board's video and
sound hardware.

**This repository contains no Namco code or data.** You need your own dump of the arcade ROMs
(MAME set `rthunder`, rev 3). The game is translated from them and compiled in memory each time it
starts, on your own PC, which takes a fraction of a second. No translated game code is in this
repository or in the downloads.

## Playing

Download the zip from [Releases](https://github.com/mistajista/Recomp-Thunder/releases), unpack it, run
`RecompThunder.exe` (64-bit Windows 10 or 11) and tell it where your ROMs are. Windows may warn about an
unknown publisher, because the program isn't signed.

The launcher takes a folder, or a zip such as MAME's `rthunder.zip`. Chips are recognised by their
contents, so file names don't matter; it must be revision 3. The place is remembered, and a `roms` folder
or `rthunder.zip` next to the program is found by itself. A path given as the first argument skips the
launcher.

## Status

- Boots, plays and sounds like the arcade game (YM2151 music, CUS30 wavetable, 63701X voice).
- Smooth frame pacing locked to the display (60 / 120 / 180 / 240 Hz), with adaptive audio resampling.
- Deterministic: with INPUT LOG on in the settings menu, a session's inputs are saved in `input_log.txt`,
  which replays it frame-exactly headless. It can be switched on after something went wrong: the log is
  always kept in memory, and what was played before is saved too. Please attach it to bug reports.
- Every recompiled 6809 instruction is cross-checked against an independent interpreter
  (`runtime/difftest6809.c`).
- Starts exactly as the arcade board: 4:3, no extras. Everything else is an option.
- True 16:9 widescreen (F5): the extra columns and sprites are drawn by re-running the game's own
  drawing code on a copy of the CPU, so game logic and timing are untouched. The title's control
  room is widened band by band (also on the splash screens between areas), a level's end walls
  at both ends are moved out to the 16:9 edges with the gap filled from the wall beside them, text screens are pillarboxed, the status display is spread to the edges, and the player's shots reach the
  16:9 edges (the one widescreen-only gameplay change). 4:3 mode runs the original program unchanged; the CPUs are only given extra time when a crowded frame needs it, so the game never slows down.
- In-game settings menu (Esc / F1, or Start + Select on a gamepad) in the arcade's own font:
  display mode, every DIP switch (mapped from the game's test screen, plus the board's hidden
  invincibility switch), and remappable keyboard
  and gamepad controls, saved to settings.ini.
- Planned: mod hooks.

## How it works

For the longer story, including what went wrong and how to do this with another game, see
[docs/PORTING_GUIDE.md](docs/PORTING_GUIDE.md).

1. During development, `tools/dis6809.py` and `tools/dis6301.py` traced the code from the
   reset/interrupt vectors, resolving ~160 jump tables (including tables of tables) and modelling the
   MCU BIOS's task block to resolve its handler calls. `tools/mkgamedata.py` keeps only the result:
   the addresses at which instructions start (`runtime/gamedata.h`), with our own patches.
2. At the start of the program, `runtime/gamecode.c` turns the instructions at those addresses in
   your ROMs into C, one `case` per original instruction inside a dispatch loop per CPU, and
   [TinyCC](https://github.com/TinyCC/tinycc) compiles that into memory. The original stack, jump tables and interrupt returns therefore behave
   exactly as on the board, and every instruction is a point where a CPU can yield.
3. `runtime/` provides the CPU helpers (flags, interrupts, HD63701 timer — following MAME's
   cores), the board (`machine.c`), video (`video.c`), audio (`sound.cpp`) and the SDL3 front end.
   The CPUs run interleaved in 4-cycle slices because the two 6809s synchronise through shared
   RAM with very little slack.

## Building

Requires MinGW-w64, the SDL3 MinGW development package, and checkouts of
[ymfm](https://github.com/aaronsgiles/ymfm) and [TinyCC](https://github.com/TinyCC/tinycc)
(commit `ec246b3` was used). No ROMs are needed to build.

```sh
tools/build_windows.sh <SDL3>/x86_64-w64-mingw32 <ymfm> <tinycc> out
```

After changing a tracer or `tools/patches.py`, make `runtime/gamedata.h` again from your ROMs with
`python3 tools/mkgamedata.py "$ROMS" runtime/gamedata.h`. `tools/gen6809.py` and `tools/gen6301.py` are the
original translators, which write the C to files for reading; `tools/check_gamecode.py` checks that the
one in the program writes exactly the same.

The launcher's picture and the icon are our own (`tools/launcher_art.py`).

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
- TinyCC (LGPL 2.1), used as a separate library, `libtcc.dll` — `third_party/TinyCC-LICENSE.txt`.
- winpthreads from mingw-w64 (MIT/BSD) — `third_party/winpthreads-LICENSE.txt`.
- SDL3 (zlib licence) — `third_party/SDL3-LICENSE.txt`.
- *Rolling Thunder* is © Namco (now Bandai Namco). This project is not affiliated with or endorsed by
  them and includes none of their code, graphics or audio.
