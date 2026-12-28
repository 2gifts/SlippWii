/* SlippWii: the replay files Ranked's test builds kept on the game's drive, deleted (ranked_legacy.h). */
#include <stdio.h>

#include "ff.h"
#include "ranked_legacy.h"

/* "drive:/slippwii/ranked[/name]" as FatFS's UTF-16 path */
static void path_of(WCHAR *out, int room, const char *drive, const char *name)
{
	char p[80];
	int i;
	snprintf(p, sizeof(p), "%s:/slippwii/ranked%s%s", drive, name[0] ? "/" : "", name);
	for (i = 0; i + 1 < room && p[i]; i++)
		out[i] = (WCHAR)(unsigned char)p[i];
	out[i] = 0;
}

int ranked_legacy_clean(const char *drive)
{
	static const char *const names[] = { "replays.bin", "replays.new" };
	WCHAR p[80];
	DIR d;
	char s[16];
	int i, n = 0;
	path_of(p, 80, drive, "");
	if (f_opendir(&d, p) != FR_OK)
		return 0;	/* (no folder: nothing was ever made on this drive) */
	f_closedir(&d);
	for (i = 0; i < 2 + 16; i++) {
		if (i < 2)
			snprintf(s, sizeof(s), "%s", names[i]);
		else
			snprintf(s, sizeof(s), "spool%02d.bin", i - 2);
		path_of(p, 80, drive, s);
		if (f_unlink(p) == FR_OK)
			n++;
	}
	path_of(p, 80, drive, "");
	f_unlink(p);	/* (the folder, only when empty: FatFS refuses one with anything left in it) */
	return n;
}
