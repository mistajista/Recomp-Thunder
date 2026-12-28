# How this port was made, and how to make another

What we learned turning the ROMs of a 1986 arcade board into a native, widescreen PC game. It is for anyone
trying the same with another game, and for an AI assistant picking up this one. Read the README first for
what the pieces are.

Places in the code are given as `file: name`. No game code is quoted here, and none should be added.

## The order that worked

1. Identify the board and check the dumps.
2. Trace the code: find every instruction and every way of reaching it.
3. Translate it to C and get it to boot without a window, sound or input.
4. Prove the CPUs right before looking at pictures.
5. Video, then sound, each compared with a known good source.
6. A window, with input recording from the first day.
7. Only then change things: widescreen, options, extras.
8. Release without any of the game in it.

The two habits that paid off most were **recording every play session** and **measuring before fixing**.
Most of what follows comes back to one of them.

## 1. Finding all the code

A static recompiler can only translate the code it knows about. Scanning a ROM from top to bottom fails,
because data and code are mixed. Follow the program instead: start at the reset and interrupt vectors and
trace every branch and call (`tools/dis6809.py`, `tools/dis6301.py`).

- **Jump tables are the real work.** A traced program stops at every computed jump. This one has about 160
  tables, some of them tables of tables. Recognise how the program builds the address, read the table, and
  stop where its entries stop making sense or where known code begins.
- **Small operating systems hide code.** The sound chip's internal ROM runs tasks from a block in memory, so
  its handlers are never called directly. That block had to be modelled before the tracer could see them.
- **Look at the gaps.** `tools/gaps.py` lists what was never reached. Each gap is data or a missed table.
- **Make a miss loud.** Every `switch` has a default that reports the address (`bad_pc`). If play ever gets
  somewhere untraced, you get a number to investigate instead of a strange bug.

## 2. Translating

Each original instruction becomes one `case` in a big loop, one loop per CPU. The original program counter
picks the case.

- **Don't try to rebuild functions.** Old assembly jumps into the middle of routines, plays with the return
  address and returns from interrupts. With one case per instruction, all of that simply works.
- **Every instruction can be a stopping point.** The two main CPUs here talk through shared memory with
  very little slack, so they run in turns of 4 cycles, as MAME does for this game.
- **Count cycles.** Timing is behaviour. Use the counts in the CPU's data sheet or in MAME's cores.
- **Patches are data** (`tools/patches.py`): an address, a switch, and a new number or a few lines of C.
  Every one can be turned off, so the original program is always one setting away.

## 3. Proving it

- **Test the CPUs on their own.** `runtime/difftest6809.c` runs every translated 6809 instruction
  against a separately written interpreter with random registers and memory. That removes a whole class of
  doubt later.
- **Everything is deterministic.** The machine takes the settings and one word of input per frame, and nothing
  else: no clock, no random numbers from outside. So a list of inputs replays a session exactly.
- **Record every session.** The game keeps a log of the settings and each change of input. It stays in memory,
  and the settings menu can save it to `input_log.txt` even after something has gone wrong.
  "The door on level 5 is wrong" becomes a replay that stops on the right frame.
- **Compare checksums, not impressions.** `runtime/headless.c` replays logs with no window and can print a
  checksum of memory for each frame. After any change that shouldn't alter the game, replay every log and
  compare memory, picture and sound with the previous build. A difference names the first frame it happens.

## 4. Video and sound

- MAME's source is the best description of the hardware that exists. Check its licence for each file, and
  keep the notices.
- Copy the odd rules exactly. Here, a sprite keeps its pixels even where a layer hides it, so a later
  sprite can't be drawn there. Signs came out wrong until that was right.
- Use a proven sound chip emulator (ymfm here) instead of writing one.
- If something "sounds wrong", compare numbers with a second emulator before changing anything. When the
  drums seemed too loud, the levels turned out to match, and nothing was changed.

## 5. Widescreen for a game that never expected it

The tempting way is to change the game's screen size. Don't: that changes its timing, and object lists and
scrolling fall apart. What worked was leaving the game alone and **running its own drawing code a second
time on a copy of the CPU** (`machine.c: ws_run`):

1. When one of the game's drawing routines returns, copy the CPU.
2. Run the same routine on the copy, pointed at the columns just off screen.
3. Keep the tiles it drew in a display-only copy of video memory, then put everything else back.

The game never notices. The sprite list is made the same way, with the off-screen limits moved out.

Expect these problems:

- **The map ends.** Beyond a level's edge there is nothing to draw. The end wall is moved out to the edge of
  the picture and the gap filled from the wall beside it (`video.c: build_margin_map`).
- **Things happen just off screen.** Characters appeared, froze and vanished at the old edge, now in plain
  view. Those limits had to move, which is a small change to the game itself, made only in widescreen.
  It also gives the original CPUs more to do, and they can run out of time in crowds. The answer was extra
  CPU time for unfinished frames (`machine.c: overtime`).
- **What is drawn and what is solid can differ.** Once a wall is drawn somewhere else, bullets hit thin air.
  Collisions near a moved wall must look things up where it is now drawn.
- **Every other screen needs a decision.** Titles, high scores and text screens were each widened or framed.

## 6. Options

If a change alters how the game plays, make it a setting, off at first, and give the menu one button that
puts everything back to the arcade's behaviour. People who want the original can trust it, and you can be
bold with the extras. Put the settings in the input log too, or replays won't match.

## 7. A release with none of the game in it

Translated code is still the game's code. An `.exe` with it compiled in contains the original program in
another form, so sharing it shares the game. Leaving the ROM files out is not enough.

Here the program is made on the player's PC:

- `runtime/gamedata.h` holds only the addresses where instructions start, and our own patches. That is the
  result of all the tracing, without any of the code.
- `runtime/gamecode.c` reads the instructions at those addresses in the player's ROMs, writes C, and has
  [TinyCC](https://github.com/TinyCC/tinycc) compile it in memory. It takes about a tenth of a second.
- `tools/check_gamecode.py` checks that it writes exactly what the development tools write.

Before publishing, search the program and every file in the repository, history included, for pieces of the
ROMs. Leave out screenshots, recordings and disassembly too. This is how we approached it, not legal advice.

Things to know about TinyCC:

- It hardly optimises. Our first version took nearly twice as long per frame as one built with GCC. Two
  changes recovered most of that: jumping through a table of labels (`goto *table[pc]`) instead of a large
  `switch`, which it turns into a search; and leaving the CPU helper functions in the main program, built by
  GCC, for the generated code to call.
- Using a 64-bit address directly as a constant, `*(int *)0x7FF6...`, read the wrong place. Put the address
  in a `static` pointer first.
- On Windows, outside variables are a problem in memory builds. Passing their addresses avoids it.
- It is LGPL: ship it as a separate library, with its licence and an offer of the source.

## 8. Smooth at 120 Hz

A light game can still stutter. This took several rounds, and fixing one cause uncovered the next.

**Measure on the machine that stutters.** We added a recorder that notes every late screen update and
how long each step took, kept in memory and written at the end. Three separate causes came out of it:

1. **Too much work in one refresh.** At 120 Hz there are 8.3 ms, and working out a frame and drawing it
   sometimes took longer. (A PC probably drops to a slower speed for a game this light, which doesn't help.)
2. **Late updates exactly every 22 refreshes.** SDL's Direct3D 11 renderer creates and frees a texture for
   every `SDL_UpdateTexture`. That came to about 16 MB every 11 game frames, which fits the driver stopping
   to clean up. Reusing a few textures ended it (`runtime/upload.c`).
3. **Then every 204 refreshes.** This fitted the vertices of the curved CRT filter: 64 MB every 102 frames.
   A smaller mesh cut that to a quarter.

The step that mattered most was simpler. When the screen's rate is a multiple of the game's, **present once
per game frame with a vsync interval of 2**, instead of showing the same picture twice. Every pause then has
two refreshes to hide in. The last test had 1 late update in 5,196.

Also worth knowing:

- **Look for a beat.** If the gaps between hitches share a common factor, something is filling up at a fixed
  rate. Multiply that interval by the bytes sent per frame. A round number of megabytes is a strong clue.
- Lock to the display when its rate is close to a multiple of the game's, and let the sound's speed drift by
  a fraction of a percent to match. Change it very slowly, or the pitch wobbles.
- After one missed refresh, do nothing. Jumping a frame to catch up is more visible than the miss.
- `SDL_FlushRenderer` in SDL 3.4 makes the Direct3D 11 renderer forget that blending is on. "No blending" is
  then ignored, and layers that should replace each other add up. It showed as a washed-out picture.
- Connecting a controller can stop the main loop for a third of a second.
- Test on the renderer players use. The washed-out picture was missed because the tests ran on another one.

## 9. Working with an AI assistant

Most of the code was written by Claude, with a person directing and playing. What made that work:

- **The player's eye finds what tests can't.** Checksums prove nothing changed. They can't say that a wall
  looks odd or a jump feels late.
- **Reports need a moment, not a diagnosis.** "Level 5, by the fence, just now" plus the input log is
  usually enough to find it.
- **Ask for the evidence.** A guess that sounds right is easy to produce. A replay, a count or a timing that
  agrees with it is what makes it a finding.
- **Say when nothing is wrong.** Some reports led to no change, because the measurements matched the arcade.

## Starting another game

Some of this carries over. The 6809 and HD63701 tools are generic apart from the tables of this game's
special cases, and the recording, replay, pacing, upload, launcher and CRT code know little about the game.
The board, video and widescreen parts are specific to Namco's System 86 and to Rolling Thunder.

Before starting, ask: is there a good emulator to compare with? Is the whole program in ROM, or is code
loaded or changed while it runs? Does the game build its own code? The last two make static translation much
harder. Home computers such as the Amiga are harder than arcade boards for the same reason, and because
games there often time themselves against custom chips.

### Not done yet

- A Mac version. TinyCC's support for the target and the system's rules on running generated code need
  checking first.
- Hooks for mods.
