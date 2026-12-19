/* main_sdl.c - Rolling Thunder native port: SDL3 window, input, audio.
 *
 * Controls (keyboard)                       Gamepad
 *   Arrows        move / aim up / crouch      D-pad or left stick
 *   Z or Left Ctrl   shoot                    X / Square (west) or B / Circle (east)
 *   X or Left Alt    jump                     A / Cross (south)
 *   5             insert coin                 Back / Select
 *   1             1-player start              Start
 *   2             2-player start
 *   P             pause            F3  reset            F11 or Alt+Enter  fullscreen
 *   F4            toggle arcade aspect / square pixels        Esc  quit
 *   F5            widescreen 16:9 on/off (restarts the game; remembered in settings.ini)
 *   F12           save a screenshot (screenshots folder next to the program)
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <string.h>
#include "machine.h"

#define TITLE "Rolling Thunder"
#define WIDE_W 384      /* 16:9 with the arcade monitor's pixel shape: 384 x 224 */

static SDL_Gamepad *pads[2];

/* Input recording: the machine is deterministic, so this file replays a whole session exactly
   (headless <roms> <frames> <dump_every> input_log.txt). Restarted on reset. */
static FILE *input_log;
static uint32_t last_logged = 0xFFFFFFFF;
static int widescreen = 1;
static void settings_path(char *out, size_t n) { SDL_snprintf(out, n, "%ssettings.ini", SDL_GetBasePath() ? SDL_GetBasePath() : ""); }
static void settings_load(void) {
    char p[1100]; settings_path(p, sizeof p);
    FILE *f = fopen(p, "r"); if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) { int v; if (sscanf(line, "widescreen=%d", &v) == 1) widescreen = v ? 1 : 0; }
    fclose(f);
}
static void settings_save(void) {
    char p[1100]; settings_path(p, sizeof p);
    FILE *f = fopen(p, "w"); if (!f) return;
    fprintf(f, "# Rolling Thunder settings\nwidescreen=%d\n", widescreen);
    fclose(f);
}
static void input_log_open(void) {
    char path[1100];
    SDL_snprintf(path, sizeof path, "%sinput_log.txt", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    if (input_log) fclose(input_log);
    input_log = fopen(path, "w");
    if (input_log) fprintf(input_log, "W %d\n", widescreen);   /* replays need the same mode */
    last_logged = 0xFFFFFFFF;
}
static void run_frame_logged(uint32_t bits, float *audio) {
    if (bits != last_logged && input_log) {
        fprintf(input_log, "%ld %x\n", machine_frame_count(), bits); fflush(input_log);
        last_logged = bits;
    }
    machine_set_inputs(bits);
    machine_run_frame(audio);
}

static void open_pad(SDL_JoystickID id) {
    for (int i = 0; i < 2; i++) if (!pads[i]) { pads[i] = SDL_OpenGamepad(id); return; }
}
static void close_pad(SDL_JoystickID id) {
    for (int i = 0; i < 2; i++)
        if (pads[i] && SDL_GetGamepadID(pads[i]) == id) { SDL_CloseGamepad(pads[i]); pads[i] = NULL; }
}

static uint32_t pad_bits(SDL_Gamepad *p, int player) {
    if (!p) return 0;
    uint32_t b = 0; int s = player ? 6 : 0;
    const int dz = 12000;
    int ax = SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTX), ay = SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTY);
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || ax < -dz)  b |= IN_P1_LEFT << s;
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || ax > dz)  b |= IN_P1_RIGHT << s;
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_UP) || ay < -dz)    b |= IN_P1_UP << s;
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ay > dz)   b |= IN_P1_DOWN << s;
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_WEST) || SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_EAST)) b |= IN_P1_SHOOT << s;
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_SOUTH)) b |= IN_P1_JUMP << s;
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_BACK))  b |= player ? IN_COIN2 : IN_COIN1;
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_START)) b |= player ? IN_START2 : IN_START1;
    return b;
}

static uint32_t read_inputs(void) {
    const bool *k = SDL_GetKeyboardState(NULL);
    uint32_t b = 0;
    if (k[SDL_SCANCODE_LEFT])  b |= IN_P1_LEFT;
    if (k[SDL_SCANCODE_RIGHT]) b |= IN_P1_RIGHT;
    if (k[SDL_SCANCODE_UP])    b |= IN_P1_UP;
    if (k[SDL_SCANCODE_DOWN])  b |= IN_P1_DOWN;
    if (k[SDL_SCANCODE_Z] || k[SDL_SCANCODE_LCTRL]) b |= IN_P1_SHOOT;
    if (k[SDL_SCANCODE_X] || k[SDL_SCANCODE_LALT])  b |= IN_P1_JUMP;
    if (k[SDL_SCANCODE_5]) b |= IN_COIN1;
    if (k[SDL_SCANCODE_6]) b |= IN_COIN2;
    if (k[SDL_SCANCODE_1]) b |= IN_START1;
    if (k[SDL_SCANCODE_2]) b |= IN_START2;
    b |= pad_bits(pads[0], 0) | pad_bits(pads[1], 1);
    /* a 4-way joystick can't press opposite directions */
    if ((b & IN_P1_LEFT) && (b & IN_P1_RIGHT)) b &= ~(IN_P1_LEFT | IN_P1_RIGHT);
    if ((b & IN_P1_UP) && (b & IN_P1_DOWN)) b &= ~(IN_P1_UP | IN_P1_DOWN);
    return b;
}

int main(int argc, char **argv) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError()); return 1;
    }
    /* ROM folder: first argument, otherwise "roms" next to the program */
    char romdir[1024];
    if (argc > 1) SDL_strlcpy(romdir, argv[1], sizeof romdir);
    else SDL_snprintf(romdir, sizeof romdir, "%sroms", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    settings_load();
    const char *e = machine_init(romdir);
    if (e) {
        char msg[1400];
        SDL_snprintf(msg, sizeof msg, "%s\n\nPut the Rolling Thunder ROM files (MAME set \"rthunder\") in a folder named "
                     "\"roms\" next to this program, or pass the folder as the first argument.", e);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, TITLE, msg, NULL);
        return 1;
    }

    SDL_Window *win = NULL; SDL_Renderer *ren = NULL;
    if (!SDL_CreateWindowAndRenderer(TITLE, 1280, 720, SDL_WINDOW_RESIZABLE, &win, &ren)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, TITLE, SDL_GetError(), NULL); return 1;
    }
    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_SetWindowMinimumSize(win, 288, 216);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, WIDE_W, VIDEO_H);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);

    SDL_AudioSpec spec = { SDL_AUDIO_F32, 1, AUDIO_RATE };
    SDL_AudioStream *audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (audio) SDL_ResumeAudioStreamDevice(audio);

    machine_set_widescreen(widescreen); machine_reset();
    input_log_open();
    static uint32_t fb[WIDE_W * VIDEO_H];
    static float abuf[AUDIO_SAMPLES_PER_FRAME];
    const int target_queued = AUDIO_SAMPLES_PER_FRAME * 3 * (int)sizeof(float);   /* ~50 ms of audio */
    const Uint64 frame_ns = (Uint64)(1e9 / MACHINE_FPS);
    Uint64 next_frame = SDL_GetTicksNS();
    bool running = true, paused = false, square_pixels = false, error_shown = false;
    bool vsync_ok = SDL_SetRenderVSync(ren, 1);
    double present_ema_ns = 0;      /* measured time between presents */
    Uint64 last_present = 0;
    int present_count = 0;
    {   /* initial guess from the display mode until we have measurements */
        const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
        if (dm && dm->refresh_rate > 0) present_ema_ns = 1e9 / dm->refresh_rate;
    }

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_EVENT_QUIT: running = false; break;
            case SDL_EVENT_GAMEPAD_ADDED: open_pad(ev.gdevice.which); break;
            case SDL_EVENT_GAMEPAD_REMOVED: close_pad(ev.gdevice.which); break;
            case SDL_EVENT_KEY_DOWN:
                if (ev.key.repeat) break;
                if (ev.key.scancode == SDL_SCANCODE_ESCAPE) running = false;
                else if (ev.key.scancode == SDL_SCANCODE_P) paused = !paused;
                else if (ev.key.scancode == SDL_SCANCODE_F3) { machine_reset(); input_log_open(); if (audio) SDL_ClearAudioStream(audio); }
                else if (ev.key.scancode == SDL_SCANCODE_F4) square_pixels = !square_pixels;
                else if (ev.key.scancode == SDL_SCANCODE_F5) {
                    widescreen = !widescreen; settings_save();
                    machine_set_widescreen(widescreen); machine_reset(); input_log_open();
                    if (audio) SDL_ClearAudioStream(audio);
                }
                else if (ev.key.scancode == SDL_SCANCODE_F12) {
                    /* save the game's own 288x224 frame, enlarged 2x, as a BMP */
                    char dir[1024], path[1200];
                    SDL_snprintf(dir, sizeof dir, "%sscreenshots", SDL_GetBasePath() ? SDL_GetBasePath() : "");
                    SDL_CreateDirectory(dir);
                    int sw = widescreen ? WIDE_W : VIDEO_W;
                    SDL_Surface *src = SDL_CreateSurfaceFrom(sw, VIDEO_H, SDL_PIXELFORMAT_XRGB8888, fb, sw * 4);
                    SDL_Surface *big = SDL_CreateSurface(sw * 2, VIDEO_H * 2, SDL_PIXELFORMAT_XRGB8888);
                    if (src && big) {
                        SDL_BlitSurfaceScaled(src, NULL, big, NULL, SDL_SCALEMODE_NEAREST);
                        for (int n = 1; n < 10000; n++) {
                            SDL_snprintf(path, sizeof path, "%s/shot_%04d_frame%ld.bmp", dir, n, machine_frame_count());
                            if (!SDL_GetPathInfo(path, NULL)) { SDL_SaveBMP(big, path); break; }
                        }
                    }
                    SDL_DestroySurface(src); SDL_DestroySurface(big);
                }
                else if (ev.key.scancode == SDL_SCANCODE_F11 ||
                         (ev.key.scancode == SDL_SCANCODE_RETURN && (ev.key.mod & SDL_KMOD_ALT)))
                    SDL_SetWindowFullscreen(win, !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
                break;
            }
        }

        if (!paused) {
            uint32_t bits = read_inputs();
            /* ---- frame pacing ----
               If the display refresh is (close to) a whole multiple of the game's 60.606 Hz, run exactly
               one game frame every k refreshes: scrolling is then perfectly even. The audio stream is
               resampled very slightly to absorb the small rate difference and keep its buffer steady.
               Otherwise fall back to a timer. */
            double refresh = present_ema_ns > 0 ? 1e9 / present_ema_ns : 0;
            int k = refresh > 0 ? (int)(refresh / MACHINE_FPS + 0.5) : 0;
            bool locked = vsync_ok && k >= 1 && SDL_fabs(refresh / k - MACHINE_FPS) / MACHINE_FPS < 0.03;
            int frames = 0;
            if (locked) {
                if (++present_count >= k) { present_count = 0; frames = 1; }
                next_frame = SDL_GetTicksNS();
            } else {
                Uint64 now = SDL_GetTicksNS();
                while (now >= next_frame && frames < 4) { frames++; next_frame += frame_ns; }
                if (now > next_frame + frame_ns * 4) next_frame = now;
            }
            for (int f = 0; f < frames; f++) {
                run_frame_logged(bits, audio ? abuf : NULL);
                if (audio) SDL_PutAudioStreamData(audio, abuf, sizeof abuf);
            }
            if (audio && SDL_GetAudioStreamQueued(audio) < (int)sizeof abuf) {
                /* nearly empty (start-up, or after a stall): top up with silence rather than crackle */
                static float silence[AUDIO_SAMPLES_PER_FRAME * 2];
                SDL_PutAudioStreamData(audio, silence, sizeof silence);
            }
            if (audio) {
                /* base ratio: how fast we produce audio relative to real time; plus a gentle correction
                   toward ~3 frames queued (at most +/-0.5%, inaudible) */
                double base = locked ? (refresh / k) / MACHINE_FPS : 1.0;
                int queued = SDL_GetAudioStreamQueued(audio);
                double err = (double)(queued - target_queued) / target_queued;
                if (err > 1) err = 1;
                if (err < -1) err = -1;
                double ratio = base * (1.0 + 0.005 * err);
                if (ratio < 0.9) ratio = 0.9;
                if (ratio > 1.1) ratio = 1.1;
                SDL_SetAudioStreamFrequencyRatio(audio, (float)ratio);
                if (queued > target_queued * 4) SDL_ClearAudioStream(audio);   /* way behind (e.g. after a stall): resync */
            }
        }
        if (machine_error() && !error_shown) {
            error_shown = true;
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, TITLE, machine_error(), win);
        }

        int vw = widescreen ? WIDE_W : VIDEO_W;
        machine_render_wide(fb, vw);
        SDL_Rect srcr = { 0, 0, vw, VIDEO_H };
        SDL_UpdateTexture(tex, &srcr, fb, vw * 4);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        int ww, wh; SDL_GetCurrentRenderOutputSize(ren, &ww, &wh);
        /* the arcade monitor shows 288x224 as 4:3, so each pixel is 1.037 times wider than tall */
        float aspect = square_pixels ? (float)vw / VIDEO_H : (4.0f / 3.0f) * vw / VIDEO_W;
        float dw = (float)ww, dh = dw / aspect;
        if (dh > wh) { dh = (float)wh; dw = dh * aspect; }
        SDL_FRect dst = { (ww - dw) / 2, (wh - dh) / 2, dw, dh };
        SDL_FRect srcf = { 0, 0, (float)vw, (float)VIDEO_H };
        SDL_RenderTexture(ren, tex, &srcf, &dst);
        SDL_RenderPresent(ren);
        {   /* measure the real refresh interval (ignores outliers such as window drags) */
            Uint64 t = SDL_GetTicksNS();
            if (last_present) {
                double dt = (double)(t - last_present);
                if (dt > 2e6 && dt < 50e6) present_ema_ns = present_ema_ns > 0 ? present_ema_ns * 0.98 + dt * 0.02 : dt;
            }
            last_present = t;
        }
        if (!vsync_ok) SDL_Delay(1);
    }
    if (audio) SDL_DestroyAudioStream(audio);
    if (input_log) fclose(input_log);
    SDL_Quit();
    return 0;
}
