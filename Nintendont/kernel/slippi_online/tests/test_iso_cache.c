/* Host tests for Ranked's replay pool lent out of the disc cache (so_iso_cache.h, ISO.c ISOCacheLend):
 * the pool's bounds next to a memory card or none, and the disc's reads while the cache is the smaller.
 * ISO.c itself does not build on a PC (FatFS, IOS); its ISORead and DI.c's read loop are modelled here
 * line for line (model_read, model_di), over a disc image and a cache region in memory, and every byte
 * of the cache's and of the destination's surroundings is checked untouched. */
#include <stdlib.h>
#include "so_iso_cache.h"
#include "test.h"

/* ---- the bounds -------------------------------------------------------------------------------- */

static void test_iso_pool_bounds(void)
{
	u32 b = 0, n = 0;
	/* no memory card: the cache 0x11000000-0x11570000, its first MiB kept: the approved pool */
	CHECK_INT(so_iso_pool_bounds(0x11000000, 0x11570000, &b, &n), 0);
	CHECK_INT(b, 0x11100000);
	CHECK_INT(n, 4653056);
	/* a memory card before the cache: 512 KiB, 2 MiB (the loader's default size, 251 blocks) */
	CHECK_INT(so_iso_pool_bounds(0x11080000, 0x11570000, &b, &n), 0);
	CHECK(b == 0x11180000 && n == 0x3F0000);
	CHECK_INT(so_iso_pool_bounds(0x11200000, 0x11570000, &b, &n), 0);
	CHECK(b == 0x11300000 && n == 0x270000);
	/* a 4 MiB card: 1.4 MiB of cache, under a MiB once kept: no pool */
	b = n = 7;
	CHECK_INT(so_iso_pool_bounds(0x11400000, 0x11570000, &b, &n), -1);
	CHECK(b == 7 && n == 7);
	/* exactly the minimum, a byte under it; a start not aligned (rounded up to 4 KiB) */
	CHECK_INT(so_iso_pool_bounds(0x11000000, 0x11100000 + SO_ISO_POOL_MIN, &b, &n), 0);
	CHECK_INT(n, SO_ISO_POOL_MIN);
	CHECK_INT(so_iso_pool_bounds(0x11000000, 0x11100000 + SO_ISO_POOL_MIN - 1, &b, &n), -1);
	CHECK_INT(so_iso_pool_bounds(0x11000010, 0x11570000, &b, &n), 0);
	CHECK(b == 0x11101000 && n == 0x46F000 && (b & 0xFFF) == 0);
	CHECK_INT(so_iso_pool_bounds(0x11000000, 0x11000000, &b, &n), -1);
}

/* ---- a read's size ------------------------------------------------------------------------------ */

static void test_iso_read_len(void)
{
	u8 cut = 0;
	/* the guess as Nintendont's: a short sequential read doubled up to 64 KiB, a long or new one not */
	CHECK_INT(so_iso_read_len(0x20, 1, &cut, 0x100000), 0x10000);
	CHECK_INT(so_iso_read_len(0x3000, 1, &cut, 0x100000), 0x12000);
	CHECK_INT(so_iso_read_len(0x7FFF, 1, &cut, 0x100000), 0xFFFE + 0x7FFF);
	CHECK_INT(so_iso_read_len(0x8000, 1, &cut, 0x100000), 0x8000);
	CHECK_INT(so_iso_read_len(0x20, 0, &cut, 0x100000), 0x20);
	CHECK_INT(so_iso_read_len(0, 1, &cut, 0x100000), 0);	/* (no endless doubling of nothing) */
	CHECK(!cut);
	/* longer than the cache: its size, cut; the next piece (sequential, short) not guessed at */
	CHECK_INT(so_iso_read_len(0x100001, 0, &cut, 0x100000), 0x100000);
	CHECK(cut);
	CHECK_INT(so_iso_read_len(1, 1, &cut, 0x100000), 1);
	CHECK(!cut);
	CHECK_INT(so_iso_read_len(0x20, 1, &cut, 0x100000), 0x10000);	/* (and the one after it is again) */
	/* three cache-sized pieces and a short end */
	CHECK_INT(so_iso_read_len(0x300020, 0, &cut, 0x100000), 0x100000);
	CHECK_INT(so_iso_read_len(0x200020, 1, &cut, 0x100000), 0x100000);
	CHECK_INT(so_iso_read_len(0x100020, 1, &cut, 0x100000), 0x100000);
	CHECK_INT(so_iso_read_len(0x20, 1, &cut, 0x100000), 0x20);
	/* a guess that would pass the cache: cut to it */
	cut = 0;
	CHECK_INT(so_iso_read_len(0x7000, 1, &cut, 0x9000), 0x9000);
	CHECK(cut);
}

/* ---- ISORead and DI.c's loop, modelled ----------------------------------------------------------- */

#define DISC (12u << 20)
#define MAX 0x400
#define WHOLE 0x570000u	/* the cache with no card, the engine's scratch free */
#define GUARD 0x10000u

typedef struct {
	u32 Offset, Size;
	u8 *Data;
} Dc;

static u8 *disc, *region, *dest;
static Dc dc[MAX];
static u32 data_off, temp_count, limit, lent;
static u64 last = ~0ULL;
static u8 cut;
static u32 misses, hits;

/* ISO.c ISOReadDirect: the disc's bytes */
static void direct(u8 *to, u32 len, u32 off)
{
	memcpy(to, disc + off, off + len <= DISC ? len : off < DISC ? DISC - off : 0);
	last = (u64)off + len;
	misses++;
}

/* ISO.c ISORead (CacheInited; no prefetch) */
static const u8 *model_read(u32 *Length, u32 Offset)
{
	u32 i, pos;
	for (i = 0; i < MAX; i++) {
		if (dc[i].Size == 0)
			continue;
		if (Offset >= dc[i].Offset && Offset + *Length <= dc[i].Offset + dc[i].Size) {
			hits++;
			return dc[i].Data + (Offset - dc[i].Offset);
		}
	}
	if (lent) {
		*Length = so_iso_read_len(*Length, Offset == last, &cut, limit);
	} else if (Offset == last && *Length < 0x8000) {
		u32 ori = *Length;
		while ((*Length += ori) < 0x10000)
			;
	}
	if (temp_count >= MAX)
		temp_count = 0;
	if (data_off + *Length >= limit) {
		for (i = 0; i < MAX; i++)
			dc[i].Size = 0;
		data_off = 0;
		temp_count = 0;
	}
	pos = temp_count++;
	dc[pos].Data = region + GUARD + data_off;
	dc[pos].Offset = Offset;
	dc[pos].Size = *Length;
	direct(dc[pos].Data, *Length, Offset);
	data_off += *Length;
	return dc[pos].Data;
}

/* DI.c's read: each piece copied out before the next is asked for */
static void model_di(u8 *to, u32 di_length, u32 di_offset)
{
	u32 Offset, Length = di_length;
	for (Offset = 0; Offset < di_length; Offset += Length) {
		const u8 *src;
		Length = di_length - Offset;
		src = model_read(&Length, di_offset + Offset);
		memcpy(to + Offset, src, Length > di_length ? di_length : Length);
	}
}

/* ISO.c ISOCacheLend / ISOCacheReturn (and ISOCacheRestart) */
static void restart(void)
{
	memset(dc, 0, sizeof(dc));
	data_off = temp_count = 0;
	cut = 0;
}
static int lend(void)
{
	u32 b, n;
	if (so_iso_pool_bounds(0x11000000, 0x11000000 + WHOLE, &b, &n) < 0)
		return -1;
	lent = 1;
	limit = b - 0x11000000;
	restart();
	return 0;
}
static void give_back(void)
{
	lent = 0;
	limit = WHOLE;
	restart();
}

static int pool_written;
/* Ranked's pool written over (as the replay capture does) */
static void write_pool(void)
{
	memset(region + GUARD + limit, 0xEE, WHOLE - limit);
	pool_written = 1;
}

/* A read of len at off through DI's loop: its bytes the disc's, nothing past its end written, the cache's
 * writes within the cache (not in the pool once lent) */
static int read_ok(u32 off, u32 len)
{
	u32 i;
	int ok;
	memset(dest, 0x5A, len + GUARD);
	model_di(dest, len, off);
	ok = !memcmp(dest, disc + off, len);
	for (i = len; i < len + GUARD; i++)
		ok &= dest[i] == 0x5A;
	for (i = 0; i < GUARD; i++)
		ok &= region[i] == 0xC3 && region[GUARD + WHOLE + i] == 0xC3;
	if (lent && pool_written)
		for (i = limit; i < WHOLE; i++)
			ok &= region[GUARD + i] == 0xEE;
	return ok;
}

static void test_iso_reads(void)
{
	static const u32 lens[] = {0x20, 0x7FFF, 0x8000, 0x60000, 0xFFFFF, 0x100000, 0x100001, 0x2F0000, 0x300007, 0x480000};
	u32 i, k, off, r = 0x1234567;
	disc = (u8 *)malloc(DISC);
	region = (u8 *)malloc(WHOLE + 2 * GUARD);
	dest = (u8 *)malloc(8u << 20);
	for (i = 0; i < DISC; i++) {
		r = r * 1103515245u + 12345u;
		disc[i] = (u8)(r >> 16);
	}
	memset(region, 0xC3, WHOLE + 2 * GUARD);
	give_back();
	/* the whole cache (offline, online outside Ranked): its reads up to its size, the pool's place used */
	for (i = 0; i < sizeof(lens) / sizeof(lens[0]); i++)
		CHECK(read_ok(0x10000 + i * 0x40000, lens[i]));
	CHECK(read_ok(0, 0x500000));	/* (a read reaching the cache's top half: into the pool's place) */
	misses = hits = 0;
	CHECK(read_ok(0x100000, 0x200));	/* (cached: from the last read) */
	CHECK(hits == 1 && misses == 0);

	/* lent: every descriptor gone (some pointed into the pool), the pool written over, reads served right */
	CHECK_INT(lend(), 0);
	CHECK_INT(limit, 0x100000);
	write_pool();
	misses = hits = 0;
	CHECK(read_ok(0x100000, 0x200));	/* (a miss: never the pool's bytes) */
	CHECK(misses == 1 && hits == 0);
	for (k = 0; k < 2; k++)
		for (i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
			off = k ? (u32)last : 0x20000 + i * 0x70000;	/* (sequential: the guess's case; or not) */
			if (off + lens[i] > DISC)
				off = 0x1000;
			CHECK(read_ok(off, lens[i]));
		}
	/* a read cut into pieces ends with a short piece right after a cut one: not guessed past its end */
	CHECK(read_ok(0x200000, 0x40));
	CHECK(read_ok(0x200040, 0x100020));
	CHECK(read_ok(0x40, 0x100000 + 0x7FFF));
	/* short sequential reads after a whole one are guessed at as before (their 64 KiB within the cache) */
	misses = 0;
	CHECK(read_ok(0x300000, 0x800));
	CHECK(read_ok(0x300800, 0x800));
	CHECK(read_ok(0x301000, 0x800));
	CHECK_INT(misses, 2);	/* (the second read 64 KiB, the third from the cache) */

	/* given back: the whole cache again, descriptors begun anew */
	give_back();
	pool_written = 0;
	misses = hits = 0;
	CHECK(read_ok(0x301000, 0x800));
	CHECK(misses == 1 && hits == 0);
	CHECK(read_ok(0, 0x500000));
	free(disc);
	free(region);
	free(dest);
}

void test_iso_cache(void)
{
	RUN(test_iso_pool_bounds);
	RUN(test_iso_read_len);
	RUN(test_iso_reads);
}
