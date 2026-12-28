#include <stdlib.h>
#include <stdio.h>
/* video.c - Namco System 86 video for Rolling Thunder: two CUS42/43 dual tilemaps,
 * CUS35/CUS39 sprites, PROM palette. Behaviour follows MAME (namcos86_v.cpp,
 * namco_cus4xtmap.cpp, namcos1_sprite.cpp, tilemap.cpp scroll handling).
 *
 * Output is a 32-bit RGB frame of the visible area: 288 x 224.
 */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "video.h"

static void unpack_tiles(void);
static uint8_t tiles0[0x18000], tiles1[0xC000];   /* MAME-shuffled planar tile data */
static uint8_t sprites[0x80000];
static uint8_t prom_tilelut[0x800], prom_sprlut[0x800], prom_addr[0x20];
static uint32_t palette[512];

/* ---- set-up ---- */
static void shuffle_tiles(uint8_t *gfx, int total) {
    int size = total * 2 / 3;
    static uint8_t buf[0x10000];
    memcpy(buf, gfx, size);
    uint8_t *d1 = gfx, *d2 = gfx + size / 2, *mono = gfx + size;
    for (int i = 0; i < size; i += 2) {
        uint8_t a = buf[i], b = buf[i + 1];
        *d1++ = (uint8_t)((a << 4) | (b & 0x0F));
        *d2++ = (uint8_t)((a & 0xF0) | (b >> 4));
        *mono ^= 0xFF; mono++;
    }
}

void video_init(const VideoRoms *r) {
    memcpy(tiles0, r->tiles0_a, 0x10000); memcpy(tiles0 + 0x10000, r->tiles0_b, 0x8000);
    memcpy(tiles1, r->tiles1_a, 0x8000);  memcpy(tiles1 + 0x8000, r->tiles1_b, 0x4000);
    shuffle_tiles(tiles0, 0x18000); shuffle_tiles(tiles1, 0xC000);
    unpack_tiles();
    memcpy(sprites, r->sprites, 0x80000);
    memcpy(prom_tilelut, r->prom_tilelut, 0x800); memcpy(prom_sprlut, r->prom_sprlut, 0x800);
    memcpy(prom_addr, r->prom_addr, 0x20);
    /* resistor network 2200/1000/470/220 ohm, normalised so all-on = 255 (MAME compute_resistor_weights) */
    const double res[4] = {2200, 1000, 470, 220}; double w[4], sum = 0;
    for (int i = 0; i < 4; i++) sum += 1.0 / res[i];
    for (int i = 0; i < 4; i++) w[i] = 255.0 * (1.0 / res[i]) / sum;
    for (int i = 0; i < 512; i++) {
        uint8_t rg = r->prom_rg[i], bl = r->prom_b[i];
        double rr = 0, gg = 0, bb = 0;
        for (int k = 0; k < 4; k++) { rr += (rg >> k & 1) * w[k]; gg += (rg >> (4 + k) & 1) * w[k]; bb += (bl >> k & 1) * w[k]; }
        int R = (int)(rr + 0.5), G = (int)(gg + 0.5), B = (int)(bb + 0.5);
        palette[i] = 0xFF000000u | (uint32_t)(R << 16 | G << 8 | B);
    }
}

/* ---- tile pixel fetch (gfx_8x8x3_planar after the shuffle) ---- */
static inline int tile_pixel(const uint8_t *gfx, int third, int code, int x, int y) {
    int o = code * 8 + y; int bit = 7 - x;
    return ((gfx[2 * third + o] >> bit & 1) << 2) | ((gfx[third + o] >> bit & 1) << 1) | (gfx[o] >> bit & 1);
}

/* every tile unpacked to one byte per pixel (drawing from the planar data took most of a frame's time) */
static uint8_t unpacked0[0x1000 * 64], unpacked1[0x800 * 64];
static void unpack_tiles(void) {
    for (int c = 0; c < 0x1000; c++) for (int i = 0; i < 64; i++) unpacked0[c * 64 + i] = (uint8_t)tile_pixel(tiles0, 0x8000, c, i & 7, i >> 3);
    for (int c = 0; c < 0x800; c++) for (int i = 0; i < 64; i++) unpacked1[c * 64 + i] = (uint8_t)tile_pixel(tiles1, 0x4000, c, i & 7, i >> 3);
}

/* visible area in MAME bitmap coordinates */
#define VIS_X0 67
#define VIS_Y0 16

#define MAXW 512
static uint8_t prio[VIDEO_H][MAXW];
static int OW = VIDEO_W, MARGIN = 0;   /* output width, extra pixels on the left */
static int16_t xsrc[MAXW];             /* widescreen margins: screen column to sample */
static int16_t xsrc_row[VIDEO_H][MAXW];   /* title room: per-row column map */
static int use_rowmap, room_spread;
static int pillar;                        /* 4:3 picture in the middle, status rows still spread */

/* Columns before the start / after the end of a level map are filled by the game with tile FF03
   in every row. In the widescreen margins, mirror the nearest real columns into that void. */
/* remembered level edges (see build_margin_map); cleared whenever a non-level screen shows,
   because the splash before a level uses the same scroll position as the level itself */
static int have_prev, prev_xs, cam, edge_valid, edge, edge_full, edge_plain, edge_tex, redge_valid, redge, redge_full, redge_plain, redge_tex;
static void edges_reset(void) { have_prev = 0; edge_valid = 0; redge_valid = 0; }

/* textured (rock): the columns vary down their height, unlike a built wall */
static int textured_cols(const VideoState *v, int c0, int n) {
    int sum = 0;
    for (int k = 0; k < n; k++) {
        int c = (c0 + k) & 63, nd = 0; uint16_t seen[32];
        for (int r = 0; r < 32; r++) {
            uint16_t t = (uint16_t)(v->vram0[2 * (r * 64 + c)] << 8 | v->vram0[2 * (r * 64 + c) + 1]); int f = 0;
            for (int j = 0; j < nd; j++) if (seen[j] == t) { f = 1; break; }
            if (!f) seen[nd++] = t;
        }
        sum += nd;
    }
    return sum > 12 * n;
}

static int plain_cols(const VideoState *v, int c0, int n) {
    for (int k = 1; k < n; k++) {
        int c = (c0 + k) & 63;
        for (int r = 0; r < 32; r++) {
            int a = 2 * (r * 64 + c0), b = 2 * (r * 64 + c);
            if (v->vram0[a] != v->vram0[b] || v->vram0[a + 1] != v->vram0[b + 1]) return 0;
        }
    }
    return 1;
}

static void build_margin_map(const VideoState *v) {
    for (int x = 0; x < OW; x++) xsrc[x] = (int16_t)(x - MARGIN);
    if (MARGIN <= 0) return;
    static uint8_t voidcol[64];
    for (int c = 0; c < 64; c++) {
        int all = 1;
        for (int r = 0; r < 32 && all; r++) { int b = 2 * (r * 64 + c); if (v->vram0[b] != 0xFF || v->vram0[b + 1] != 0x03) all = 0; }
        voidcol[c] = (uint8_t)all;
    }
    int xs = v->xscroll0[0], dx = 47;
    #define ISVOID(ox) (voidcol[((((ox) + VIS_X0) + xs - dx) & 0x1FF) >> 3])
    #define TCOL(ox) (((((ox) + VIS_X0) + xs - dx) & 0x1FF) >> 3)
    /* plain: n tile columns starting at screen x `from` are identical (no door or other feature) */
    #define PLAIN(from, n) plain_cols(v, TCOL(from), n)
    #define TEXTURED(from, n) textured_cols(v, TCOL(from), n)
    /* only when the original screen itself shows real level */
    int real = 0; for (int ox = 0; ox < VIDEO_W; ox += 8) if (!ISVOID(ox)) { real = 1; break; }
    if (!real) return;
    /* Left end of a level (no map beyond it): the level's end wall (first 5 tile columns, incl.
       the shadow it casts) is moved left to the edge of the wide picture, and the gap between
       it and the rest of the level is filled by repeating the two plain tile columns that
       follow (no posts, cracks or shadows to duplicate), joining the real level seamlessly. */
    /* The edge is remembered in unwrapped scroll coordinates, because once the player walks
       right the game reuses the empty tile columns beyond it for scenery further right. */
    int xs9 = xs & 0x1FF;
    if (have_prev) {
        int d = ((xs9 - prev_xs + 256) & 0x1FF) - 256;
        if (d > 64 || d < -64) { edge_valid = 0; redge_valid = 0; }   /* jump: new area / restart */
        cam += d;
    }
    have_prev = 1; prev_xs = xs9;
    /* How far an end wall is moved out (0..48 px). If the level's end was already on the original
       4:3 screen when first seen (as at a level start), the full amount, kept while scrolling. If
       it is first seen while scrolling towards it, the wall rests against the screen edge while
       the last 48 px scroll in and the gap opens up, so nothing ever jumps. */
    if (ISVOID(-MARGIN)) {
        int b = -MARGIN; while (b < VIDEO_W && ISVOID(b)) b++;          /* first real pixel */
        if (b < VIDEO_W) {
            if (!edge_valid) edge_full = (b >= 0);
            if (b >= -MARGIN - 16 || !edge_valid) { edge_plain = PLAIN(b, 5); edge_tex = TEXTURED(b, 3); }   /* re-checked while drawn (levels draw in over a few frames) */
            edge = cam + b; edge_valid = 1;
        }
    }
    if (edge_valid) {
        int b = edge - cam;                                              /* edge in screen pixels */
        if (b >= 0) edge_full = 1;
        if (b < -MARGIN - 64) { if (b < -2000) edge_valid = 0; }
        else {
            const int wall = 40;
            int sh = edge_full ? MARGIN : b + MARGIN; if (sh < 0) sh = 0; if (sh > MARGIN) sh = MARGIN;
            if (edge_plain)                                              /* plain wall: just carry it on */
                for (int x = 0; x < OW; x++) { int u = (x - MARGIN) - b; if (u < 0) xsrc[x] = (int16_t)(b + (u & 7)); }
            else if (edge_tex)                                           /* rock: a copy of the 48 px beside it */
                for (int x = 0; x < OW; x++) { int u = (x - MARGIN) - b; if (u < 0 && u >= -sh) xsrc[x] = (int16_t)(b + u + 48); }
            else for (int x = 0; x < OW; x++) {
                int u = (x - MARGIN) - b;
                if (u < -sh) continue;                                   /* beyond: stays void */
                else if (u < wall - sh) xsrc[x] = (int16_t)(b + u + sh);
                else if (u < wall) {
                    int i = u - (wall - sh) + (MARGIN - sh);             /* gap pattern anchored to the level side */
                    if ((i >> 3) == 4 && (i & 7) < 6) xsrc[x] = (int16_t)(b + 64 + (i & 7));   /* one post (left of tile 8) mid-gap */
                    else xsrc[x] = (int16_t)(b + wall + (i & 15));
                }
            }
        }
    }
    /* Right end of a level: the end wall (last 4 tile columns, with the exit door) is moved right
       to the edge of the wide picture and the gap is filled by repeating the two tile columns
       before it. */
    {   /* look for the map's end in the columns drawn ahead, up to 56 px past the wide picture */
        int e = -1;
        for (int ox = VIDEO_W + MARGIN; ox < VIDEO_W + MARGIN + 56; ox++) if (ISVOID(ox)) { e = ox; break; }
        if (e < 0 && ISVOID(VIDEO_W + MARGIN - 1)) e = VIDEO_W + MARGIN;   /* already inside the picture */
        if (e >= 0) {
            while (e > 0 && ISVOID(e - 1)) e--;                         /* first void pixel */
            if (!redge_valid) redge_full = (e >= VIDEO_W + 2 * MARGIN - 16 || e <= VIDEO_W);  /* wall not yet visible */
            redge_plain = PLAIN(e - 32, 4); redge_tex = TEXTURED(e - 24, 3);   /* re-checked while drawn */
            redge = cam + e; redge_valid = 1;
        }
    }
    if (redge_valid) {
        int e = redge - cam;
        if (e <= VIDEO_W) redge_full = 1;
        if (e > VIDEO_W + MARGIN + 120) { if (e > 2000) redge_valid = 0; }
        else {
            const int wall = 32;
            int sh = redge_full ? MARGIN : VIDEO_W + MARGIN - e; if (sh < 0) sh = 0; if (sh > MARGIN) sh = MARGIN;
            if (redge_plain)                                             /* plain wall: just carry it on */
                for (int x = 0; x < OW; x++) { int v_ = (x - MARGIN) - e; if (v_ >= 0) xsrc[x] = (int16_t)(e - 8 + (v_ & 7)); }
            else if (redge_tex) {                                        /* rock: 48 px of rock from further back that joins on seamlessly */
                /* (copying the 48 px right beside the edge doubles any pillar standing at the end) */
                int last = TCOL(e - 8), best = 48, bestn = -1;
                for (int off = 96; off <= 280 && e - off - 8 >= -MARGIN; off += 8) {
                    int c = TCOL(e - off - 8), n = 0;               /* column before the block vs the last real column */
                    for (int r = 0; r < 32; r++) { int a = 2 * (r * 64 + last), b = 2 * (r * 64 + c);
                        n += v->vram0[a] == v->vram0[b] && v->vram0[a + 1] == v->vram0[b + 1]; }
                    if (n > bestn) { bestn = n; best = off; }
                }
                for (int x = 0; x < OW; x++) { int v_ = (x - MARGIN) - e; if (v_ >= 0 && v_ < 48) xsrc[x] = (int16_t)(e - best + v_); }
            }
            else for (int x = 0; x < OW; x++) {
                int v = (x - MARGIN) - e;
                if (v >= sh) continue;                                        /* beyond: stays void */
                else if (v >= sh - wall) xsrc[x] = (int16_t)(e + v - sh);     /* the wall, moved out */
                else if (v >= -wall) xsrc[x] = (int16_t)(e - wall - 16 + ((v + wall) & 15));
            }
        }
    }
    #undef ISVOID
    #undef TCOL
    #undef PLAIN
    #undef TEXTURED
}

/* half-pixel scrolling: whole-pixel shift of the world for the picture being drawn (see video_render_halves) */
static int world_dx;

/* which original-screen column each output column of a row shows (NOCOL = nothing), and how many
   columns from there on are consecutive, so that whole tiles can be drawn or skipped at once */
#define NOCOL (-32768)
static void row_columns(const VideoState *v, int hud, int layerbit, int y, int16_t *src, uint8_t *run) {
    for (int x = 0; x < OW; x++) {
        int ox = x - MARGIN;                    /* x in original-screen coordinates */
        if (hud) {
            if (MARGIN >= 8 && (!use_rowmap || room_spread) && (y < 24 || y >= 208)) {   /* 208: machine-gun counter row */
                /* widescreen status rows: player-1 items (x < 96) move out to the left edge and
                   player-2 / timer items (x >= 216) to the right; high score and life bar stay */
                int sh = MARGIN - 8;
                if (ox + sh < 96) ox += sh;
                else if (ox - sh >= 216) ox -= sh;
                else if (ox < 96 || ox >= 216) ox = NOCOL;
            }
            if (ox < 0 || ox >= VIDEO_W) ox = NOCOL;
        } else if (pillar && (ox < 0 || ox >= VIDEO_W)) ox = NOCOL;
        else {
            int sx = x;
            if (world_dx && v->halflayer[layerbit]) { sx += world_dx; if (sx < 0) sx = 0; if (sx >= OW) sx = OW - 1; }
            ox = use_rowmap ? xsrc_row[y][sx] : xsrc[sx];
        }
        src[x] = (int16_t)ox;
    }
    run[OW - 1] = 1;
    for (int x = OW - 2; x >= 0; x--) run[x] = (uint8_t)(src[x + 1] == src[x] + 1 || (src[x] == NOCOL && src[x + 1] == NOCOL) ? (run[x + 1] < 8 ? run[x + 1] + 1 : 8) : 1);
}

static void draw_tilemap(const VideoState *v, uint32_t *out, int chip, int layer, int prival) {
    const uint8_t *vram = chip ? v->vram1 : v->vram0;
    int xs = chip ? v->xscroll1[layer] : v->xscroll0[layer];
    int ys = chip ? v->yscroll1[layer] : v->yscroll0[layer];
    int dx = (chip ? 46 : 47) + (layer ? 2 : 0);   /* set_offset + adj[] */
    int dy = -9;
    int hud = (chip == 1 && layer == 1);        /* fixed status layer: keep it to the original 288 columns */
    int16_t src[MAXW]; uint8_t run[MAXW]; int kind = -1;
    for (int y = 0; y < VIDEO_H; y++) {
        int k = hud ? (y < 24 || y >= 208) : 0;
        if (k != kind || (use_rowmap && !hud)) { row_columns(v, hud, chip * 2 + layer, y, src, run); kind = k; }
        int ty = ((y + VIS_Y0) + ys - dy) & 0xFF;
        for (int x = 0; x < OW; ) {
            if (src[x] == NOCOL) { x += run[x]; continue; }
            int tx = ((src[x] + VIS_X0) + xs - dx) & 0x1FF;
            int n = 8 - (tx & 7); if (n > run[x]) n = run[x];
            int base = (layer << 12) + 2 * ((ty >> 3) * 64 + (tx >> 3));
            int code = vram[base], attr = vram[base + 1]; const uint8_t *row;
            if (!chip) {
                code |= (((prom_addr[((layer & 1) << 4) + ((attr & 3) << 2)] & 0x0E) >> 1) << 8) | (v->tilebank << 11);
                row = unpacked0 + (code & 0xFFF) * 64 + (ty & 7) * 8;
            } else {
                code |= ((prom_addr[((layer & 1) << 4) + (attr & 3)] & 0xE0) >> 5) << 8;
                row = unpacked1 + (code & 0x7FF) * 64 + (ty & 7) * 8;
            }
            uint64_t eight; memcpy(&eight, row, 8);
            if (eight != 0x0707070707070707ull) {     /* 7 = the transparent pen */
                uint32_t *o = out + y * OW + x; uint8_t *p = prio[y] + x;
                row += tx & 7;
                for (int i = 0; i < n; i++)
                    if (row[i] != 7) { o[i] = palette[prom_tilelut[attr * 8 + row[i]]]; p[i] = (uint8_t)prival; }
            }
            x += n;
        }
    }
}

static void draw_sprites(const VideoState *v, uint32_t *out) {
    static const int ssize[4] = {16, 8, 32, 4};
    const uint8_t *sr = v->spriteram;
    int xoffs = sr[0x7F5] + ((sr[0x7F4] & 1) << 8), yoffs = sr[0x7F7];
    for (int s = 0x800 - 0x20; s >= 0; s -= 0x10) {
        const uint8_t *src = sr + s;
        uint8_t a1 = src[10], a2 = src[14]; int color = src[12];
        int flipx = a1 >> 5 & 1, flipy = a2 & 1;
        int sizex = ssize[(a1 & 0xC0) >> 6], sizey = ssize[(a2 & 0x06) >> 1];
        int tx = (a1 & 0x18) & ~(sizex - 1), ty = (a2 & 0x18) & ~(sizey - 1);
        int sx = src[13] + ((color & 1) << 8), sy = -src[15] - sizey;
        int code = (src[11] & 127) + (a1 & 7) * 128;
        int pri = (a2 & 0xE0) >> 5;
        /* MAME drawgfx prio_transpen: "high bit of the mask is implicitly on", so a pixel already
           taken by a sprite (priority 31) can't be overdrawn: earlier-drawn (higher-numbered) sprites win */
        uint32_t pmask = ((0xFFu << (pri + 1)) & 0xFF) | (1u << 31);
        color >>= 1;
        sx += xoffs; sy -= yoffs; sy++;
        sx &= 0x1FF; sy = ((sy + 16) & 0xFF) - 16;
        const uint8_t *g = sprites + code * 512;
        for (int yy = 0; yy < sizey; yy++) {
            int py = sy + yy - VIS_Y0; if (py < 0 || py >= VIDEO_H) continue;
            if (MARGIN > 0 && py >= 216) continue;   /* widescreen: a stray sprite sits in the bottom status row (hidden by the text in 4:3) */
            int gy = ty + (flipy ? sizey - 1 - yy : yy);
            for (int xx = 0; xx < sizex; xx++) {
                int px = (((sx + xx) & 0x1FF) - VIS_X0);
                /* 9-bit sprite x wraps at 512: map into a window centred on the original screen */
                if (px < -MARGIN - 64) px += 512; else if (px >= 512 - MARGIN - 64) px -= 512;
                if (pillar && (px < 0 || px >= VIDEO_W)) continue;   /* pillarboxed screens: characters as on the original screen */
                px += MARGIN; if (world_dx && !v->sprite_fixed[s >> 4]) px -= world_dx;
                if (px < 0 || px >= OW) continue;
                int gx = tx + (flipx ? sizex - 1 - xx : xx);
                int off = ((gy >> 4) * 256) + ((gx >> 4) * 128) + (gy & 15) * 8 + ((gx & 15) >> 1);
                int pix = (gx & 1) ? (g[off] & 0x0F) : (g[off] >> 4);
                if (pix == 15) continue;
                /* MAME PIXEL_OP_REBASE_TRANSPEN_PRIORITY: draw only if no higher layer is there,
                   but mark the pixel as taken by a sprite either way */
                if (!((1u << (prio[py][px] & 0x1F)) & pmask))
                    out[py * OW + px] = palette[256 + prom_sprlut[(color * 16 + pix) & 0x7FF]];
                prio[py][px] = 0x1F;
            }
        }
    }
}

int debug_layer_mask = 0xF;   /* bit i = draw layer i (chip i>>1, layer i&1) */
int debug_sprites = 1;
/* Title screen control room, widened to 16:9 by stretching it in horizontal bands: the window,
   ceiling lights and console row each get 48 px more on both sides by repeating a plain stretch
   of themselves; the side walls move out to the edges. Positions are original-screen pixels. */
static const struct { int y0, y1, l, ls0, ls1, r, rs0, rs1; } room_bands[] = {
    {  0,  30,  56,  40,  72, 232, 216, 248 },   /* ceiling lights */
    { 30, 128,  56,  40,  72, 232, 216, 248 },   /* window */
    {128, 224, 104,  96, 128, 216, 224, 256 },   /* consoles and floor */
};
static void build_room_map(void) {
    for (unsigned b = 0; b < sizeof room_bands / sizeof room_bands[0]; b++)
        for (int y = room_bands[b].y0; y < room_bands[b].y1 && y < VIDEO_H; y++)
            for (int x = 0; x < OW; x++) {
                int L = room_bands[b].l, R = room_bands[b].r, src;
                if (x < L) src = x;
                else if (x < L + 48) src = room_bands[b].ls0 + (x - L) % (room_bands[b].ls1 - room_bands[b].ls0);
                else if (x < R + 48) src = x - 48;
                else if (x < R + 96) src = room_bands[b].rs0 + (x - R - 48) % (room_bands[b].rs1 - room_bands[b].rs0);
                else src = x - 96;
                xsrc_row[y][x] = (int16_t)src;
            }
}

/* The control room (title, and the splash screen between areas) is recognised by a few of its
   background tiles (chip 0 layer 0: offset, code, attribute). */
static const uint16_t room_tiles[][3] = {
    {0x088,0xFF,0x02}, {0x14C,0xFF,0x02}, {0x240,0x3E,0x82}, {0x334,0x5D,0x8A}, {0x428,0xF8,0x7E}, {0x51C,0xF8,0x7E},
    {0x610,0xF8,0x7E}, {0x6D4,0x10,0x61}, {0x7C8,0x00,0x61}, {0x8BC,0xF8,0x7E}, {0x9B0,0xF8,0x7E}, {0xAA4,0xF9,0x7E},
    {0xB98,0xF9,0x7E}, {0xC8C,0xF9,0x7E}, {0xD50,0x12,0x61}, {0xE94,0x00,0x10},
};
static const uint16_t room_tiles1[][3] = {    /* chip 1 layer 0: drawn first, bottom up */
    {0x088,0xFF,0x60}, {0x130,0xFF,0x60}, {0x208,0x02,0x61}, {0x2B0,0x68,0x61}, {0x390,0xFF,0x60}, {0x588,0x98,0x61},
    {0x828,0xFF,0x60}, {0x908,0xEA,0x61}, {0x9B0,0x40,0x62}, {0xA90,0x20,0x62}, {0xB38,0x6A,0x62}, {0xC18,0x92,0x62},
    {0xCC0,0xF8,0x66}, {0xDA0,0x1A,0x65}, {0xE48,0x39,0x5D}, {0xF20,0xFF,0x5C},
};
static int room_showing(const VideoState *v) {
    if ((v->xscroll0[0] & 0x1FF) != 0x00C || (v->xscroll1[0] & 0x1FF) != 0x00B) return 0;
    int m0 = 0, m1 = 0, other = 0;
    for (unsigned i = 0; i < sizeof room_tiles / sizeof room_tiles[0]; i++) {
        const uint8_t *t = v->vram0 + room_tiles[i][0];
        if (t[0] == room_tiles[i][1] && t[1] == room_tiles[i][2]) m0++; else if (!(t[0] == 0xFF && t[1] == 0x03)) other++;
    }
    for (unsigned i = 0; i < sizeof room_tiles1 / sizeof room_tiles1[0]; i++) {
        const uint8_t *t = v->vram1 + room_tiles1[i][0];
        if (t[0] == room_tiles1[i][1] && t[1] == room_tiles1[i][2]) m1++; else if (!(t[0] == 0xFF && t[1] == 0x03)) other++;
    }
    return m0 >= 13 || (other == 0 && m1 >= 2);   /* complete, or being drawn in (rest still blank) */
}

static int16_t track_src[VIDEO_W + 96]; static int track_wide;
void video_track(const VideoState *v, int wide) {
    track_wide = 0;
    if (!wide) return;
    if (v->pillarbox || v->titleroom || room_showing(v)) { edges_reset(); return; }
    OW = VIDEO_W + 96; MARGIN = 48; build_margin_map(v);
    memcpy(track_src, xsrc, sizeof track_src); track_wide = 1;
}
int video_tile(const VideoState *v, int x, int y) {
    if (track_wide) { if (x < -48 || x >= VIDEO_W + 48) return -1; x = track_src[x + 48]; }
    else if (x < 0 || x >= VIDEO_W) return -1;
    int tx = ((x + VIS_X0) + v->xscroll0[0] - 47) & 0x1FF, ty = ((y + VIS_Y0) + v->yscroll0[0] + 9) & 0xFF;   /* as draw_tilemap, chip 0 layer 0 */
    int b = 2 * ((ty >> 3) * 64 + (tx >> 3));
    return v->vram0[b] << 8 | v->vram0[b + 1];
}
int video_moved(int x) { return track_wide && x >= -48 && x < VIDEO_W + 48 ? track_src[x + 48] - x : 0; }
void video_render_wide(const VideoState *v, uint32_t *out, int width) {
    use_rowmap = 0; room_spread = 0;
    int splash = width == VIDEO_W + 96 && !v->titleroom && !v->pillarbox && room_showing(v);
    if (width == VIDEO_W + 96 && (v->titleroom || splash)) {
        edges_reset();
        room_spread = splash;          /* splash carries the in-game status display: spread it as in play */
        VideoState o = *v; o.titleroom = 0; o.pillarbox = 0;
        OW = width; MARGIN = 48;
        build_room_map(); use_rowmap = 1;
        uint32_t bg = palette[prom_tilelut[(8 * o.backcolor + 7) & 0x7FF]];
        for (int i = 0; i < OW * VIDEO_H; i++) out[i] = bg;
        memset(prio, 0, sizeof prio);
        for (int layer = 0; layer < 8; layer++)
            for (int i = 3; i >= 0; i--) {
                int chip = i >> 1, l = i & 1;
                int xs = chip ? o.xscroll1[l] : o.xscroll0[l];
                if (((xs & 0x0E00) >> 9) == layer && (debug_layer_mask >> i & 1)) draw_tilemap(&o, out, chip, l, layer);
            }
        if (debug_sprites) draw_sprites(&o, out);
        use_rowmap = 0; room_spread = 0;
        return;
    }
    pillar = 0;
    if (width > VIDEO_W && v->pillarbox) {     /* non-level screens: original picture in the middle, black sides */
        edges_reset();
        OW = width > MAXW ? MAXW : width; MARGIN = (OW - VIDEO_W) / 2;
        for (int x = 0; x < OW; x++) xsrc[x] = (int16_t)(x - MARGIN);
        pillar = 1;
        uint32_t bg = palette[prom_tilelut[(8 * v->backcolor + 7) & 0x7FF]];
        for (int y = 0; y < VIDEO_H; y++)
            for (int x = 0; x < OW; x++) out[y * OW + x] = (x >= MARGIN && x < MARGIN + VIDEO_W) ? bg : 0xFF000000u;
        memset(prio, 0, sizeof prio);
        for (int layer = 0; layer < 8; layer++)
            for (int i = 3; i >= 0; i--) {
                int chip = i >> 1, l = i & 1;
                int xs = chip ? v->xscroll1[l] : v->xscroll0[l];
                if (((xs & 0x0E00) >> 9) == layer && (debug_layer_mask >> i & 1)) draw_tilemap(v, out, chip, l, layer);
            }
        if (debug_sprites) draw_sprites(v, out);
        pillar = 0;
        return;
    }
    OW = width > MAXW ? MAXW : width; MARGIN = (OW - VIDEO_W) / 2;
    build_margin_map(v);
    uint32_t bg = palette[prom_tilelut[(8 * v->backcolor + 7) & 0x7FF]];
    for (int i = 0; i < OW * VIDEO_H; i++) out[i] = bg;
    memset(prio, 0, sizeof prio);
    for (int layer = 0; layer < 8; layer++)
        for (int i = 3; i >= 0; i--) {
            int chip = i >> 1, l = i & 1;
            int xs = chip ? v->xscroll1[l] : v->xscroll0[l];
            if (((xs & 0x0E00) >> 9) == layer && (debug_layer_mask >> i & 1)) draw_tilemap(v, out, chip, l, layer);
        }
    if (debug_sprites) draw_sprites(v, out);
}
int video_render_halves(const VideoState *v, uint32_t *left, uint32_t *right, int width) {
    if (!v->half || !v->sprite_fixed || width <= VIDEO_W || v->pillarbox || v->titleroom || room_showing(v)) {
        video_render_wide(v, left, width); return 0;
    }
    /* world half a pixel to the left: the left half of each screen pixel shows the picture as it is,
       the right half shows it moved by one (and the other way round for the other direction) */
    world_dx = v->half > 0 ? 0 : -1; video_render_wide(v, left, width);
    world_dx = v->half > 0 ? 1 : 0;  video_render_wide(v, right, width);
    world_dx = 0;
    return 1;
}
void video_render(const VideoState *v, uint32_t *out) { video_render_wide(v, out, VIDEO_W); }

/* ---- overlay text in the game's own font (chip 1 text tiles) ----
   codes: 0-9 = 0x00-0x09, A-Z = 0x0A-0x23, space = 0xFF; punctuation looked up in font_punct */
static int font_code(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    if (ch >= 'A' && ch <= 'Z') return 0x0A + (ch - 'A');
    switch (ch) {
    case '?': return 0x24; case '!': return 0x25; case '.': return 0x26; case ',': return 0x27;
    case ':': return 0x28; case ';': return 0x29; case '&': return 0x2A; case '\'': return 0x2B;
    case '"': return 0x2C; case '[': return 0x2E; case ']': return 0x2F; case '+': return 0x32;
    case '-': return 0x33; case '=': return 0x36; case '/': return 0x37;
    case ' ': return -1;
    default: return (unsigned char)ch >= 0x80 ? (unsigned char)ch - 0x80 : -1;   /* 0x80+code = raw font tile */
    }
}
int video_font_tile(int code, int x, int y) {      /* pen 0-7 of font tile `code` (7 = transparent) */
    int bank = (prom_addr[16] & 0xE0) >> 5;
    return tile_pixel(tiles1, 0x4000, (code & 0xFF) | (bank << 8), x, y);
}
uint32_t video_font_color(int pen) { return palette[prom_tilelut[(0xFC * 8 + pen) & 0x7FF]]; }
void video_draw_text(uint32_t *out, int w, int h, int x, int y, const char *str, uint32_t tint) {
    for (; *str; str++, x += 8) {
        int code = font_code(*str);
        if (code < 0) continue;
        for (int ty = 0; ty < 8; ty++)
            for (int tx = 0; tx < 8; tx++) {
                int px = x + tx, py = y + ty;
                if (px < 0 || py < 0 || px >= w || py >= h) continue;
                int pen = video_font_tile(code, tx, ty);
                if (pen == 7) continue;
                uint32_t c = video_font_color(pen);
                if (tint) {   /* tint: scale the font's brightness onto the chosen colour */
                    int l = ((c >> 16 & 255) + (c >> 8 & 255) + (c & 255)) / 3;
                    c = 0xFF000000u | (uint32_t)(((tint >> 16 & 255) * l / 255) << 16 | ((tint >> 8 & 255) * l / 255) << 8 | ((tint & 255) * l / 255));
                }
                out[py * w + px] = c;
            }
    }
}
