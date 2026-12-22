/* SlippWii: putting back a memory card that a save cut short. Apart from MemCard.c so the PC
 * test (tools/test_loader_memcard.py) builds it without the loader's screen and card format. */
#include <string.h>
#include "global.h"
#include "ff_utf8.h"

void MemCardPath(const char *path, WCHAR *out, size_t count);	/* (MemCard.c uses it too) */

/* A path as FatFS takes it. */
void MemCardPath(const char *path, WCHAR *out, size_t count)
{
	size_t i;
	for (i = 0; i + 1 < count && path[i]; i++)
		out[i] = (unsigned char)path[i];
	out[i] = 0;
}

/**
 * SlippWii: put back a memory card that a save cut short left as NAME.bak.
 * The kernel saves the card as NAME.tmp, then renames the old card to NAME.bak and
 * NAME.tmp to the card (kernel/GCNCard.c, GCNCard_SaveStep). Cut off between the two
 * renames, the card is NAME.bak: put it back rather than make a blank card over the
 * player's save. A NAME.tmp left over is a save that did not finish, and goes.
 * A cut there always leaves NAME.tmp as well. NAME.bak with no NAME.tmp is a player who
 * took NAME.raw away to start a new card: that stays as it is.
 * If NAME.bak can't be put back (a drive error), NAME.tmp stays, so the next start tries again, and
 * the caller must not make a blank card: the next save would then delete NAME.bak, the player's save.
 * @param MemCard Memory card filename (NAME.raw).
 * @return 1 if all is well (there may be no card at all); 0 on a drive error.
 */
int RestoreMemCard(const char *MemCard)
{
	char other[64];
	WCHAR w_card[64], w_tmp[64], w_bak[64];
	FIL f;
	FRESULT res;
	size_t n = MemCard ? strlen(MemCard) : 0;
	if (n < 4 || n >= sizeof(other))
		return 0;
	memcpy(other, MemCard, n + 1);

	memcpy(&other[n - 3], "tmp", 3);
	MemCardPath(other, w_tmp, 64);
	res = f_open_char(&f, other, FA_READ|FA_OPEN_EXISTING);
	if (res == FR_NO_FILE || res == FR_NO_PATH)
		return 1;	// no save was cut short
	if (res != FR_OK)
		return 0;
	f_close(&f);

	if (f_open_char(&f, MemCard, FA_READ|FA_OPEN_EXISTING) == FR_OK)
		f_close(&f);
	else
	{
		memcpy(&other[n - 3], "bak", 3);
		MemCardPath(other, w_bak, 64);
		MemCardPath(MemCard, w_card, 64);
		res = f_rename(w_bak, w_card);
		if (res != FR_OK && res != FR_NO_FILE)	// (no NAME.bak either: GenerateMemCard makes a card)
			return 0;
	}
	f_unlink(w_tmp);	// last: cut off before this, the next start does it all again
	return 1;
}
