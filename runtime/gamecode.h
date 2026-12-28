/* gamecode.h - the recompiled programs: translated from the player's own ROMs and compiled in memory */
#ifndef GAMECODE_H
#define GAMECODE_H
#include "cpu6809.h"
typedef struct M6301 M6301;
extern void (*cpu1_run)(M6809 *c), (*cpu2_run)(M6809 *c), (*mcu_run)(M6301 *c);
/* after romset_open(): translate and compile. NULL, or an error message */
const char *gamecode_build(void);
/* the C text for "cpu1", "cpu2" or "mcu" (malloc'd), or NULL with a message in err */
char *gamecode_translate(const char *cpu, char *err, int errsize);
typedef struct { const char *name; void *fn; } Helper;      /* CPU helper functions the generated code calls */
extern const Helper helpers6301[];
#endif
