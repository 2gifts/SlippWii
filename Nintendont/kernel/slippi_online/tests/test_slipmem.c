/* Host test of the kernel's replay ring (Nintendont/kernel/SlippiMemory.c), compiled from a copy beside
 * the stand-in headers in tests/slipmem (run_tests.sh). The ring is SlipMem pointed at host memory.
 * It pins two fixes that change the replays the Wii saves today (SlippiFileWriter.c reads the ring
 * through SlippiMemoryRead):
 * - setPayloadSizes cleared only the first 256 bytes of its u16 table (commands 0x00-0x7F): a size
 *   from an earlier game's 0x35 for a command 0x80-0xFF survived into the next game;
 * - a 0x35 whose bytes straddle the ring's end was read past the ring instead of from its start.
 * And Ranked's latch of game starts (SlippiMemoryView): off until armed, then every 0x35's cursor. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "SlippiMemory.h"

#define RING 0x00280000

extern u8 *SlipMem;
extern volatile u64 SlipMemCursor;
static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("  %s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

void *memset32(void *dst, int x, size_t len) { return memset(dst, x, len); }

/* A 0x35 naming (command, size) pairs: its own payload length first. */
static u32 table(u8 *out, const u8 *cmds, const u16 *sizes, int n)
{
	int i;
	out[0] = 0x35;
	out[1] = (u8)(1 + 3 * n);
	for (i = 0; i < n; i++) {
		out[2 + 3 * i] = cmds[i];
		out[3 + 3 * i] = (u8)(sizes[i] >> 8);
		out[4 + 3 * i] = (u8)sizes[i];
	}
	return 2 + 3 * (u32)n;
}

static void command(u8 cmd, u16 size)
{
	u8 buf[64];
	memset(buf, 0xAB, sizeof(buf));
	buf[0] = cmd;
	SlippiMemoryWrite(buf, (u32)size + 1);
}

static void reset(void)
{
	memset(SlipMem, 0, RING);
	SlipMemCursor = 0;
}

/* Game A names command 0x90; game B does not: in game B a 0x90 has no size (it is no command of B's). */
static void test_table_cleared_whole(void)
{
	static const u8 ca[] = {0x36, 0x37, 0x39, 0x90}, cb[] = {0x36, 0x37, 0x39};
	static const u16 sa[] = {8, 12, 2, 5}, sb[] = {8, 12, 2};
	u8 t[64], buf[256];
	SlpGameReader rd;
	u64 pos;
	u32 n;
	printf("test_table_cleared_whole\n");
	reset();
	memset(&rd, 0, sizeof(rd));
	n = table(t, ca, sa, 4);
	SlippiMemoryWrite(t, n);
	command(0x36, 8);
	command(0x90, 5);
	command(0x39, 2);
	CHECK(SlippiMemoryRead(&rd, buf, sizeof(buf), 0) == SLP_MEM_OK);
	CHECK(rd.lastReadResult.isGameEnd);
	CHECK(rd.payloadSizes[0x90] == 5);
	pos = rd.lastReadPos;
	n = table(t, cb, sb, 3);
	SlippiMemoryWrite(t, n);
	command(0x36, 8);
	command(0x90, 5);	/* (not B's: B's reader must stop here) */
	CHECK(SlippiMemoryRead(&rd, buf, sizeof(buf), pos) == SLP_PL_MISSING);
	CHECK(rd.payloadSizes[0x90] == 0);
	CHECK(rd.payloadSizes[0x36] == 8 && rd.payloadSizes[0x35] == 10);
}

/* A 0x35 that begins 4 bytes before the ring's end: its table is read through the wrap. */
static void test_table_across_the_wrap(void)
{
	static const u8 c[] = {0x36, 0x37, 0x38, 0x39};
	static const u16 s[] = {8, 12, 20, 2};
	u8 t[64], buf[256];
	SlpGameReader rd;
	u32 n, at;
	printf("test_table_across_the_wrap\n");
	reset();
	memset(&rd, 0, sizeof(rd));
	for (at = 4; at < RING / 2; at++)	/* (behind the start, a different table, as a stale wrap would see) */
		SlipMem[at] = 0x77;
	SlipMemCursor = 3 * (u64)RING - 4;	/* (the ring's third lap: the cursor is absolute) */
	n = table(t, c, s, 4);
	SlippiMemoryWrite(t, n);
	CHECK(SlipMem[RING - 4] == 0x35 && SlipMem[n - 5] == t[n - 1]);
	command(0x36, 8);
	command(0x38, 20);
	command(0x39, 2);
	CHECK(SlippiMemoryRead(&rd, buf, sizeof(buf), 3 * (u64)RING - 4) == SLP_MEM_OK);
	CHECK(rd.lastReadResult.isNewGame && rd.lastReadResult.isGameEnd);
	CHECK(rd.payloadSizes[0x35] == 13 && rd.payloadSizes[0x36] == 8 && rd.payloadSizes[0x37] == 12);
	CHECK(rd.payloadSizes[0x38] == 20 && rd.payloadSizes[0x39] == 2 && rd.payloadSizes[0x77] == 0);
	CHECK(rd.lastReadResult.bytesRead == n + 9 + 21 + 3);
	CHECK(!memcmp(buf, t, n) && buf[n] == 0x36);
}

/* Ranked's latch: nothing until armed; then the cursor before each write that begins with a 0x35, and
 * the view reads the ring and its cursor as SlippiMemoryWrite left them. */
static void test_start_latch(void)
{
	static const u8 c[] = {0x36, 0x39};
	static const u16 s[] = {8, 2};
	static SoRrStarts st;
	SoRing ring;
	u8 t[16];
	u32 n = table(t, c, s, 2);
	u64 at;
	printf("test_start_latch\n");
	reset();
	SlippiMemoryWrite(t, n);	/* (not armed: nothing latched, nothing else different) */
	command(0x39, 2);
	CHECK(st.count == 0);
	SlippiMemoryView(&ring, &st, 0x10000);
	CHECK(ring.base == SlipMem && ring.size == RING && ring.guard == 0x10000 && ring.starts == &st);
	at = SlipMemCursor;
	SlippiMemoryWrite(t, n);
	command(0x36, 8);
	command(0x39, 2);
	SlipMemCursor = 5 * (u64)RING + 7;	/* (a later lap: the latch keeps the absolute position) */
	SlippiMemoryWrite(t, n);
	CHECK(st.count == 2);
	CHECK(st.lo[0] == (u32)at && st.hi[0] == 0);
	CHECK(st.lo[1] == (u32)(5 * (u64)RING + 7) && st.hi[1] == (u32)((5 * (u64)RING + 7) >> 32));
	CHECK(ring.cursor(ring.ctx) == 5 * (u64)RING + 7 + n);
	SlippiMemoryView(&ring, NULL, 0x10000);	/* (disarmed) */
	SlippiMemoryWrite(t, n);
	CHECK(st.count == 2);
}

/* Ranked's look at each game's start (SlippiMemoryOnStart): none until set; then the whole write
 * that begins with a 0x35, once, and nothing for any other write. */
static const u8 *hook_buf;
static u32 hook_len, hook_calls;
static void hook(const u8 *buf, u32 len)
{
	hook_buf = buf;
	hook_len = len;
	hook_calls++;
}

static void test_start_hook(void)
{
	static const u8 c[] = {0x36, 0x39};
	static const u16 s[] = {8, 2};
	u8 t[16];
	u32 n = table(t, c, s, 2);
	printf("test_start_hook\n");
	reset();
	SlippiMemoryWrite(t, n);	/* (not set) */
	CHECK(hook_calls == 0);
	SlippiMemoryOnStart(hook);
	command(0x36, 8);
	command(0x39, 2);
	CHECK(hook_calls == 0);
	SlippiMemoryWrite(t, n);
	CHECK(hook_calls == 1 && hook_buf == t && hook_len == n);
	SlippiMemoryOnStart(NULL);
	SlippiMemoryWrite(t, n);
	CHECK(hook_calls == 1);
}

int main(void)
{
	SlipMem = (u8 *)malloc(RING);
	test_table_cleared_whole();
	test_table_across_the_wrap();
	test_start_latch();
	test_start_hook();
	printf("%d checks, %d failures\n", checks, failures);
	return failures != 0;
}
