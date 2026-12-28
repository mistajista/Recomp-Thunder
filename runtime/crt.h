/* CRT filters: drawn with plain SDL_Renderer steps (no shaders), sized from the output picture. */
#ifndef CRT_H
#define CRT_H
#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>
enum { CRT_OFF, CRT_SCANLINES, CRT_ARCADE, CRT_CURVED, CRT_N };
/* px: sw x sh picture (sw = two samples per game pixel). fresh: the picture changed since the last call.
 * Returns false when the filter could not be drawn (draw the plain picture instead). */
bool crt_draw(SDL_Renderer *ren, const uint32_t *px, int sw, int sh, SDL_FRect dst, int mode, bool fresh);
/* call for every new picture, before crt_draw; may run on another thread while nothing is being drawn */
#define CRT_MAXW 1024
#define CRT_MAXH 256
void crt_prepare(const uint32_t *px, int sw, int sh, int mode);
void crt_reset(void);   /* the graphics device was reset: build everything again */
#endif
