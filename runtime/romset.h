/* romset.h - finds the 28 ROM chips of Rolling Thunder (rev 3) in a folder or a .zip */
#ifndef ROMSET_H
#define ROMSET_H
#include <stddef.h>
#include <stdint.h>
enum { ROMSET_COUNT = 28 };
/* path (UTF-8): a folder, a .zip (such as MAME's rthunder.zip) or any one of the ROM files.
 * Chips are recognised by their contents, whatever the files are called; a file with the right name and
 * size but other contents is accepted too (a modified ROM). Returns 1 when the set is complete.
 * msg always gets a sentence for the player. */
int romset_open(const char *path, char *msg, size_t n);
const uint8_t *romset_get(const char *name, size_t size);   /* after a successful romset_open; NULL = no such chip */
void romset_free(void);
#endif
