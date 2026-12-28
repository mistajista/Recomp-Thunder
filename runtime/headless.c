/* headless.c - run the machine without a window: writes PPM frames and a WAV of the audio.
 * usage: headless <rom dir> <frames> [dump_every] [input_script]
 * input script lines: "<frame> <hex input bits>" (bits as in machine.h) */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include "machine.h"
extern FILE *vram_log, *cmd_log, *vread_log;
extern int watch_lo, watch_hi;
extern FILE *snd_log;
void machine_dump_vram(const char *path);
uint32_t machine_ram_hash(void);
void machine_dump_ram(const char *path);
void machine_debug_dump(void);
extern int debug_layer_mask, debug_sprites;

static void write_wav_header(FILE *f, uint32_t nsamples) {
    uint32_t data = nsamples * 2, riff = 36 + data, rate = AUDIO_RATE, byterate = AUDIO_RATE * 2, fmt = 16;
    uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&byterate, 4, 1, f);
    fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s <rom dir> <frames> [dump_every] [input_script]\n", argv[0]); return 1; }
    if (getenv("LAYERS")) debug_layer_mask = (int)strtol(getenv("LAYERS"), 0, 16);
    if (getenv("NOSPR")) debug_sprites = 0;
    if (getenv("SNDLOG")) snd_log = fopen(getenv("SNDLOG"), "w");
    if (getenv("FENCE")) machine_set_fence_fix(atoi(getenv("FENCE")));
    if (getenv("WATCH")) sscanf(getenv("WATCH"), "%x-%x", &watch_lo, &watch_hi);
    if (getenv("VREADLOG")) vread_log = fopen(getenv("VREADLOG"), "w");
    if (getenv("CMDLOG")) cmd_log = fopen(getenv("CMDLOG"), "w");
    if (getenv("VRAMLOG")) vram_log = fopen(getenv("VRAMLOG"), "w");
    const char *e = machine_init(argv[1]);
    if (e) { fprintf(stderr, "%s\n", e); return 1; }
    if (getenv("WIDE")) { machine_set_widescreen(1); machine_reset(); }
    if (getenv("DSWA")) machine_set_dips((uint8_t)strtol(getenv("DSWA"), 0, 16), getenv("DSWB") ? (uint8_t)strtol(getenv("DSWB"), 0, 16) : 0xFF);
    long frames = atol(argv[2]), every = argc > 3 ? atol(argv[3]) : 0;
    long script_frame[4096]; uint32_t script_bits[4096]; int nscript = 0, si = 0;
    long dip_frame[64]; uint8_t dip_a[64], dip_b[64]; int ndip = 0, di = 0;
    long roam_frame[64]; int roam_val[64], nroam = 0, vi = 0;
    long quick_frame[64]; int quick_val[64], nquick = 0, qi = 0;
    long exit_frame[64]; int exit_val[64], nexit = 0, ei = 0;
    long ammo_frame[64]; int ammo_val[64], nammo = 0, bi = 0;
    long lives_frame[64]; int lives_val[64], nlives = 0, li = 0;
    long over_frame[64]; int over_val[64], nover = 0, oi = 0;
    long start_frame[64]; int start_val[64], nstart = 0, sti = 0;
    long fence_frame[64]; int fence_val[64], nfence = 0, fi = 0;
    if (argc > 4) {
        FILE *s = fopen(argv[4], "r");
        char line[128];
        while (s && nscript < 4096 && fgets(line, sizeof line, s)) {
            int w;
            if (sscanf(line, "W %d", &w) == 1) { machine_set_widescreen(w); machine_reset(); continue; }
            { long vf; int vv; if (sscanf(line, "V %ld %d", &vf, &vv) == 2) { if (nroam < 64) { roam_frame[nroam] = vf; roam_val[nroam++] = vv; } continue; }
              if (sscanf(line, "V %d", &vv) == 1) { machine_set_free_roam(vv); continue; } }
            { long jf; int jv; if (sscanf(line, "J %ld %d", &jf, &jv) == 2) { if (nquick < 64) { quick_frame[nquick] = jf; quick_val[nquick++] = jv; } continue; }
              if (sscanf(line, "J %d", &jv) == 1) { machine_set_quick_controls(jv); continue; } }
            { long ef; int ev_; if (sscanf(line, "E %ld %d", &ef, &ev_) == 2) { if (nexit < 64) { exit_frame[nexit] = ef; exit_val[nexit++] = ev_; } continue; }
              if (sscanf(line, "E %d", &ev_) == 1) { machine_set_exit_shots(ev_); continue; } }
            { long bf; int bv; if (sscanf(line, "B %ld %d", &bf, &bv) == 2) { if (nammo < 64) { ammo_frame[nammo] = bf; ammo_val[nammo++] = bv; } continue; }
              if (sscanf(line, "B %d", &bv) == 1) { machine_set_infinite_ammo(bv); continue; } }
            { long lf; int lv; if (sscanf(line, "L %ld %d", &lf, &lv) == 2) { if (nlives < 64) { lives_frame[nlives] = lf; lives_val[nlives++] = lv; } continue; }
              if (sscanf(line, "L %d", &lv) == 1) { machine_set_infinite_lives(lv); continue; } }
            { long of; int ov; if (sscanf(line, "O %ld %d", &of, &ov) == 2) { if (nover < 64) { over_frame[nover] = of; over_val[nover++] = ov; } continue; }
              if (sscanf(line, "O %d", &ov) == 1) { machine_set_no_slowdown(ov); continue; } }
            { long sf; int sv; if (sscanf(line, "S %ld %d", &sf, &sv) == 2) { if (nstart < 64) { start_frame[nstart] = sf; start_val[nstart++] = sv; } continue; }
              if (sscanf(line, "S %d", &sv) == 1) { machine_set_start_area(sv); continue; } }
            { long ff; int fv; if (sscanf(line, "F %ld %d", &ff, &fv) == 2) { if (nfence < 64) { fence_frame[nfence] = ff; fence_val[nfence++] = fv; } continue; }
              if (sscanf(line, "F %d", &fv) == 1) { machine_set_fence_fix(fv); continue; } }   /* recorded widescreen state */
            { long df; unsigned da, db;
              if (sscanf(line, "D %ld %x %x", &df, &da, &db) == 3) { if (ndip < 64) { dip_frame[ndip] = df; dip_a[ndip] = (uint8_t)da; dip_b[ndip++] = (uint8_t)db; } continue; }
              if (sscanf(line, "D %x %x", &da, &db) == 2) { machine_set_dips((uint8_t)da, (uint8_t)db); continue; } }   /* recorded DIP switches */
            if (sscanf(line, "%ld %x", &script_frame[nscript], &script_bits[nscript]) == 2) nscript++;
        }
        if (s) fclose(s);
    }
    FILE *wav = fopen("audio.wav", "wb"); write_wav_header(wav, 0);
    static float buf[AUDIO_SAMPLES_PER_FRAME]; static uint32_t rgb[512 * VIDEO_H];
    uint32_t total = 0; float peak = 0;
    clock_t t0 = clock();
    void machine_poke(int off, uint8_t v);
    for (long f = 0; f < frames; f++) {
        if (getenv("POKE")) {   /* debug: POKE=off=val@frame[,off=val@frame...] (shared RAM offsets, hex) */
            const char *q = getenv("POKE"); unsigned o, v; long pf; int n;
            while (sscanf(q, "%x=%x@%ld%n", &o, &v, &pf, &n) == 3) { if (pf == f) machine_poke((int)o, (uint8_t)v); q += n; if (*q == ',') q++; else break; }
        }
        while (si < nscript && script_frame[si] <= f) machine_set_inputs(script_bits[si++]);
        while (di < ndip && dip_frame[di] <= f) { machine_set_dips(dip_a[di], dip_b[di]); di++; }
        while (vi < nroam && roam_frame[vi] <= f) { machine_set_free_roam(roam_val[vi]); vi++; }
        while (qi < nquick && quick_frame[qi] <= f) { machine_set_quick_controls(quick_val[qi]); qi++; }
        while (ei < nexit && exit_frame[ei] <= f) { machine_set_exit_shots(exit_val[ei]); ei++; }
        while (bi < nammo && ammo_frame[bi] <= f) { machine_set_infinite_ammo(ammo_val[bi]); bi++; }
        while (li < nlives && lives_frame[li] <= f) { machine_set_infinite_lives(lives_val[li]); li++; }
        while (oi < nover && over_frame[oi] <= f) { machine_set_no_slowdown(over_val[oi]); oi++; }
        while (sti < nstart && start_frame[sti] <= f) { machine_set_start_area(start_val[sti]); sti++; }
        while (fi < nfence && fence_frame[fi] <= f) { machine_set_fence_fix(fence_val[fi]); fi++; }
        machine_run_frame(buf);
        if (getenv("RAMRANGE")) { long a0, a1; if (sscanf(getenv("RAMRANGE"), "%ld-%ld", &a0, &a1) == 2 && f >= a0 && f <= a1) { char n[64]; snprintf(n, sizeof n, "ram_%05ld.bin", f); machine_dump_ram(n); } }
        if (getenv("RAMDUMP") && f == atol(getenv("RAMDUMP"))) { machine_dump_ram("ram.bin"); machine_dump_vram("vram.bin"); }
        if (getenv("HASHLOG")) printf("H %ld %08X\n", f, machine_ram_hash());
        for (int i = 0; i < AUDIO_SAMPLES_PER_FRAME; i++) {
            float v = buf[i]; if (v < 0 ? -v > peak : v > peak) peak = v < 0 ? -v : v;
            int16_t s = (int16_t)(v * 32767); fwrite(&s, 2, 1, wav);
        }
        total += AUDIO_SAMPLES_PER_FRAME;
        if (every && f % every == 0) {
            if (getenv("DEBUG_PRI")) { printf("=== frame %ld\n", f); machine_debug_dump(); }
            int W = getenv("WIDTH") ? atoi(getenv("WIDTH")) : VIDEO_W;
            machine_render_wide(rgb, W);
            if (getenv("IMGHASH")) { uint32_t h = 2166136261u; for (int i = 0; i < W * VIDEO_H; i++) h = (h ^ rgb[i]) * 16777619u; printf("I %ld %08X\n", f, h); }
            long slo = 0, shi = 1L << 40;   /* SAVERANGE=lo-hi: render every frame but only save these */
            if (getenv("SAVERANGE")) sscanf(getenv("SAVERANGE"), "%ld-%ld", &slo, &shi);
            if (f < slo || f > shi) continue;
            if (getenv("HALVES")) {   /* the double-width picture the game window shows */
                static uint32_t a[512 * VIDEO_H], b[512 * VIDEO_H]; int two = machine_render_halves(a, b, W);
                char n2[64]; snprintf(n2, sizeof n2, "half_%05ld.ppm", f); FILE *h = fopen(n2, "wb"); fprintf(h, "P6\n%d %d\n255\n", W * 2, VIDEO_H);
                for (int i = 0; i < W * VIDEO_H; i++) for (int k = 0; k < 2; k++) { uint32_t c = k && two ? b[i] : a[i]; uint8_t p[3] = {c >> 16, c >> 8, c}; fwrite(p, 1, 3, h); }
                fclose(h);
            }
            char n[64]; snprintf(n, sizeof n, "frame_%05ld.ppm", f);
            FILE *o = fopen(n, "wb"); fprintf(o, "P6\n%d %d\n255\n", W, VIDEO_H);
            for (int i = 0; i < W * VIDEO_H; i++) { uint8_t p[3] = {rgb[i] >> 16, rgb[i] >> 8, rgb[i]}; fwrite(p, 1, 3, o); }
            fclose(o);
        }
        if (machine_error()) { fprintf(stderr, "%s\n", machine_error()); break; }
    }
    fseek(wav, 0, SEEK_SET); write_wav_header(wav, total); fclose(wav);
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("%ld frames in %.2f s CPU time (%.0f fps), audio peak %.3f\n", machine_frame_count(), secs, machine_frame_count() / secs, peak);
    return 0;
}
