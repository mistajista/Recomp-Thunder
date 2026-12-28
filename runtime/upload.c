/* upload.c - SDL's Direct3D 11 renderer creates and frees a staging texture on every SDL_UpdateTexture. At a few
 * uploads per game frame that is about 16 MB every 11 frames, and the driver's housekeeping then held up a screen
 * refresh at exactly that interval. Here a few staging textures are made once and used in turn.
 * Upload before drawing with the texture in the same refresh: what SDL still has queued is not carried out first.
 * (SDL_FlushRenderer would do that, but SDL then forgets that blending was on, and 'no blending' stays without effect.) */
#include "upload.h"
#include <string.h>
#ifdef _WIN32
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#define SIZES 4
#define RING 6
typedef struct { int w, h, next; DXGI_FORMAT fmt; ID3D11Texture2D *t[RING]; } Pool;
static Pool pools[SIZES];
static ID3D11Device *dev;                       /* only compared, except through ctx */
static ID3D11DeviceContext *ctx;

static void drop(Pool *p) { for (int i = 0; i < RING; i++) if (p->t[i]) ID3D11Texture2D_Release(p->t[i]); memset(p, 0, sizeof *p); }
void upload_reset(void) {
    for (int i = 0; i < SIZES; i++) drop(&pools[i]);
    if (ctx) ID3D11DeviceContext_Release(ctx);
    ctx = NULL; dev = NULL;
}
static bool upload_d3d11(SDL_Renderer *ren, SDL_Texture *tex, const uint8_t *px, int w, int h) {
    ID3D11Device *d = SDL_GetPointerProperty(SDL_GetRendererProperties(ren), SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, NULL);
    ID3D11Texture2D *dst = SDL_GetPointerProperty(SDL_GetTextureProperties(tex), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, NULL);
    if (!d || !dst) return false;
    if (d != dev) { upload_reset(); dev = d; ID3D11Device_GetImmediateContext(d, &ctx); }
    D3D11_TEXTURE2D_DESC desc; ID3D11Texture2D_GetDesc(dst, &desc);
    if ((int)desc.Width < w || (int)desc.Height < h) return false;
    Pool *p = NULL;
    for (int i = 0; i < SIZES && !p; i++) if (pools[i].w == w && pools[i].h == h && pools[i].fmt == desc.Format) p = &pools[i];
    for (int i = 0; i < SIZES && !p; i++) if (!pools[i].w) p = &pools[i];
    if (!p) { p = &pools[0]; drop(p); }         /* sizes only change with the settings */
    if (!p->w) {
        desc.Width = w; desc.Height = h; desc.MipLevels = desc.ArraySize = 1; desc.SampleDesc.Count = 1; desc.SampleDesc.Quality = 0;
        desc.BindFlags = desc.MiscFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; desc.Usage = D3D11_USAGE_STAGING;
        for (int i = 0; i < RING; i++) if (FAILED(ID3D11Device_CreateTexture2D(d, &desc, NULL, &p->t[i]))) { p->t[i] = NULL; drop(p); return false; }
        p->w = w; p->h = h; p->fmt = desc.Format;
    }
    for (int n = 0; n < RING; n++) {            /* the card may still be reading the last ones */
        ID3D11Resource *s = (ID3D11Resource *)p->t[p->next]; p->next = (p->next + 1) % RING;
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(ID3D11DeviceContext_Map(ctx, s, 0, D3D11_MAP_WRITE, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) continue;
        for (int y = 0; y < h; y++) memcpy((uint8_t *)m.pData + (size_t)y * m.RowPitch, px + (size_t)y * w * 4, (size_t)w * 4);
        ID3D11DeviceContext_Unmap(ctx, s, 0);
        ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)dst, 0, 0, 0, 0, s, 0, NULL);
        return true;
    }
    return false;
}
#else
static bool upload_d3d11(SDL_Renderer *ren, SDL_Texture *tex, const uint8_t *px, int w, int h) { (void)ren; (void)tex; (void)px; (void)w; (void)h; return false; }
void upload_reset(void) { }
#endif
void upload(SDL_Renderer *ren, SDL_Texture *tex, const void *px, int w, int h) {
    if (!upload_d3d11(ren, tex, px, w, h)) { SDL_Rect r = { 0, 0, w, h }; SDL_UpdateTexture(tex, &r, px, w * 4); }
}
