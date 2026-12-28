/* machine.h - the Rolling Thunder board (Namco System 86): three recompiled CPUs,
 * memory maps, interrupts and inputs. Shared by the SDL front end and the headless test. */
#ifndef MACHINE_H
#define MACHINE_H
#include <stdint.h>
#include "video.h"

#define MACHINE_FPS (6144000.0 / (384.0 * 264.0))   /* 60.606 Hz */
#define AUDIO_RATE 48000
#define AUDIO_SAMPLES_PER_FRAME 792                  /* 48000 / 60.606 exactly */

/* inputs: one bit per control, 1 = pressed */
enum {
    IN_P1_LEFT = 1 << 0, IN_P1_RIGHT = 1 << 1, IN_P1_UP = 1 << 2, IN_P1_DOWN = 1 << 3,
    IN_P1_SHOOT = 1 << 4, IN_P1_JUMP = 1 << 5,
    IN_P2_LEFT = 1 << 6, IN_P2_RIGHT = 1 << 7, IN_P2_UP = 1 << 8, IN_P2_DOWN = 1 << 9,
    IN_P2_SHOOT = 1 << 10, IN_P2_JUMP = 1 << 11,
    IN_COIN1 = 1 << 12, IN_COIN2 = 1 << 13, IN_START1 = 1 << 14, IN_START2 = 1 << 15,
    IN_SERVICE = 1 << 16, IN_SERVICE_COIN = 1 << 17,
};

/* returns NULL on success, or a message naming the missing/bad ROM file */
const char *machine_init(const char *rompath);   /* a folder or a zip; returns an error message or NULL */
void machine_reset(void);
void machine_set_inputs(uint32_t bits);
void machine_set_dips(uint8_t dswa, uint8_t dswb);
/* run one video frame; fills `audio` with AUDIO_SAMPLES_PER_FRAME mono samples (may be NULL) */
void machine_run_frame(float *audio);
/* the video state as of the last vblank (what the screen shows) */
void machine_render(uint32_t *rgb_out);
int machine_render_halves(uint32_t *left, uint32_t *right, int width);
void machine_render_wide(uint32_t *rgb_out, int width);
/* diagnostics: non-NULL if a CPU reached code that was not recompiled */
const char *machine_error(void);
long machine_frame_count(void);
/* widescreen game-logic patches; takes full effect from the next reset */
void machine_set_widescreen(int on);
void machine_set_free_roam(int on);  /* float through the levels, ignoring everything */
void machine_set_quick_controls(int on);  /* controls act 2 frames sooner; jumps still count just past a ledge */
void machine_set_exit_shots(int on);     /* shots go into the exit doorway or hit the wall beside it */
void machine_set_infinite_ammo(int on);  /* shooting uses up no bullets, pistol or machine gun */
void machine_set_infinite_lives(int on);  /* dying no longer uses up a life */
void machine_set_no_slowdown(int on);  /* keep full speed when the arcade board would have slowed down */
void machine_set_start_area(int area);  /* 1-10: where a new game begins */
void machine_set_fence_fix(int on);   /* no ledge jumps from behind fences (changes gameplay, takes effect at once) */
int machine_widescreen(void);
#endif
