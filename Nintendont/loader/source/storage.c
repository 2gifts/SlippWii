/* SlippWii: how full the drive is that Slippi writes to, for the bar in every screen's header.
 *
 * The kernel writes a replay of about 3 MB after each game (Slippi Replays), and the connect codes
 * it remembers; the loader writes the account signed in. On a full card none of them is saved and
 * nothing says so: a 2 GB card with replays on is full after some 300 games. So the header shows
 * the space left on the drive the games are played from (or on the one the accounts are on, when
 * that is another and has less), in orange under 100 MB and in red when a replay no longer fits. */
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
static const char *const names[2] = { "SD", "USB" };

static int shown = -1;		/* the drive in the bar; -1: none read */
static u64 free_bytes, total_bytes;
static char text[32];
static u32 color;

static int space(int d, u64 *free_out, u64 *total_out)
{
	DWORD clusters;
	FATFS *fs;
	if (!devices[d] || f_getfree(ff_names[d], &clusters, &fs) != FR_OK)
		return 0;
	*free_out = (u64)clusters * fs->csize * SECTOR(fs);
	*total_out = (u64)(fs->n_fatent - 2) * fs->csize * SECTOR(fs);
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
	u64 f, t;
	char n[16];

	want[game && strcmp(game, "usb") == 0 ? DEV_USB : DEV_SD] = 1;	/* the games' drive */
	want[devices[DEV_SD] ? DEV_SD : DEV_USB] = 1;			/* the accounts' (accounts.c) */
	shown = -1;
	for (d = 0; d < 2; d++)
		if (want[d] && space(d, &f, &t) && (shown < 0 || f < free_bytes)) {
			shown = d;
			free_bytes = f;
			total_bytes = t;
		}
	if (shown < 0)
		return;
	amount(n, sizeof(n), free_bytes);
	if (free_bytes < NO_REPLAY) {
		snprintf(text, sizeof(text), "FULL: replays won't save");
		color = MAROON;
	} else if (free_bytes < LOW) {
		snprintf(text, sizeof(text), "%s left", n);
		color = ORANGE;
	} else {
		snprintf(text, sizeof(text), "%s free", n);
		color = BLACK;
	}
}

int Storage_Bar(const char **drive, u32 *permille, const char **out, u32 *out_color)
{
	if (shown < 0 || !total_bytes)
		return 0;
	*drive = names[shown];
	*permille = free_bytes >= total_bytes ? 0 : (u32)((total_bytes - free_bytes) * 1000 / total_bytes);
	*out = text;
	*out_color = color;
	return 1;
}

int Storage_Full(void)
{
	return shown >= 0 && free_bytes < FULL;
}
