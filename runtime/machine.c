/* machine.c - Rolling Thunder board: memory maps (from MAME namcos86.cpp), interrupts,
 * inputs, and the three recompiled CPUs run in tight lockstep. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "machine.h"
#include "romset.h"
#include "sound.h"
#include "cpu6809.h"
/* the 6301 header reuses some helper names; rename them for this file */
#define RD8 RD8_6301
#define WR8 WR8_6301
#define RD16 RD16_6301
#define WR16 WR16_6301
#define D D_6301
#define setD setD_6301
#undef C_BHI
#undef C_BLS
#undef C_BCC
#undef C_BCS
#undef C_BNE
#undef C_BEQ
#undef C_BVC
#undef C_BVS
#undef C_BPL
#undef C_BMI
#undef C_BGE
#undef C_BLT
#undef C_BGT
#undef C_BLE
#include "cpu6301.h"
#undef RD8
#undef WR8
#undef RD16
#undef WR16
#undef D
#undef setD

#include "gamecode.h"      /* cpu1_run, cpu2_run, mcu_run: built from the ROMs at the start */

#define CYCLES_PER_FRAME 25344                 /* 1.536 MHz / 60.606 Hz */
#define VBLANK_AT (CYCLES_PER_FRAME * 240 / 264)
#define SLICE 4                                /* MAME uses a clock/4 quantum for this game */

static uint8_t rom1[0x8000], rom2[0x10000], banks1[0x40000], mcu_int[0x1000], mcu_ext[0x8000];
static uint8_t voice_rom[0x80000];
static uint8_t gfx_t0a[0x10000], gfx_t0b[0x8000], gfx_t1a[0x8000], gfx_t1b[0x4000], gfx_spr[0x80000], proms[0x1420];

static uint8_t shared[0x1800], cus30[0x400], spriteram[0x800], vram0[0x2000], vram1[0x2000], mcu_ram[0xC00];
/* display copies of video memory: every game write, plus the widescreen margin columns.
   The game only ever reads vram0/vram1, so widescreen can't change what it sees. */
static uint8_t dvram0[0x2000], dvram1[0x2000], dspriteram[0x800];
int rt_clone;            /* inside a shadow run: widened limits active (tools/patches.py) */
static int ws_active;   /* inside a shadow run: video writes go to the display copy only */
static int bank1, bank2, copy_sprites;
static uint8_t scroll0[8], scroll1[8], backcolor, tilebank;
static uint8_t in0 = 0xFF, in1 = 0xFF, in2 = 0xFF, dswa = 0xFF, dswb = 0xFF;
static M6809 cpu1, cpu2;
static M6301 mcu;
static long frame;
static int64_t frame_start;
static char err[256];
int rt_infinite_lives;
int rt_infinite_ammo;
int rt_exit_shots;
int rt_fly, rt_fly_on, rt_fly_moving;   /* optional: free roam (see rt_fly_move) */
int rt_quick;        /* optional: quicker controls and a little grace at ledges */
static uint32_t raw_inputs;
int rt_start_area;   /* optional: 0 = area 1 (untouched), 1-9 = new games start at area 2-10 */
int rt_fence;        /* optional fix: no ledge jumps from behind fences (tools/patches.py) */
static int no_slowdown;   /* optional: extra CPU time for frames whose work isn't finished (see overtime) */
int rt_widescreen;   /* draw extra background columns for widescreen (see tools/patches.py); change only before a reset */

/* snapshot of the video state at vblank */
static uint8_t snap_vram0[0x2000], snap_vram1[0x2000], snap_spr[0x800];
static VideoState snap;

/* debug: log background tile writes with the layer's scroll at that moment */
FILE *vram_log;
FILE *cmd_log;
FILE *vread_log;
int watch_lo = -1, watch_hi = -1;
FILE *snd_log;   /* debug: every sound-chip write (frame, cycle, chip, reg, value) */   /* debug: log writes to shared RAM offsets [lo,hi] */   /* debug: log CPU reads of video memory */
static int log_cpu;
static void log_vram(int chip, uint16_t off) {
    if (!vram_log) return;
    int layer = (off >> 12) & 1, tile = (off & 0xFFF) >> 1, col = tile & 63, row = tile >> 6;
    uint8_t *sc = chip ? scroll1 : scroll0;
    int xs = (sc[layer * 4] << 8 | sc[layer * 4 + 1]) & 0x1FF;
    fprintf(vram_log, "%ld %d %d %d %d %d %d %04X\n", frame, chip, layer, col, row, xs, log_cpu, log_cpu == 1 ? cpu1.ipc : cpu2.ipc);
}
static int cyc_in_frame(int64_t cyc) { int c = (int)(cyc - frame_start); return c < 0 ? 0 : c; }

/* ---------------- main CPU ---------------- */
static uint8_t rd1(M6809 *c, uint16_t a) {
    (void)c;
    if (a < 0x4000 && vread_log && c->halted == 0 && c == &cpu1) fprintf(vread_log, "%ld 1 %04X %04X\n", frame, a, cpu1.ipc);
    if (a < 0x2000) return vram0[a];
    if (a < 0x4000) return vram1[a - 0x2000];
    if (a < 0x4400) return cus30[a - 0x4000];
    if (a < 0x5800) return shared[a - 0x4000];
    if (a < 0x6000) return spriteram[a - 0x5800];
    if (a < 0x8000) return banks1[bank1 * 0x2000 + (a - 0x6000)];
    return rom1[a - 0x8000];
}
static void wr1(M6809 *c, uint16_t a, uint8_t v) {
    if (a < 0x2000) { dvram0[a] = v; if (!ws_active) { vram0[a] = v; log_cpu = 1; log_vram(0, a); } return; }
    if (a < 0x4000) { dvram1[a - 0x2000] = v; if (!ws_active) { vram1[a - 0x2000] = v; log_cpu = 1; log_vram(1, a - 0x2000); } return; }
    if (a < 0x4400) {
        cus30[a - 0x4000] = v;
        if (snd_log && (a < 0x4100 || a >= 0x4140) && !ws_active) fprintf(snd_log, "M %ld %d %d %d %04X\n", frame, cyc_in_frame(c->cyc), a - 0x4000, v, c->ipc);
        if (a >= 0x4100 && a < 0x4140) { sound_cus30_write(cyc_in_frame(c->cyc), a - 0x4100, v); if (snd_log) fprintf(snd_log, "C %ld %d %d %d\n", frame, cyc_in_frame(c->cyc), a - 0x4100, v); }
        return;
    }
    if (a - 0x4000 >= watch_lo && a - 0x4000 <= watch_hi) fprintf(stderr, "W %ld cpu1 %04X=%02X pc %04X\n", frame, a - 0x4000, v, cpu1.ipc);
    if (a < 0x5800) { shared[a - 0x4000] = v; if (cmd_log && a >= 0x5500 && a < 0x5600) fprintf(cmd_log, "%ld 1 %04X %02X %04X\n", frame, a, v, cpu1.ipc); return; }
    if (a < 0x6000) { spriteram[a - 0x5800] = v; dspriteram[a - 0x5800] = v; if (a == 0x5FF2) copy_sprites = 1; return; }
    if (a < 0x8000) {
        int sel = (a & 0x1E00) >> 9;
        if (sel < 4) { sound_voice_write(cyc_in_frame(c->cyc), sel, v); if (snd_log) fprintf(snd_log, "V %ld %d %d %d\n", frame, cyc_in_frame(c->cyc), sel, v); }
        else if (sel == 4) bank1 = v & 0x1F;
        return;
    }
    if (a == 0x8400) { cpu1.irq_line = 0; return; }
    if (a >= 0x8800 && a < 0x9000) { tilebank = (a >> 10) & 1; return; }
    if (a >= 0x9000 && a <= 0x9006) { scroll0[a & 7] = v; return; }
    if (a >= 0x9400 && a <= 0x9406) { scroll1[a & 7] = v; return; }
    if (a == 0xA000) { backcolor = v; return; }
}
/* ---------------- sub CPU ---------------- */
static uint8_t rd2(M6809 *c, uint16_t a) {
    (void)c;
    if (a < 0x1800) return shared[a];
    if (a < 0x2000) return ws_active ? dspriteram[a - 0x1800] : spriteram[a - 0x1800];   /* shadow list: read what it wrote */
    if (a >= 0x2000 && a < 0x6000 && vread_log) fprintf(vread_log, "%ld 2 %04X %04X\n", frame, a - 0x2000, cpu2.ipc);
    /* widescreen: characters look up floors and ledges in the tilemap (sub_9302); read the copy
       that also holds the extra columns drawn for the 16:9 sides (identical inside the game's own window) */
    if (a < 0x4000) return rt_widescreen ? dvram0[a - 0x2000] : vram0[a - 0x2000];
    if (a < 0x6000) return rt_widescreen ? dvram1[a - 0x4000] : vram1[a - 0x4000];
    if (a < 0x8000) return rom2[bank2 * 0x2000 + (a - 0x6000)];
    return rom2[a];
}
/* which object the display-only sprite list is being built for: slots belonging to the player (record
   0410) are fixed to the screen, everything else moves with the world. Goes through the same
   two-step buffering as the sprites themselves. */
static uint16_t sprite_owner; static uint8_t fixed_new[128], fixed_live[128], fixed_snap[128];
void rt_sprite_owner(M6809 *c) { sprite_owner = c->u; }
static void wr2(M6809 *c, uint16_t a, uint8_t v) {
    (void)c;
    if (a < 0x1800 && a >= watch_lo && a <= watch_hi) fprintf(stderr, "W %ld cpu2 %04X=%02X pc %04X\n", frame, a, v, cpu2.ipc);
    if (a < 0x1800) { shared[a] = v; if (cmd_log && a >= 0x1500 && a < 0x1600) fprintf(cmd_log, "%ld 2 %04X %02X %04X\n", frame, a + 0x4000, v, cpu2.ipc); return; }
    if (a < 0x2000) {
        if (ws_active) { if (a < 0x1FF0) { dspriteram[a - 0x1800] = v; fixed_new[(a - 0x1800) >> 4] = sprite_owner == 0x0410; } return; }   /* shadow list: display copy only */
        spriteram[a - 0x1800] = v; dspriteram[a - 0x1800] = v; if (a == 0x1FF2) copy_sprites = 1; return;
    }
    if (a < 0x4000) { vram0[a - 0x2000] = v; dvram0[a - 0x2000] = v; log_cpu = 2; log_vram(0, a - 0x2000); return; }
    if (a < 0x6000) { vram1[a - 0x4000] = v; dvram1[a - 0x4000] = v; log_cpu = 2; log_vram(1, a - 0x4000); return; }
    if (a == 0x8800) { cpu2.irq_line = 0; return; }
    if (a == 0xD803) { bank2 = v & 3; return; }
}
/* ---------------- MCU ---------------- */
static uint8_t dsw0(void) {
    int hi = ((dswa & 0x01) << 4) | ((dswa & 0x04) << 3) | ((dswa & 0x10) << 2) | ((dswa & 0x40) << 1);
    int lo = (dswb & 0x01) | ((dswb & 0x04) >> 1) | ((dswb & 0x10) >> 2) | ((dswb & 0x40) >> 3);
    return (uint8_t)(hi | lo);
}
static uint8_t dsw1(void) {
    int hi = ((dswa & 0x02) << 3) | ((dswa & 0x08) << 2) | ((dswa & 0x20) << 1) | (dswa & 0x80);
    int lo = ((dswb & 0x02) >> 1) | ((dswb & 0x08) >> 2) | ((dswb & 0x20) >> 3) | ((dswb & 0x80) >> 4);
    return (uint8_t)(hi | lo);
}
static uint8_t rdm(M6301 *c, uint16_t a) {
    (void)c;
    if (a >= 0xF000) return mcu_int[a - 0xF000];
    if (a >= 0x4000 && a < 0xC000) return mcu_ext[a - 0x4000];
    if (a >= 0x1000 && a < 0x1400) return cus30[a - 0x1000];
    if (a >= 0x1400 && a < 0x2000) return mcu_ram[a - 0x1400];
    if (a == 0x2000 || a == 0x2001) return 0;          /* YM2151 status: never busy */
    if (a == 0x2020) return in0;
    if (a == 0x2021) return in1;
    if (a == 0x2030) return dsw0();
    if (a == 0x2031) return dsw1();
    return 0xFF;
}
static void wrm(M6301 *c, uint16_t a, uint8_t v) {
    if (a >= 0x1000 && a < 0x1400) {
        cus30[a - 0x1000] = v;
        if (a >= 0x1100 && a < 0x1140) { sound_cus30_write(cyc_in_frame(c->cyc), a - 0x1100, v); if (snd_log) fprintf(snd_log, "C %ld %d %d %d\n", frame, cyc_in_frame(c->cyc), a - 0x1100, v); }
        return;
    }
    if (a >= 0x1400 && a < 0x2000) { mcu_ram[a - 0x1400] = v; return; }
    if (a == 0x2000) { sound_ym_write(cyc_in_frame(c->cyc), 0, v); if (snd_log) fprintf(snd_log, "A %ld %d %d\n", frame, cyc_in_frame(c->cyc), v); return; }
    if (a == 0x2001) { sound_ym_write(cyc_in_frame(c->cyc), 1, v); if (snd_log) fprintf(snd_log, "D %ld %d %d\n", frame, cyc_in_frame(c->cyc), v); return; }
}
/* port 1 = IN2 for the pins set as inputs; port 2 inputs read high (MAME: "leds won't work otherwise") */
static uint8_t mcu_port_rd(M6301 *c, int port) {
    uint8_t ddr = c->regs[port == 1 ? 0 : 1], latch = c->regs[port == 1 ? 2 : 3];
    uint8_t in = port == 1 ? in2 : 0xFF;
    return (uint8_t)((latch & ddr) | (in & ~ddr));
}

static void bad6809(M6809 *c) {
    snprintf(err, sizeof err, "%s reached non-recompiled address %04X in frame %ld", c == &cpu1 ? "Main CPU" : "Sub CPU", c->pc, frame);
    c->halted = 1;
}
static void bad6301(M6301 *c) {
    snprintf(err, sizeof err, "MCU reached non-recompiled address %04X in frame %ld", c->pc, frame);
    c->halted = 1;
}

/* ===================== widescreen: shadow background drawing =====================
   The game keeps a 44-column window of each background layer in video memory. After each of
   its own drawing calls returns, we run the same routine again on a copy of the main CPU,
   aimed at extra columns just outside that window (WS_EXTRA on each side). The copy's cycles
   are not counted and everything it touches except those tiles is restored, so the game's
   own behaviour and timing are exactly those of the original. */
#define WS_EXTRA 8                       /* columns added on the left (48 px, plus 16 so characters just outside can find the floor) */
#define WS_EXTRA_R 10                    /* on the right: 48 px plus look-ahead to spot a level's end early */
static int ws_stop;
static void ws_bad(M6809 *c) { ws_stop = 1; c->halted = 1; }

static int ws_norm(int *ab, int col, int width) {     /* keep a map column inside its block */
    if (width <= 0) width = 32;
    while (col < 0) { col += width; *ab = (*ab - 1) & 0xFF; }
    while (col >= width) { col -= width; *ab = (*ab + 1) & 0xFF; }
    return col;
}

/* run the game's routine at `pc` on a copy of the CPU; `extra_byte` >= 0 pushes one more byte
   (for routines that pop a saved value before returning) */
static uint8_t ws_save_dp[256], ws_save_stack[96], ws_save_entry[8];
static int ws_save_bank;
static void ws_save(M6809 *c) {
    uint16_t dp = (uint16_t)(c->dp << 8);
    for (int i = 0; i < 256; i++) ws_save_dp[i] = rd1(c, (uint16_t)(dp + i));
    for (int i = 0; i < 96; i++) ws_save_stack[i] = rd1(c, (uint16_t)(c->s - 96 + i));
    for (int i = 0; i < 8; i++) ws_save_entry[i] = rd1(c, (uint16_t)(c->x + i));
    ws_save_bank = bank1;
}
static void ws_restore(M6809 *c) {
    uint16_t dp = (uint16_t)(c->dp << 8);
    for (int i = 0; i < 256; i++) wr1(c, (uint16_t)(dp + i), ws_save_dp[i]);
    for (int i = 0; i < 96; i++) wr1(c, (uint16_t)(c->s - 96 + i), ws_save_stack[i]);
    for (int i = 0; i < 8; i++) wr1(c, (uint16_t)(c->x + i), ws_save_entry[i]);
    bank1 = ws_save_bank;
}
/* run the game's routine at `pc` on a copy of the CPU until it returns; `extra_byte` >= 0
   pushes one more byte (for routines that pop a saved value before returning) */
static void ws_run(const M6809 *src, uint16_t pc, int extra_byte) {
    M6809 k = *src;
    k.s = (uint16_t)(src->s - 2); wr1(&k, k.s, 0x00); wr1(&k, (uint16_t)(k.s + 1), 0x00);   /* return to 0000 stops the copy */
    if (extra_byte >= 0) { k.s--; wr1(&k, k.s, (uint8_t)extra_byte); }
    k.pc = pc; k.irq_line = 0; k.firq_line = 0; k.cc |= CC_I | CC_F; k.halted = 0;
    k.bad_pc = ws_bad; k.cyc = 0; k.budget = 2000000;
    ws_stop = 0;
    ws_active = 1; rt_clone = 1;
    cpu1_run(&k);
    ws_active = 0; rt_clone = 0;
    if (!(ws_stop && k.pc == 0) && !err[0]) snprintf(err, sizeof err, "widescreen: background routine %04X did not return (pc %04X)", pc, k.pc);
}

void rt_ws_hook(M6809 *c, int site) {
    if (c != &cpu1) return;
    uint16_t dp = (uint16_t)(c->dp << 8), X = c->x, Y = c->y;
    uint8_t entry[8];
    for (int i = 0; i < 8; i++) entry[i] = rd1(c, (uint16_t)(X + i));
    int width = rd1(c, (uint16_t)(Y + 10));
    (void)entry;
    if (site != 0xA62F && site != 0xB31F && site != 0xB35F && site != 0xB1EF && site != 0xB228) return;
    if (site == 0xA62F || site == 0xB31F || site == 0xB35F) {
        /* a full row was drawn: add WS_EXTRA columns on the left and on the right.
           first map column as the game computes it: ((8,Y * scroll_lo) << 1) >> 8, minus 4 */
        int hi, lo;
        if (site == 0xA62F) { hi = rd1(c, (uint16_t)(dp + 0x80)); lo = rd1(c, (uint16_t)(dp + 0x81)); }
        else                { hi = entry[1]; lo = entry[2]; }
        int base = ((rd1(c, (uint16_t)(Y + 8)) * lo) << 1) >> 8 & 0xFF;
        int origin = site == 0xA62F ? rd1(c, (uint16_t)(Y + 5)) : entry[5];
        for (int side = 0; side < 2; side++) {
            int ab = hi;
            int n = side == 0 ? WS_EXTRA : WS_EXTRA_R;
            int col = ws_norm(&ab, side == 0 ? base - 4 - WS_EXTRA : base - 4 + 44, width);
            int slot = side == 0 ? origin - 2 * WS_EXTRA : origin + 2 * 44;
            ws_save(c);
            wr1(c, (uint16_t)(dp + 0xAB), (uint8_t)ab);
            wr1(c, (uint16_t)(dp + 0xAD), (uint8_t)col);
            wr1(c, (uint16_t)(dp + 0xB2), (uint8_t)n);
            wr1(c, (uint16_t)(X + 5), (uint8_t)(slot & 0x7E));
            /* area start enters the row loop at A643; scrolled rows at B389 (which pops a saved byte) */
            ws_run(c, site == 0xA62F ? 0xA643 : 0xB389, site == 0xA62F ? -1 : 0);
            ws_restore(c);
        }
    } else if (site == 0xB1EF || site == 0xB228) {
        /* a column was drawn at map column (<$AB,<$AD) into slot <$A9: draw the one WS_EXTRA further out */
        int dir = site == 0xB1EF ? 1 : -1, n = dir > 0 ? WS_EXTRA_R : WS_EXTRA;
        int ab = rd1(c, (uint16_t)(dp + 0xAB));
        int col = ws_norm(&ab, rd1(c, (uint16_t)(dp + 0xAD)) + dir * n, width);
        uint8_t a9 = rd1(c, (uint16_t)(dp + 0xA9)), aa = rd1(c, (uint16_t)(dp + 0xAA));
        ws_save(c);
        wr1(c, (uint16_t)(dp + 0xAB), (uint8_t)ab);
        wr1(c, (uint16_t)(dp + 0xAD), (uint8_t)col);
        wr1(c, (uint16_t)(dp + 0xA9), a9);
        wr1(c, (uint16_t)(dp + 0xAA), (uint8_t)((aa & 0x80) | ((aa + dir * 2 * n) & 0x7E)));
        ws_run(c, 0xB237, -1);
        ws_restore(c);
    }
}

/* sprites: after the game finishes its sprite list, rebuild it on a copy of the sub CPU with
   widened horizontal limits, into the display copy of sprite RAM only */
void rt_ws_hook2(M6809 *c, int site) {
    (void)site;
    if (c != &cpu2 || ws_active) return;
    static uint8_t save_dp[256], save_stack[96];
    uint16_t dp = (uint16_t)(c->dp << 8);
    for (int i = 0; i < 256; i++) save_dp[i] = rd2(c, (uint16_t)(dp + i));
    for (int i = 0; i < 96; i++) save_stack[i] = rd2(c, (uint16_t)(c->s - 96 + i));
    int save_bank = bank2;
    M6809 k = *c;
    /* call 81BB (sort the visible objects into the draw list at 0000), which returns into 830D
       (build the sprite list), then 848B (hide unused slots), then 0000 */
    k.s = (uint16_t)(c->s - 2); wr2(&k, k.s, 0x00); wr2(&k, (uint16_t)(k.s + 1), 0x00);
    k.s -= 2; wr2(&k, k.s, 0x84); wr2(&k, (uint16_t)(k.s + 1), 0x8B);
    k.s -= 2; wr2(&k, k.s, 0x83); wr2(&k, (uint16_t)(k.s + 1), 0x0D);
    k.pc = 0x81BB; k.irq_line = 0; k.firq_line = 0; k.cc |= CC_I | CC_F; k.halted = 0;
    k.bad_pc = ws_bad; k.cyc = 0; k.budget = 2000000;
    /* Scenery objects (signs etc., main CPU table at 5000, types 48+) are marked hidden by the game
       (D89E) once they are 32 px past the 4:3 screen edges. For this display-only rebuild, show
       the ones that are still inside the 16:9 picture, then put the flags back. */
    int unhide[64], nun = 0, todo = shared[0x1650];
    for (int i = 0; i < 64 && todo > 0; i++) {
        uint8_t *o = &shared[0x1000 + i * 16];
        if (o[0] == 0xFF || (o[0] & 0x7F) < 0x48) continue;
        todo--;
        if (!(o[0] & 0x80)) continue;
        int16_t x = (int16_t)(o[10] << 8 | o[11]), y = (int16_t)(o[12] << 8 | o[13]);
        if (y < (int16_t)0xFF00 || y >= 0x0F00) continue;
        if ((x >= (int16_t)0xFB00 && x < (int16_t)0xFE00) || (x >= 0x1400 && x < 0x1700)) { o[0] &= 0x7F; unhide[nun++] = i; }
    }
    static uint8_t save_list[0x100];
    memcpy(save_list, shared, sizeof save_list);                 /* the game's own sorted draw list */
    shared[0x1652] = (uint8_t)(shared[0x1652] + nun);            /* visible count the sort uses (DP 16: restored below) */
    ws_stop = 0; ws_active = 1; rt_clone = 1;
    cpu2_run(&k);
    ws_active = 0; rt_clone = 0;
    for (int j = 0; j < nun; j++) shared[0x1000 + unhide[j] * 16] |= 0x80;
    memcpy(shared, save_list, sizeof save_list);
    if (!(ws_stop && k.pc == 0) && !err[0]) snprintf(err, sizeof err, "widescreen: sprite list rebuild did not return (pc %04X)", k.pc);
    for (int i = 0; i < 256; i++) wr2(c, (uint16_t)(dp + i), save_dp[i]);
    for (int i = 0; i < 96; i++) wr2(c, (uint16_t)(c->s - 96 + i), save_stack[i]);
    bank2 = save_bank;
}

/* ---------------- ROM loading ---------------- */
#define LOAD(name, dst, n) do { const uint8_t *r_ = romset_get(name, n); if (!r_) return "Missing ROM file: " name; memcpy(dst, r_, n); } while (0)

const char *machine_init(const char *rompath) {
    static char msg[512];
    if (!romset_open(rompath, msg, sizeof msg)) return msg;
    LOAD("rt3_1b.9c", rom1, 0x8000);
    LOAD("rt3_3.12d", rom2, 0x8000); LOAD("rt3_2b.12c", rom2 + 0x8000, 0x8000);
    LOAD("rt1_17.f1", banks1, 0x10000); LOAD("rt1_18.h1", banks1 + 0x10000, 0x10000);
    LOAD("rt3_19.k1", banks1 + 0x20000, 0x10000); LOAD("rt3_20.m1", banks1 + 0x30000, 0x10000);
    LOAD("cus60-60a1.mcu", mcu_int, 0x1000); LOAD("rt3_4.6b", mcu_ext, 0x8000);
    LOAD("rt1_21.f3", voice_rom, 0x10000); LOAD("rt2_22.h3", voice_rom + 0x20000, 0x10000);
    LOAD("rt1_7.7r", gfx_t0a, 0x10000); LOAD("rt1_8.7s", gfx_t0b, 0x8000);
    LOAD("rt1_5.4r", gfx_t1a, 0x8000); LOAD("rt1_6.4s", gfx_t1b, 0x4000);
    {
        static const char *sn[8] = {"rt1_9.12h","rt1_10.12k","rt1_11.12l","rt1_12.12m","rt1_13.12p","rt1_14.12r","rt1_15.12t","rt1_16.12u"};
        for (int k = 0; k < 8; k++) { const uint8_t *r = romset_get(sn[k], 0x10000); if (!r) return "Missing ROM file"; memcpy(gfx_spr + k * 0x10000, r, 0x10000); }
    }
    LOAD("rt1-1.3r", proms, 0x200); LOAD("rt1-2.3s", proms + 0x200, 0x200);
    LOAD("rt1-3.4v", proms + 0x400, 0x800); LOAD("rt1-4.5v", proms + 0xC00, 0x800); LOAD("rt1-5.6u", proms + 0x1400, 0x20);
    { const char *e = gamecode_build(); if (e) return e; }
    romset_free();
    VideoRoms vr = { gfx_t0a, gfx_t0b, gfx_t1a, gfx_t1b, gfx_spr, proms, proms + 0x200, proms + 0x400, proms + 0xC00, proms + 0x1400 };
    video_init(&vr);
    sound_init(voice_rom, cus30);
    cpu1.rd = rd1; cpu1.wr = wr1; cpu1.bad_pc = bad6809;
    cpu2.rd = rd2; cpu2.wr = wr2; cpu2.bad_pc = bad6809;
    mcu.rd = rdm; mcu.wr = wrm; mcu.bad_pc = bad6301; mcu.port_rd = mcu_port_rd;
    machine_reset();
    return NULL;
}

void machine_reset(void) {
    memset(shared, 0, sizeof shared); memset(cus30, 0, sizeof cus30); memset(spriteram, 0, sizeof spriteram); memset(dspriteram, 0, sizeof dspriteram);
    memset(vram0, 0, sizeof vram0); memset(vram1, 0, sizeof vram1); memset(dvram0, 0, sizeof dvram0); memset(dvram1, 0, sizeof dvram1); memset(mcu_ram, 0, sizeof mcu_ram);
    memset(scroll0, 0, sizeof scroll0); memset(scroll1, 0, sizeof scroll1);
    bank1 = bank2 = copy_sprites = 0; backcolor = tilebank = 0;
    cpu1.cyc = cpu2.cyc = mcu.cyc = 0; frame = 0; frame_start = 0; err[0] = 0;
    cpu1.irq_line = cpu2.irq_line = 0; mcu.irq1_line = 0;
    cpu6809_reset(&cpu1); cpu6809_reset(&cpu2);
    memset(mcu.iram, 0, sizeof mcu.iram); m6301_reset(&mcu);
    sound_reset();
    memset(&snap, 0, sizeof snap);
}

/* ---- quick controls ---- */
static uint8_t quick_saved[12];
void rt_quick_input(M6809 *c) {        /* X = 4276 (player 1's controls) or 426A (player 2's) */
    static uint8_t held[2]; static long at[2];
    int p2 = c->x != 0x4276; uint32_t in = p2 ? raw_inputs >> 6 : raw_inputs;
    for (int i = 0; i < 12; i++) quick_saved[i] = c->rd(c, (uint16_t)(c->x + i));
    uint8_t now = (uint8_t)(in & (IN_P1_JUMP | IN_P1_SHOOT)), was = frame - at[p2] > 8 ? now : held[p2], press = now & ~was;
    held[p2] = now; at[p2] = frame;
    uint8_t rec[12] = { (press & IN_P1_JUMP) != 0, (in & IN_P1_JUMP) != 0, (press & IN_P1_SHOOT) != 0, (in & IN_P1_SHOOT) != 0,
        0, (in & IN_P1_UP) != 0, 0, (in & IN_P1_DOWN) != 0, 0, (in & IN_P1_RIGHT) != 0, 0, (in & IN_P1_LEFT) != 0 };
    for (int i = 0; i < 12; i++) c->wr(c, (uint16_t)(c->x + i), rec[i]);
}
void rt_quick_input_end(M6809 *c) { for (int i = 0; i < 12; i++) c->wr(c, (uint16_t)(c->x + i), quick_saved[i]); }
/* ---- free roam: float through the levels to look at them ---- */
void rt_fly_hold(M6809 *c) {           /* start of the player's turn: keep him alive and standing */
    uint8_t *o = &shared[0x410];
    rt_fly_on = c == &cpu2 && !ws_active && shared[0x1602] == 6 && shared[0x1604] == 8 && o[0] != 0xFF
        && (o[1] & 0xFC) != 0x9C && (o[7] & 0xFC) != 0x9C;          /* 9C: walking out of the level */
    if (!rt_fly_on) return;
    o[0] &= 0x7F; o[1] = o[7] = (uint8_t)((o[1] & 3) == 2 ? 2 : 1);     /* standing */
    o[-2] = 0x6E; o[-1] = 0x70;                                         /* the picture for it */
    shared[0x16C1] = 0x40; shared[0x1614] = shared[0x1615] = 0;         /* full health, none being lost */
    if (shared[0x1611] == 0 && shared[0x1612] < 0x60) shared[0x1612] = 0x60;   /* clock */
}
static void fly_call(M6809 *c, uint16_t pc) {      /* run one of the game's routines to its end, for real */
    M6809 k = *c;
    k.s = (uint16_t)(c->s - 2); wr2(&k, k.s, 0); wr2(&k, (uint16_t)(k.s + 1), 0);
    k.pc = pc; k.irq_line = k.firq_line = 0; k.cc |= CC_I | CC_F; k.halted = 0; k.bad_pc = ws_bad; k.cyc = 0; k.budget = 200000;
    ws_stop = 0; rt_fly_moving = 1; cpu2_run(&k); rt_fly_moving = 0;
    if (!(ws_stop && k.pc == 0) && !err[0]) snprintf(err, sizeof err, "free roam: movement routine %04X did not return (pc %04X)", pc, k.pc);
}
static void fly_step(M6809 *c, uint8_t *o, int vx, int vy) {
    o[-14] = o[-13] = 0;                                    /* no gravity while roaming */
    o[-10] = (uint8_t)(vx >> 8); o[-9] = (uint8_t)vx; o[-8] = (uint8_t)(vy >> 8); o[-7] = (uint8_t)vy;
    if (vx) fly_call(c, 0x8E05);
    if (vy) {
        /* going down: the camera follows if the level goes on below; otherwise stay out of the pit
           under the screen (the game would call that a fatal fall) */
        int y = (int16_t)(o[-4] << 8 | o[-3]), low = vy < 0 && y < -vy + 0x10;
        if (low) { o[-4] = (uint8_t)((y - vy) >> 8); o[-3] = (uint8_t)(y - vy); }
        fly_call(c, 0x9076);
        if (low) { o[-4] = (uint8_t)(y >> 8); o[-3] = (uint8_t)y; }
    }
}
void rt_fly_move(M6809 *c) {
    uint32_t in = raw_inputs | raw_inputs >> 6;
    int fast = (in & IN_P1_SHOOT) ? 0x70 : 0x30;            /* 1/16 pixel per frame */
    int vx = (in & IN_P1_RIGHT ? fast : 0) - (in & IN_P1_LEFT ? fast : 0), vy = (in & IN_P1_UP ? fast : 0) - (in & IN_P1_DOWN ? fast : 0);
    uint8_t *o = &shared[0x410];
    uint8_t g0 = o[-14], g1 = o[-13];
    /* Steering against the end of a section: the way on is up or down a shaft, and only opens once
       the camera is level with it. Follow the shaft (down first, then up) until it does. */
    static int slide = -1, flips;
    if (vx) {
        int cam = shared[0x1680] << 8 | shared[0x1681], px = o[-6] << 8 | o[-5];
        fly_step(c, o, vx, 0);
        if ((shared[0x1680] << 8 | shared[0x1681]) != cam || (o[-6] << 8 | o[-5]) != px) { slide = -1; flips = 0; }
        else if (!vy && flips < 2) {
            int camy = shared[0x1682] << 8 | shared[0x1683], py = o[-4] << 8 | o[-3];
            fly_step(c, o, 0, slide * fast);
            if ((shared[0x1682] << 8 | shared[0x1683]) == camy && (o[-4] << 8 | o[-3]) == py) { slide = -slide; flips++; }
        }
    } else { slide = -1; flips = 0; }
    if (vy) fly_step(c, o, 0, vy);
    o[-10] = o[-9] = o[-8] = o[-7] = 0; o[-14] = g0; o[-13] = g1;
}
void machine_set_free_roam(int on) {
    if (rt_fly_on && !on) shared[0x417] = 0x31;             /* hand him back to the game falling (state 30) */
    rt_fly = on ? 1 : 0; rt_fly_on = 0;
}
#define LEDGE_GRACE 4                  /* frames */
int rt_ledge_grace(M6809 *c) {
    static long first, last;
    if (c->x != 0x0410 || (shared[0x411] & 0xFC) != 0x04) return 0;     /* only the player, only running */
    if (frame - last > LEDGE_GRACE || frame < last) first = frame;      /* (the game skips this check every fourth frame) */
    last = frame;
    return frame - first < LEDGE_GRACE;
}
void machine_set_quick_controls(int on) { rt_quick = on ? 1 : 0; }
void machine_set_inputs(uint32_t b) {
    raw_inputs = b;
    /* active-low ports, bit layout from MAME's rthunder input definitions */
    uint8_t i0 = 0xFF, i1 = 0xFF, i2 = 0xFF;
    if (b & IN_P1_JUMP)  i0 &= ~0x02;
    if (b & IN_P1_DOWN)  i0 &= ~0x04;
    if (b & IN_P2_DOWN)  i0 &= ~0x08;
    if (b & IN_P2_RIGHT) i0 &= ~0x10;
    if (b & IN_COIN1)    i0 &= ~0x20;
    if (b & IN_START1)   i0 &= ~0x40;
    if (b & IN_SERVICE)  i0 &= ~0x80;
    if (b & IN_P2_JUMP)  i1 &= ~0x02;
    if (b & IN_P1_UP)    i1 &= ~0x04;
    if (b & IN_P2_UP)    i1 &= ~0x08;
    if (b & IN_SERVICE_COIN) i1 &= ~0x10;
    if (b & IN_COIN2)    i1 &= ~0x20;
    if (b & IN_START2)   i1 &= ~0x40;
    if (b & IN_P1_SHOOT) i2 &= ~0x08;
    if (b & IN_P1_LEFT)  i2 &= ~0x10;
    if (b & IN_P1_RIGHT) i2 &= ~0x20;
    if (b & IN_P2_SHOOT) i2 &= ~0x40;
    if (b & IN_P2_LEFT)  i2 &= ~0x80;
    in0 = i0; in1 = i1; in2 = i2;
}
void machine_set_dips(uint8_t a, uint8_t b) { dswa = a; dswb = b; }

static void take_snapshot(void) {
    memcpy(snap_vram0, dvram0, sizeof dvram0); memcpy(snap_vram1, dvram1, sizeof dvram1); memcpy(snap_spr, dspriteram, sizeof dspriteram);
    snap.vram0 = snap_vram0; snap.vram1 = snap_vram1; snap.spriteram = snap_spr;
    for (int l = 0; l < 2; l++) {
        snap.xscroll0[l] = (uint16_t)(scroll0[l * 4] << 8 | scroll0[l * 4 + 1]); snap.yscroll0[l] = scroll0[l * 4 + 2];
        snap.xscroll1[l] = (uint16_t)(scroll1[l * 4] << 8 | scroll1[l * 4 + 1]); snap.yscroll1[l] = scroll1[l * 4 + 2];
    }
    /* A running jump moves 2.5 pixels a frame, but the hardware scrolls whole pixels: 2, 3, 2, 3...
       After each step of 2 the world really belongs half a pixel further on; the widescreen picture
       shows it there, so that every step is 2.5. */
    {
        static int prev[4], fast_before; int step[4];
        for (int i = 0; i < 4; i++) {
            int x = (i < 2 ? snap.xscroll0[i] : snap.xscroll1[i - 2]) & 0x1FF;
            step[i] = ((x - prev[i] + 256) & 0x1FF) - 256; prev[i] = x;
        }
        int v = (int16_t)(shared[0x406] << 8 | shared[0x407]), fast = v == 0x28 || v == -0x28;
        int was = snap.half;
        snap.half = 0;
        if (rt_widescreen && shared[0x1602] == 6 && (fast || fast_before)) {
            if (step[0] == 2) snap.half = 1; else if (step[0] == -2) snap.half = -1;
            else if (step[0] == 0 && fast) snap.half = (int8_t)was;      /* held up by a wall for a moment */
        }
        fast_before = fast;
        for (int i = 0; i < 4; i++) if (step[0]) snap.halflayer[i] = step[i] == step[0];
        memcpy(fixed_snap, fixed_live, sizeof fixed_snap); snap.sprite_fixed = fixed_snap;
    }
    snap.backcolor = backcolor; snap.tilebank = tilebank;
    /* main CPU game state (direct page 5600, byte 02): 3 = attract demo, 6 = gameplay (scrolling levels);
       other states are the title and static screens, shown 4:3 in the middle of a widescreen picture */
    { uint8_t st = shared[0x1602]; snap.pillarbox = rt_widescreen && st != 3 && st != 6 && !getenv("NOPILLAR");
      snap.titleroom = rt_widescreen && (st == 2 || st == 4); }   /* the control room: title, high scores and the villain */
    video_track(&snap, rt_widescreen);
    if (getenv("SCROLLLOG")) fprintf(stderr, "S %ld st=%d x0=%03X,%03X x1=%03X,%03X y0=%02X,%02X tb=%d\n", frame, shared[0x1602], snap.xscroll0[0], snap.xscroll0[1], snap.xscroll1[0], snap.xscroll1[1], snap.yscroll0[0], snap.yscroll0[1], tilebank);
}

/* The game does each frame's work inside the vblank interrupt; with a lot on screen the real
   CPUs don't finish before the next one, which is then lost: the game runs at half speed. With
   no_slowdown on, unfinished work gets extra CPU time just before the next interrupt, during which
   the machine's clock stands still. Frames that finish in time run exactly as before. Long jobs
   (drawing a new level takes many frames) use up the allowance and then carry on as normal. */
static void overtime(int64_t now) {
    static int stuck;
    if (!cpu1.irq_line && !cpu2.irq_line) { stuck = 0; return; }
    if (stuck || shared[0x1602] != 6) return;
    for (int n = 0; n < CYCLES_PER_FRAME * 3 / SLICE; n++) {
        if (!cpu1.irq_line && !cpu2.irq_line) return;
        /* a CPU that has finished waits; the other's clock is put back by the time it is given */
        if (cpu1.irq_line) { cpu1.cyc -= SLICE; cpu1.budget = now; cpu1_run(&cpu1); }
        if (cpu2.irq_line) { cpu2.cyc -= SLICE; cpu2.budget = now; cpu2_run(&cpu2); }
    }
    stuck = 1;
}

void machine_run_frame(float *audio) {
    if (err[0]) { if (audio) memset(audio, 0, sizeof(float) * AUDIO_SAMPLES_PER_FRAME); return; }
    for (int t = 0; t < CYCLES_PER_FRAME; t += SLICE) {
        if (t <= VBLANK_AT && t + SLICE > VBLANK_AT) {
            if (no_slowdown) overtime(frame_start + t);
            cpu1.irq_line = 1; cpu2.irq_line = 1; mcu.irq1_line = 1;
            take_snapshot();
            if (copy_sprites) {   /* sprite chip buffers its list at vblank (MAME copy_sprites) */
                for (int i = 0; i < 0x800; i += 16) for (int j = 10; j < 16; j++) { spriteram[i + j] = spriteram[i + j - 6]; dspriteram[i + j] = dspriteram[i + j - 6]; }
                memcpy(fixed_live, fixed_new, sizeof fixed_live);
                copy_sprites = 0;
            }
        }
        int64_t target = frame_start + t + SLICE;
        cpu1.budget = target; cpu1_run(&cpu1);
        cpu2.budget = target; cpu2_run(&cpu2);
        mcu.budget = target;  mcu_run(&mcu);
    }
    if (audio) sound_render_frame(audio, AUDIO_SAMPLES_PER_FRAME, CYCLES_PER_FRAME);
    frame_start += CYCLES_PER_FRAME;
    frame++;
}

void machine_render(uint32_t *rgb) {
    if (!snap.vram0) { memset(rgb, 0, VIDEO_W * VIDEO_H * 4); return; }
    video_render(&snap, rgb);
}
void machine_render_wide(uint32_t *rgb, int width) {
    if (!snap.vram0) { memset(rgb, 0, (size_t)width * VIDEO_H * 4); return; }
    video_render_wide(&snap, rgb, width);
}
int machine_render_halves(uint32_t *left, uint32_t *right, int width) {
    if (!snap.vram0) { memset(left, 0, (size_t)width * VIDEO_H * 4); return 0; }
    return video_render_halves(&snap, left, right, width);
}
const char *machine_error(void) { return err[0] ? err : NULL; }
long machine_frame_count(void) { return frame; }
void machine_set_widescreen(int on) { rt_widescreen = on ? 1 : 0; }
/* Is the character at X on the back plane, behind a wire fence or prison bars, with a balcony overhead?
   (tile addresses worked out as the game does in sub_9324; the fence is a checkerboard of tiles
   0051/0151 on chip 0 layer 1, the bars are upright tiles C1..EB with attribute D6 there, the balcony floor is tile 64-67 on chip 1 layer 0) */
static int behind_fence(const uint8_t *o) {
    if ((o[5] & 0xC0) != 0x40) return 0;
    const uint8_t *u = &shared[0x13E0], *v0 = rt_widescreen ? dvram0 : vram0, *v1 = rt_widescreen ? dvram1 : vram1;
    int x = (int16_t)(o[-6] << 8 | o[-5]), y = (int16_t)(o[-4] << 8 | o[-3]);
    int cx = ((x + (u[1] & 0x70)) >> 7) + 4, cy = (y + (u[3] & 0x70)) >> 7, base = u[6] << 8 | u[7];
    #define TILE(v, dx, dy) (&(v)[((((0x1D - (cy + (dy))) & 0xFF) * 0x80 + base) & 0xF80) + (((cx + (dx)) * 2 + u[5]) & 0x7E)])
    int fence = 0, ledge = 0;
    for (int dx = -4; dx <= 4 && !fence; dx++) {          /* +-4 columns: also in the gaps of the fence */
        int wire = 1, bars = 1;
        for (int dy = 3; dy <= 5; dy++) {
            const uint8_t *t = TILE(v0 + 0x1000, dx, dy), *n = TILE(v0 + 0x1000, dx, dy + 1);
            if (t[1] != 0x51 || n[1] != 0x51 || t[0] > 1 || n[0] != (t[0] ^ 1)) wire = 0;
            if (t[1] != 0xD6 || !memchr("\xC1\xC3\xC9\xCB\xE3\xE6\xE9\xEB", t[0], 8)) bars = 0;
        }
        fence = wire || bars;
    }
    for (int dy = 4; dy <= 14 && fence && !ledge; dy++) { const uint8_t *t = TILE(v1, 0, dy); ledge = (t[1] & 3) == 3 && (t[0] >> 2) == 0x19; }
    #undef TILE
    return fence && ledge;
}
/* a character is about to enter state B: replace a high jump (28-2B) behind a fence */
void rt_fence_jump(M6809 *c, int instead) {
    int a = c == &cpu1 ? c->x - 0x4000 : c->x;
    if ((c->b & 0xFC) != 0x28 || a < 0x400 || a >= 0x1400 || !behind_fence(&shared[a])) return;
    c->b = (uint8_t)(instead | (c->b & 3));
}
void rt_fence_refuse(M6809 *c) {      /* A = class of the floor tile an enemy is about to jump from */
    int a = c == &cpu1 ? c->x - 0x4000 : c->x;
    if (a >= 0x400 && a < 0x1400 && behind_fence(&shared[a])) c->a = 0x23;
}
void rt_set_start_area(M6809 *c) {    /* two stories of five areas; the area number shown runs 1-10 (BCD) */
    int n = rt_start_area, a = c->u - 0x4000;
    if (n < 1 || n > 9 || (a != 0x1480 && a != 0x14A0)) return;
    uint8_t *p = &shared[a];
    p[2] = (uint8_t)(n / 5); p[3] = (uint8_t)(n / 5 + 1);
    p[4] = (uint8_t)(n % 5); p[5] = n == 9 ? 0x10 : (uint8_t)(n + 1);
    p[16] = (uint8_t)(n + 1);         /* which scene the screen after this area shows */
}
void rt_give_life(void) {              /* lives left (16C0) is BCD; the next life takes one off again */
    uint8_t *n = &shared[0x16C0];
    if (*n < 0x99) *n = (uint8_t)((*n & 15) == 9 ? *n + 7 : *n + 1);
}
void machine_set_exit_shots(int on) { rt_exit_shots = on ? 1 : 0; }
/* cpu2, looking up the tile at a shot (X): D += its x, as if it were at the original of the scenery drawn there */
void rt_shot_x(M6809 *c) {
    int o = c->x & 0x7FFF; int16_t px = 0;
    if (o < 0x17F0) px = (int16_t)(shared[o + 10] << 8 | shared[o + 11]);
    uint16_t d = (uint16_t)((c->a << 8 | c->b) + px + video_moved((px >> 4) + 12) * 16);
    c->a = (uint8_t)(d >> 8); c->b = (uint8_t)d;
}
/* cpu2, a shot (X) has just moved, B = it hit something solid. At the end of a level, stop it at the end wall:
   at the height of the doorway it goes in (it is moved far off and the game removes it), elsewhere it
   hits the wall (the game's own spark). All the exits are built from the same tiles. */
void rt_end_wall(M6809 *c) {
    if (c->b & 1) return;
    int cam = shared[0x1680] << 8 | shared[0x1681], end = (shared[0x16C8] - 2) << 8 | 0xE0;
    if (!snap.vram0 || shared[0x16C8] < 3 || cam < end - 0xA0) return;
    int o = c->x & 0x7FFF; if (o < 0x0400 || o >= 0x1000) return;
    int16_t vx = (int16_t)(shared[o + 6] << 8 | shared[o + 7]), px = (int16_t)(shared[o + 10] << 8 | shared[o + 11]), py = (int16_t)(shared[o + 12] << 8 | shared[o + 13]);
    if (vx <= 0) return;
    int tip = px / 16 + 11, y = 216 - py / 16, wall = 0, door = 0;
    if (y < 0 || y >= VIDEO_H) return;
    for (int k = 0; k < 3; k++) {                       /* how many 8-pixel columns of the wall's side lie behind the tip */
        int t = video_tile(&snap, tip - 8 * k, y), code = t >> 8, attr = t & 0xFF;
        if (t < 0) break;
        if (attr == 0x3C || (attr == 0x2C && (code == 0xF0 || code == 0xF3 || (code == 0x00 && door)))) door++;
        else if (attr == 0x2C && (code == 0x14 || code == 0x10)) wall++;
        else break;
    }
    if (door == 3) { shared[o + 10] = 0x70; shared[o + 11] = 0; }
    else if (wall >= 2) c->b |= 1;
}
void machine_set_infinite_ammo(int on) {
    rt_infinite_ammo = on ? 1 : 0;
    if (on && shared[0x1602] == 6 && !shared[0x16CA] && !shared[0x16CB]) shared[0x16CB] = 0x50;   /* already out: a full pistol */
}
void machine_set_infinite_lives(int on) { rt_infinite_lives = on ? 1 : 0; }
void machine_set_no_slowdown(int on) { no_slowdown = on ? 1 : 0; }
void machine_set_start_area(int area) { rt_start_area = area >= 1 && area <= 10 ? area - 1 : 0; }
void machine_set_fence_fix(int on) { rt_fence = on ? 1 : 0; }
int machine_widescreen(void) { return rt_widescreen; }

/* debug: print layer priorities and the sprite list as the renderer sees it */
void machine_debug_dump(void) {
    const VideoState *v = &snap;
    if (!v->spriteram) return;
    for (int i = 0; i < 4; i++) {
        int chip = i >> 1, l = i & 1;
        int xs = chip ? v->xscroll1[l] : v->xscroll0[l];
        printf("tilemap chip%d layer%d: xscroll=%04X pri=%d yscroll=%02X\n", chip, l, xs, (xs >> 9) & 7, chip ? v->yscroll1[l] : v->yscroll0[l]);
    }
    const uint8_t *sr = v->spriteram;
    printf("sprite ctrl 7F0-7F7: "); for (int i = 0x7F0; i < 0x7F8; i++) printf("%02X ", sr[i]); printf("\n");
    for (int s = 0; s < 0x7F0; s += 16) {
        const uint8_t *p = sr + s;
        if (p[15] == 0 && p[13] == 0 && p[11] == 0) continue;
        printf("spr %3d: live[4-9]=%02X %02X %02X %02X %02X %02X  buffered[10-15]=%02X %02X %02X %02X %02X %02X  pri(buffered)=%d pri(live)=%d\n",
               s / 16, p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[15], p[14] >> 5, p[8] >> 5);
    }
}

/* debug: checksum of the CPUs' RAM (not video memory) to find where two runs diverge */
uint32_t machine_ram_hash(void) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < (int)sizeof shared; i++) { if ((i >= 0x1500 && i < 0x1600) || (i >= 0x16A2 && i <= 0x16B2)) continue; h = (h ^ shared[i]) * 16777619u; }
    for (int i = 0; i < (int)sizeof mcu_ram; i++) h = (h ^ mcu_ram[i]) * 16777619u;
    for (int i = 0x140; i < 0x400; i++) h = (h ^ cus30[i]) * 16777619u;
    return h;
}

void machine_dump_vram(const char *path) { FILE *f = fopen(path, "wb"); if (!f) return; fwrite(vram0, 1, sizeof vram0, f); fwrite(vram1, 1, sizeof vram1, f); fclose(f); }
void machine_poke(int off, uint8_t v) { if (off >= 0 && off < 0x1800) shared[off] = v; else if (off >= 0x10000 && off < 0x10400) cus30[off - 0x10000] = v; }   /* debug: shared RAM, or 1xxxx = sound chip RAM */

void machine_dump_ram(const char *path) {
    FILE *f = fopen(path, "wb"); if (!f) return;
    fwrite(shared, 1, sizeof shared, f); fwrite(cus30, 1, sizeof cus30, f); fwrite(mcu_ram, 1, sizeof mcu_ram, f);
    fclose(f);
}
