/* upload.h - sends a picture to a texture without making the graphics driver allocate anything */
#ifndef UPLOAD_H
#define UPLOAD_H
#include <SDL3/SDL.h>
/* the top left w x h of tex := px (32-bit pixels, rows of w). As SDL_UpdateTexture, which it falls back on */
void upload(SDL_Renderer *ren, SDL_Texture *tex, const void *px, int w, int h);
void upload_reset(void);        /* the graphics device was reset, or the program ends */
#endif
