/* SlippWii: how full the drive is that Slippi writes to (storage.c): replays, the connect codes
 * remembered, the account signed in. A full card saves none of them, without a word. */
#ifndef STORAGE_H
#define STORAGE_H

#include <gctypes.h>

/* Reads the free space (main.c, once the drives are mounted; accounts.c, after it writes). */
void Storage_Update(void);

/* The space free ("SD card: 12 GB free"), for the Slippi Replays row's description; "" before
 * Storage_Update, or when no drive could be read. */
const char *Storage_Free(void);

/* Under 100 MB free, the header's second line in place of the build: "SD card: 64 MB left (about 21
 * games)" in orange, or "SD card full: replays won't save" in red under 5 MB. 0 otherwise. */
int Storage_Warning(const char **text, u32 *color);

/* 1 when the drive Slippi writes to has under 1 MB free: a sign-in can't be saved (accounts.c). */
int Storage_Full(void);

#endif
