/* slippi_online/so_iso_cache.h
 * Ranked's replay pool lent out of the disc cache's top (ISO.c ISOCacheLend): the bounds, and how a
 * read is sized while the cache is the smaller. Pure (tests/test_iso_cache.c); ISO.c applies it under
 * so_fs_lock, which every disc read holds from ISORead to its copy out (DI.c).
 *
 * The cache runs from its start (0x11000000, after an emulated memory card when there is one) to
 * 0x11570000 when the rollback engine's scratch is free, which Ranked requires (so_ranked_prereq). The
 * cache keeps its first MiB (ISO.c's own minimum next to the scratch); the rest is the pool:
 * 0x11100000-0x11570000, 4,653,056 bytes, with no memory card. A memory card moves both up (a 2 MiB card:
 * a 2,555,904-byte pool); a pool under SO_ISO_POOL_MIN is none (Ranked refused).
 *
 * While lent: a read longer than the cache is read in pieces of the cache's size (DI.c's loop takes a
 * shorter length and asks again from where it ended), and the piece after a cut piece is never read
 * ahead: ISORead's guess (a short read right after the last one doubled to 64 KiB) would be copied out
 * past the request's end on the piece that ends it (DI.c copies min(length, the request's whole length)).
 * Offline, and online outside Ranked, ISORead is as Nintendont has it.
 */
#ifndef SO_ISO_CACHE_H
#define SO_ISO_CACHE_H

#include "global.h"

#define SO_ISO_CACHE_MIN 0x100000u	/* the cache's own first MiB, kept */
#define SO_ISO_POOL_MIN 0x200000u	/* a pool smaller than this is none: an 8-minute game is ~1.5 MB */
#define SO_ISO_AHEAD_MAX 0x8000u	/* ISORead's guess: reads shorter than this, doubled up to 64 KiB */
#define SO_ISO_AHEAD_TO 0x10000u

/* The pool in a cache of [start, end): 0 with its base and size (4 KiB aligned), or -1 (too small). */
static inline int so_iso_pool_bounds(u32 start, u32 end, u32 *base, u32 *size)
{
	u32 b = (start + SO_ISO_CACHE_MIN + 0xFFFu) & ~0xFFFu, s;
	if (end <= b)
		return -1;
	s = (end - b) & ~0xFFFu;
	if (s < SO_ISO_POOL_MIN)
		return -1;
	*base = b;
	*size = s;
	return 0;
}

/* The bytes to read into a cache of `limit` bytes for a request of `len` (sequential: it starts where
 * the last read ended). *cut: the last piece was cut short (in), this one is (out). */
static inline u32 so_iso_read_len(u32 len, int sequential, u8 *cut, u32 limit)
{
	if (sequential && !*cut && len && len < SO_ISO_AHEAD_MAX) {
		u32 ori = len;
		while ((len += ori) < SO_ISO_AHEAD_TO)
			;
	}
	*cut = len > limit;
	return *cut ? limit : len;
}

#endif
