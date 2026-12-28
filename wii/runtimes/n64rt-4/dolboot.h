/* Starting another Wii program (a .dol) from this one: the n64toWii launcher
   starts the game ports, and a port started by the launcher goes back to it.
   Shared by the launcher (wii/launcher) and the runtime (plat_wii.c). */
#ifndef N64RT_DOLBOOT_H
#define N64RT_DOLBOOT_H

/* Reads the .dol at `path` and runs it in place of this program. Returns only
   if it could not (with a reason in `why`); devices are still up then. The
   new program must not load over this one (the launcher is linked at
   0x81200000, above every port, for that). */
int dolboot_run(const char *path, const char **why);

/* The marker the launcher leaves in high MEM2 for the program it starts:
   dolboot_mark() before starting a port, dolboot_take_mark() (once, at start-
   up) in the port to learn whether to go back to the launcher on exit. */
void dolboot_mark(void);
int dolboot_take_mark(void);

/* Where the launcher is installed on the SD card. */
#define DOLBOOT_LAUNCHER_PATH "sd:/apps/n64wii/boot.dol"

#endif
