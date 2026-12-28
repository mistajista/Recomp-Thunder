/* main_sdl.c - Recomp Thunder, a native port of Rolling Thunder: SDL3 window, input, audio.
 *
 * Default controls (all changeable in the in-game menu: Esc or F1, or Start + Select on a gamepad)
 *   Arrows        move / aim up / crouch      D-pad or left stick
 *   Z or Left Ctrl   shoot                    X / Square (west) or B / Circle (east)
 *   X or Left Alt    jump                     A / Cross (south)
 *   5             insert coin                 Select / Back
 *   1             1-player start              Start
 *   6 / 2         player 2 coin / start       (a second gamepad controls player 2)
 *   P             pause            F3  reset            F11 or Alt+Enter  fullscreen
 *   F4            arcade pixel shape / square pixels
 *   F5            widescreen 16:9 on/off (restarts the game)
 *   F6            CRT filter: off / scanlines / arcade monitor / curved monitor
 *   F12           save a screenshot (screenshots folder next to the program)
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "machine.h"
#include "menu.h"
#include "crt.h"
#include "upload.h"
#include "launcher.h"
#include "romset.h"
#include "buttons.h"
#include "video.h"

#define TITLE "Recomp Thunder"
#define WIDE_W 384      /* 16:9 with the arcade monitor's pixel shape: 384 x 224 */

static SDL_Gamepad *pads[2];

/* The session's inputs, for bug reports: replays it exactly (headless <roms> <frames> <dump_every> input_log.txt).
   Always kept in memory, from the last reset on; written to input_log.txt only while INPUT LOG is on in the settings,
   which can be switched on after something went wrong: what has been played so far is then saved too */
static char *log_text; static size_t log_n, log_cap;
static FILE *log_file;
static uint32_t last_logged = 0xFFFFFFFF;
#define widescreen settings.widescreen
static void log_put(const char *f, ...) {
    char b[128]; va_list a; va_start(a, f); int k = SDL_vsnprintf(b, sizeof b, f, a); va_end(a);
    if (k <= 0 || k >= (int)sizeof b || log_n + k > 16u << 20) return;
    if (log_n + k > log_cap) { size_t c = log_cap * 2 + 65536; char *p = SDL_realloc(log_text, c); if (!p) return; log_text = p; log_cap = c; }
    memcpy(log_text + log_n, b, k); log_n += k;
    if (log_file) { fwrite(b, 1, k, log_file); fflush(log_file); }
}
static void log_switch(void) {      /* follow the setting */
    if (!settings.input_log) { if (log_file) fclose(log_file); log_file = NULL; return; }
    if (log_file) return;
    char path[1100];
    SDL_snprintf(path, sizeof path, "%sinput_log.txt", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    if ((log_file = fopen(path, "w"))) { fwrite(log_text, 1, log_n, log_file); fflush(log_file); }
}
static void input_log_open(void) {  /* a new session: replays need the same mode and DIP switches */
    if (log_file) fclose(log_file);
    log_file = NULL; log_n = 0; last_logged = 0xFFFFFFFF;
    log_put("W %d\nD %02X %02X\nF %d\nS %d\nO %d\n", widescreen, settings.dswa, settings.dswb, settings.fence_fix, settings.start_area, 1);
    log_put("L %d\nJ %d\nV %d\nB %d\nE %d\n", settings.infinite_lives, settings.quick_controls, settings.free_roam, settings.infinite_ammo, settings.exit_shots);
    log_switch();
}
/* ---- timing.txt: late screen updates and what the time went on. Kept in memory while playing, written at the end */
#ifdef TIMING_LOG
typedef struct { float at, gap, events, wait, ahead, game, draw, show, lost; int queued; uint8_t late, extra, empty; } Tick;
static Tick ticks[6000]; static int nticks; static long nshown, nlate, nextra, nempty; static float worst_game, worst_draw;
static Tick tick;
typedef struct { float at, ms; unsigned next; } Slow; static Slow slows[40]; static int nslow;      /* slow events: `next` is the type that came after */
static void timing_note(double ema) {
    nshown++; nlate += tick.late; nextra += tick.extra; nempty += tick.empty;
    if (tick.game > worst_game) worst_game = tick.game;
    if (tick.draw > worst_draw) worst_draw = tick.draw;
    if ((tick.late || tick.extra || tick.empty || tick.game + tick.draw > ema * 0.5e-6) && nticks < 6000) ticks[nticks++] = tick;
    memset(&tick, 0, sizeof tick);
}
static void timing_write(SDL_Renderer *ren, double ema, int locked) {
    char p[1100]; SDL_snprintf(p, sizeof p, "%stiming.txt", SDL_GetBasePath() ? SDL_GetBasePath() : ""); FILE *f = fopen(p, "a"); if (!f) return;
    fprintf(f, "== %s, %s, screen %.3f Hz, %s, crt %d, wide %d: %ld updates, %ld late, %ld extra frames, %ld times sound ran out, slowest game frame %.2f ms, slowest draw %.2f ms\n",
        TIMING_LOG, SDL_GetRendererName(ren), ema > 0 ? 1e9 / ema : 0, locked ? "locked" : "timer", settings.crt, widescreen, nshown, nlate, nextra, nempty, worst_game, worst_draw);
    for (int i = 0; i < nslow; i++) fprintf(f, "slow events at %.3f: %.1f ms, next type %x\n", slows[i].at, slows[i].ms, slows[i].next);
    for (int i = 0; i < nticks; i++) { Tick *t = &ticks[i]; fprintf(f, "%.3f gap %.2f events %.2f wait %.2f ahead %.2f game %.2f draw %.2f show %.2f lost %.2f queued %d%s%s%s\n", t->at, t->gap, t->events, t->wait, t->ahead, t->game, t->draw, t->show, t->lost, t->queued, t->late ? " LATE" : "", t->extra ? " EXTRA" : "", t->empty ? " EMPTY" : ""); }
    fclose(f);
}
#define TIMING(...) __VA_ARGS__
#else
#define TIMING(...)
#endif
static void run_frame_logged(uint32_t bits, float *audio) {
    if (bits != last_logged) {
        log_put("%ld %x\n", machine_frame_count(), bits);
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

/* gamepad button state, including the triggers as buttons */
static bool pad_down(SDL_Gamepad *p, int b) {
    if (b == PAD_NONE) return false;
    if (b == PAD_LT) return SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000;
    if (b == PAD_RT) return SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000;
    return SDL_GetGamepadButton(p, (SDL_GamepadButton)b);
}
static bool pad_action(SDL_Gamepad *p, int a) { return pad_down(p, settings.pad[a][0]) || pad_down(p, settings.pad[a][1]); }

static bool key_action(const bool *k, int a) {
    return (settings.key[a][0] && k[settings.key[a][0]]) || (settings.key[a][1] && k[settings.key[a][1]]);
}

/* coin and start: see buttons.h. One set per player; the keyboard's coin / start keys feed the same ones */
static Buttons buttons[2];
static bool tapped[2][2];
static bool chord_menu;              /* set when Start + Select is pressed */
static void pad_coin_start(int i, SDL_Gamepad *p) {
    bool held[2] = { pad_action(p, A_COIN), pad_action(p, A_START) };
    if (buttons_pad(&buttons[i], held, tapped[i], SDL_GetTicksNS())) chord_menu = true;
    tapped[i][0] = tapped[i][1] = false;
}
static void pad_tapped(SDL_JoystickID id, int button) {   /* so that not even the quickest tap falls between two looks */
    for (int i = 0; i < 2; i++) if (pads[i] && SDL_GetGamepadID(pads[i]) == id)
        for (int k = 0; k < 2; k++) { int a = k ? A_START : A_COIN; if (settings.pad[a][0] == button || settings.pad[a][1] == button) tapped[i][k] = true; }
}
static void key_tapped(SDL_Scancode sc) {
    if (sc == settings.key[A_COIN][0] || sc == settings.key[A_COIN][1]) buttons_press(&buttons[0], B_COIN);
    if (sc == settings.key[A_START][0] || sc == settings.key[A_START][1]) buttons_press(&buttons[0], B_START);
    if (sc == SDL_SCANCODE_6) buttons_press(&buttons[1], B_COIN);
    if (sc == SDL_SCANCODE_2) buttons_press(&buttons[1], B_START);
}
static uint32_t coin_start_frame(void) {                  /* once per game frame */
    const bool *k = SDL_GetKeyboardState(NULL); uint32_t b = 0;
    if (buttons_frame(&buttons[0], B_COIN, key_action(k, A_COIN)))   b |= IN_COIN1;
    if (buttons_frame(&buttons[0], B_START, key_action(k, A_START))) b |= IN_START1;
    if (buttons_frame(&buttons[1], B_COIN, k[SDL_SCANCODE_6]))       b |= IN_COIN2;
    if (buttons_frame(&buttons[1], B_START, k[SDL_SCANCODE_2]))      b |= IN_START2;
    return b;
}

static uint32_t pad_bits(SDL_Gamepad *p, int player) {
    if (!p) return 0;
    uint32_t b = 0; int s = player ? 6 : 0;
    const int dz = 12000;
    int ax = SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTX), ay = SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTY);
    if (pad_action(p, A_LEFT) || ax < -dz)  b |= IN_P1_LEFT << s;
    if (pad_action(p, A_RIGHT) || ax > dz)  b |= IN_P1_RIGHT << s;
    if (pad_action(p, A_UP) || ay < -dz)    b |= IN_P1_UP << s;
    if (pad_action(p, A_DOWN) || ay > dz)   b |= IN_P1_DOWN << s;
    if (pad_action(p, A_SHOOT)) b |= IN_P1_SHOOT << s;
    if (pad_action(p, A_JUMP))  b |= IN_P1_JUMP << s;
    return b;
}

static uint32_t read_inputs(void) {
    const bool *k = SDL_GetKeyboardState(NULL);
    uint32_t b = 0;
    if (key_action(k, A_LEFT))  b |= IN_P1_LEFT;
    if (key_action(k, A_RIGHT)) b |= IN_P1_RIGHT;
    if (key_action(k, A_UP))    b |= IN_P1_UP;
    if (key_action(k, A_DOWN))  b |= IN_P1_DOWN;
    if (key_action(k, A_SHOOT)) b |= IN_P1_SHOOT;
    if (key_action(k, A_JUMP))  b |= IN_P1_JUMP;
    b |= pad_bits(pads[0], 0) | pad_bits(pads[1], 1);
    /* a 4-way joystick can't press opposite directions */
    if ((b & IN_P1_LEFT) && (b & IN_P1_RIGHT)) b &= ~(IN_P1_LEFT | IN_P1_RIGHT);
    if ((b & IN_P1_UP) && (b & IN_P1_DOWN)) b &= ~(IN_P1_UP | IN_P1_DOWN);
    return b;
}

/* menu navigation from a gamepad: D-pad or stick with auto-repeat, A = OK, B = back, Y = clear */
static int pad_nav_dir(SDL_Gamepad *p) {
    const int dz = 20000;
    int ax = SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTX), ay = SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTY);
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_UP) || ay < -dz) return NAV_UP;
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ay > dz) return NAV_DOWN;
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || ax < -dz) return NAV_LEFT;
    if (SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || ax > dz) return NAV_RIGHT;
    return -1;
}

/* ---- the picture ---- worked out here, or ahead of time on another core (see "launch" in the main loop) */
static uint32_t fb[WIDE_W * VIDEO_H], fb2[WIDE_W * VIDEO_H], fbx[WIDE_W * 2 * VIDEO_H];   /* left / right half of each pixel, and both */
static float abuf[AUDIO_SAMPLES_PER_FRAME];
static void make_picture(int vw, int crt, bool menu) {
    int two = machine_render_halves(fb, fb2, vw);
    if (menu) { menu_draw(fb, vw, VIDEO_H); if (two) menu_draw(fb2, vw, VIDEO_H); }
    const uint32_t *r = two ? fb2 : fb;
    for (int i = 0; i < vw * VIDEO_H; i++) { fbx[i * 2] = fb[i]; fbx[i * 2 + 1] = r[i]; }
    crt_prepare(fbx, vw * 2, VIDEO_H, crt);
}
static struct { SDL_Thread *thread; SDL_Semaphore *go, *done; uint32_t bits; int vw, crt; bool sound, running, quit; float ms; } ahead;
static int SDLCALL ahead_main(void *u) {
    (void)u; SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
    for (;;) {
        SDL_WaitSemaphore(ahead.go);
        if (ahead.quit) return 0;
        Uint64 t = SDL_GetTicksNS();
        run_frame_logged(ahead.bits, ahead.sound ? abuf : NULL);
        make_picture(ahead.vw, ahead.crt, false);
        ahead.ms = (SDL_GetTicksNS() - t) / 1e6f;
        SDL_SignalSemaphore(ahead.done);
    }
}

/* On a 120 Hz screen each game frame is shown for two refreshes. Let the graphics system hold it (vsync 2) rather than
   hand it over twice: a pause in the driver then has two refreshes to pass unnoticed, not one. Returns the time between
   presents to expect, 0 if unknown; *exact: that is close enough to the game's frame to run in step with it */
static int vsync_held = 1;      /* refreshes per present asked for */
static double choose_vsync(SDL_Window *win, SDL_Renderer *ren, bool *ok, bool *exact) {
    const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
    double hz = dm ? dm->refresh_rate : 0; int k = (int)(hz / MACHINE_FPS + 0.5), use = 1;
    *exact = k >= 1 && SDL_fabs(hz / k - MACHINE_FPS) / MACHINE_FPS < 0.03;
    if (*exact && k >= 2 && k <= 4 && SDL_SetRenderVSync(ren, k)) { use = k; *ok = true; }
    else *ok = SDL_SetRenderVSync(ren, 1);
    *exact = *exact && *ok; vsync_held = use;
    return hz > 0 ? 1e9 * use / hz : 0;
}

int main(int argc, char **argv) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError()); return 1;
    }
    /* ROMs: a folder or a zip. First argument, else the remembered place, else "roms" or rthunder.zip next to the program */
    settings_load();
    const char *rompath = settings.rom_path, *e = NULL;
    char msg[512];
    if (argc > 1) rompath = argv[1];
    else {
        const char *base = SDL_GetBasePath() ? SDL_GetBasePath() : "";
        bool found = romset_open(settings.rom_path, msg, sizeof msg);
        for (int i = 0; i < 2 && !found; i++) {
            char p[1024]; SDL_snprintf(p, sizeof p, "%s%s", base, i ? "rthunder.zip" : "roms");
            if ((found = romset_open(p, msg, sizeof msg))) SDL_strlcpy(settings.rom_path, p, sizeof settings.rom_path);
        }
        if (settings.launcher || !found) { if (!launcher_run()) { SDL_Quit(); return 0; } }
    }
    e = machine_init(rompath);
    if (e) {
        char full[1400];
        SDL_snprintf(full, sizeof full, "%s\n\n%s", e, rompath);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, TITLE, full, NULL);
        return 1;
    }

    SDL_Window *win = NULL; SDL_Renderer *ren = NULL;
    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()); if (scale < 1) scale = 1;   /* same size to the eye at any scaling */
    SDL_Rect room; int win_w = (int)(1280 * scale), win_h = (int)(720 * scale);
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &room) && (win_w > room.w || win_h > room.h - 40)) { win_w = 1280; win_h = 720; }
    if (!SDL_CreateWindowAndRenderer(TITLE, win_w, win_h, SDL_WINDOW_RESIZABLE, &win, &ren)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, TITLE, SDL_GetError(), NULL); return 1;
    }
    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_SetWindowMinimumSize(win, 288, 216);
    SDL_HideCursor();   /* no mouse pointer over the game (it reappears outside the window) */
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, WIDE_W * 2, VIDEO_H);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);

    SDL_AudioSpec spec = { SDL_AUDIO_F32, 1, AUDIO_RATE };
    SDL_AudioStream *audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (audio) SDL_ResumeAudioStreamDevice(audio);

    machine_set_dips(settings.dswa, settings.dswb);
    machine_set_fence_fix(settings.fence_fix);
    machine_set_start_area(settings.start_area);
    machine_set_no_slowdown(1);                 /* always full speed: busy scenes, mostly in widescreen, would slow down otherwise */
    machine_set_infinite_lives(settings.infinite_lives);
    machine_set_exit_shots(settings.exit_shots);
    machine_set_infinite_ammo(settings.infinite_ammo);
    machine_set_quick_controls(settings.quick_controls);
    machine_set_widescreen(widescreen); machine_reset();
    if (settings.fullscreen) SDL_SetWindowFullscreen(win, true);
    input_log_open();
    ahead.go = SDL_CreateSemaphore(0); ahead.done = SDL_CreateSemaphore(0);
    if (ahead.go && ahead.done) ahead.thread = SDL_CreateThread(ahead_main, "next frame", NULL);
    bool have_ahead = false;        /* the next game frame has been run already, and its picture and sound are waiting */
    bool tex_old = true;            /* tex does not hold the latest picture (it isn't needed with a CRT filter) */
    const int target_queued = AUDIO_SAMPLES_PER_FRAME * 3 * (int)sizeof(float);   /* ~50 ms of audio */
    const Uint64 frame_ns = (Uint64)(1e9 / MACHINE_FPS);
    Uint64 next_frame = SDL_GetTicksNS();
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);      /* so that background jobs don't hold up a frame */
    bool running = true, paused = false, error_shown = false;
    int nav_last[2] = {-1, -1}; Uint64 nav_next[2] = {0, 0};
    int pending_menu = 0;
    bool vsync_ok = false, re_vsync = false;
    double present_ema_ns = 0;      /* measured time between presents (slowly averaged) */
    bool locked = false;            /* one game frame every k refreshes (with hysteresis) */
    double lost_ns = 0;             /* locked mode: time lost to missed refreshes, to be caught up */
    bool redraw = true, picture = false;    /* picture: a new one is waiting in fbx */
    int pace = 1;                   /* screen refreshes per game frame */
    int lock_count = 0;
    double queued_ema = -1, cur_ratio = 0;
    Uint64 last_present = 0;
    int present_count = 0, odd_count = 0;
    present_ema_ns = choose_vsync(win, ren, &vsync_ok, &locked);     /* a first guess, until there are measurements */

    while (running) {
        SDL_Event ev;
        TIMING(tick.wait = 0; tick.ahead = 0;)
        if (ahead.running) {                /* everything below may touch the machine, so the other core must be finished */
            TIMING(Uint64 w0 = SDL_GetTicksNS();)
            SDL_WaitSemaphore(ahead.done); ahead.running = false; have_ahead = true;
            TIMING(tick.wait = (SDL_GetTicksNS() - w0) / 1e6f; tick.ahead = ahead.ms;)
        }
        TIMING(Uint64 e0 = SDL_GetTicksNS(); Uint64 e1 = e0;)
        while (SDL_PollEvent(&ev)) {
            TIMING({ Uint64 n = SDL_GetTicksNS(); if (n - e1 > 5000000 && nslow < 40) slows[nslow++] = (Slow){ e1 / 1e9f, (n - e1) / 1e6f, ev.type }; e1 = n; })
            switch (ev.type) {
            case SDL_EVENT_QUIT: running = false; break;
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED: case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED: case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: case SDL_EVENT_WINDOW_RESTORED: re_vsync = true; break;
            case SDL_EVENT_RENDER_TARGETS_RESET: case SDL_EVENT_RENDER_DEVICE_RESET: crt_reset(); upload_reset(); tex_old = true; break;
            case SDL_EVENT_GAMEPAD_ADDED: open_pad(ev.gdevice.which); break;
            case SDL_EVENT_GAMEPAD_REMOVED: close_pad(ev.gdevice.which); break;
            case SDL_EVENT_KEY_DOWN:
                if (menu_is_open()) {
                    int r = 0;
                    if (menu_capturing() == 1) { if (!ev.key.repeat) r = menu_capture_key(ev.key.scancode); }
                    else switch (ev.key.scancode) {
                        case SDL_SCANCODE_UP: r = menu_nav(NAV_UP); break;
                        case SDL_SCANCODE_DOWN: r = menu_nav(NAV_DOWN); break;
                        case SDL_SCANCODE_LEFT: r = menu_nav(NAV_LEFT); break;
                        case SDL_SCANCODE_RIGHT: r = menu_nav(NAV_RIGHT); break;
                        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: case SDL_SCANCODE_Z:
                            if (!ev.key.repeat) r = menu_nav(NAV_OK);
                            break;
                        case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_F1: case SDL_SCANCODE_X:
                            if (!ev.key.repeat) r = menu_nav(NAV_BACK);
                            break;
                        case SDL_SCANCODE_DELETE: case SDL_SCANCODE_BACKSPACE: if (!ev.key.repeat) r = menu_nav(NAV_CLEAR); break;
                        default: break;
                    }
                    pending_menu |= r;
                    break;
                }
                if (ev.key.repeat) break;
                key_tapped(ev.key.scancode);
                if (ev.key.scancode == SDL_SCANCODE_ESCAPE || ev.key.scancode == SDL_SCANCODE_F1) menu_open();
                else if (ev.key.scancode == SDL_SCANCODE_P) paused = !paused;
                else if (ev.key.scancode == SDL_SCANCODE_F3) pending_menu |= M_RESET;
                else if (ev.key.scancode == SDL_SCANCODE_F4) { settings.square_pixels = !settings.square_pixels; settings_save(); }
                else if (ev.key.scancode == SDL_SCANCODE_F5) { widescreen = !widescreen; pending_menu |= M_WIDESCREEN; settings_save(); }
                else if (ev.key.scancode == SDL_SCANCODE_F6) { settings.crt = (settings.crt + 1) % 4; settings_save(); }
                else if (ev.key.scancode == SDL_SCANCODE_F12) {
                    /* save the game's own frame, enlarged 2x, as a BMP */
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
                         (ev.key.scancode == SDL_SCANCODE_RETURN && (ev.key.mod & SDL_KMOD_ALT))) {
                    settings.fullscreen = !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN); pending_menu |= M_FULLSCREEN; settings_save();
                }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                if (menu_is_open()) {
                    if (menu_capturing() == 2) pending_menu |= menu_capture_button(ev.gbutton.button);
                    else if (ev.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) pending_menu |= menu_nav(NAV_OK);
                    else if (ev.gbutton.button == SDL_GAMEPAD_BUTTON_EAST) pending_menu |= menu_nav(NAV_BACK);
                    else if (ev.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH) pending_menu |= menu_nav(NAV_CLEAR);
                } else pad_tapped(ev.gbutton.which, ev.gbutton.button);
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:   /* triggers can be bound too */
                if (menu_is_open() && menu_capturing() == 2 && ev.gaxis.value > 20000) {
                    if (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) pending_menu |= menu_capture_button(PAD_LT);
                    if (ev.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) pending_menu |= menu_capture_button(PAD_RT);
                }
                break;
            }
        }

        /* gamepads: Start + Select chord, and menu navigation with auto-repeat */
        for (int i = 0; i < 2; i++) {
            if (!pads[i]) continue;
            pad_coin_start(i, pads[i]);
            if (menu_is_open() && !menu_capturing()) {
                int d = pad_nav_dir(pads[i]); Uint64 now = SDL_GetTicksNS();
                if (d != nav_last[i]) { nav_last[i] = d; nav_next[i] = now + 400000000ull; if (d >= 0) pending_menu |= menu_nav(d); }
                else if (d >= 0 && now >= nav_next[i]) { nav_next[i] = now + 120000000ull; pending_menu |= menu_nav(d); }
            } else nav_last[i] = -1;
        }
        if (chord_menu) {
            chord_menu = false;
            if (menu_is_open()) { if (!menu_capturing()) pending_menu |= menu_nav(NAV_BACK); } else menu_open();
        }
        if (pending_menu) {   /* act on what the menu (or a hotkey) changed */
            int r = pending_menu; pending_menu = 0;
            if (r & M_QUIT) running = false;
            if (r & M_ROAM) {
                machine_set_free_roam(settings.free_roam);
                log_put("V %ld %d\n", machine_frame_count(), settings.free_roam);
            }
            if (r & M_QUICK) {
                machine_set_quick_controls(settings.quick_controls);
                log_put("J %ld %d\n", machine_frame_count(), settings.quick_controls);
            }
            if (r & M_EXIT) {
                machine_set_exit_shots(settings.exit_shots);
                log_put("E %ld %d\n", machine_frame_count(), settings.exit_shots);
            }
            if (r & M_AMMO) {
                machine_set_infinite_ammo(settings.infinite_ammo);
                log_put("B %ld %d\n", machine_frame_count(), settings.infinite_ammo);
            }
            if (r & M_LIVES) {
                machine_set_infinite_lives(settings.infinite_lives);
                log_put("L %ld %d\n", machine_frame_count(), settings.infinite_lives);
            }
            if (r & M_START) {
                machine_set_start_area(settings.start_area);
                log_put("S %ld %d\n", machine_frame_count(), settings.start_area);
            }
            if (r & M_FENCE) {
                machine_set_fence_fix(settings.fence_fix);
                log_put("F %ld %d\n", machine_frame_count(), settings.fence_fix);
            }
            if (r & M_DIPS) {
                machine_set_dips(settings.dswa, settings.dswb);
                log_put("D %ld %02X %02X\n", machine_frame_count(), settings.dswa, settings.dswb);
            }
            if (r & M_FULLSCREEN) SDL_SetWindowFullscreen(win, settings.fullscreen != 0);
            if (r & M_LOG) log_switch();
            redraw = true;
            if (r & (M_WIDESCREEN | M_RESET)) {
                machine_set_widescreen(widescreen); machine_reset(); input_log_open(); have_ahead = false;
                if (audio) SDL_ClearAudioStream(audio);
            }
        }

        if (re_vsync) {                     /* another screen, or the same one at another rate */
            re_vsync = false; present_ema_ns = choose_vsync(win, ren, &vsync_ok, &locked);
            last_present = 0; lost_ns = 0; lock_count = present_count = odd_count = 0; next_frame = SDL_GetTicksNS();
        }
        TIMING(tick.events = (SDL_GetTicksNS() - e0) / 1e6f;)
        if (paused || menu_is_open()) { buttons_clear(&buttons[0]); buttons_clear(&buttons[1]); }
        if (!paused && !menu_is_open()) {
            uint32_t bits = read_inputs();
            /* ---- frame pacing ----
               If the display refresh is (close to) a whole multiple of the game's 60.606 Hz, run exactly
               one game frame every k refreshes: scrolling is then perfectly even. The audio stream is
               resampled very slightly to absorb the small rate difference and keep its buffer steady.
               Otherwise fall back to a timer. */
            double refresh = present_ema_ns > 0 ? 1e9 / present_ema_ns : 0;
            int k = refresh > 0 ? (int)(refresh / MACHINE_FPS + 0.5) : 0;
            if (k < 1) k = 1;
            pace = k;
            {   /* switch pacing mode only after a sustained change (flip-flopping changed the pitch) */
                double dev = SDL_fabs(refresh / k - MACHINE_FPS) / MACHINE_FPS;
                bool want_change = locked ? (!vsync_ok || dev > 0.05) : (vsync_ok && dev < 0.03);
                lock_count = want_change ? lock_count + 1 : 0;
                if (lock_count > 120) { locked = !locked; lock_count = 0; present_count = 0; next_frame = SDL_GetTicksNS(); }
            }
            int frames = 0;
            if (locked) {
                if (++present_count >= k) { present_count = 0; frames = 1; }
                /* a missed refresh (the PC was busy) would slow the game down and starve the sound. One now and
                   then is made up by the sound's speed; only when the sound is about to run out, or a lot
                   has been lost, run an extra game frame, because that jump shows in scrolling */
                double one = present_ema_ns * k;
                if (lost_ns >= one && (lost_ns >= one * 2.5 || (audio && SDL_GetAudioStreamQueued(audio) < (int)sizeof abuf))) { frames++; lost_ns -= one; if (lost_ns > one * 3) lost_ns = 0; }
                next_frame = SDL_GetTicksNS();
            } else {
                Uint64 now = SDL_GetTicksNS();
                while (now >= next_frame && frames < 4) { frames++; next_frame += frame_ns; }
                if (now > next_frame + frame_ns * 4) next_frame = now;
            }
            bool ready = have_ahead && frames == 1 && !redraw && ahead.vw == (widescreen ? WIDE_W : VIDEO_W) && ahead.crt == settings.crt;
            TIMING(Uint64 g0 = SDL_GetTicksNS(); tick.extra = frames > 1 && locked;)
            for (int f = 0; f < frames; f++) {
                if (have_ahead) have_ahead = false;
                else run_frame_logged(bits | coin_start_frame(), audio ? abuf : NULL);
                if (audio) SDL_PutAudioStreamData(audio, abuf, sizeof abuf);
            }
            if (ready) picture = true; else if (frames) redraw = true;
            TIMING(tick.game = (SDL_GetTicksNS() - g0) / 1e6f; tick.queued = audio ? SDL_GetAudioStreamQueued(audio) : 0;)
            if (audio && SDL_GetAudioStreamQueued(audio) < (int)sizeof abuf / 4) {
                TIMING(tick.empty = 1;)
                /* nearly empty (start-up, or after a stall): fill up with silence rather than crackle */
                static float silence[AUDIO_SAMPLES_PER_FRAME * 3];
                SDL_PutAudioStreamData(audio, silence, sizeof silence); queued_ema = target_queued;
            }
            if (audio) {
                /* Playback speed = how fast we produce audio relative to real time (from the slowly
                   averaged refresh rate), plus a very slow correction toward ~3 frames queued. The
                   queue level is averaged and the speed may only drift by 0.002% per refresh, so
                   the pitch never audibly wavers (it used to swing by up to half a semitone). */
                double base = locked ? (refresh / k) / MACHINE_FPS : 1.0;
                int queued = SDL_GetAudioStreamQueued(audio);
                if (queued_ema < 0) queued_ema = queued;
                queued_ema += (queued - queued_ema) * 0.01;
                double err = (queued_ema - target_queued) / target_queued;
                if (err > 1) err = 1;
                if (err < -1) err = -1;
                double want = base * (1.0 + 0.003 * err);
                if (cur_ratio <= 0) cur_ratio = want;
                double step = want - cur_ratio;
                if (step > 2e-5) step = 2e-5;
                if (step < -2e-5) step = -2e-5;
                cur_ratio += step;
                if (cur_ratio < 0.9) cur_ratio = 0.9;
                if (cur_ratio > 1.1) cur_ratio = 1.1;
                SDL_SetAudioStreamFrequencyRatio(audio, (float)cur_ratio);
                if (queued > target_queued * 8) {   /* far behind (e.g. after a long stall): resync */
                    SDL_ClearAudioStream(audio); queued_ema = target_queued; cur_ratio = base;
                }
            }
        }
        if (machine_error() && !error_shown) {
            error_shown = true;
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, TITLE, machine_error(), win);
        }

        int vw = widescreen ? WIDE_W : VIDEO_W;
        bool fresh = redraw || picture || menu_is_open();
        TIMING(Uint64 d0 = SDL_GetTicksNS();)
        if (redraw || menu_is_open()) {     /* on a 120 Hz screen each game frame is shown twice: draw it once */
            make_picture(vw, settings.crt, true);
            redraw = menu_is_open();        /* once more after the menu closes */
        }
        picture = false; if (fresh) tex_old = true;
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        int ww, wh; SDL_GetCurrentRenderOutputSize(ren, &ww, &wh);
        /* the arcade monitor shows 288x224 as 4:3, so each pixel is 1.037 times wider than tall */
        float aspect = settings.square_pixels ? (float)vw / VIDEO_H : (4.0f / 3.0f) * vw / VIDEO_W;
        float dw = (float)ww, dh = dw / aspect;
        if (dh > wh) { dh = (float)wh; dw = dh * aspect; }
        SDL_FRect dst = { (ww - dw) / 2, (wh - dh) / 2, dw, dh };
        SDL_FRect srcf = { 0, 0, (float)vw * 2, (float)VIDEO_H };
        if (!crt_draw(ren, fbx, vw * 2, VIDEO_H, dst, settings.crt, fresh)) {
            if (tex_old) { upload(ren, tex, fbx, vw * 2, VIDEO_H); tex_old = false; }
            SDL_RenderTexture(ren, tex, &srcf, &dst);
        }
        /* launch: on a screen that shows each game frame more than once, the refresh before the next game frame has
           nothing to do. The next frame is made then, on another core, which leaves nearly two refreshes for it */
        if (ahead.thread && locked && pace > 1 && present_count == pace - 1 && !have_ahead && !redraw && !paused && !menu_is_open() && !pending_menu) {
            ahead.bits = read_inputs() | coin_start_frame(); ahead.vw = vw; ahead.crt = settings.crt; ahead.sound = audio != NULL;
            ahead.running = true; SDL_SignalSemaphore(ahead.go);
        }
        TIMING(Uint64 s0 = SDL_GetTicksNS(); tick.draw = (s0 - d0) / 1e6f;)
        SDL_RenderPresent(ren);
        TIMING(tick.show = (SDL_GetTicksNS() - s0) / 1e6f;)
        {   /* measure the real refresh interval (ignores outliers such as window drags) */
            Uint64 t = SDL_GetTicksNS();
            if (last_present) {
                double dt = (double)(t - last_present);
                TIMING(tick.at = t / 1e9f; tick.gap = (float)(dt / 1e6); tick.lost = (float)(lost_ns / 1e6); tick.late = present_ema_ns > 0 && dt > present_ema_ns * 1.3;
                    if (!paused && !menu_is_open()) timing_note(present_ema_ns); else memset(&tick, 0, sizeof tick);)
                if (locked && present_ema_ns > 0 && !paused && !menu_is_open()) {
                    /* long and short intervals even out; what remains is time really lost */
                    lost_ns = lost_ns * 0.998 + (dt - present_ema_ns);
                    if (lost_ns < -present_ema_ns) lost_ns = -present_ema_ns;
                } else lost_ns = 0;
                if (vsync_held > 1) {       /* a driver that shows each present for one refresh only would run the game too fast */
                    static int quick; quick = dt < present_ema_ns * 0.7 ? quick + 1 : quick > 0 && dt < present_ema_ns * 1.25 ? quick - 1 : quick;
                    if (quick > 12) { quick = 0; SDL_SetRenderVSync(ren, 1); present_ema_ns /= vsync_held; vsync_held = 1; lost_ns = 0; }
                }
                if (present_ema_ns <= 0) { if (dt > 2e6 && dt < 50e6) present_ema_ns = dt; }
                else if (dt > present_ema_ns * 0.8 && dt < present_ema_ns * 1.25) present_ema_ns += (dt - present_ema_ns) * 0.002;
                else if (dt > 2e6 && dt < 50e6 && ++odd_count > 240) { present_ema_ns = dt; odd_count = 0; }   /* refresh rate really changed */
                if (dt > present_ema_ns * 0.8 && dt < present_ema_ns * 1.25) odd_count = 0;
            }
            last_present = t;
        }
        if (!vsync_ok) SDL_Delay(1);
    }
    if (ahead.running) SDL_WaitSemaphore(ahead.done);
    if (ahead.thread) { ahead.quit = true; SDL_SignalSemaphore(ahead.go); SDL_WaitThread(ahead.thread, NULL); }
    TIMING(timing_write(ren, present_ema_ns, locked);)
    if (audio) SDL_DestroyAudioStream(audio);
    if (log_file) fclose(log_file);
    SDL_Quit();
    return 0;
}
