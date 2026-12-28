#ifndef VIDEO_H_INCLUDED
#define VIDEO_H_INCLUDED
#include <stdint.h>
#define VIDEO_W 288
#define VIDEO_H 224

typedef struct {
    const uint8_t *tiles0_a, *tiles0_b;   /* rt1_7.7r (64K), rt1_8.7s (32K) */
    const uint8_t *tiles1_a, *tiles1_b;   /* rt1_5.4r (32K), rt1_6.4s (16K) */
    const uint8_t *sprites;               /* rt1_9 .. rt1_16 (512K) */
    const uint8_t *prom_rg, *prom_b;      /* rt1-1.3r, rt1-2.3s */
    const uint8_t *prom_tilelut, *prom_sprlut, *prom_addr;   /* rt1-3.4v, rt1-4.5v, rt1-5.6u */
} VideoRoms;

typedef struct {
    const uint8_t *vram0, *vram1;         /* 0x2000 each: tilemap chips 0 and 1 */
    const uint8_t *spriteram;             /* 0x800 */
    uint16_t xscroll0[2], xscroll1[2];    /* includes priority in bits 9-11 */
    uint8_t yscroll0[2], yscroll1[2];
    uint8_t backcolor, tilebank;
    uint8_t titleroom;                    /* widescreen: the title's control room is showing (widen it) */
    int8_t half;                          /* widescreen: the world should appear half a pixel further left (1) or right (-1) */
    uint8_t halflayer[4];                 /* the tile layers that move with the world (chip * 2 + layer) */
    const uint8_t *sprite_fixed;          /* per sprite slot: 1 = fixed to the screen (the player), not to the world */
    uint8_t pillarbox;                    /* widescreen output, but show the original 4:3 picture centred */
} VideoState;

void video_init(const VideoRoms *r);
/* overlay text in the game's own font; tint 0 = the font's own colours */
void video_draw_text(uint32_t *out, int w, int h, int x, int y, const char *str, uint32_t tint);
int video_font_tile(int code, int x, int y);
uint32_t video_font_color(int pen);
/* widescreen moves some end walls. video_track: once per game frame, keeps count of that the same way
   whether or not the frame is drawn. video_tile: scenery tile (code << 8 | attribute) shown at a point of the
   screen (original-screen x, so -48..335 in widescreen), or -1. */
void video_track(const VideoState *v, int wide);
int video_tile(const VideoState *v, int x, int y);
int video_moved(int x);      /* how far to the right of x the original of what is shown at x lies */
void video_render(const VideoState *v, uint32_t *out);
/* wider output centred on the original screen; width <= 512, out is width x VIDEO_H */
void video_render_wide(const VideoState *v, uint32_t *out, int width);
/* as above, as two pictures: the left and right halves of every pixel. Returns 1 if they differ. */
int video_render_halves(const VideoState *v, uint32_t *left, uint32_t *right, int width);
#endif
