/* SlippWii: starting the app on the card in place of this one (source/restart.c). */
#ifndef __RESTART_H__
#define __RESTART_H__

#include <gctypes.h>

/* First thing in main(), before RAMInit writes over them: the memory sizes and ranges the console
 * set up for this app, which the next one needs too. */
void Restart_SaveLowMem(void);

/* Reads the .dol at `path` ("sd:/apps/SlippWii/boot.dol") into memory. False: it can't be read, or
 * isn't whole, and Restart_Start must not be called. */
bool Restart_Load(const char *path);

/* Leaves this app and starts the one Restart_Load read, with its path as argv[0]. */
void Restart_Start(void) __attribute__((noreturn));

#endif
