/* CRT filters.
 *
 * On a real monitor each line of the picture is a soft stripe, thin where it is dark and fat where it is
 * bright. That is  picture * M1 + picture^2 * M2 , with M1 the thin stripe and M2 what a white line adds.
 * M1 and M2 are worked out once for the size of the output (each pixel averaged over the piece of line it
 * covers, so uneven scales do not band), together with the colour mask, the corners and the curve of the
 * glass. Per game frame that leaves a few textured draws. Glow is a small blurred copy added on top. */
#include "crt.h"
#include "upload.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define GX 24      /* the glass, as a mesh. SDL sends it anew each time, so keep it small (within 0.1 pixel at 4K) */
#define GY 16
typedef struct { float thin, fat, mask, glow, gamma, gain, kx, ky, corner; bool soft; } Look;
static const Look looks[CRT_N] = {
    [CRT_SCANLINES] = { 0.40f, 0.80f, 0.00f, 0.00f, 0.80f, 0.22f, 0.000f, 0.000f, 0.000f, false },
    [CRT_ARCADE]    = { 0.36f, 0.74f, 0.24f, 0.16f, 0.76f, 0.20f, 0.000f, 0.000f, 0.000f, true },
    [CRT_CURVED]    = { 0.36f, 0.74f, 0.24f, 0.16f, 0.76f, 0.28f, 0.030f, 0.045f, 0.035f, true },
};

static SDL_Texture *src_p, *src_s, *big_p, *big_s, *lay_p, *lay_s, *m1, *m2, *edge, *glow_t;
static int k_sw, k_sh, k_w, k_h, k_mode;
static SDL_Vertex vtx[(GX + 1) * (GY + 1)];
static int idx[GX * GY * 6];
static uint32_t *work;

static void drop(SDL_Texture **t) { if (*t) SDL_DestroyTexture(*t); *t = NULL; }
void crt_reset(void) {
    drop(&src_p); drop(&src_s); drop(&big_p); drop(&big_s); drop(&lay_p); drop(&lay_s);
    drop(&m1); drop(&m2); drop(&edge); drop(&glow_t); free(work); work = NULL; k_w = 0;
}

/* where on the picture (-1..1) the glass at u,v shows */
static void bend(const Look *l, float u, float v, float *pu, float *pv) {
    *pu = u * (1 + l->kx * v * v); *pv = v * (1 + l->ky * u * u);
}
/* running total of a soft stripe across lines, for averaging: stripe centre at .5 of each line */
static float stripe_sum[2][1025], stripe_all[2];
static void stripes(const Look *l) {
    for (int k = 0; k < 2; k++) {
        float w = k ? l->fat : l->thin, s = 0;
        for (int i = 0; i < 1024; i++) {
            float d = ((i + .5f) / 1024 - .5f) / w;
            stripe_sum[k][i] = s; s += expf(-d * d * 2.0f) / 1024;
        }
        stripe_sum[k][1024] = stripe_all[k] = s;
    }
}
static float upto(int k, float y) {
    float f = floorf(y), t = (y - f) * 1024; int i = (int)t;
    return f * stripe_all[k] + stripe_sum[k][i] + (stripe_sum[k][i + 1] - stripe_sum[k][i]) * (t - i);
}
static uint32_t rgb(const float c[3]) {
    uint32_t o = 0;
    for (int i = 0; i < 3; i++) { float v = c[i] * 255 + .5f; o = o << 8 | (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
    return o | 0xFF000000u;
}

static bool build(SDL_Renderer *ren, int sw, int sh, int w, int h, int mode) {
    const Look *l = &looks[mode];
    crt_reset();
    int ky = (h + sh - 1) / sh; if (ky < 1) ky = 1; if (ky > 10) ky = 10;
    int kx = l->soft ? 1 : (w + sw - 1) / sw; if (kx < 1) kx = 1; if (kx > 5) kx = 5;
#define TEX(t, acc, tw, th) (*(t) = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, acc, tw, th))
    if (!TEX(&src_p, SDL_TEXTUREACCESS_STREAMING, sw, sh) || !TEX(&src_s, SDL_TEXTUREACCESS_STREAMING, sw, sh) ||
        !TEX(&big_p, SDL_TEXTUREACCESS_TARGET, sw * kx, sh * ky) || !TEX(&big_s, SDL_TEXTUREACCESS_TARGET, sw * kx, sh * ky) ||
        !TEX(&lay_p, SDL_TEXTUREACCESS_TARGET, w, h) || !TEX(&lay_s, SDL_TEXTUREACCESS_TARGET, w, h) ||
        !TEX(&m1, SDL_TEXTUREACCESS_STATIC, w, h) || !TEX(&m2, SDL_TEXTUREACCESS_STATIC, w, h) ||
        (l->corner > 0 && !TEX(&edge, SDL_TEXTUREACCESS_STATIC, w, h)) ||
        !TEX(&glow_t, SDL_TEXTUREACCESS_STREAMING, sw / 8, sh / 4) ||
        !(work = malloc((size_t)w * h * 4 * 3))) { crt_reset(); return false; }
    SDL_SetTextureScaleMode(src_p, SDL_SCALEMODE_NEAREST); SDL_SetTextureScaleMode(src_s, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureScaleMode(lay_p, SDL_SCALEMODE_NEAREST); SDL_SetTextureScaleMode(lay_s, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureScaleMode(m1, SDL_SCALEMODE_NEAREST); SDL_SetTextureScaleMode(m2, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureScaleMode(big_p, SDL_SCALEMODE_LINEAR); SDL_SetTextureScaleMode(big_s, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureScaleMode(glow_t, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(src_p, SDL_BLENDMODE_NONE); SDL_SetTextureBlendMode(src_s, SDL_BLENDMODE_NONE);
    SDL_SetTextureBlendMode(big_p, SDL_BLENDMODE_NONE); SDL_SetTextureBlendMode(big_s, SDL_BLENDMODE_NONE);
    SDL_SetTextureBlendMode(lay_p, SDL_BLENDMODE_NONE); SDL_SetTextureBlendMode(lay_s, SDL_BLENDMODE_ADD);
    SDL_SetTextureBlendMode(m1, SDL_BLENDMODE_MOD); SDL_SetTextureBlendMode(m2, SDL_BLENDMODE_MOD);
    SDL_SetTextureBlendMode(glow_t, SDL_BLENDMODE_ADD);
    if (edge) { SDL_SetTextureScaleMode(edge, SDL_SCALEMODE_NEAREST); SDL_SetTextureBlendMode(edge, SDL_BLENDMODE_MOD); }

    stripes(l);
    float per = (float)h / sh;                              /* output pixels per line: too few and lines fade out */
    float deep = per < 2 ? 0 : per > 3 ? 1 : per - 2;
    int tri = (h + 180) / 360; if (tri < 3) tri = 3;        /* colour stripes: 3 pixels at 1080, 6 at 2160 */
    float mdeep = h < 700 ? 0 : l->mask, col[16][3];
    if (tri > 15) tri = 15;
    for (int x = 0; x < tri; x++) for (int c = 0; c < 3; c++) {
        float a = (float)x / tri, b = (float)(x + 1) / tri, lo = c / 3.0f, hi = (c + 1) / 3.0f;
        float over = (b < hi ? b : hi) - (a > lo ? a : lo); if (over < 0) over = 0;
        col[x][c] = 1 - mdeep * (1 - over * tri);
    }
    float asp = (float)w / h, rad = l->corner * 2;
    uint32_t *a = work, *b = a + (size_t)w * h, *e = b + (size_t)w * h;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        float u = (x + .5f) / w * 2 - 1, v = (y + .5f) / h * 2 - 1, pu, pv;
        bend(l, u, v, &pu, &pv);
        float line = (pv + 1) * .5f * sh, half = .5f * sh / h * (1 + l->ky * u * u), s[2];
        for (int k = 0; k < 2; k++) s[k] = 1 - deep + deep * (upto(k, line + half) - upto(k, line - half)) / (2 * half);
        float shade = 1;
        if (rad > 0) {                                      /* round the corners off, one pixel soft, and dim a little towards them */
            float qx = fabsf(pu) * asp - (asp - rad), qy = fabsf(pv) - (1 - rad);
            float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0, in = qx > qy ? qx : qy;
            float d = (sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - rad) * h * .5f;
            shade = .5f - d * .6f; shade = shade < 0 ? 0 : shade > 1 ? 1 : shade;
            shade *= 1 - .16f * pu * pu * pv * pv - .05f * (pu * pu + pv * pv);
        }
        float c1[3], c2[3];
        for (int c = 0; c < 3; c++) { c1[c] = s[0] * col[x % tri][c]; c2[c] = (s[1] - s[0]) * col[x % tri][c]; }
        a[(size_t)y * w + x] = rgb(c1); b[(size_t)y * w + x] = rgb(c2);
        if (edge) { float c3[3] = { shade, shade, shade }; e[(size_t)y * w + x] = rgb(c3); }
    }
    SDL_UpdateTexture(m1, NULL, a, w * 4); SDL_UpdateTexture(m2, NULL, b, w * 4);
    if (edge) SDL_UpdateTexture(edge, NULL, e, w * 4);

    for (int j = 0, n = 0; j <= GY; j++) for (int i = 0; i <= GX; i++, n++) {
        float u = 2.0f * i / GX - 1, v = 2.0f * j / GY - 1, pu, pv;
        bend(l, u, v, &pu, &pv);
        vtx[n].position.x = (float)w * i / GX; vtx[n].position.y = (float)h * j / GY;
        vtx[n].tex_coord.x = (pu + 1) / 2; vtx[n].tex_coord.y = (pv + 1) / 2;
        vtx[n].color.r = vtx[n].color.g = vtx[n].color.b = vtx[n].color.a = 1;
    }
    for (int j = 0, n = 0; j < GY; j++) for (int i = 0; i < GX; i++) {
        int p = j * (GX + 1) + i, q = p + GX + 1;
        idx[n++] = p; idx[n++] = p + 1; idx[n++] = q; idx[n++] = q; idx[n++] = p + 1; idx[n++] = q + 1;
    }
    k_sw = sw; k_sh = sh; k_w = w; k_h = h; k_mode = mode;
    return true;
}

/* the part that needs no graphics device, so that it can be done ahead on another core */
static uint32_t p_main[CRT_MAXW * CRT_MAXH], p_square[CRT_MAXW * CRT_MAXH], p_glow[128 * 64];
static int p_mode, p_sw, p_sh;
static void make_glow(const uint32_t *px, int sw, int sh) {
    enum { MW = 128, MH = 64 };
    static float g[2][MH][MW][3];
    int gw = sw / 8, gh = sh / 4;
    if (gw > MW || gh > MH) return;
    for (int y = 0; y < gh; y++) for (int x = 0; x < gw; x++) {
        int t[3] = { 0, 0, 0 };
        for (int j = 0; j < 4; j++) for (int i = 0; i < 8; i++) {
            uint32_t p = px[(y * 4 + j) * sw + x * 8 + i];
            t[0] += p >> 16 & 255; t[1] += p >> 8 & 255; t[2] += p & 255;
        }
        for (int c = 0; c < 3; c++) g[0][y][x][c] = t[c] / 32.0f;
    }
    static const float k[4] = { .30f, .22f, .10f, .03f };
    for (int pass = 0; pass < 2; pass++)
        for (int y = 0; y < gh; y++) for (int x = 0; x < gw; x++) for (int c = 0; c < 3; c++) {
            float s = 0;
            for (int d = -3; d <= 3; d++) {
                int xx = pass ? x : x + d, yy = pass ? y + d : y;
                xx = xx < 0 ? 0 : xx >= gw ? gw - 1 : xx; yy = yy < 0 ? 0 : yy >= gh ? gh - 1 : yy;
                s += g[pass][yy][xx][c] * k[abs(d)];
            }
            g[!pass][y][x][c] = s;
        }
    for (int y = 0; y < gh; y++) for (int x = 0; x < gw; x++) {
        float c[3]; for (int i = 0; i < 3; i++) c[i] = g[0][y][x][i] / 255;
        p_glow[y * gw + x] = rgb(c);
    }
}

void crt_prepare(const uint32_t *px, int sw, int sh, int mode) {
    static uint32_t l1[3][256], l2[3][256]; static int lmode;
    p_mode = 0;
    if (mode <= CRT_OFF || mode >= CRT_N || sw > CRT_MAXW || sh > CRT_MAXH) return;
    if (lmode != mode) {
        for (int i = 0; i < 256; i++) {
            float v = powf(i / 255.0f, looks[mode].gamma);  /* lift the middle tones: the gaps between lines cost light */
            for (int c = 0; c < 3; c++) { l1[c][i] = (uint32_t)(v * 255 + .5f) << (16 - 8 * c); l2[c][i] = (uint32_t)(v * v * 255 + .5f) << (16 - 8 * c); }
        }
        lmode = mode;
    }
    uint32_t last = ~px[0], a = 0, b = 0;
    for (int i = 0; i < sw * sh; i++) {
        uint32_t p = px[i];
        if (p != last) { int r = p >> 16 & 255, g = p >> 8 & 255, u = p & 255; a = l1[0][r] | l1[1][g] | l1[2][u]; b = l2[0][r] | l2[1][g] | l2[2][u]; last = p; }
        p_main[i] = a; p_square[i] = b;
    }
    if (looks[mode].glow > 0) make_glow(p_main, sw, sh);
    p_mode = mode; p_sw = sw; p_sh = sh;
}

static void layer(SDL_Renderer *ren, SDL_Texture *lay, SDL_Texture *big, SDL_Texture *src, SDL_Texture *m) {
    SDL_SetRenderTarget(ren, big); SDL_RenderTexture(ren, src, NULL, NULL);
    SDL_SetRenderTarget(ren, lay);
    if (looks[k_mode].kx > 0) SDL_RenderGeometry(ren, big, vtx, (GX + 1) * (GY + 1), idx, GX * GY * 6);
    else SDL_RenderTexture(ren, big, NULL, NULL);
    SDL_RenderTexture(ren, m, NULL, NULL);
}

bool crt_draw(SDL_Renderer *ren, const uint32_t *px, int sw, int sh, SDL_FRect dst, int mode, bool fresh) {
    if (mode <= CRT_OFF || mode >= CRT_N) { if (k_w) crt_reset(); return false; }
    int w = (int)(dst.w + .5f), h = (int)(dst.h + .5f);
    if (w < 64 || h < 64) return false;
    /* while the window is being dragged, stretch the last size instead of working everything out each frame */
    static int want_w, want_h; static Uint64 since;
    if (w != want_w || h != want_h) { want_w = w; want_h = h; since = SDL_GetTicks(); }
    SDL_FRect d = { floorf(dst.x + .5f), floorf(dst.y + .5f), (float)w, (float)h };
    if (k_w && sw == k_sw && sh == k_sh && mode == k_mode && SDL_GetTicks() - since < 200) { w = k_w; h = k_h; }
    if (w != k_w || h != k_h || sw != k_sw || sh != k_sh || mode != k_mode) {
        if (!build(ren, sw, sh, w, h, mode)) return false;
        fresh = true;
    }
    if (fresh) {
        if (p_mode != mode || p_sw != sw || p_sh != sh) crt_prepare(px, sw, sh, mode);
        if (p_mode != mode) return false;
        upload(ren, src_p, p_main, sw, sh); upload(ren, src_s, p_square, sw, sh);
        if (looks[mode].glow > 0) upload(ren, glow_t, p_glow, sw / 8, sh / 4);
        layer(ren, lay_s, big_s, src_s, m2);
        layer(ren, lay_p, big_p, src_p, m1);
        SDL_RenderTexture(ren, lay_s, NULL, NULL);          /* still aimed at lay_p: it ends up holding the finished picture */
        if (looks[mode].glow > 0) {
            Uint8 g = (Uint8)(looks[mode].glow * 255);
            SDL_SetTextureColorMod(glow_t, g, g, g);
            SDL_RenderTexture(ren, glow_t, NULL, NULL);
        }
        if (edge) SDL_RenderTexture(ren, edge, NULL, NULL); /* the rounded edge of the glass, over glow and all */
        SDL_SetRenderTarget(ren, NULL);
    }
    /* the gaps and the mask cost light: like a real tube, run brighter to make up for it */
    Uint8 g = (Uint8)(looks[mode].gain * 255);
    SDL_SetTextureBlendMode(lay_p, SDL_BLENDMODE_NONE); SDL_SetTextureColorMod(lay_p, 255, 255, 255);
    bool ok = SDL_RenderTexture(ren, lay_p, NULL, &d);
    SDL_SetTextureBlendMode(lay_p, SDL_BLENDMODE_ADD); SDL_SetTextureColorMod(lay_p, g, g, g);
    return SDL_RenderTexture(ren, lay_p, NULL, &d) && ok;
}
