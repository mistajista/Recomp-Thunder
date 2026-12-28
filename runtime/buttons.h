/* buttons.h - coin and start buttons: every press reaches the game, once, whatever its length.
 *
 * The game only notices a coin or start that lasts 2 of its frames, and on a gamepad Start + Select
 * together opens the menu, so a single one has to wait a moment to see whether the other follows.
 * Presses are therefore counted here and played to the game one by one at a length it always sees. */
#ifndef BUTTONS_H
#define BUTTONS_H
#include <stdbool.h>
#include <stdint.h>
enum { B_COIN, B_START };
#define CHORD_NS 100000000ull            /* how long Start or Select waits for the other one */
#define PRESS_ON 5                       /* game frames */
#define PRESS_OFF 4
typedef struct {
    uint64_t since[2]; bool counted[2], hold[2], chord;   /* the gamepad's two buttons */
    int queue[2], on[2], off[2];                          /* presses waiting, and the one being played */
} Buttons;

static void buttons_press(Buttons *b, int k) { if (b->queue[k] < 4) b->queue[k]++; }
static void buttons_clear(Buttons *b) { for (int k = 0; k < 2; k++) b->queue[k] = b->on[k] = b->off[k] = 0; }

/* gamepad state, any number of times per frame. tapped: went down since the last call (even if up again).
   Returns true when Start + Select is pressed. */
static bool buttons_pad(Buttons *b, const bool held[2], const bool tapped[2], uint64_t now) {
    if (b->chord) { if (!held[0] && !held[1]) b->chord = false; b->hold[0] = b->hold[1] = false; return false; }
    if ((held[0] || tapped[0]) && (held[1] || tapped[1])) {
        b->chord = held[0] || held[1]; b->since[0] = b->since[1] = 0; b->hold[0] = b->hold[1] = false; return true;
    }
    for (int k = 0; k < 2; k++) {
        if (held[k]) {
            if (!b->since[k]) { b->since[k] = now ? now : 1; b->counted[k] = false; }
            if (!b->counted[k] && now - b->since[k] >= CHORD_NS) { b->counted[k] = true; buttons_press(b, k); }
        } else {
            if (b->since[k] ? !b->counted[k] : tapped[k]) buttons_press(b, k);     /* a short one: counts when let go */
            b->since[k] = 0;
        }
        b->hold[k] = held[k] && b->counted[k];
    }
    return false;
}
/* once per game frame: is the button down for the game? key: the keyboard's key is being held */
static bool buttons_frame(Buttons *b, int k, bool key) {
    if (b->on[k]) {
        if (b->on[k] > 1 || !(b->hold[k] || key) || b->queue[k]) b->on[k]--;      /* a held button stays down */
        if (!b->on[k]) b->off[k] = PRESS_OFF;
    } else if (b->off[k]) b->off[k]--;
    else if (b->queue[k]) { b->queue[k]--; b->on[k] = PRESS_ON; }
    return b->on[k] > 0;
}
#endif
