"""Run-time switchable patches applied by the recompilers.

Each entry: address -> (switch, kind, data)
  kind 'imm':  replace the instruction's immediate value: data = (old, new)
  kind 'c':    C code to run instead of the instruction's body
  kind 'pre':  C code to run before the instruction (the original still runs)
The patched form is used when the named global switch is non-zero.
"""

# Widescreen: the game itself is left completely unmodified (same code paths, same timing).
# After each of its own background-drawing calls returns, the runtime runs the same routine
# on a copy of the CPU, aimed at the extra columns beyond its 44-column window, with the
# cycles not counted and all state other than the new tiles restored (runtime/machine.c,
# rt_ws_hook). Hook sites:
WIDESCREEN = {
    'cpu1': {
        # Optional (settings menu): a new game starts at any area. As the game finishes a new
        # player's record (U = 5480 or 54A0; last field stored at 9CE7), set its story/area fields.
        # Optional (settings menu): quick controls. The game's input decoder (82C1) reads the controls
        # from a record the input chip fills in; by the time a press gets through it is 2 frames
        # old. Put the controls as they are right now in that record while the decoder reads it.
        0x82CA: ('rt_quick', 'pre', 'rt_quick_input(c);'),
        0x82F9: ('rt_quick', 'pre', 'rt_quick_input_end(c);'),
        0x8311: ('rt_quick', 'pre', 'rt_quick_input_end(c);'),
        0x8319: ('rt_quick', 'pre', 'rt_quick_input_end(c);'),
        0x8321: ('rt_quick', 'pre', 'rt_quick_input_end(c);'),
        # Optional (settings menu): infinite lives. Runs after each death, before the game saves the
        # player's record and checks for game over: give the life back.
        0xA1B0: ('rt_infinite_lives', 'pre', 'rt_give_life();'),
        0x9CEA: ('rt_start_area', 'pre', 'rt_set_start_area(c);'),
        0xB88E: ('rt_fence', 'pre', 'rt_fence_jump(c, 0x04);'),   # optional fence fix, see cpu2 below
        0xBF8B: ('rt_fence', 'pre', 'rt_fence_refuse(c);'),
        0xCE1B: ('rt_fence', 'pre', 'rt_fence_refuse(c);'),
        0xA62F: ('rt_widescreen', 'pre', 'rt_ws_hook(c, 0xA62F);'),   # area start: after each row (BSR A63F)
        0xB1EF: ('rt_widescreen', 'pre', 'rt_ws_hook(c, 0xB1EF);'),   # column scrolled in on the right (BSR B237)
        0xB228: ('rt_widescreen', 'pre', 'rt_ws_hook(c, 0xB228);'),   # column scrolled in on the left (BSR B237)
        0xB31F: ('rt_widescreen', 'pre', 'rt_ws_hook(c, 0xB31F);'),   # row scrolled in (BSR B36E)
        0xB35F: ('rt_widescreen', 'pre', 'rt_ws_hook(c, 0xB35F);'),   # row scrolled in, other direction
    },
    # Sprites: the game drops object pieces more than ~32 px outside the 288 px screen when it
    # builds the sprite list. After it finishes the list (RTS of sub_848B), the runtime rebuilds
    # it on a copy of the sub CPU into a display-only copy of sprite RAM, with these limits
    # widened by 64 px each side (active only inside that copy: rt_clone).
    'cpu2': {
        0x849A: ('rt_widescreen', 'pre', 'rt_ws_hook2(c, 0x849A);'),
        # display-only list: note which object each sprite belongs to (half-pixel scrolling)
        0x8347: ('rt_clone', 'pre', 'rt_sprite_owner(c);'),
        0x83D7: ('rt_clone', 'pre', 'rt_sprite_owner(c);'),
        0x8425: ('rt_clone', 'pre', 'rt_sprite_owner(c);'),
        0x8380: ('rt_clone', 'imm', (0x0140, 0x0180)),   # piece routine 8343: x < 320 -> x < 384
        0x8386: ('rt_clone', 'imm', (0xFFE0, 0xFFA0)),   #                     x >= -32 -> x >= -96
        0x839F: ('rt_clone', 'imm', (0x0140, 0x0180)),   #   (mirrored objects)
        0x83A5: ('rt_clone', 'imm', (0xFFE0, 0xFFA0)),
        0x8455: ('rt_clone', 'imm', (0x011F, 0x015F)),   # piece routine 8423: x <= 287 -> x <= 351
        0x845B: ('rt_clone', 'imm', (0xFFE1, 0xFFA1)),   #                     x >= -31 -> x >= -95
        0x83E8: ('rt_clone', 'imm', (0xFE00, 0xFA00)),   # piece routine 83D5 (x in 1/16 px): -32 -> -96
        0x83EE: ('rt_clone', 'imm', (0x1400, 0x1800)),   #                                    320 -> 384
        # Gameplay change (widescreen only): the player's shots are removed at x >= 288 px or
        # x < -16 px (sub_D410); widen to the 16:9 edges (336 / -64) so they cross the whole view.
        0xD42B: ('rt_widescreen', 'imm', (0x1200, 0x1500)),
        0xD416: ('rt_widescreen', 'imm', (0xFF00, 0xFC00)),
        # Gameplay change (widescreen only): characters (the 0430 table) are hidden and frozen more
        # than 48 px outside the 288 px screen and deleted more than 112 px outside it; in 16:9 the
        # hiding line is the picture edge itself, so characters vanished at the edge and were deleted
        # (and replaced by new ones) just past it. Both lines move out by the 48 px the view grew.
        0x866A: ('rt_widescreen', 'imm', (0x1500, 0x1800)),   # hide/freeze line
        0x8670: ('rt_widescreen', 'imm', (0xFD00, 0xFA80)),   # hide/freeze line (left: -88 px, inside the extra floor columns)
        0xB2E2: ('rt_widescreen', 'imm', (0x1500, 0x1800)),   # hide/freeze line
        0xB2E8: ('rt_widescreen', 'imm', (0xFD00, 0xFA80)),   # hide/freeze line (left: -88 px, inside the extra floor columns)
        0xB32D: ('rt_widescreen', 'imm', (0xFD00, 0xFA80)),   # hide/freeze line (left: -88 px, inside the extra floor columns)
        0xB336: ('rt_widescreen', 'imm', (0x1500, 0x1800)),   # hide/freeze line
        0xB352: ('rt_widescreen', 'imm', (0x1500, 0x1800)),   # hide/freeze line
        0xB358: ('rt_widescreen', 'imm', (0xFD00, 0xFA80)),   # hide/freeze line (left: -88 px, inside the extra floor columns)
        0xAE05: ('rt_widescreen', 'imm', (0x1900, 0x1C00)),   # delete line
        0xAE1A: ('rt_widescreen', 'imm', (0x1900, 0x1C00)),   # delete line
        0xAE45: ('rt_widescreen', 'imm', (0xF900, 0xF600)),   # delete line
        0xAE5A: ('rt_widescreen', 'imm', (0xF900, 0xF600)),   # delete line
        0xAECD: ('rt_widescreen', 'imm', (0x1900, 0x1C00)),   # delete line
        0xAEEA: ('rt_widescreen', 'imm', (0x1900, 0x1C00)),   # delete line
        0xAF1D: ('rt_widescreen', 'imm', (0xF900, 0xF600)),   # delete line
        0xAF3A: ('rt_widescreen', 'imm', (0xF900, 0xF600)),   # delete line
        0xAFAD: ('rt_widescreen', 'imm', (0x1900, 0x1C00)),   # delete line
        0xAFCA: ('rt_widescreen', 'imm', (0x1900, 0x1C00)),   # delete line
        0xAFFD: ('rt_widescreen', 'imm', (0x1900, 0x1C00)),   # delete line
        0xB01A: ('rt_widescreen', 'imm', (0x1900, 0x1C00)),   # delete line
        # characters walking (sub_9497) are deleted once they pass 32 px outside the 4:3 screen:
        # 32 px outside the 16:9 picture instead (title and between-area screens use this too)
        0x949D: ('rt_widescreen', 'imm', (0x1400, 0x1700)),
        0x9511: ('rt_widescreen', 'imm', (0xFE00, 0xFB00)),
        # characters knocked back when shot are removed when they pass the screen edge (+32 px)
        0xBF70: ('rt_widescreen', 'imm', (0x1400, 0x1700)),
        0xBF95: ('rt_widescreen', 'imm', (0xFE00, 0xFB00)),
        0xBFCC: ('rt_widescreen', 'imm', (0x1400, 0x1700)),
        0xBFF5: ('rt_widescreen', 'imm', (0xFE00, 0xFB00)),
        0xC06C: ('rt_widescreen', 'imm', (0x1200, 0x1500)),
        0xC096: ('rt_widescreen', 'imm', (0xFE00, 0xFB00)),
        # characters only fire while on the screen (-16..304 px): include the 16:9 sides
        0x9A64: ('rt_widescreen', 'imm', (0xFF00, 0xFC00)),
        0x9A6A: ('rt_widescreen', 'imm', (0x1300, 0x1600)),
        # Optional (settings menu): infinite bullets. A shot adds 9999 (BCD, so minus one) to the
        # pistol (16CA) or machine-gun (16CC) count; add nothing instead.
        0xA318: ('rt_infinite_ammo', 'imm', (0x9999, 0x0000)),
        0xA688: ('rt_infinite_ammo', 'imm', (0x9999, 0x0000)),
        # Widescreen moves the walls at a level's ends outwards: when the game looks up the tile a shot
        # touches (sub_D477, ADDD 10,X), look where that wall is drawn, so sparks don't hang in mid-air.
        0xD47E: ('rt_widescreen', 'c', 'rt_shot_x(c);'),
        # Optional (settings menu): shots stop at a level's exit. In the arcade they fly on over the doorway.
        # sub_D410 moves a shot and answers "hit something solid" in B: let it answer for that wall too.
        0xD426: ('rt_exit_shots', 'pre', 'rt_end_wall(c);'),
        # Optional (settings menu): free roam, for looking round the levels. The player's own state
        # routine is skipped and rt_fly_move moves him with the game's movement and camera code
        # (8E05 across, 9076 up/down); while that runs, walls and floors answer "nothing here".
        0x98A0: ('rt_fly', 'pre', 'rt_fly_hold(c);'),
        0x98C6: ('rt_fly_on', 'c', 'c->pc = 0x98C8; rt_fly_move(c);'),
        0x9929: ('rt_fly_on', 'pre', '(void)op_ld8(c, 0);'),       # level exit: no need to stand on the ground
        0x8ECE: ('rt_fly_moving', 'c', 'c->b = op_and(c, 0, 0x01);'),
        0x8EEA: ('rt_fly_moving', 'c', 'c->b = op_and(c, 0, 0x01);'),
        0x8FF8: ('rt_fly_moving', 'c', 'c->b = op_and(c, 0, 0x01);'),
        0x9014: ('rt_fly_moving', 'c', 'c->b = op_and(c, 0, 0x01);'),
        0x92B3: ('rt_fly_moving', 'c', '(void)op_and(c, 0, 0x06);'),
        0x92E8: ('rt_fly_moving', 'c', '(void)op_and(c, 0, 0x06);'),
        # Quick controls: "no floor here" (state $30, fall) while the player runs: let him run on for
        # a few frames first, so that a jump pressed right at a ledge still counts.
        0x9A8D: ('rt_quick', 'c', 'c->b = op_ld8(c, rt_ledge_grace(c) ? 0 : 0x30);'),
        # Optional fix (settings menu, off by default): behind the fences in area 5 a character is
        # on the back plane (object byte 5 = $40), where the balcony overhead is a floor but, unlike
        # other back-plane floors, not a ceiling, so the high jump (state $28) goes up through it.
        # With rt_fence on, a high jump chosen behind a fence becomes a hop on the spot (state $20)
        # for the player, and walking on (state $04) for the enemies. Both CPUs run characters.
        0x993B: ('rt_fence', 'pre', 'rt_fence_jump(c, 0x20);'),   # player: new state in B
        0xB429: ('rt_fence', 'pre', 'rt_fence_jump(c, 0x04);'),   # enemies: new state in B
        # Enemies looking up for a jump already refuse from floor tiles of class $23 / $2F (and then
        # walk on without trying again): behind a fence, report such a tile.
        0xBD0B: ('rt_fence', 'pre', 'rt_fence_refuse(c);'),
    },
}
HOOK_DECLS = {'cpu1': 'void rt_ws_hook(M6809 *c, int site);\nvoid rt_fence_jump(M6809 *c, int instead); void rt_fence_refuse(M6809 *c); void rt_set_start_area(M6809 *c); void rt_give_life(void); void rt_quick_input(M6809 *c); void rt_quick_input_end(M6809 *c);\n', 'cpu2': 'void rt_ws_hook2(M6809 *c, int site); void rt_end_wall(M6809 *c); void rt_shot_x(M6809 *c);\nint rt_ledge_grace(M6809 *c); extern int rt_fly_on, rt_fly_moving; void rt_fly_hold(M6809 *c); void rt_fly_move(M6809 *c);\nvoid rt_sprite_owner(M6809 *c);\nvoid rt_fence_jump(M6809 *c, int instead); void rt_fence_refuse(M6809 *c);\n'}

def patches_for(cpu):
    return WIDESCREEN.get(cpu, {})
