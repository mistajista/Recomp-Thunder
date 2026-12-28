/* menu.h - in-game settings menu, settings file and control bindings */
#ifndef MENU_H
#define MENU_H
#include <SDL3/SDL.h>
#include <stdint.h>

enum { A_UP, A_DOWN, A_LEFT, A_RIGHT, A_SHOOT, A_JUMP, A_COIN, A_START, A_COUNT };
#define PAD_LT 100          /* triggers act as buttons */
#define PAD_RT 101
#define PAD_NONE -1

typedef struct {
    char rom_path[1024];                     /* the player's ROMs: a folder or a zip (UTF-8) */
    int input_log;                           /* write input_log.txt, for bug reports */
    int launcher;                            /* show the launcher window at the start */
    int widescreen, square_pixels, fullscreen;
    int free_roam;                           /* float through the levels (not saved: always starts off) */
    int quick_controls;                      /* controls act sooner, ledges are forgiving */
    int crt;                                 /* CRT filter: 0 off, 1 scanlines, 2 arcade monitor, 3 curved monitor */
    int exit_shots;                          /* shots stop at a level's end wall / go into its doorway */
    int infinite_ammo;                       /* shooting uses up no bullets */
    int infinite_lives;                      /* dying doesn't use up a life */
    int start_area;                          /* 1-10: where a new game begins */
    int fence_fix;                           /* optional: no ledge jumps from behind fences */
    uint8_t dswa, dswb;                      /* DIP switches, active low, as the board reads them */
    SDL_Scancode key[A_COUNT][2];            /* two keys per action (0 = none) */
    int pad[A_COUNT][2];                     /* two gamepad buttons per action (PAD_NONE = none) */
} Settings;

extern Settings settings;

void settings_defaults(void);
void settings_load(void);
void settings_save(void);
void bindings_defaults(void);

/* what the caller must do after a menu input */
enum { M_NONE = 0, M_CLOSE = 1, M_RESET = 2, M_QUIT = 4, M_WIDESCREEN = 8, M_FULLSCREEN = 16, M_DIPS = 32, M_FENCE = 64, M_START = 128, M_LIVES = 512, M_QUICK = 1024, M_ROAM = 2048, M_AMMO = 4096, M_EXIT = 8192, M_LOG = 16384 };
enum { NAV_UP, NAV_DOWN, NAV_LEFT, NAV_RIGHT, NAV_OK, NAV_BACK, NAV_CLEAR };

void menu_open(void);
int  menu_is_open(void);
int  menu_capturing(void);            /* waiting for a key/button to bind: 1 = key, 2 = button */
int  menu_nav(int nav);               /* returns M_ flags */
int  menu_capture_key(SDL_Scancode sc);
int  menu_capture_button(int button);
void menu_draw(uint32_t *fb, int w, int h);

#endif
