/* launcher.h - the window that asks where the ROMs are */
#ifndef LAUNCHER_H
#define LAUNCHER_H
#include <stdbool.h>
bool launcher_run(void);   /* true = play (settings.rom_path holds a complete ROM set), false = closed */
#endif
