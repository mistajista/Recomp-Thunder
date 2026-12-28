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
#include <stdio.h>
#include <string.h>
#include "machine.h"
#include "menu.h"
#include "crt.h"
#include "launcher.h"
#include "romset.h"
#include "buttons.h"
#include "video.h"

#define TITLE "Recomp Thunder"
#define WIDE_W 384      /* 16:9 with the arcade monitor's pixel shape: 384 x 224 */

static SDL_Gamepad *pads[2];

/* Input recording: the machine is deterministic, so this file replays a whole session exactly
   (headless <roms> <frames> <dump_every> input_log.txt). Restarted on reset. */
static FILE *input_log;
static uint32_t last_logged = 0xFFFFFFFF;
#define widescreen settings.widescreen
static void input_log_open(void) {
    char path[1100];
    SDL_snprintf(path, sizeof path, "%sinput_log.txt", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    if (input_log) fclose(input_log);
    input_log = fopen(path, "w");
    if (input_log) fprintf(input_log, "W %d\nD %02X %02X\nF %d\nS %d\nO %d\nL %d\nJ %d\nV %d\nB %d\nE %d\n", widescreen, settings.dswa, settings.dswb, settings.fence_fix, settings.start_area, settings.no_slowdown, settings.infinite_lives, settings.quick_controls, settings.free_roam, settings.infinite_ammo, settings.exit_shots);   /* replays need the same mode and DIP switches */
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
    machine_set_no_slowdown(settings.no_slowdown);
    machine_set_infinite_lives(settings.infinite_lives);
    machine_set_exit_shots(settings.exit_shots);
    machine_set_infinite_ammo(settings.infinite_ammo);
    machine_set_quick_controls(settings.quick_controls);
    machine_set_widescreen(widescreen); machine_reset();
    if (settings.fullscreen) SDL_SetWindowFullscreen(win, true);
    input_log_open();
    static uint32_t fb[WIDE_W * VIDEO_H], fb2[WIDE_W * VIDEO_H], fbx[WIDE_W * 2 * VIDEO_H];   /* left / right half of each pixel, and both */
    static float abuf[AUDIO_SAMPLES_PER_FRAME];
    const int target_queued = AUDIO_SAMPLES_PER_FRAME * 3 * (int)sizeof(float);   /* ~50 ms of audio */
    const Uint64 frame_ns = (Uint64)(1e9 / MACHINE_FPS);
    Uint64 next_frame = SDL_GetTicksNS();
    bool running = true, paused = false, error_shown = false;
    int nav_last[2] = {-1, -1}; Uint64 nav_next[2] = {0, 0};
    int pending_menu = 0;
    bool vsync_ok = SDL_SetRenderVSync(ren, 1);
    double present_ema_ns = 0;      /* measured time between presents (slowly averaged) */
    bool locked = false;            /* one game frame every k refreshes (with hysteresis) */
    double lost_ns = 0;             /* locked mode: time lost to missed refreshes, to be caught up */
    bool redraw = true;
    int lock_count = 0;
    double queued_ema = -1, cur_ratio = 0;
    Uint64 last_present = 0;
    int present_count = 0, odd_count = 0;
    {   /* initial guess from the display mode until we have measurements */
        const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
        if (dm && dm->refresh_rate > 0) {
            present_ema_ns = 1e9 / dm->refresh_rate;
            int k0 = (int)(dm->refresh_rate / MACHINE_FPS + 0.5);
            locked = vsync_ok && k0 >= 1 && SDL_fabs(dm->refresh_rate / k0 - MACHINE_FPS) / MACHINE_FPS < 0.03;
        }
    }

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_EVENT_QUIT: running = false; break;
            case SDL_EVENT_RENDER_TARGETS_RESET: case SDL_EVENT_RENDER_DEVICE_RESET: crt_reset(); break;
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
                if (input_log) { fprintf(input_log, "V %ld %d\n", machine_frame_count(), settings.free_roam); fflush(input_log); }
            }
            if (r & M_QUICK) {
                machine_set_quick_controls(settings.quick_controls);
                if (input_log) { fprintf(input_log, "J %ld %d\n", machine_frame_count(), settings.quick_controls); fflush(input_log); }
            }
            if (r & M_EXIT) {
                machine_set_exit_shots(settings.exit_shots);
                if (input_log) { fprintf(input_log, "E %ld %d\n", machine_frame_count(), settings.exit_shots); fflush(input_log); }
            }
            if (r & M_AMMO) {
                machine_set_infinite_ammo(settings.infinite_ammo);
                if (input_log) { fprintf(input_log, "B %ld %d\n", machine_frame_count(), settings.infinite_ammo); fflush(input_log); }
            }
            if (r & M_LIVES) {
                machine_set_infinite_lives(settings.infinite_lives);
                if (input_log) { fprintf(input_log, "L %ld %d\n", machine_frame_count(), settings.infinite_lives); fflush(input_log); }
            }
            if (r & M_SPEED) {
                machine_set_no_slowdown(settings.no_slowdown);
                if (input_log) { fprintf(input_log, "O %ld %d\n", machine_frame_count(), settings.no_slowdown); fflush(input_log); }
            }
            if (r & M_START) {
                machine_set_start_area(settings.start_area);
                if (input_log) { fprintf(input_log, "S %ld %d\n", machine_frame_count(), settings.start_area); fflush(input_log); }
            }
            if (r & M_FENCE) {
                machine_set_fence_fix(settings.fence_fix);
                if (input_log) { fprintf(input_log, "F %ld %d\n", machine_frame_count(), settings.fence_fix); fflush(input_log); }
            }
            if (r & M_DIPS) {
                machine_set_dips(settings.dswa, settings.dswb);
                if (input_log) { fprintf(input_log, "D %ld %02X %02X\n", machine_frame_count(), settings.dswa, settings.dswb); fflush(input_log); }
            }
            if (r & M_FULLSCREEN) SDL_SetWindowFullscreen(win, settings.fullscreen != 0);
            redraw = true;
            if (r & (M_WIDESCREEN | M_RESET)) {
                machine_set_widescreen(widescreen); machine_reset(); input_log_open();
                if (audio) SDL_ClearAudioStream(audio);
            }
        }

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
            {   /* switch pacing mode only after a sustained change (flip-flopping changed the pitch) */
                double dev = SDL_fabs(refresh / k - MACHINE_FPS) / MACHINE_FPS;
                bool want_change = locked ? (!vsync_ok || dev > 0.05) : (vsync_ok && dev < 0.03);
                lock_count = want_change ? lock_count + 1 : 0;
                if (lock_count > 120) { locked = !locked; lock_count = 0; present_count = 0; next_frame = SDL_GetTicksNS(); }
            }
            int frames = 0;
            if (locked) {
                if (++present_count >= k) { present_count = 0; frames = 1; }
                /* a missed refresh (the PC was busy) would slow the game down and starve the sound:
                   once a whole game frame has been lost, run an extra one */
                double one = present_ema_ns * k;
                if (lost_ns >= one) { frames++; lost_ns -= one; if (lost_ns > one * 3) lost_ns = 0; }
                next_frame = SDL_GetTicksNS();
            } else {
                Uint64 now = SDL_GetTicksNS();
                while (now >= next_frame && frames < 4) { frames++; next_frame += frame_ns; }
                if (now > next_frame + frame_ns * 4) next_frame = now;
            }
            if (frames) redraw = true;
            for (int f = 0; f < frames; f++) {
                run_frame_logged(bits | coin_start_frame(), audio ? abuf : NULL);
                if (audio) SDL_PutAudioStreamData(audio, abuf, sizeof abuf);
            }
            if (audio && SDL_GetAudioStreamQueued(audio) < (int)sizeof abuf / 4) {
                /* nearly empty (start-up, or after a stall): top up with silence rather than crackle */
                static float silence[AUDIO_SAMPLES_PER_FRAME * 2];
                SDL_PutAudioStreamData(audio, silence, sizeof silence);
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
        bool fresh = redraw || menu_is_open();
        if (redraw || menu_is_open()) {     /* on a 120 Hz screen each game frame is shown twice: draw it once */
            int two = machine_render_halves(fb, fb2, vw);
            menu_draw(fb, vw, VIDEO_H);
            if (two) menu_draw(fb2, vw, VIDEO_H);
            for (int i = 0; i < vw * VIDEO_H; i++) { fbx[i * 2] = fb[i]; fbx[i * 2 + 1] = two ? fb2[i] : fb[i]; }
            SDL_Rect srcr = { 0, 0, vw * 2, VIDEO_H };
            SDL_UpdateTexture(tex, &srcr, fbx, vw * 8);
            redraw = menu_is_open();        /* once more after the menu closes */
        }
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        int ww, wh; SDL_GetCurrentRenderOutputSize(ren, &ww, &wh);
        /* the arcade monitor shows 288x224 as 4:3, so each pixel is 1.037 times wider than tall */
        float aspect = settings.square_pixels ? (float)vw / VIDEO_H : (4.0f / 3.0f) * vw / VIDEO_W;
        float dw = (float)ww, dh = dw / aspect;
        if (dh > wh) { dh = (float)wh; dw = dh * aspect; }
        SDL_FRect dst = { (ww - dw) / 2, (wh - dh) / 2, dw, dh };
        SDL_FRect srcf = { 0, 0, (float)vw * 2, (float)VIDEO_H };
        if (!crt_draw(ren, fbx, vw * 2, VIDEO_H, dst, settings.crt, fresh)) SDL_RenderTexture(ren, tex, &srcf, &dst);
        SDL_RenderPresent(ren);
        {   /* measure the real refresh interval (ignores outliers such as window drags) */
            Uint64 t = SDL_GetTicksNS();
            if (last_present) {
                double dt = (double)(t - last_present);
                if (locked && present_ema_ns > 0 && !paused && !menu_is_open()) {
                    /* long and short intervals even out; what remains is time really lost */
                    lost_ns = lost_ns * 0.998 + (dt - present_ema_ns);
                    if (lost_ns < -present_ema_ns) lost_ns = -present_ema_ns;
                } else lost_ns = 0;
                if (present_ema_ns <= 0) { if (dt > 2e6 && dt < 50e6) present_ema_ns = dt; }
                else if (dt > present_ema_ns * 0.8 && dt < present_ema_ns * 1.25) present_ema_ns += (dt - present_ema_ns) * 0.002;
                else if (dt > 2e6 && dt < 50e6 && ++odd_count > 240) { present_ema_ns = dt; odd_count = 0; }   /* refresh rate really changed */
                if (dt > present_ema_ns * 0.8 && dt < present_ema_ns * 1.25) odd_count = 0;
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
