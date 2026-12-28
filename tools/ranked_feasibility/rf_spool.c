/* tools/ranked_feasibility/rf_spool.c
 * FEASIBILITY PROTOTYPE ONLY (docs/RANKED_FEASIBILITY.md, task 04): not built into the kernel, not
 * wired into the online path. Built against the kernel's headers only to measure what it costs.
 *
 * The Ranked replay spool: a third reader of the replay ring (SlippiMemory.c, beside the SD replay
 * writer and the PC mirror), draining one game's raw events (0x35 to 0x39) into a temporary file
 * on the boot drive, a piece at a time, with the FatFS lock. SlippiMemoryRead already checks each
 * command's size against the game's 0x35 table and stops at 0x39. Then the wrapper Slippi's
 * reporter puts around the events (UBJSON: {"raw": [$U#l N <events>], "metadata": {}}), written
 * at the start once the length is known.
 *
 * It must run while the game plays: a game's events (up to 8.5 MB measured, 30 MB and more for an
 * 8-minute game) do not stay in the 2.5 MB ring.
 */
#include "global.h"
#include "string.h"
#include "common.h"
#include "SlippiMemory.h"
#include "ff_utf8.h"
#include "so_platform.h"
#include "so_util.h"

#define PIECE 4096	/* as the SD replay writer's */

typedef struct {
	SlpGameReader reader;
	u64 pos;
	FIL file;
	u32 bytes;	/* the events written */
	u32 limit;	/* the spool's room, reserved before the search */
	int open, done, failed;
	u8 buf[PIECE] __attribute__((aligned(32)));
} RfSpool;

static const u8 header_head[] = {'{', 'U', 3, 'r', 'a', 'w', '[', '$', 'U', '#', 'l'};
static const u8 footer[] = {'U', 8, 'm', 'e', 't', 'a', 'd', 'a', 't', 'a', '{', '}', '}'};

/* (the header's room is kept at the file's start; its length is filled in by rf_spool_close) */
int rf_spool_open(RfSpool *s, const char *path, u32 limit)
{
	UINT wrote;
	u8 head[sizeof(header_head) + 4];
	int res;
	memset(s, 0, sizeof(*s));
	s->limit = limit;
	s->pos = SlippiRestoreReadPos();
	memcpy(head, header_head, sizeof(header_head));
	so_fs_lock();
	res = f_open_main_drive(&s->file, path, FA_CREATE_ALWAYS | FA_WRITE) == FR_OK &&
		f_write(&s->file, head, sizeof(head), &wrote) == FR_OK && wrote == sizeof(head);
	so_fs_unlock();
	s->open = res;
	return res ? 0 : -1;
}

/* One pass: what the ring holds of this game, to the file. 1 the game's end is in, 0 more to
 * come, < 0 failed (the ring overran the spool, the card is full or failed). */
int rf_spool_step(RfSpool *s)
{
	while (!s->done && !s->failed) {
		UINT wrote;
		SlpMemError err = SlippiMemoryRead(&s->reader, s->buf, PIECE, s->pos);
		u32 n = s->reader.lastReadResult.bytesRead;
		if (err != SLP_MEM_OK) {
			s->failed = 1;	/* (an overrun: never upload a game with a hole in it) */
			break;
		}
		if (!n)
			break;
		if (s->bytes + n > s->limit) {
			s->failed = 1;
			break;
		}
		so_fs_lock();
		if (f_write(&s->file, s->buf, n, &wrote) != FR_OK || wrote != n)
			s->failed = 1;
		so_fs_unlock();
		s->pos = s->reader.lastReadPos;
		s->bytes += n;
		if (s->reader.lastReadResult.isGameEnd)
			s->done = 1;
	}
	return s->failed ? -1 : s->done;
}

int rf_spool_close(RfSpool *s)
{
	UINT wrote;
	u8 len[4];
	int ok;
	if (!s->open)
		return -1;
	so_put_u32(len, s->bytes);
	so_fs_lock();
	ok = s->done && !s->failed && f_write(&s->file, footer, sizeof(footer), &wrote) == FR_OK &&
		f_lseek(&s->file, sizeof(header_head)) == FR_OK && f_write(&s->file, len, 4, &wrote) == FR_OK;
	ok = f_close(&s->file) == FR_OK && ok;
	so_fs_unlock();
	s->open = 0;
	return ok ? 0 : -1;
}

u32 rf_spool_state_size(void)
{
	return sizeof(RfSpool);
}
