/* helpers6301.c - the HD63701 helpers for the generated code (apart from the 6809's: the names overlap) */
#include "cpu6301.h"
typedef struct { const char *name; void *fn; } Helper;
typedef struct { uint16_t addr; const char *sw; char kind; uint16_t old, now; const char *code; } Patch;
#include "gamedata.h"
#define AH(n) { #n, (void *)n },
extern const Helper helpers6301[];
const Helper helpers6301[] = { HELPERS6301(AH) { 0, 0 } };
