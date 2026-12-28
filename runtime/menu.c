/* menu.c - in-game settings menu (drawn in the game's own font), settings.ini, control bindings.
 *
 * Opened with Esc or F1 on the keyboard, or Start + Select together on a gamepad. The game is
 * paused while it is open. Pages: main (display, game settings from the DIP switches, reset,
 * quit) and controls (two keys and two gamepad buttons per action, set by pressing them).
 */
#include "menu.h"
#include "video.h"
#include <stdio.h>
#include <string.h>

Settings settings;

/* ---------------- DIP switches (mapped with the game's own test screen) ---------------- */
typedef struct { const char *label; int reg; uint8_t mask; int n; uint8_t val[4]; const char *name[4]; } Dip;
static const Dip dips[] = {   /* reg 0 = switch A, 1 = switch B; values are the masked bits (active low) */
    { "LIVES",        1, 0x80, 2, {0x80, 0x00}, {"3", "5"} },
    { "DIFFICULTY",   1, 0x10, 2, {0x10, 0x00}, {"NORMAL", "EASY"} },
    { "TIMER",        1, 0x20, 2, {0x20, 0x00}, {"120 SEC", "150 SEC"} },
    { "BONUS LIFE",   1, 0x40, 2, {0x40, 0x00}, {"70000/200000", "100000/300000"} },
    { "CONTINUES",    1, 0x01, 2, {0x01, 0x00}, {"6", "3"} },
    { "LEVEL SELECT", 1, 0x08, 2, {0x08, 0x00}, {"NO", "YES"} },
    { "DEMO SOUND",   0, 0x10, 2, {0x10, 0x00}, {"ON", "OFF"} },
    { "COIN 1",       0, 0x60, 4, {0x60, 0x40, 0x20, 0x00}, {"1 COIN 1 CREDIT", "1 COIN 3 CREDITS", "2 COINS 1 CREDIT", "3 COINS 1 CREDIT"} },
    { "COIN 2",       0, 0x03, 4, {0x03, 0x02, 0x01, 0x00}, {"1 COIN 1 CREDIT", "1 COIN 2 CREDITS", "1 COIN 5 CREDITS", "1 COIN 6 CREDITS"} },
    { "INVINCIBLE",   0, 0x08, 2, {0x08, 0x00}, {"OFF", "ON"} },   /* hidden arcade switch: not on the test screen */
};
#define NDIPS (int)(sizeof dips / sizeof dips[0])
static uint8_t *dipreg(int r) { return r ? &settings.dswb : &settings.dswa; }
static int dip_index(const Dip *d) {
    uint8_t v = *dipreg(d->reg) & d->mask;
    for (int i = 0; i < d->n; i++) if (d->val[i] == v) return i;
    return 0;
}
static void dip_step(const Dip *d, int dir) {
    int i = (dip_index(d) + dir + d->n) % d->n;
    uint8_t *r = dipreg(d->reg); *r = (uint8_t)((*r & ~d->mask) | d->val[i]);
}

/* ---------------- bindings ---------------- */
static const char *act_name[A_COUNT] = { "UP", "DOWN", "LEFT", "RIGHT", "SHOOT", "JUMP", "COIN", "START" };
static const char *act_id[A_COUNT]   = { "up", "down", "left", "right", "shoot", "jump", "coin", "start" };

void bindings_defaults(void) {
    static const SDL_Scancode k[A_COUNT][2] = {
        {SDL_SCANCODE_UP, 0}, {SDL_SCANCODE_DOWN, 0}, {SDL_SCANCODE_LEFT, 0}, {SDL_SCANCODE_RIGHT, 0},
        {SDL_SCANCODE_Z, SDL_SCANCODE_LCTRL}, {SDL_SCANCODE_X, SDL_SCANCODE_LALT}, {SDL_SCANCODE_5, 0}, {SDL_SCANCODE_1, 0} };
    static const int p[A_COUNT][2] = {
        {SDL_GAMEPAD_BUTTON_DPAD_UP, PAD_NONE}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, PAD_NONE},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, PAD_NONE}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PAD_NONE},
        {SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_EAST}, {SDL_GAMEPAD_BUTTON_SOUTH, PAD_NONE},
        {SDL_GAMEPAD_BUTTON_BACK, PAD_NONE}, {SDL_GAMEPAD_BUTTON_START, PAD_NONE} };
    memcpy(settings.key, k, sizeof k); memcpy(settings.pad, p, sizeof p);
}
/* back to how the arcade board plays and looks; leaves the controls, fullscreen, the launcher and the ROMs alone */
static void arcade_defaults(void) {
    settings.widescreen = 0; settings.square_pixels = 0; settings.crt = 0;
    settings.no_slowdown = 0; settings.quick_controls = 0; settings.fence_fix = 0; settings.exit_shots = 0;
    settings.start_area = 1; settings.infinite_lives = 0; settings.infinite_ammo = 0; settings.free_roam = 0;
    settings.dswa = 0xFF; settings.dswb = 0xFF;       /* factory switches, invincibility off */
}
void settings_defaults(void) {
    settings.widescreen = 1; settings.square_pixels = 0; settings.fullscreen = 0; settings.fence_fix = 0; settings.start_area = 1; settings.no_slowdown = 1; settings.infinite_lives = 0; settings.infinite_ammo = 0; settings.crt = 0; settings.exit_shots = 0; settings.launcher = 1; settings.rom_path[0] = 0; settings.quick_controls = 0; settings.free_roam = 0;
    settings.dswa = 0xFF; settings.dswb = 0xFF;
    bindings_defaults();
}

/* names that the game's font can show (capitals, digits, a little punctuation), at most 6 wide */
static void key_label(SDL_Scancode sc, char *out) {
    if (!sc) { strcpy(out, "-"); return; }
    static const struct { SDL_Scancode sc; const char *s; } fixed[] = {
        {SDL_SCANCODE_LCTRL, "LCTRL"}, {SDL_SCANCODE_RCTRL, "RCTRL"}, {SDL_SCANCODE_LSHIFT, "LSHIFT"},
        {SDL_SCANCODE_RSHIFT, "RSHIFT"}, {SDL_SCANCODE_LALT, "LALT"}, {SDL_SCANCODE_RALT, "RALT"},
        {SDL_SCANCODE_RETURN, "ENTER"}, {SDL_SCANCODE_BACKSPACE, "BKSP"}, {SDL_SCANCODE_SPACE, "SPACE"},
        {SDL_SCANCODE_UP, "UP"}, {SDL_SCANCODE_DOWN, "DOWN"}, {SDL_SCANCODE_LEFT, "LEFT"}, {SDL_SCANCODE_RIGHT, "RIGHT"},
        {SDL_SCANCODE_TAB, "TAB"}, {SDL_SCANCODE_LGUI, "LWIN"}, {SDL_SCANCODE_RGUI, "RWIN"},
    };
    for (unsigned i = 0; i < sizeof fixed / sizeof fixed[0]; i++) if (fixed[i].sc == sc) { strcpy(out, fixed[i].s); return; }
    const char *n = SDL_GetScancodeName(sc); int j = 0;
    for (; *n && j < 6; n++) {
        char c = *n;
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr(".,;'-=/[]", c)) out[j++] = c;
    }
    out[j] = 0; if (!j) strcpy(out, "?");
}
static const char *pad_label(int b) {
    switch (b) {
    case PAD_NONE: return "-";
    case SDL_GAMEPAD_BUTTON_SOUTH: return "A"; case SDL_GAMEPAD_BUTTON_EAST: return "B";
    case SDL_GAMEPAD_BUTTON_WEST: return "X"; case SDL_GAMEPAD_BUTTON_NORTH: return "Y";
    case SDL_GAMEPAD_BUTTON_BACK: return "SEL"; case SDL_GAMEPAD_BUTTON_START: return "START";
    case SDL_GAMEPAD_BUTTON_GUIDE: return "HOME";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "LB"; case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "RB";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "L3"; case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "R3";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return "D-UP"; case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "D-DN";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "D-LT"; case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "D-RT";
    case PAD_LT: return "LT"; case PAD_RT: return "RT";
    default: return "MISC";
    }
}

/* ---------------- settings.ini ---------------- */
static void path(char *out, size_t n) { SDL_snprintf(out, n, "%ssettings.ini", SDL_GetBasePath() ? SDL_GetBasePath() : ""); }
static int pad_from_string(const char *s) {
    if (!strcmp(s, "none")) return PAD_NONE;
    if (!strcmp(s, "lefttrigger")) return PAD_LT;
    if (!strcmp(s, "righttrigger")) return PAD_RT;
    SDL_GamepadButton b = SDL_GetGamepadButtonFromString(s);
    return b == SDL_GAMEPAD_BUTTON_INVALID ? PAD_NONE : (int)b;
}
static const char *pad_to_string(int b) {
    if (b == PAD_NONE) return "none";
    if (b == PAD_LT) return "lefttrigger";
    if (b == PAD_RT) return "righttrigger";
    const char *s = SDL_GetGamepadStringForButton((SDL_GamepadButton)b);
    return s ? s : "none";
}
void settings_load(void) {
    settings_defaults();
    char p[1100]; path(p, sizeof p);
    FILE *f = fopen(p, "r"); if (!f) return;
    char line[1200], name[64], val[1100];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || sscanf(line, " %63[^=]=%1099[^\r\n]", name, val) != 2) continue;
        if (!strcmp(name, "rom_path")) SDL_strlcpy(settings.rom_path, val, sizeof settings.rom_path);
        else if (!strcmp(name, "launcher")) settings.launcher = atoi(val) != 0;
        else if (!strcmp(name, "widescreen")) settings.widescreen = atoi(val) != 0;
        else if (!strcmp(name, "square_pixels")) settings.square_pixels = atoi(val) != 0;
        else if (!strcmp(name, "fullscreen")) settings.fullscreen = atoi(val) != 0;
        else if (!strcmp(name, "quick_controls")) settings.quick_controls = atoi(val) != 0;
        else if (!strcmp(name, "crt_filter")) { settings.crt = atoi(val); if (settings.crt < 0 || settings.crt > 3) settings.crt = 0; }
        else if (!strcmp(name, "exit_shots")) settings.exit_shots = atoi(val) != 0;
        else if (!strcmp(name, "infinite_ammo")) settings.infinite_ammo = atoi(val) != 0;
        else if (!strcmp(name, "infinite_lives")) settings.infinite_lives = atoi(val) != 0;
        else if (!strcmp(name, "no_slowdown")) settings.no_slowdown = atoi(val) != 0;
        else if (!strcmp(name, "start_area")) { int n = atoi(val); settings.start_area = n >= 1 && n <= 10 ? n : 1; }
        else if (!strcmp(name, "fence_fix")) settings.fence_fix = atoi(val) != 0;
        else if (!strcmp(name, "dip_a")) settings.dswa = (uint8_t)strtol(val, NULL, 16);
        else if (!strcmp(name, "dip_b")) settings.dswb = (uint8_t)strtol(val, NULL, 16);
        else for (int a = 0; a < A_COUNT; a++) for (int s = 0; s < 2; s++) {
            char k[32];
            SDL_snprintf(k, sizeof k, "key_%s_%d", act_id[a], s + 1);
            if (!strcmp(name, k)) settings.key[a][s] = strcmp(val, "none") ? SDL_GetScancodeFromName(val) : 0;
            SDL_snprintf(k, sizeof k, "pad_%s_%d", act_id[a], s + 1);
            if (!strcmp(name, k)) settings.pad[a][s] = pad_from_string(val);
        }
    }
    fclose(f);
}
void settings_save(void) {
    char p[1100]; path(p, sizeof p);
    FILE *f = fopen(p, "w"); if (!f) return;
    fprintf(f, "# Recomp Thunder settings (also changed from the in-game menu: Esc / F1, or Start + Select)\n");
    fprintf(f, "# where the ROMs are (a folder or a zip), and 1 = show the launcher first\n");
    if (settings.rom_path[0]) fprintf(f, "rom_path=%s\n", settings.rom_path);
    fprintf(f, "launcher=%d\n", settings.launcher);
    fprintf(f, "widescreen=%d\nsquare_pixels=%d\nfullscreen=%d\n", settings.widescreen, settings.square_pixels, settings.fullscreen);
    fprintf(f, "# 1 = full speed in busy scenes, 0 = slows down like the arcade board\nno_slowdown=%d\n", settings.no_slowdown);
    fprintf(f, "# 1 = controls act sooner and jumps still count just past a ledge, 0 = as the arcade board\nquick_controls=%d\n", settings.quick_controls);
    fprintf(f, "# CRT filter: 0 = off, 1 = scanlines, 2 = arcade monitor, 3 = curved monitor\ncrt_filter=%d\n", settings.crt);
    fprintf(f, "# 1 = shots go into the exit doorway or hit the wall beside it (0 = fly over it, as in the arcade)\nexit_shots=%d\n", settings.exit_shots);
    fprintf(f, "# 1 = shooting uses up no bullets\ninfinite_ammo=%d\n", settings.infinite_ammo);
    fprintf(f, "# 1 = dying doesn't use up a life\ninfinite_lives=%d\n", settings.infinite_lives);
    fprintf(f, "# area a new game starts at: 1-5 = story 1, 6-10 = story 2\nstart_area=%d\n", settings.start_area);
    fprintf(f, "# 1 = characters behind a fence can't jump up to the ledge above (not arcade behaviour)\nfence_fix=%d\n", settings.fence_fix);
    fprintf(f, "# DIP switches as the board reads them (hex, active low)\ndip_a=%02X\ndip_b=%02X\n", settings.dswa, settings.dswb);
    fprintf(f, "# controls: SDL key names / gamepad button names, or none\n");
    for (int a = 0; a < A_COUNT; a++) for (int s = 0; s < 2; s++) {
        fprintf(f, "key_%s_%d=%s\n", act_id[a], s + 1, settings.key[a][s] ? SDL_GetScancodeName(settings.key[a][s]) : "none");
        fprintf(f, "pad_%s_%d=%s\n", act_id[a], s + 1, pad_to_string(settings.pad[a][s]));
    }
    fclose(f);
}

/* ---------------- the menu ---------------- */
enum { PAGE_MAIN, PAGE_CONTROLS, PAGE_ARCADE };
enum { I_SCREEN, I_PIXELS, I_CRT, I_FULL, I_SPEED, I_QUICK, I_FENCE, I_EXIT, I_START, I_LIVES, I_AMMO, I_INVINC, I_ROAM, I_ARCADE, I_CONTROLS, I_LAUNCH, I_DEFAULTS, I_RESET, I_QUIT, I_CLOSE, I_MAIN_N };
enum { D_BACK = NDIPS - 1, D_N };      /* arcade page: every switch but the last in the list (INVINCIBLE, on the main page) */
enum { C_ROW0, C_DEFAULTS = C_ROW0 + A_COUNT, C_BACK, C_N };
static int open_, page, sel, col, capture;   /* col: 0,1 = keys, 2,3 = pad buttons */
static const char *note;
static int sure;                             /* ARCADE DEFAULTS was pressed once */

void menu_open(void) { open_ = 1; page = PAGE_MAIN; sel = 0; col = 0; capture = 0; note = NULL; sure = 0; }
int menu_is_open(void) { return open_; }
int menu_capturing(void) { return capture; }

static int main_change(int dir) {
    if (sel == I_SCREEN) { settings.widescreen = !settings.widescreen; return M_WIDESCREEN; }
    if (sel == I_PIXELS) { settings.square_pixels = !settings.square_pixels; settings_save(); return 0; }
    if (sel == I_CRT) { settings.crt = (settings.crt + (dir < 0 ? 3 : 1)) % 4; settings_save(); return 0; }
    if (sel == I_LAUNCH) { settings.launcher = !settings.launcher; settings_save(); return 0; }
    if (sel == I_FULL) { settings.fullscreen = !settings.fullscreen; return M_FULLSCREEN; }
    if (sel == I_SPEED) { settings.no_slowdown = !settings.no_slowdown; note = "WORKS STRAIGHT AWAY"; return M_SPEED; }
    if (sel == I_START) { settings.start_area = (settings.start_area - 1 + (dir < 0 ? 9 : 1)) % 10 + 1; note = "APPLIES FROM THE NEXT GAME"; return M_START; }
    if (sel == I_FENCE) { settings.fence_fix = !settings.fence_fix; note = "WORKS STRAIGHT AWAY"; return M_FENCE; }
    if (sel == I_EXIT) { settings.exit_shots = !settings.exit_shots; note = "WORKS STRAIGHT AWAY"; return M_EXIT; }
    if (sel == I_AMMO) { settings.infinite_ammo = !settings.infinite_ammo; note = "WORKS STRAIGHT AWAY"; return M_AMMO; }
    if (sel == I_LIVES) { settings.infinite_lives = !settings.infinite_lives; note = "WORKS STRAIGHT AWAY"; return M_LIVES; }
    if (sel == I_QUICK) { settings.quick_controls = !settings.quick_controls; note = "WORKS STRAIGHT AWAY"; return M_QUICK; }
    if (sel == I_ROAM) { settings.free_roam = !settings.free_roam; note = settings.free_roam ? "STEER ANYWHERE  HOLD SHOOT=FAST" : "BACK TO NORMAL PLAY"; return M_ROAM; }
    if (sel == I_INVINC) { dip_step(&dips[NDIPS - 1], dir); note = "WORKS STRAIGHT AWAY"; return M_DIPS; }
    return 0;
}

int menu_nav(int nav) {
    if (!open_) return 0;
    int r = 0;
    if (sure && (nav != NAV_OK || page != PAGE_MAIN || sel != I_DEFAULTS)) { sure = 0; note = NULL; if (nav == NAV_BACK) return 0; }
    if (page == PAGE_MAIN) {
        switch (nav) {
        case NAV_UP: sel = (sel + I_MAIN_N - 1) % I_MAIN_N; break;
        case NAV_DOWN: sel = (sel + 1) % I_MAIN_N; break;
        case NAV_LEFT: r = main_change(-1); break;
        case NAV_RIGHT: r = main_change(1); break;
        case NAV_OK:
            if (sel == I_CONTROLS) { page = PAGE_CONTROLS; sel = 0; col = 0; }
            else if (sel == I_ARCADE) { page = PAGE_ARCADE; sel = 0; note = NULL; }
            else if (sel == I_DEFAULTS) {
                if (!sure) { sure = 1; note = "THE GAME RESTARTS  OK CONFIRMS"; break; }
                sure = 0; note = NULL; arcade_defaults(); settings_save(); open_ = 0;
                r = M_ROAM | M_QUICK | M_AMMO | M_EXIT | M_LIVES | M_SPEED | M_START | M_FENCE | M_DIPS | M_WIDESCREEN | M_CLOSE;
            }
            else if (sel == I_RESET) { r = M_RESET | M_CLOSE; open_ = 0; }
            else if (sel == I_QUIT) r = M_QUIT;
            else if (sel == I_CLOSE) { r = M_CLOSE; open_ = 0; }
            else r = main_change(1);
            break;
        case NAV_BACK: r = M_CLOSE; open_ = 0; break;
        }
    } else if (page == PAGE_ARCADE) {
        switch (nav) {
        case NAV_UP: sel = (sel + D_N - 1) % D_N; break;
        case NAV_DOWN: sel = (sel + 1) % D_N; break;
        case NAV_LEFT: case NAV_RIGHT: case NAV_OK:
            if (sel < D_BACK) { dip_step(&dips[sel], nav == NAV_LEFT ? -1 : 1); r = M_DIPS; }
            else if (nav == NAV_OK) { page = PAGE_MAIN; sel = I_ARCADE; note = NULL; }
            break;
        case NAV_BACK: page = PAGE_MAIN; sel = I_ARCADE; note = NULL; break;
        }
    } else {
        switch (nav) {
        case NAV_UP: sel = (sel + C_N - 1) % C_N; break;
        case NAV_DOWN: sel = (sel + 1) % C_N; break;
        case NAV_LEFT: col = (col + 3) % 4; break;
        case NAV_RIGHT: col = (col + 1) % 4; break;
        case NAV_OK:
            if (sel == C_DEFAULTS) bindings_defaults();
            else if (sel == C_BACK) { page = PAGE_MAIN; sel = I_CONTROLS; }
            else capture = col < 2 ? 1 : 2;
            break;
        case NAV_CLEAR:
            if (sel < C_DEFAULTS) { if (col < 2) settings.key[sel][col] = 0; else settings.pad[sel][col - 2] = PAD_NONE; }
            break;
        case NAV_BACK: page = PAGE_MAIN; sel = I_CONTROLS; break;
        }
    }
    if (r & (M_CLOSE | M_RESET | M_WIDESCREEN | M_FULLSCREEN | M_DIPS | M_FENCE | M_START | M_SPEED | M_LIVES | M_QUICK | M_AMMO | M_EXIT)) settings_save();
    if (page == PAGE_CONTROLS || nav == NAV_OK) settings_save();
    return r;
}
int menu_capture_key(SDL_Scancode sc) {
    if (capture != 1) return 0;
    if (sc != SDL_SCANCODE_ESCAPE) {
        for (int a = 0; a < A_COUNT; a++) for (int s = 0; s < 2; s++) if (settings.key[a][s] == sc) settings.key[a][s] = 0;   /* one job per key */
        settings.key[sel][col] = sc;
    }
    capture = 0; settings_save(); return 0;
}
int menu_capture_button(int b) {
    if (capture != 2) return 0;
    for (int a = 0; a < A_COUNT; a++) for (int s = 0; s < 2; s++) if (settings.pad[a][s] == b) settings.pad[a][s] = PAD_NONE;
    settings.pad[sel][col - 2] = b;
    capture = 0; settings_save(); return 0;
}

/* ---------------- drawing ---------------- */
#define WHITE  0xFFFFFFu
#define YELLOW 0xFFE040u
#define GREY   0x9090A0u
#define CYAN   0x60D0FFu
static void text(uint32_t *fb, int w, int h, int col_, int row, const char *s, uint32_t c, int x0, int y0) {
    video_draw_text(fb, w, h, x0 + col_ * 8, y0 + row * 9, s, c);
}
static void rtext(uint32_t *fb, int w, int h, int rcol, int row, const char *s, uint32_t c, int x0, int y0) {
    text(fb, w, h, rcol - (int)strlen(s), row, s, c, x0, y0);
}
void menu_draw(uint32_t *fb, int w, int h) {
    if (!open_) return;
    for (int i = 0; i < w * h; i++) {             /* dim the paused game behind the menu */
        uint32_t c = fb[i];
        fb[i] = 0xFF000000u | ((c >> 18 & 0x3F) << 16) | ((c >> 10 & 0x3F) << 8) | (c >> 2 & 0x3F);
    }
    const int cols = 34, pw = cols * 8 + 12, ph = 222;
    int px = (w - pw) / 2, py = (h - ph) / 2;
    for (int y = py; y < py + ph; y++) for (int x = px; x < px + pw; x++) {
        int edge = y == py || y == py + ph - 1 || x == px || x == px + pw - 1;
        if (x >= 0 && y >= 0 && x < w && y < h) fb[y * w + x] = edge ? 0xFF7080A0u : 0xFF101828u;
    }
    int x0 = px + 6, y0 = py + 5;
    char buf[64], cur[2] = { (char)(0x80 + 0x63), 0 };   /* life-bar block as the cursor */
    if (page == PAGE_MAIN) {
        text(fb, w, h, 12, 0, "SETTINGS", CYAN, x0, y0);
        int row = 2; y0 -= 6;
        for (int i = 0; i < I_MAIN_N; i++) {
            if (i == I_SPEED || i == I_START) y0 += 4;                 /* small gaps between the groups */
            if (i == I_ARCADE || i == I_CLOSE) y0 += 4;
            const char *lab = "", *val = "";
            switch (i) {
            case I_SCREEN: lab = "SCREEN"; val = settings.widescreen ? "16:9 WIDE" : "4:3 ORIGINAL"; break;
            case I_PIXELS: lab = "PIXEL SHAPE"; val = settings.square_pixels ? "SQUARE" : "ARCADE"; break;
            case I_CRT: { static const char *const n[] = { "OFF", "SCANLINES", "ARCADE MONITOR", "CURVED MONITOR" }; lab = "CRT FILTER"; val = n[settings.crt]; break; }
            case I_FULL: lab = "FULLSCREEN"; val = settings.fullscreen ? "ON" : "OFF"; break;
            case I_SPEED: lab = "BUSY SCENES"; val = settings.no_slowdown ? "FULL SPEED" : "ARCADE SLOWDOWN"; break;
            case I_START: lab = "START AREA"; SDL_snprintf(buf, sizeof buf, "%d - STORY %d", settings.start_area, settings.start_area > 5 ? 2 : 1); val = buf; break;
            case I_FENCE: lab = "JUMPS BEHIND FENCES"; val = settings.fence_fix ? "BLOCKED" : "ARCADE"; break;
            case I_EXIT: lab = "SHOTS ENTER DOORWAYS"; val = settings.exit_shots ? "ON" : "OFF"; break;
            case I_AMMO: lab = "INFINITE BULLETS"; val = settings.infinite_ammo ? "ON" : "OFF"; break;
            case I_LIVES: lab = "INFINITE LIVES"; val = settings.infinite_lives ? "ON" : "OFF"; break;
            case I_QUICK: lab = "CONTROL RESPONSE"; val = settings.quick_controls ? "QUICK" : "ARCADE"; break;
            case I_INVINC: lab = "INVINCIBLE"; val = dips[NDIPS - 1].name[dip_index(&dips[NDIPS - 1])]; break;
            case I_ROAM: lab = "FREE ROAM"; val = settings.free_roam ? "ON" : "OFF"; break;
            case I_ARCADE: lab = "ARCADE SWITCHES"; break;
            case I_CONTROLS: lab = "CONTROLS"; break;
            case I_LAUNCH: lab = "LAUNCHER AT START"; val = settings.launcher ? "ON" : "OFF"; break;
            case I_DEFAULTS: lab = "ARCADE DEFAULTS"; val = sure ? "SURE?" : ""; break;
            case I_RESET: lab = "RESET GAME"; break;
            case I_QUIT: lab = "QUIT"; break;
            case I_CLOSE: lab = "BACK TO GAME"; break;
            default: break;
            }
            uint32_t c = i == sel ? YELLOW : WHITE;
            if (i == sel) text(fb, w, h, 0, row, cur, YELLOW, x0, y0);
            text(fb, w, h, 2, row, lab, c, x0, y0);
            rtext(fb, w, h, cols, row, val, i == sel ? YELLOW : GREY, x0, y0);
            row++;
        }
        const char *foot = note ? note : sel == I_SCREEN ? "THIS RESTARTS THE GAME" : sel == I_DEFAULTS ? "UNDO ALL CHANGES EXCEPT CONTROLS" : "LEFT/RIGHT CHANGES  OK SELECTS";
        y0 = py + 14;
        text(fb, w, h, (cols - (int)strlen(foot)) / 2, 22, foot, GREY, x0, y0);
    } else if (page == PAGE_ARCADE) {
        text(fb, w, h, 9, 0, "ARCADE SWITCHES", CYAN, x0, y0);
        for (int i = 0; i < D_N; i++) {
            int row = 3 + i + (i == D_BACK);
            if (i == sel) text(fb, w, h, 0, row, cur, YELLOW, x0, y0);
            text(fb, w, h, 2, row, i == D_BACK ? "BACK" : dips[i].label, i == sel ? YELLOW : WHITE, x0, y0);
            if (i < D_BACK) rtext(fb, w, h, cols, row, dips[i].name[dip_index(&dips[i])], i == sel ? YELLOW : GREY, x0, y0);
        }
        text(fb, w, h, 4, 22, "APPLIES FROM THE NEXT GAME", GREY, x0, py + 14);
    } else {
        text(fb, w, h, 12, 0, "CONTROLS", CYAN, x0, y0);
        text(fb, w, h, 8, 2, "KEY 1", GREY, x0, y0);
        text(fb, w, h, 15, 2, "KEY 2", GREY, x0, y0); text(fb, w, h, 22, 2, "PAD 1", GREY, x0, y0); text(fb, w, h, 28, 2, "PAD 2", GREY, x0, y0);
        for (int a = 0; a < A_COUNT; a++) {
            int row = 4 + a;
            if (a == sel) text(fb, w, h, 0, row, cur, YELLOW, x0, y0);
            text(fb, w, h, 2, row, act_name[a], a == sel ? YELLOW : WHITE, x0, y0);
            for (int c = 0; c < 4; c++) {
                const char *v; char kb[8];
                if (c < 2) { key_label(settings.key[a][c], kb); v = kb; } else v = pad_label(settings.pad[a][c - 2]);
                int hl = a == sel && c == col;
                if (hl && capture) v = "...";
                SDL_snprintf(buf, sizeof buf, "%s", v);
                text(fb, w, h, (int[]){8, 15, 22, 28}[c], row, buf, hl ? YELLOW : GREY, x0, y0);
            }
        }
        text(fb, w, h, 2, 4 + A_COUNT + 1, "LEFT STICK ALSO MOVES", GREY, x0, y0);
        int r1 = 4 + A_COUNT + 3;
        if (sel == C_DEFAULTS) text(fb, w, h, 0, r1, cur, YELLOW, x0, y0);
        text(fb, w, h, 2, r1, "RESTORE DEFAULTS", sel == C_DEFAULTS ? YELLOW : WHITE, x0, y0);
        if (sel == C_BACK) text(fb, w, h, 0, r1 + 1, cur, YELLOW, x0, y0);
        text(fb, w, h, 2, r1 + 1, "BACK", sel == C_BACK ? YELLOW : WHITE, x0, y0);
        const char *foot = capture == 1 ? "PRESS A KEY - ESC CANCELS" : capture == 2 ? "PRESS A GAMEPAD BUTTON" :
                           "OK SETS   DEL OR Y CLEARS";
        text(fb, w, h, (cols - (int)strlen(foot)) / 2, 21, foot, GREY, x0, y0);
    }
}
