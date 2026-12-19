/* sound.h - Rolling Thunder audio: YM2151 (via ymfm), Namco CUS30 wavetable, 63701X voice player.
 * Writes are stamped with the CPU cycle within the current frame, so the audio
 * renderer can apply them at the right sample. */
#ifndef SOUND_H
#define SOUND_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void sound_init(const uint8_t *voice_rom /* 0x80000 */, const uint8_t *cus30_ram /* 0x400, read live */);
void sound_reset(void);
void sound_ym_write(int cycle, int port, uint8_t data);     /* port 0 = address, 1 = data */
void sound_cus30_write(int cycle, int reg, uint8_t data);   /* reg 0x00-0x3F (CUS30 offset 0x100+reg) */
void sound_voice_write(int cycle, int offset, uint8_t data);/* 63701X offset 0-3 */
/* render one frame of mono audio; cycles_per_frame maps cycle stamps to samples */
void sound_render_frame(float *out, int nsamples, int cycles_per_frame);
#ifdef __cplusplus
}
#endif
#endif
