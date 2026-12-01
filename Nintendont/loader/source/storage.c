/* SlippWii: how full the drive is that Slippi writes to.
 *
 * The kernel writes a replay of about 3 MB after each game (Slippi Replays), and the connect codes
 * it remembers; the loader writes the account signed in. On a full card none of them is saved and
 * nothing says so: a 2 GB card with replays on is full after some 300 games. So the space left on
 * the drive the games are played from (or on the one the accounts are on, when that is another and
 * has less) is in the Slippi Replays row's description, and under 100 MB it takes the header's second
 * line: in orange, then in red when a replay no longer fits. */
#include <gccore.h>
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "ff_utf8.h"
#include "diskio.h"
#include "storage.h"

extern FATFS *devices[2];

#define MB (1024ull * 1024)
#define LOW (100 * MB)		/* some 30 replays left */
#define NO_REPLAY (5 * MB)	/* a replay is about 3 MB */
#define FULL MB			/* not even a user.json, with large clusters */

#if _MAX_SS != _MIN_SS
#define SECTOR(fs) ((u64)(fs)->ssize)
#else
#define SECTOR(fs) 512ull
#endif

static const WCHAR ff_names[2][8] = { { 's', 'd', ':', 0 }, { 'u', 's', 'b', ':', 0 } };
static const char *const names[2] = { "SD card", "USB drive" };

static int shown = -1;		/* the drive measured; -1: none read */
static u64 free_bytes;
static char free_text[40], warning[48];
static u32 color;

static int space(int d, u64 *free_out)
{
	DWORD clusters;
	FATFS *fs;
	if (!devices[d] || f_getfree(ff_names[d], &clusters, &fs) != FR_OK)
		return 0;
	*free_out = (u64)clusters * fs->csize * SECTOR(fs);
	return 1;
}

static void amount(char *out, size_t size, u64 bytes)
{
	if (bytes >= 10 * 1024 * MB)
		snprintf(out, size, "%u GB", (unsigned)(bytes / (1024 * MB)));
	else if (bytes >= 1024 * MB)
		snprintf(out, size, "%u.%u GB", (unsigned)(bytes / (1024 * MB)), (unsigned)(bytes % (1024 * MB) * 10 / (1024 * MB)));
	else
		snprintf(out, size, "%u MB", (unsigned)(bytes / MB));
}

void Storage_Update(void)
{
	const char *game = GetRootDevice();
	int want[2] = { 0, 0 }, d;
	u64 f;
	char n[16];

	want[game && strcmp(game, "usb") == 0 ? DEV_USB : DEV_SD] = 1;	/* the games' drive */
	want[devices[DEV_SD] ? DEV_SD : DEV_USB] = 1;			/* the accounts' (accounts.c) */
	shown = -1;
	free_text[0] = warning[0] = '\0';
	for (d = 0; d < 2; d++)
		if (want[d] && space(d, &f) && (shown < 0 || f < free_bytes)) {
			shown = d;
			free_bytes = f;
		}
	if (shown < 0)
		return;
	amount(n, sizeof(n), free_bytes);
	snprintf(free_text, sizeof(free_text), "%s: %s free", names[shown], n);
	if (free_bytes < NO_REPLAY) {
		snprintf(warning, sizeof(warning), "%s full: replays won't save", names[shown]);
		color = MAROON;
	} else if (free_bytes < LOW) {
		snprintf(warning, sizeof(warning), "%s: %s left (about %u games)", names[shown], n,
			(unsigned)(free_bytes / (3 * MB)));
		color = ORANGE;
	}
}

const char *Storage_Free(void)
{
	return free_text;
}

int Storage_Warning(const char **text, u32 *out_color)
{
	if (!warning[0])
		return 0;
	*text = warning;
	*out_color = color;
	return 1;
}

int Storage_Full(void)
{
	return shown >= 0 && free_bytes < FULL;
}
