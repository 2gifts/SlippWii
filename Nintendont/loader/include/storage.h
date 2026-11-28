/* SlippWii: how full the drive is that Slippi writes to (storage.c): replays, the connect codes
 * remembered, the account signed in. A full card saves none of them, without a word. */
#ifndef STORAGE_H
#define STORAGE_H

#include <gctypes.h>

/* Reads the free space (main.c, once the drives are mounted; accounts.c, after it writes). */
void Storage_Update(void);

/* For the header's bar: the drive's name ("SD", "USB"), how full it is (0 to 1000), the text beside
 * the bar ("995 MB free", "FULL: replays won't save") and its colour. 0 before Storage_Update, or
 * when no drive could be read. */
int Storage_Bar(const char **drive, u32 *permille, const char **text, u32 *color);

/* 1 when the drive Slippi writes to has under 1 MB free: a sign-in can't be saved (accounts.c). */
int Storage_Full(void);

#endif
