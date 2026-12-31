/* The rollback engine's own code (../rollback.c) on a PC, against a simulated
 * Wii: MEM1, SlippWii's MEM2 scratch and the locked cache at their Wii
 * addresses, the DMA engine as copies, and the MMU's changed bits set by every
 * write the "game" makes. A game of random writes, captures and loads at
 * random depths, as Slippi asks for them; after every load, each byte of MEM1
 * is checked: the saved ones are the loaded frame's, the rest (the parts left
 * out, the blocks preserved, memory outside the regions) as they were.
 *
 * Then the parts on their own (test_*): the last, test_give_back, a game's heap that runs out.
 *
 *   python tools/rollback/test/run.py [frames] [seed]
 *
 * In the environment: RB_SKIPCAP=0..2 the kernel's rollback_skipcap,
 * RB_ARENA_HI=0x80BE7000 more file pages than there is room for, RB_HEAP=1 test_give_back alone.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RB_HOST 1
/* (what the engine leaves the game's heap: a test's own, to have it run out) */
#define MEM1_RESERVE_REAL 0x80000u
static unsigned int test_reserve = MEM1_RESERVE_REAL;
#define MEM1_RESERVE test_reserve
#include "../rollback.c"
#include "data.inc"	/* DATA_LIST: glue.s's regions and excludes (run.py) */

#define MEM1 0x80000000u
#define MEM1_SIZE 0x01800000u
#define ENGINE_AT 0x80190000u	/* below 2 MB: not written by the game */
#define DATA_AT 0x80191000u
#define WRAPPER_AT 0x80192000u
#define HEAP_LO 0x80BE7600u	/* a Wii game's main heap */
#define HEAP_HI 0x811DE400u
/* Melee's arena (its file heaps around the HSD heap), here a part of it: its pages outside the
 * regions are saved from their first write (file_page_save), or, past the room for them, not at all */
#define ARENA_LO 0x8071B000u
#define ARENA_HI 0x807A0000u

/* ---- the hardware ---------------------------------------------------------- */

static u64 tb;
static u32 bats[8] = { 0x800001FF, 0x00000002, 0xC0001FFF, 0x0000002A, 0x810000FF, 0x01000002, 0, 0 };
static u32 sdr1, sr8, last_cmd;

u64 timebase(void) { return tb += 61; }
u32 irq_off(void) { return 0x8000; }
void irq_restore(u32 msr) { (void)msr; }
void flush_code(u32 a, u32 n) { (void)a; (void)n; }
void store_lines(u32 a, u32 n) { (void)a; (void)n; }
void kill_lines(u32 a, u32 n) { (void)a; (void)n; }
void flush_lines(u32 a, u32 n) { (void)a; (void)n; }
void zero_lines(u32 a, u32 n) { memset((void *)(uintptr_t)a, 0, n * 32); }
u32 rd_bat(int i) { return bats[i]; }
/* as the Homebrew Channel leaves them: SBE on, MEM2 cached at 0x90000000 and
 * uncached at 0xD0000000 by the extra DBATs */
static const u32 xbats[8] = { 0x90001FFF, 0x10000002, 0xD0001FFF, 0x1000002A, 0, 0, 0, 0 };
static u32 hid4 = 0x83900000;
u32 rd_hid4(void) { return hid4; }
void set_hid4(u32 v) { hid4 = v; }
u32 rd_xbat(int i) { return xbats[i]; }
void set_dbat0(u32 u, u32 l) { bats[0] = u; bats[1] = l; }
void set_dbat2(u32 u, u32 l) { bats[4] = u; bats[5] = l; }
void set_dbat3(u32 u, u32 l) { bats[6] = u; bats[7] = l; }
u32 host_hot;	/* (where the engine's tables are: rollback.c, HOT; 0, nowhere, until they are first mapped) */
void set_dbat6(u32 u, u32 l) { (void)u; host_hot = M2(l & 0xFFFE0000u); }
u32 rd_sdr1(void) { return sdr1; }
void wr_sdr1(u32 v) { sdr1 = v; }
u32 rd_sr(u32 ea) { (void)ea; return sr8; }
void wr_sr(u32 ea, u32 v) { (void)ea; sr8 = v; }
void tlb_flush(void) {}
void tlb_kill(const u16 *pages, u32 n) { (void)pages; (void)n; }
void set_dec(u32 t) { (void)t; }
u32 pad_shim_at(void) { return 0; }
u32 early_shim_at(void) { return 0; }
u32 load_shim_at(void) { return 0; }
void lc_on(void) {}
void lc_off(void) {}
/* The locked cache's queue: two operations a page, one done at each look. (Each is made when it is queued.) */
static u32 lc_ops;
u32 lc_queue(void) { return lc_ops ? lc_ops-- : 0; }
int host_dvd_status(void) { return 0; }

static void *phys(u32 p)
{
	if (p < MEM1_SIZE || (p >= 0x10000000u && p < 0x14000000u))
		return (void *)(uintptr_t)(p | 0x80000000u);
	fprintf(stderr, "DMA to physical %08x\n", p);
	exit(2);
}

void lc_load(u32 lc, u32 p, u32 blocks) { lc_ops++; memcpy((void *)(uintptr_t)lc, phys(p), blocks * 32); }
void lc_store(u32 lc, u32 p, u32 blocks) { lc_ops++; memcpy(phys(p), (void *)(uintptr_t)lc, blocks * 32); }

/* the report's lines (0xDA kind 4: two fields, put together), the last ones */
#define SAID_MOST 64
static char said[SAID_MOST][128];
static int said_n;

/* the kernel: 0xD9 says yes (or no to a game: one of several, or rollback off; the scratch, asked for once a boot
 * with a 3, is the engine's all the same) */
static int kernel_no, last_state;
void host_exi(void *buf, int len, int mode)
{
	u8 *b = buf;
	(void)len;
	if (mode == 1 && b[0] == 0xDA && b[1] == 4)
		snprintf(said[said_n++ % SAID_MOST], sizeof(said[0]), "%.47s | %.63s", (char *)b + 0x10, (char *)b + 0x40);
	if (mode == 1)
		last_cmd = b[0], last_state = b[2];
	else
		b[0] = last_cmd == CMD_ROLLBACK && (!kernel_no || last_state == 3);
}

static void map(u32 at, u32 size)
{
	if (VirtualAlloc((void *)(uintptr_t)at, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) != (void *)(uintptr_t)at) {
		fprintf(stderr, "cannot map %08x\n", at);
		exit(2);
	}
}

/* ---- the game ----------------------------------------------------------------- */

static u32 rng = 1;
static u32 rnd(u32 n) { rng = rng * 1664525u + 1013904223u; return (rng >> 8) % n; }

static u8 *saved;	/* per byte of MEM1: in the savestate (the regions less the excludes) */
static u8 *keep_map;	/* per byte: preserved by this load */
static u8 *snap[CAPS];	/* MEM1 at each capture Slippi asks for, oldest first (skip_capture's too) */
static s32 snap_frame[CAPS];
static u8 snap_skipped[CAPS];	/* left out by skip_capture */
static u8 snap_final[CAPS];	/* a pass's X+1 whose input was final (sk_final): Slippi does not ask for it */
static u32 snap_rng[CAPS];	/* the game's random state before that frame's writes: the frame again (sk_fall_back) */
static int snaps;

static Engine *game_engine;
static u32 dsi_faults;

/* The MMU at a write to a: a read-only page faults first (file pages: rb_dsi), then its page
 * is marked */
static void mmu_write(u32 a)
{
	u32 p = (a - MEM1) >> 12;
	volatile u32 *w1 = (volatile u32 *)(uintptr_t)M2(sdr1 + t16(T_PTE_OF)[p] * 8 + 4);
	if (p < FIRST)
		return;
	if ((*w1 & 3) == 3 || (*w1 & 3) == 0) {	/* read only, or no access (Ks 1) */
		rb_dsi(game_engine, a);
		dsi_faults++;
		if ((*w1 & 3) != 2) {
			printf("a write to %08x: its page still read-only after rb_dsi\n", a);
			exit(1);
		}
	}
	*w1 |= 0x80;
}

/* ---- the OS's alarms --------------------------------------------------------- */

/* The disc's and serial interface's alarms (in the parts left out: not
 * rewound) and two of the game's (rewound): OSAlarm is handler, tag, fire
 * (s64), prev, next, period (s64), start. The OS keeps them queued by fire. */
static const u32 io_alarms[] = { 0x804A74C8, 0x804A74F0, 0x804A7518, 0x804A7610, 0x804A7E38, 0x804A7E60 };
static const u32 game_alarms[] = { 0x80432A00, 0x80432A40 };
#define N_ALARMS 8
static s64 now_time;

static u32 alarm_at(int i) { return i < 6 ? io_alarms[i] : game_alarms[i - 6]; }
static int is_alarm(u32 a)
{
	int i;
	for (i = 0; i < N_ALARMS; i++)
		if (a >= alarm_at(i) && a < alarm_at(i) + 0x28)
			return 1;
	return 0;
}

static void os_w32(u32 a, u32 v)	/* the OS's write */
{
	mmu_write(a);
	*(u32 *)(uintptr_t)a = v;
}

static void os_insert(u32 a, s64 fire)
{
	u32 prev = 0, next = rd32(ALARM_QUEUE);
	os_w32(a + 8, (u32)((u64)fire >> 32));
	os_w32(a + 12, (u32)fire);
	while (next && alarm_fire(next) <= fire) {
		prev = next;
		next = rd32(next + 0x14);
	}
	os_w32(a + 0x10, prev);
	os_w32(a + 0x14, next);
	if (prev)
		os_w32(prev + 0x14, a);
	else
		os_w32(ALARM_QUEUE, a);
	if (next)
		os_w32(next + 0x10, a);
	else
		os_w32(ALARM_QUEUE + 4, a);
}

static void os_remove(u32 a)
{
	u32 prev = rd32(a + 0x10), next = rd32(a + 0x14);
	if (prev)
		os_w32(prev + 0x14, next);
	else
		os_w32(ALARM_QUEUE, next);
	if (next)
		os_w32(next + 0x10, prev);
	else
		os_w32(ALARM_QUEUE + 4, prev);
}

/* a frame's alarm work: some set, some cancelled, the due ones fired (the
 * first game alarm is periodic, as the controller sampling alarm) */
static void os_alarms(void)
{
	int i;
	now_time += 1000;
	for (i = 0; i < N_ALARMS; i++) {
		u32 a = alarm_at(i);
		if (!rd32(a) && rnd(3) == 0) {
			os_w32(a, 0x80001000 + i);
			os_w32(a + 0x18, i == 6 ? 0 : 0);
			os_insert(a, now_time + 100 + rnd(5000));
		} else if (rd32(a) && i != 6 && rnd(6) == 0) {
			os_remove(a);
			os_w32(a, 0);
		}
	}
	while (rd32(ALARM_QUEUE) && alarm_fire(rd32(ALARM_QUEUE)) <= now_time) {
		u32 a = rd32(ALARM_QUEUE);
		os_remove(a);
		if (a == game_alarms[0])
			os_insert(a, alarm_fire(a) + 1000);
		else
			os_w32(a, 0);
	}
}

/* After a load: the queue is sorted and linked both ways, and holds the I/O
 * alarms armed before the load and the game alarms armed at the frame loaded,
 * these as they were then. */
static int check_alarms(const u8 *before, const u8 *expect)
{
	u32 a = rd32(ALARM_QUEUE), prev = 0, count = 0, want = 0;
	int i;
	for (i = 0; i < N_ALARMS; i++) {
		u32 at = alarm_at(i);
		const u8 *src = i < 6 ? before : expect;
		u32 handler = *(const u32 *)(src + at - MEM1);
		if (handler)
			want++;
		if (i >= 6 && (rd32(at) != handler || rd32(at + 8) != *(const u32 *)(expect + at + 8 - MEM1) ||
			       rd32(at + 12) != *(const u32 *)(expect + at + 12 - MEM1))) {
			printf("ALARM %08x not the frame's\n", at);
			return 0;
		}
	}
	while (a) {
		if (!is_alarm(a) || rd32(a + 0x10) != prev || !rd32(a) || (prev && alarm_fire(prev) > alarm_fire(a)) || ++count > 16) {
			printf("ALARM QUEUE broken at %08x\n", a);
			return 0;
		}
		prev = a;
		a = rd32(a + 0x14);
	}
	if (rd32(ALARM_QUEUE + 4) != prev || count != want) {
		printf("ALARM QUEUE: %u queued, %u armed\n", count, want);
		return 0;
	}
	return 1;
}

static u32 test_heap_cell;

/* the bytes the test must not write: the engine, the scene, the heap's
 * bounds, the queues the engine walks (left empty) */
static int reserved(u32 a)
{
	return (a >= ENGINE_AT && a < WRAPPER_AT + 0x100) || (a >= 0x80479D30 && a < 0x80479D34) ||
		(a >= 0x804D76B8 && a < 0x804D76C0) || (a >= 0x804D7360 && a < 0x804D7368) ||
		(a >= 0x804D6018 && a < 0x804D601C) || (a >= 0x804C6320 && a < 0x804C6330) ||
		(a >= 0x804D77F0 && a < 0x804D7810) || (a >= ALARM_QUEUE && a < ALARM_QUEUE + 8) ||
		(a >= OS_ARENA_HI && a < OS_ARENA_HI + 4) || (a >= OS_CURRENT_HEAP && a < OS_CURRENT_HEAP + 4) ||
		(a >= SDA_BASE + OFST_R13_ODB_ADDR && a < SDA_BASE + OFST_R13_ODB_ADDR + 4) ||
		(a >= EXI_BRANCH && a < EXI_BRANCH + 4) ||
		(test_heap_cell && ((a >= test_heap_cell && a < test_heap_cell + 16) || (a >= 0x8065CC18 && a < 0x8065CC24))) ||
		(game_engine && game_engine->mem1_phys && a >= (MEM1 | game_engine->mem1_phys) && a < m1s()->end) ||
		is_alarm(a);
}

/* The game's heap code (the test's, or DLInsert called by the engine) writes a word: never over the engine's tables
 * or the page table while they are in use */
static int table_writes;
static void over_tables(u32 a)
{
	if (game_engine->mmu && (a - M2(game_engine->htab) < 0x10000 || a - host_hot - HOT_FROM < HOT_END - HOT_FROM))
		table_writes++;
}

void host_w32(u32 a, u32 v)
{
	over_tables(a);
	if (game_engine->mmu)
		mmu_write(a);
	*(u32 *)(uintptr_t)a = v;
}

static void game_write(u32 a, u32 len)
{
	u32 i;
	for (i = 0; i < len; i++, a++) {
		if (a >= MEM1 + MEM1_SIZE || reserved(a))
			continue;
		mmu_write(a);
		*(u8 *)(uintptr_t)a = (u8)rnd(256);
	}
}

/* one frame's writes: mostly the regions, some anywhere */
static void play_frame(const u32 *list)
{
	int w, n = 50 + rnd(400);
	for (w = 0; w < n; w++) {
		u32 a, len = rnd(4) == 0 ? 32 + rnd(256) : 1 + rnd(8);
		if (rnd(10) < 8) {
			u32 r = rnd(4), lo = list[2 * r], hi = list[2 * r + 1];
			a = lo + rnd(hi - lo);
		} else {
			a = MEM1 + rnd(MEM1_SIZE);
		}
		game_write(a, len);
	}
}

/* Slippi's SSRB: [cmd][frame][ODB addr, size][RXB addr, size][SSCB addr, size][0] */
static void ssrb(u8 *b, u8 cmd, s32 frame)
{
	static const u32 blocks[6] = { HEAP_LO + 0x1000, ODB_SIZE, HEAP_LO + 0x2000, RXB_SIZE, HEAP_LO + 0x3004, 0x3A9 };
	int i;
	memset(b, 0, 33);
	b[0] = cmd;
	for (i = 0; i < 4; i++)
		b[1 + i] = (u8)((u32)frame >> (24 - 8 * i));
	for (i = 0; i < 6; i++) {
		b[5 + i * 4] = (u8)(blocks[i] >> 24);
		b[6 + i * 4] = (u8)(blocks[i] >> 16);
		b[7 + i * 4] = (u8)(blocks[i] >> 8);
		b[8 + i * 4] = (u8)blocks[i];
	}
}

/* Slippi's ODB and RXB (the first two blocks a load keeps), as the engine reads them (native order here) */
#define ODB_AT (HEAP_LO + 0x1000)
#define RXB_AT (HEAP_LO + 0x2000)
static void odb8(u32 off, u8 v) { *(u8 *)(uintptr_t)(ODB_AT + off) = v; }
static void odb32(u32 off, s32 v) { memcpy((void *)(uintptr_t)(ODB_AT + off), &v, 4); }
static s32 odb_rd(u32 off) { s32 v; memcpy(&v, (void *)(uintptr_t)(ODB_AT + off), 4); return v; }

/* Before a capture of `frame` in a rollback that ends at `end` (0: none active) */
static void slippi_capture(s32 frame, s32 end)
{
	odb32(ODB_RXB_ADDR, (s32)RXB_AT);
	odb8(ODB_ROLLBACK_IS_ACTIVE, end && frame <= end);
	odb8(ODB_ROLLBACK_SHOULD_LOAD_STATE, 0);
	odb32(ODB_ROLLBACK_END_FRAME, end);
}

/* Before Slippi's load of `frame`, in a rollback to end at `end`, the opponent's newest input `head`
 * and the finalized frame sent with the 0xB0 that set it off */
/* The first frame that ran with a predicted input, as Slippi keeps it (0: none): the next load's */
static void slippi_predicting(s32 frame)
{
	odb8(ODB_SAVESTATE_IS_PREDICTING, frame != 0);
	if (frame)
		odb32(ODB_SAVESTATE_FRAME, frame);
}
static void slippi_load(s32 frame, s32 end, s32 head, s32 finalized)
{
	int i;
	odb32(ODB_RXB_ADDR, (s32)RXB_AT);
	odb8(ODB_ROLLBACK_IS_ACTIVE, 1);
	odb8(ODB_ROLLBACK_SHOULD_LOAD_STATE, 1);
	odb32(ODB_ROLLBACK_END_FRAME, end);
	odb32(ODB_SAVESTATE_FRAME, frame);
	odb32(ODB_STABLE_SAVESTATE_FRAME, frame);
	odb32(ODB_STABLE_FINALIZED_FRAME, finalized);
	*(u8 *)(uintptr_t)(RXB_AT + RXB_OPNT_COUNT) = 1;
	for (i = 0; i < 4; i++)	/* (big-endian, as the kernel puts it: rd32_bytes) */
		*(u8 *)(uintptr_t)(RXB_AT + RXB_OPNT_FRAME_NUMS + i) = (u8)((u32)head >> (24 - 8 * i));
}

/* MEM1's saved bytes (not those a load keeps, nor the test's reserved ones) against a copy: how many differ */
static u32 saved_diff(const u8 *expect, const u8 *blocks, u32 *first)
{
	u32 i, bad = 0, k;
	memset(keep_map, 0, MEM1_SIZE);
	for (k = 0; k < 3; k++)
		memset(keep_map + be32(blocks + k * 8) - MEM1, 1, be32(blocks + k * 8 + 4));
	for (i = 0; i < MEM1_SIZE; i++) {
		u8 cls = t8(T_CLASS)[i >> 12];
		if (!(saved[i] || cls == 3 || cls == 4) || keep_map[i] || reserved(MEM1 + i))
			continue;
		if (*(u8 *)(uintptr_t)(MEM1 + i) != expect[i] && !bad++)
			*first = MEM1 + i;
	}
	return bad;
}

static int check_load(s32 frame, const u8 *before, const u8 *expect, const u8 *blocks)
{
	u32 i, bad = 0, first = 0, k;
	memset(keep_map, 0, MEM1_SIZE);
	for (k = 0; k < 3; k++) {
		u32 at = be32(blocks + k * 8) - MEM1, size = be32(blocks + k * 8 + 4);
		memset(keep_map + at, 1, size);
	}
	for (i = 0; i < MEM1_SIZE; i++) {
		u8 now = *(u8 *)(uintptr_t)(MEM1 + i), cls = t8(T_CLASS)[i >> 12];
		/* (a file page: rewound once saved, class 4; not written yet, 3, the same either way; refused, 0) */
		u8 want = (saved[i] || cls == 3 || cls == 4) && !keep_map[i] ? expect[i] : before[i];
		if (reserved(MEM1 + i))
			continue;
		if (now != want && !bad++)
			first = i;
	}
	if (bad) {
		u32 a = MEM1 + first;
		printf("LOAD of frame %d: %u bytes wrong, the first at %08x (now %02x, frame's %02x, before %02x, saved %u, kept %u)\n",
			(int)frame, bad, a, *(u8 *)(uintptr_t)a, expect[first], before[first], saved[first], keep_map[first]);
		return 0;
	}
	return 1;
}

/* ---- frames a refresh sooner: direct_track's decisions, with no console -------- */

static int direct_fails, direct_checks;
#define CHECK(cond) do { direct_checks++; if (!(cond)) { printf("direct: FAILED line %d: %s\n", __LINE__, #cond); direct_fails++; } } while (0)
#define FLAG (*(volatile s32 *)(uintptr_t)VB_FLAG)
#define WORD (*SCRATCH_WORD(T_DIRECT))

/* A game's start, the kernel's word as given (1 under its ping limit, 3 over it; 0x200 the first game
 * against this opponent) */
static void direct_game(Engine *e, u32 word)
{
	direct_end(e);	/* (the game before it: rb_frame, at its end) */
	memset(e, 0, sizeof(*e));
	e->poll_cb = 1;
	WORD = word;
	FLAG = 0;
	direct_begin(e);
}

#define RC (*(volatile u32 *)(uintptr_t)RETRACE_COUNT)

/* A frame drawn at this tick: level or a refresh behind, its pass's work in ms (over 12: a rollback of
 * two frames, 3 loops). `put_off`: its read came during the rollback before it, which ended past the next
 * retrace, and its renewal with it */
static void direct_frame_read(Engine *e, u32 tick, int behind, u32 work_ms, int put_off)
{
	u32 built = RC + 1;
	e->pass_n[work_ms > 12 ? 2 : 0]++;	/* (count_frame's, at the pass's end) */
	e->game_frames = tick;
	RC = built - (behind ? 2 : 1);	/* its read's line */
	if (put_off) {
		poll_put_off(e);
		RC += 1;
	}
	poll_count(e);
	e->pass_poll_rc = e->poll_rc;	/* (count_frame's) */
	RC = built;
	e->pass_start = (u32)tb - work_ms * 1000 * 61;
	direct_track(e);
}

static void direct_frame(Engine *e, u32 tick, int behind, u32 work_ms)
{
	direct_frame_read(e, tick, behind, work_ms, 0);
}

static void direct_frames(Engine *e, u32 from, u32 to, int behind, u32 work_ms)
{
	u32 t;
	for (t = from; t <= to; t++)
		direct_frame(e, t, behind, work_ms);
}

/* The visual buffer fix's check takes the skip (the game's own code), and the next frame starts */
static void direct_take(Engine *e)
{
	FLAG = 0;
	count_frame(e);
}

static int test_direct(void)
{
	static Engine engine;
	Engine *e = &engine;
	/* (the flag is game memory the main game's captures hold: written here by the PC, not through game_write,
	 * no page is marked, and a later load would bring back the captured value, not this test's. Put back as found.) */
	const s32 flag0 = FLAG;
	const u32 word0 = WORD;

	/* under the ping limit, a first game: the skip in the countdown, after DIRECT_START frames behind */
	direct_game(e, 1 | 0x200);
	direct_frames(e, 41, 48, 1, 6);
	CHECK(!e->direct_skip && FLAG == 0);
	direct_frame(e, 49, 1, 6);
	CHECK(e->direct_skip == 1 && FLAG == -1 && (e->direct_is & 1) && e->direct_skips == 1);
	/* a rollback loads a state from before the asking: the flag is back, and the skip is not "taken" */
	FLAG = 0;
	direct_after_load(e);
	CHECK(FLAG == -1);
	count_frame(e);
	CHECK(e->direct_skip == 1);
	/* the rollback's own frame is drawn (its loops go round the check): still asked */
	FLAG = 0;
	direct_frame(e, 51, 1, 15);
	CHECK(e->direct_skip == 1 && FLAG == -1 && e->direct_skips == 1);
	/* taken; level to tick 500 (past DIRECT_CALM) */
	direct_take(e);
	CHECK(e->direct_skip == 0 && FLAG == 0);
	direct_frames(e, 52, 500, 0, 6);
	CHECK((e->direct_is & 1) && !e->direct_skip && FLAG == 0 && e->direct_overruns == 0 && e->direct_skips == 1);
	/* a state from the asking's time, loaded after the skip was taken: not taken twice */
	FLAG = -1;
	direct_after_load(e);
	CHECK(FLAG == 0);
	/* a frame late in play: level again at once (a skip), at the same step: the timing kept */
	direct_frame(e, 501, 1, 21);
	CHECK(e->direct_overruns == 1 && (e->direct_is & DIRECT_RELEVEL) && !(e->direct_is & 8) && e->direct_step == 0x00 &&
	      e->deep_game == 1);
	direct_frame(e, 502, 1, 6);
	CHECK(e->direct_skip == 1 && FLAG == -1 && e->direct_skips == 2 && !(e->direct_is & DIRECT_RELEVEL));
	direct_take(e);
	direct_frames(e, 503, 700, 0, 6);
	CHECK(!e->direct_skip && e->direct_skips == 2 && (e->direct_step & 3) == 0);
	/* a second within DIRECT_STEP_WINDOW: step 1 (the answer before), behind while the read moves, then level */
	direct_frame(e, 701, 1, 21);
	CHECK(e->direct_step == 0x01 && e->direct_overruns == 2);
	direct_frames(e, 702, 725, 1, 6);
	CHECK(!e->direct_skip && e->direct_skips == 2);
	direct_frames(e, 726, 740, 1, 6);
	CHECK(e->direct_skip == 1 && e->direct_skips == 3);
	direct_take(e);
	direct_frames(e, 741, 750, 0, 6);
	/* passes are measured against step 1's room now: 21 ms is not too long */
	direct_frame(e, 751, 0, 21);
	CHECK(e->deep_game == 2);
	/* a frame late again soon: a refresh behind to the game's end, no skip again */
	direct_frame(e, 800, 1, 30);
	CHECK(e->direct_step == 0x02 && (e->direct_is & 8) && e->deep_game == 3);
	direct_frames(e, 801, 2400, 1, 6);
	CHECK(!e->direct_skip && FLAG == 0 && e->direct_skips == 3);

	/* several opponents: at step 1 a frame late again is never the game's end level, but the skip waits until
	 * DIRECT_MULTI_EVERY frames after the last one */
	direct_game(e, 1 | DIRECT_MULTI);
	direct_frames(e, 41, 49, 1, 6);
	direct_take(e);
	direct_frames(e, 50, 500, 0, 6);
	direct_frames(e, 501, 502, 1, 21);
	direct_take(e);
	direct_frames(e, 503, 600, 0, 6);
	direct_frame(e, 601, 1, 21);
	CHECK(e->direct_step == 0x01);
	direct_frames(e, 602, 640, 1, 6);
	CHECK(e->direct_skip == 1 && e->direct_skips == 3);
	direct_take(e);
	direct_frames(e, 641, 700, 0, 6);
	direct_frame(e, 701, 1, 30);
	CHECK(e->direct_step == 0x01 && !(e->direct_is & 8) && (e->direct_is & DIRECT_RELEVEL));
	direct_frames(e, 702, 900, 1, 6);
	CHECK(!e->direct_skip && e->direct_skips == 3);
	direct_frames(e, 901, 960, 1, 6);
	CHECK(e->direct_skip == 1 && e->direct_skips == 4);
	direct_take(e);
	direct_frames(e, 961, 1400, 0, 6);
	direct_frames(e, 1401, 1402, 1, 30);	/* (long after the last: at once) */
	CHECK(e->direct_skip == 1 && e->direct_skips == 5 && e->direct_step == 0x01);

	/* the next game against the same opponent: step 0 again, nothing carried from the game before */
	direct_game(e, 1);
	CHECK(e->direct_step == 0x00 && e->deep_game == 0);
	direct_frames(e, 41, 49, 1, 6);
	CHECK(e->direct_skip == 1);
	direct_take(e);
	direct_frames(e, 50, 2400, 0, 6);
	/* the kernel's bit 10 (a ping over step 0's limit): step 1 at best, the skip in the countdown all the same */
	direct_game(e, 1 | DIRECT_ANSWER_EARLY);
	CHECK(e->direct_step == 0x11);
	direct_frames(e, 41, 49, 1, 6);
	CHECK(e->direct_skip == 1 && (e->direct_step & 3) == 1);
	direct_take(e);
	direct_frames(e, 50, 2400, 0, 6);

	/* passes over DIRECT_FIT_US are counted (the report's), level or behind; shorter ones are not */
	direct_game(e, 1);
	direct_frames(e, 41, 49, 1, 6);
	direct_take(e);
	direct_frames(e, 50, 60, 0, 18);
	CHECK(e->deep_game == 0);
	direct_frame(e, 61, 0, 20);
	CHECK(e->deep_game == 1);
	direct_frames(e, 62, 2400, 0, 6);
	/* (and a new game's first ticks, before the engine runs it (poll_early_on), are not the last game's) */
	direct_game(e, 1);
	e->poll_cb = 0;
	direct_frames(e, 1, 39, 1, 25);
	CHECK(e->deep_game == 0);
	e->poll_cb = 1;

	/* frames late in the first seconds of play (before DIRECT_CALM): level again each time, never a step */
	direct_frames(e, 41, 49, 1, 6);
	CHECK(e->direct_skip == 1);
	direct_take(e);
	direct_frames(e, 50, 99, 0, 6);
	direct_frames(e, 100, 101, 0, 20);
	direct_frame(e, 102, 1, 6);
	CHECK(e->direct_overruns == 1 && !(e->direct_is & 8) && e->direct_step == 0x00 && (e->direct_is & DIRECT_RELEVEL));
	direct_frame(e, 103, 1, 6);
	CHECK(e->direct_skip == 1 && e->direct_skips == 2);
	direct_take(e);
	direct_frames(e, 104, 199, 0, 6);
	direct_frame(e, 200, 1, 6);
	CHECK(e->direct_overruns == 2 && e->direct_step == 0x00);
	direct_frame(e, 201, 1, 6);
	CHECK(e->direct_skip == 1 && e->direct_skips == 3);
	direct_take(e);
	/* ... and the first late frame after them is a first one: level again, no step */
	direct_frames(e, 202, 430, 0, 6);
	direct_frame(e, 431, 1, 6);
	CHECK(e->direct_overruns == 3 && e->direct_step == 0x00 && (e->direct_is & DIRECT_RELEVEL));
	direct_frame(e, 432, 1, 6);
	direct_take(e);
	direct_frames(e, 433, 600, 0, 6);
	CHECK(!e->direct_skip && !(e->direct_is & 8) && e->direct_step == 0x00);

	/* a run ended in the countdown, and the ticks (a rollback's loops count) past DIRECT_LAST by the retry:
	 * retried all the same */
	direct_game(e, 1);
	direct_frames(e, 41, 49, 1, 6);
	CHECK(e->direct_skip == 1);
	direct_take(e);
	direct_frames(e, 50, 59, 0, 6);
	direct_frame(e, 60, 1, 6);
	CHECK(e->direct_overruns == 1 && (e->direct_is & DIRECT_RETRY));
	direct_frames(e, 61, 84, 1, 6);
	e->game_frames = 170;	/* (the ticks run ahead of the frames) */
	direct_frames(e, 170, 171, 1, 6);
	CHECK(e->direct_skip == 1 && e->direct_skips == 2 && !(e->direct_is & DIRECT_RETRY));
	direct_take(e);
	direct_frames(e, 172, 400, 0, 6);
	CHECK(!e->direct_skip && !(e->direct_is & 8) && e->direct_step == 0x00);
	e->deep_game = 0;

	/* the ping not measured yet, a first game against someone: a refresh behind */
	direct_game(e, 3 | 0x200);
	direct_frames(e, 41, 400, 1, 6);
	CHECK(!e->direct_skip && e->direct_skips == 0 && FLAG == 0);
	/* ... unless its ping, measured a few frames in, is under the limit after all */
	direct_game(e, 3 | 0x200);
	direct_frames(e, 41, 52, 1, 6);
	CHECK(!e->direct_skip);
	WORD = 1 | 0x200;
	direct_frame(e, 53, 1, 6);
	CHECK(e->direct_skip == 1);
	/* mode 3, an opponent already played: from the countdown */
	direct_take(e);
	direct_game(e, 3);
	direct_frames(e, 41, 49, 1, 6);
	CHECK(e->direct_skip == 1);

	/* the start's time sync ends the run before tick 85: once more there, and that one stays */
	direct_take(e);
	direct_frames(e, 50, 59, 0, 6);
	direct_frame(e, 60, 1, 6);
	CHECK(e->direct_overruns == 1 && !(e->direct_is & 8) && !e->direct_skip);
	direct_frames(e, 61, 85, 1, 6);
	CHECK(!e->direct_skip);
	direct_frame(e, 86, 1, 6);
	CHECK(e->direct_skip == 1 && e->direct_skips == 2);
	/* never asked from DIRECT_LAST on */
	direct_game(e, 1);
	e->direct_hold = 200;
	direct_frames(e, 41, 400, 1, 6);
	CHECK(!e->direct_skip && e->direct_skips == 0);

	/* asked, and the game is level by itself before the skip is taken: withdrawn */
	direct_game(e, 1);
	direct_frames(e, 41, 49, 1, 6);
	CHECK(e->direct_skip == 1);
	direct_frame(e, 50, 0, 15);
	CHECK(!e->direct_skip && FLAG == 0 && (e->direct_is & 1));

	/* the kernel's word to 0 with a skip asked and not taken yet (the ping, measured in the countdown, too
	 * far over its limit): not asked any more */
	direct_game(e, 3);
	direct_frames(e, 41, 49, 1, 6);
	CHECK(e->direct_skip == 1 && FLAG == -1 && (e->direct_is & 1));
	WORD = 0;
	direct_frame(e, 50, 1, 6);
	CHECK(!e->direct_skip && FLAG == 0 && !(e->direct_is & 1) && e->direct_skips == 1);
	direct_frames(e, 51, 400, 1, 6);
	CHECK(!e->direct_skip && FLAG == 0 && e->direct_overruns == 0);
	/* the setting off: nothing, whatever the frames do */
	direct_game(e, 0);
	direct_frames(e, 41, 300, 1, 6);
	CHECK(!e->direct_skip && FLAG == 0 && !(e->direct_is & 1) && e->direct_skips == 0);
	/* tests' "level whatever comes": a skip whenever a frame is behind, in play too */
	direct_game(e, 2);
	direct_frames(e, 41, 49, 1, 6);
	CHECK(e->direct_skip == 1);
	direct_take(e);
	direct_frames(e, 50, 700, 0, 6);
	direct_frame(e, 701, 1, 25);
	CHECK(e->direct_skip == 1 && e->direct_skips == 2);

	/* a game level by itself (the kernel's hold in the countdown), no skip asked: a run level as any other from
	 * DIRECT_SETTLED on. Its first late frame is put level again at the same step, whatever the tick */
	direct_game(e, 1 | DIRECT_HOLD_1F);
	direct_frames(e, 41, 84, 0, 6);
	CHECK(!(e->direct_is & 1));
	direct_frames(e, 85, 499, 0, 6);
	CHECK((e->direct_is & 1) && e->direct_skips == 0 && !e->direct_skip && FLAG == 0);
	direct_frame(e, 500, 1, 21);
	CHECK(e->direct_overruns == 1 && e->direct_step == 0x00 && (e->direct_is & DIRECT_RELEVEL));
	direct_frame(e, 501, 1, 6);
	CHECK(e->direct_skip == 1 && e->direct_skips == 1);
	direct_take(e);
	direct_frames(e, 502, 700, 0, 6);
	/* ... and a second one soon is a step down, as in a game that began with a skip */
	direct_frame(e, 701, 1, 21);
	CHECK(e->direct_step == 0x01 && e->direct_overruns == 2);
	/* ... behind in the countdown first, then level: the same (what is left of the wait for a skip is gone) */
	direct_game(e, 1);
	direct_frames(e, 41, 44, 1, 6);
	direct_frames(e, 45, 2000, 0, 6);
	CHECK((e->direct_is & 1) && e->direct_hold == 0 && e->direct_skips == 0);
	direct_frames(e, 2001, 2002, 1, 6);
	CHECK(e->direct_skip == 1 && e->direct_step == 0x00);
	/* ... not one meant to be a refresh behind: the ping not measured yet, or the game stepped down */
	direct_game(e, 3 | 0x200);
	direct_frames(e, 41, 300, 1, 6);
	direct_frame(e, 301, 0, 6);
	CHECK(!(e->direct_is & 1));
	direct_frames(e, 302, 400, 1, 6);
	CHECK(!e->direct_skip && e->direct_skips == 0);
	direct_game(e, 1);
	direct_frames(e, 41, 600, 0, 6);
	e->direct_is = 8;
	e->direct_step = 2;
	direct_frame(e, 601, 0, 6);
	direct_frames(e, 602, 700, 1, 6);
	CHECK(!e->direct_skip && e->direct_skips == 0 && !(e->direct_is & 1));

	/* ... level by itself between a late frame and its skip: that skip's run, the step's window from there */
	direct_game(e, 1);
	direct_frames(e, 41, 49, 1, 6);
	direct_take(e);
	direct_frames(e, 50, 999, 0, 6);
	direct_frame(e, 1000, 1, 21);
	CHECK(e->direct_overruns == 1 && (e->direct_is & DIRECT_RELEVEL));
	direct_frames(e, 1001, 1100, 0, 6);
	CHECK((e->direct_is & 1) && !(e->direct_is & DIRECT_RELEVEL) && e->direct_skips == 1);
	direct_frame(e, 1101, 1, 21);
	CHECK(e->direct_overruns == 2 && e->direct_step == 0x01);
	/* ... but not in the ramp that follows a step */
	direct_frame(e, 1102, 0, 6);
	CHECK(!(e->direct_is & 1) && (e->direct_is & DIRECT_RELEVEL) && e->direct_hold > 0);

	/* a frame late from a rollback that ran past the next retrace, the next frame's read put off to its end: that
	 * one is a refresh behind too, by its read's line. The skip is asked for, and the late frame is one */
	direct_game(e, 1);
	direct_frames(e, 41, 49, 1, 6);
	direct_take(e);
	direct_frames(e, 50, 999, 0, 6);
	direct_frame(e, 1000, 1, 21);
	direct_frame_read(e, 1001, 1, 15, 1);
	CHECK(!(e->direct_is & 4) && e->direct_skip == 1 && FLAG == -1 && e->direct_skips == 2);
	/* ... and not taken back by such a frame while it waits (a rollback's loops go round the check) */
	FLAG = 0;
	direct_frame_read(e, 1002, 1, 15, 1);
	CHECK(e->direct_skip == 1 && FLAG == -1);
	direct_take(e);
	/* ... one drawn before the retrace after its line is level all the same, and the reads after it count as ever */
	direct_frame_read(e, 1004, 0, 6, 1);
	CHECK((e->direct_is & 5) == 5 && !e->direct_skip);
	direct_frames(e, 1005, 1700, 0, 6);
	CHECK((e->direct_is & 5) == 5 && e->direct_overruns == 1 && e->direct_step == 0x00 && e->direct_skips == 2);
	/* ... the first renewal after a read put off has its line's count, whichever it is (it plays that read's pad),
	 * and the next its own. With both waiting at a frame's start the older one goes by its renewal */
	poll_put_off(e);
	RC += 1;
	poll_count(e);
	CHECK(e->poll_rc == (u16)(RC - 1));
	poll_count(e);
	CHECK(e->poll_rc == (u16)RC && e->poll_prev_rc == (u16)RC);

	/* an excused late frame's skip, withdrawn as the game is level by itself: the next late frame is a first one */
	direct_game(e, 1);
	direct_frames(e, 41, 49, 1, 6);
	direct_take(e);
	direct_frames(e, 50, 999, 0, 6);
	e->load_waits++;
	direct_frames(e, 1000, 1001, 1, 21);
	CHECK(e->direct_skip == 1);
	direct_frames(e, 1002, 1199, 0, 6);
	CHECK(!e->direct_skip);
	direct_frame(e, 1200, 1, 21);
	CHECK(e->direct_overruns == 2 && e->direct_step == 0x00);

	/* late frames in a pass that waited for a file (Stadium's transformations), or soon after one: put level,
	 * nothing toward a step. (Two within DIRECT_STEP_WINDOW without one are a step: above.) */
	direct_game(e, 1);
	direct_frames(e, 41, 49, 1, 6);
	direct_take(e);
	direct_frames(e, 50, 999, 0, 6);
	e->load_waits++;
	direct_frame(e, 1000, 1, 21);
	CHECK(e->direct_overruns == 1 && e->direct_step == 0x00 && e->net_excused == 1);
	direct_frame(e, 1001, 1, 6);
	direct_take(e);
	direct_frames(e, 1002, 1199, 0, 6);
	direct_frame(e, 1200, 1, 21);
	CHECK(e->direct_overruns == 2 && e->direct_step == 0x00 && e->net_excused == 1);
	direct_frame(e, 1201, 1, 6);
	direct_take(e);
	direct_frames(e, 1202, 1300, 0, 6);
	e->load_waits++;
	direct_frame(e, 1301, 1, 21);
	CHECK(e->direct_overruns == 3 && e->direct_step == 0x00 && e->net_excused == 2);
	/* ... the excuse over between the late frame and its skip: still nothing toward a step */
	direct_game(e, 1);
	direct_frames(e, 41, 49, 1, 6);
	direct_take(e);
	direct_frames(e, 50, 999, 0, 6);
	e->load_waits++;
	direct_frames(e, 1000, 999 + NET_GRACE - 1, 0, 6);
	direct_frame(e, 999 + NET_GRACE, 1, 21);
	CHECK(e->direct_overruns == 1 && e->net_excused == 1);
	direct_frame(e, 1000 + NET_GRACE, 1, 6);
	CHECK(e->direct_skip == 1);
	direct_take(e);
	direct_frames(e, 1001 + NET_GRACE, 1299, 0, 6);
	direct_frame(e, 1300, 1, 21);
	CHECK(e->direct_overruns == 2 && e->direct_step == 0x00);

	/* DIRECT_HOLD_1F (T_DIRECT bit 11): arms a one-shot countdown poll hold on step-0 games only,
	 * consumes cleanly on the first early-poll interrupt, does not interfere with direct_track's
	 * countdown skip, and clears cleanly on direct_end() and reset(). */
	direct_game(e, 1 | DIRECT_HOLD_1F);
	CHECK(e->direct_step == 0x00 && e->countdown_hold == 1);
	CHECK(vi_countdown_hold(e) == 1 && e->countdown_hold == 0);
	CHECK(vi_countdown_hold(e) == 0 && e->countdown_hold == 0);
	direct_frames(e, 41, 49, 1, 6);
	CHECK(e->direct_skip == 1 && FLAG == -1 && e->direct_skips == 1);
	direct_take(e);
	/* without DIRECT_HOLD_1F: never armed */
	direct_game(e, 1);
	CHECK(e->countdown_hold == 0 && vi_countdown_hold(e) == 0);
	direct_game(e, 1 | DIRECT_ANSWER_EARLY);
	CHECK(e->direct_step == 0x11 && e->countdown_hold == 0);
	direct_game(e, 0);
	CHECK(e->countdown_hold == 0);
	/* direct_end() and reset() clear any unconsumed countdown_hold */
	direct_game(e, 1 | DIRECT_HOLD_1F);
	CHECK(e->countdown_hold == 1);
	direct_end(e);
	CHECK(e->countdown_hold == 0);
	direct_game(e, 1 | DIRECT_HOLD_1F);
	CHECK(e->countdown_hold == 1);
	reset(e);
	CHECK(e->countdown_hold == 0);

	e->deep_game = 0;
	e->direct_is = 0;
	FLAG = flag0;
	WORD = word0;

	printf("direct: %d checks, %d failed\n", direct_checks, direct_fails);
	return direct_fails;
}

/* A frame drawn just after a retrace (late_flip_due): put up at once only if that refresh can still show it, and only
 * the frame it was for, read over a refresh before it (one read just before it is for the next). */
static int test_late_flip(void)
{
	const u32 us = 243 / 4, starts[] = { 0x40000000u, 0xFFFFF000u, 100u };	/* (the timebase's low word wraps) */
	u32 i, bad = 0;
	for (i = 0; i < 3; i++) {
		u32 rt = starts[i];
		bad += !late_flip_due(rt + 300 * us, rt, rt - 23700 * us);	/* level, 0.3 ms late */
		bad += !late_flip_due(rt + 300 * us, rt, rt - 32000 * us);	/* read an answer earlier, as late */
		bad += late_flip_due(rt + (LATE_FLIP_US + 60) * us, rt, rt - 23700 * us);	/* too late for this refresh */
		bad += late_flip_due(rt + 300 * us, rt, rt - 7000 * us);	/* a fast frame, for the next retrace */
		bad += late_flip_due(rt + 300 * us, rt, rt - 15300 * us);	/* the same, read an answer earlier */
		bad += late_flip_due(rt + 300 * us, rt, rt + 100 * us);	/* read after the retrace */
		bad += late_flip_due(rt - 100 * us, rt, rt - 23700 * us);	/* (a retrace not come yet: its time is ahead) */
	}
	if (bad) {
		printf("late flip: %u of 21 wrong\n", bad);
		return 1;
	}
	/* The retrace's time (retrace_time) through an hour's play, each interrupt handled 0 to 1.5 ms late but one in 8
	 * at once. Never early, and late by next to nothing. */
	{
		u64 half = 0x7FFFFFF0u;	/* (half ticks: a refresh is 1013512.5) */
		u32 last = 0, n, most = 0;
		for (n = 0; n < 216000; n++) {
			u32 at;
			half += 2027025;
			at = (u32)(half >> 1);
			last = retrace_time(at + (rnd(8) ? rnd(1500 * us) : 0), last);
			if (n > 60 && (s32)(last - at) < 0)
				bad++;
			else if (n > 60 && last - at > most)
				most = last - at;
		}
		if (bad || most > 5 * us) {
			printf("late flip: the retrace's time: early %u times, late by up to %u ticks\n", bad, most);
			return 1;
		}
	}
	/* The time of a retrace whose interrupt came later still (over 3 ms, interrupts off) is not known */
	for (i = 0; i < 3; i++) {
		u32 last = starts[i], next = last + FIELD_TICKS;
		if (!retrace_timely(next, last) || !retrace_timely(next - 40, last) || !retrace_timely(next + 2900 * us, last) ||
		    retrace_timely(next + 3100 * us, last) || retrace_timely(next + 9000 * us, last)) {
			printf("late flip: a late retrace's time taken as known, or a timely one's not\n");
			return 1;
		}
	}
	printf("late flip: a frame up to %u us past its retrace still goes up, a fast one waits for its own\n", LATE_FLIP_US);
	return 0;
}

/* The lines the pad is read at (poll_line_pair): in 480i as they have always been, in 480p one before
 * each of the frame's two retraces, a refresh apart. */
static int test_poll_lines(void)
{
	static const u32 us[] = { 2000, 3500, 5500, 7996, 8000, 12000 };
	u32 i, a, b, bad = 0;
	for (i = 0; i < sizeof(us) / sizeof(us[0]); i++) {
		u32 lines = us[i] * 263 / FIELD_US;
		poll_line_pair(263, us[i], &a, &b);
		if (a != 263 - lines || b != 525 - lines || b - a != 262)
			bad++;
		lines = us[i] * 525 / FIELD_US;
		poll_line_pair(526, us[i], &a, &b);
		/* before the retrace at 526 and before the one at 1 (after line 1050): 525 lines apart, both
		 * in their own field, as early as asked to within a line (31.8 us) */
		if (a != 526 - lines || b != 1051 - lines || b - a != 525 || a < 1 || a > 525 || b < 527 || b > 1050)
			bad++;
		if ((526 - a) * FIELD_US / 525 > us[i] || (526 - a + 1) * FIELD_US / 525 < us[i])
			bad++;
	}
	if (bad)
		printf("poll lines: %u cases wrong\n", (unsigned)bad);
	return (int)bad;
}

/* ---- rb_refresh: a rollback's frames with the inputs that came during it --------------------- */

#ifdef RB_NEXT
#define RF_ODB 0x80194000u	/* (below 2 MB, as the engine: nothing else here writes there) */
#define RF_RXB 0x80195000u
#define RF_RXB_SIZE 0x240u

static void rf_be32(u32 a, u32 v)	/* (the answer's words as the kernel puts them: bytes, big-endian) */
{
	int i;
	for (i = 0; i < 4; i++)
		*(u8 *)(uintptr_t)(a + i) = (u8)(v >> (24 - 8 * i));
}

static void rf_pad(u8 *pad, u8 seed)	/* a pad's 12 bytes as the answer holds one: 9, then 3 zero */
{
	int i;
	for (i = 0; i < 12; i++)
		pad[i] = i < 9 ? (u8)(seed * 7 + i) : 0;
}

/* The kernel's writes (so_netplay.c, refresh_put): the frame, then the pad's words, in the network thread's
 * ring (rf_put) or the receive thread's (rf_put_early, early_put) */
static void rf_put_at(u32 t, u32 head, s32 frame, const u8 *pad)
{
	volatile u32 *at = SCRATCH_WORD(t);
	int i;
	at[0] = (u32)frame;
	for (i = 0; i < 3; i++)
		at[1 + i] = (u32)pad[i * 4] << 24 | (u32)pad[i * 4 + 1] << 16 | (u32)pad[i * 4 + 2] << 8 | pad[i * 4 + 3];
	*SCRATCH_WORD(head) = (u32)frame;
}

static void rf_put(s32 frame, const u8 *pad)
{
	rf_put_at(T_REFRESH + 32 + ((u32)frame % REFRESH_N) * 16, T_REFRESH + 4, frame, pad);
}

static void rf_put_early(s32 frame, const u8 *pad)
{
	rf_put_at(T_EARLY + ((u32)frame % EARLY_N) * 16, T_EARLY_HEAD, frame, pad);
}

static void rf_rings(u32 mode)	/* both rings, empty */
{
	int i;
	SCRATCH_WORD(T_REFRESH)[0] = mode;
	SCRATCH_WORD(T_REFRESH)[1] = REFRESH_NONE;
	for (i = 0; i < REFRESH_N; i++)
		SCRATCH_WORD(T_REFRESH + 32 + i * 16)[0] = REFRESH_NONE;
	*SCRATCH_WORD(T_EARLY_HEAD) = REFRESH_NONE;
	for (i = 0; i < EARLY_N; i++)
		SCRATCH_WORD(T_EARLY + i * 16)[0] = REFRESH_NONE;
}

/* A rollback from savestate frame `latest` + 1 to `end`, the answer's newest input at `latest`; its
 * predictions all that input (no suggestion), but slot `sug` (-1 none) a suggestion */
static void rf_setup(u32 mode, s32 latest, s32 end, int sug)
{
	u8 pad[12];
	int k;
	*(u32 *)(uintptr_t)(SDA_BASE + OFST_R13_ODB_ADDR) = RF_ODB;
	memset((void *)(uintptr_t)RF_ODB, 0, 0x400);
	memset((void *)(uintptr_t)RF_RXB, 0x5A, RF_RXB_SIZE);
	*(u32 *)(uintptr_t)(RF_ODB + ODB_RXB_ADDR) = RF_RXB;
	*(u8 *)(uintptr_t)(RF_ODB + ODB_ROLLBACK_IS_ACTIVE) = 1;
	*(u32 *)(uintptr_t)(RF_ODB + ODB_ROLLBACK_END_FRAME) = (u32)end;
	*(u8 *)(uintptr_t)(RF_ODB + ODB_DELAY_FRAMES) = 1;
	*(u8 *)(uintptr_t)(RF_RXB + RXB_OPNT_COUNT) = 1;
	rf_be32(RF_RXB + RXB_OPNT_FRAME_NUMS, (u32)latest);
	rf_pad(pad, 1);	/* the newest input in the answer */
	memcpy((void *)(uintptr_t)(RF_RXB + RXB_OPNT_INPUTS), pad, 12);
	for (k = 0; k < ROLLBACK_MAX_FRAME_COUNT; k++) {
		if (k == sug)
			rf_pad(pad, 9);
		else
			rf_pad(pad, 1);
		memcpy((void *)(uintptr_t)(RF_RXB + RXB_OPNT_PREDICTED_INPUTS + k * PAD_REPORT_SIZE), pad, 12);
	}
	rf_rings(mode);
	memset(rf(), 0, sizeof(Rf));
}

/* rb_refresh for the rollback's frame `frame`; 1 if the answer is as it was but for slot (frame - latest - 1),
 * which holds `want` (NULL: unchanged too) */
static int rf_frame(Engine *e, s32 latest, s32 frame, const u8 *want)
{
	static u8 before[RF_RXB_SIZE];
	u32 slot = RXB_OPNT_PREDICTED_INPUTS + (u32)(frame - latest - 1) * PAD_REPORT_SIZE, i;
	memcpy(before, (void *)(uintptr_t)RF_RXB, RF_RXB_SIZE);
	*(u32 *)(uintptr_t)(RF_ODB + ODB_FRAME) = (u32)frame;
	rb_refresh(e);
	for (i = 0; i < RF_RXB_SIZE; i++) {
		u8 now = *(u8 *)(uintptr_t)(RF_RXB + i);
		int in_slot = want && i >= slot && i < slot + PAD_REPORT_SIZE;
		if (now != (in_slot ? want[i - slot] : before[i]))
			return 0;
	}
	return 1;
}

/* Three opponents (Teams and Party): each one's words and ring; a frame's inputs are in once all three's are */
static int test_lobby(void)
{
	static Engine engine;
	Engine *e = &engine;
	const u32 odb0 = *(u32 *)(uintptr_t)(SDA_BASE + OFST_R13_ODB_ADDR), rem0 = *SCRATCH_WORD(T_REMOTES);
	const u32 changed0 = *SCRATCH_WORD(T_REMOTE_CHANGED), head0 = *SCRATCH_WORD(T_REMOTE_HEAD);
	const s32 L = 500;
	const u32 one = ROLLBACK_MAX_FRAME_COUNT * PAD_REPORT_SIZE;
	static u8 before[RF_RXB_SIZE];
	u8 p2[12], p3[12], p4[12];
	u32 i;
	s32 k;
	memset(e, 0, sizeof(*e));
	e->scratch_ok = 1;
	rf_pad(p2, 2);
	rf_pad(p3, 3);
	rf_pad(p4, 4);

	/* the heads and the changes: the oldest head, and only a change newer than its own opponent's last head seen */
	*SCRATCH_WORD(T_REMOTES) = 3;
	*SCRATCH_WORD(T_REMOTE_HEAD) = 500;
	*SCRATCH_WORD(T_REMOTE_CHANGED) = 500;
	for (k = 1; k < 3; k++) {
		*SCRATCH_WORD(T_MORE(k) + 16) = 500 - k;
		*SCRATCH_WORD(T_MORE(k) + 20) = 490;
	}
	CHECK(remote_head() == 498);
	remote_seen(e);
	CHECK(e->head_seen == 498 && !remote_changed());	/* (500's change is known, though the oldest head is 498) */
	*SCRATCH_WORD(T_MORE(2) + 16) = 499;
	CHECK(!remote_changed() && !remote_seen(e) && e->head_seen == 499);	/* (come, the same as before it) */
	*SCRATCH_WORD(T_MORE(1) + 20) = 500;
	*SCRATCH_WORD(T_MORE(1) + 16) = 500;
	CHECK(remote_changed() == 500 && e->head_seen == 499);
	*SCRATCH_WORD(T_MORE(2) + 16) = REMOTE_GONE;	/* (left: waited for no more) */
	*SCRATCH_WORD(T_MORE(2) + 20) = 0;
	CHECK(remote_head() == 500 && remote_seen(e) == 500 && e->head_seen == 500 && !remote_changed());

	/* a rollback's frame: each opponent's input to its own place in the answer, the frame final with all three */
	rf_setup(1, L, L + 2, -1);
	*(u8 *)(uintptr_t)(RF_RXB + RXB_OPNT_COUNT) = 3;
	rf_be32(RF_RXB + RXB_OPNT_FRAME_NUMS + 4, (u32)L + 1);	/* (the second's for L + 1 is in the answer) */
	rf_be32(RF_RXB + RXB_OPNT_FRAME_NUMS + 8, (u32)L - 1);
	for (k = 1; k < 3; k++)
		for (i = 0; i < REFRESH_N; i++)
			SCRATCH_WORD(T_MORE(k) + 32 + i * 16)[0] = REFRESH_NONE;
	seen()[0] = L;
	seen()[1] = L + 1;
	seen()[2] = L;
	*(u32 *)(uintptr_t)(RF_ODB + ODB_FRAME) = (u32)L + 1;
	memcpy(before, (void *)(uintptr_t)RF_RXB, RF_RXB_SIZE);
	rf_put(L + 1, p2);
	rb_refresh(e);
	memcpy(before + RXB_OPNT_PREDICTED_INPUTS, p2, 12);
	CHECK(!memcmp(before, (void *)(uintptr_t)RF_RXB, RF_RXB_SIZE) && rf()->exact == 1 && rf()->missing == 1 && rf()->own != L + 1);
	CHECK(seen()[0] == L + 1 && e->head_seen == L);
	rf_put_at(T_MORE(2) + 32 + ((u32)(L + 1) % REFRESH_N) * 16, T_MORE(2) + 4, L + 1, p3);
	rb_refresh(e);
	memcpy(before + RXB_OPNT_PREDICTED_INPUTS + 2 * one + PAD_REPORT_SIZE, p3, 12);	/* (its second frame past its newest) */
	CHECK(!memcmp(before, (void *)(uintptr_t)RF_RXB, RF_RXB_SIZE) && rf()->own == L + 1 && e->head_seen == L + 1);
	/* the second's next: past the answer, in its own ring */
	*(u32 *)(uintptr_t)(RF_ODB + ODB_FRAME) = (u32)L + 2;
	rf_put_at(T_MORE(1) + 32 + ((u32)(L + 2) % REFRESH_N) * 16, T_MORE(1) + 4, L + 2, p4);
	rb_refresh(e);
	memcpy(before + RXB_OPNT_PREDICTED_INPUTS + one, p4, 12);
	CHECK(!memcmp(before, (void *)(uintptr_t)RF_RXB, RF_RXB_SIZE) && rf()->own == L + 1);

	rf_rings(0);
	*(u32 *)(uintptr_t)(SDA_BASE + OFST_R13_ODB_ADDR) = odb0;
	*SCRATCH_WORD(T_REMOTES) = rem0;
	*SCRATCH_WORD(T_REMOTE_CHANGED) = changed0;
	*SCRATCH_WORD(T_REMOTE_HEAD) = head0;
	printf("three opponents: %s\n", direct_fails ? "FAILED" : "ok");
	return direct_fails != 0;
}

/* Early rollback's two decisions: when the waiting loop has Slippi renew a frame's pad at once (rb_idle), and when a
 * usual renewal puts its rollback off to the next frame's early one (er_put_off) */
static int test_early(void)
{
	static Engine engine;
	Engine *e = &engine;
	const u32 word0 = *SCRATCH_WORD(T_INPUT_WAIT), changed0 = *SCRATCH_WORD(T_REMOTE_CHANGED), head0 = *SCRATCH_WORD(T_REMOTE_HEAD);
	volatile u8 *renew = (volatile u8 *)(uintptr_t)(ODB_AT + ODB_SHOULD_FORCE_PAD_RENEW), *active = (volatile u8 *)(uintptr_t)(ODB_AT + ODB_ROLLBACK_IS_ACTIVE);
	volatile u8 *queue = (volatile u8 *)(uintptr_t)PAD_QUEUE_COUNT;
	const u8 renew0 = *renew, active0 = *active, queue0 = *queue;
	const u32 frame0 = rd32(ODB_AT + ODB_FRAME);
	int k;
	memset(e, 0, sizeof(*e));
	*SCRATCH_WORD(T_INPUT_WAIT) = ER_ON;
	*renew = *active = *queue = 0;

	/* put off: frame 500, the opponent's inputs in to 496 (4 loops at 3.5 ms), 498 changed; the poll at its line */
	e->direct_is = 5;
	e->in_poll = 1;
	e->poll_cb = 1;
	e->poll_us = 7000;
	e->loop_us = 3500;
	seen()[0] = e->head_seen = 496;
	*SCRATCH_WORD(T_REMOTE_CHANGED) = 498;
	CHECK(er_put_off(e, 500) && e->er_off == 500);
	CHECK(er_put_off(e, 501));	/* twice running at most, */
	CHECK(!er_put_off(e, 502));
	seen()[0] = e->head_seen = 499;
	*SCRATCH_WORD(T_REMOTE_CHANGED) = 500;
	CHECK(er_put_off(e, 503));	/* and then again */
	seen()[0] = e->head_seen = 496;
	*SCRATCH_WORD(T_REMOTE_CHANGED) = 498;
	e->er_off = 0;
	/* not when it fits: a light game's loops, or fewer of them */
	e->loop_us = 2500;
	CHECK(!er_put_off(e, 500));
	e->loop_us = 3500;
	seen()[0] = e->head_seen = 497;
	CHECK(!er_put_off(e, 500));
	/* but 3 loops found 6 ms after the line (a read put off to the last rollback's end) do not */
	e->in_poll = 0;
	e->off_tb = (u32)timebase() - 6000 * 61;
	CHECK(er_put_off(e, 500));
	e->in_poll = 1;
	e->er_off = 0;
	seen()[0] = e->head_seen = 496;
	/* nothing changed, or only for frames not run yet: no rollback comes */
	*SCRATCH_WORD(T_REMOTE_CHANGED) = 496;
	CHECK(!er_put_off(e, 500));
	*SCRATCH_WORD(T_REMOTE_CHANGED) = 500;
	CHECK(!er_put_off(e, 500));
	*SCRATCH_WORD(T_REMOTE_CHANGED) = 498;
	/* at Slippi's limit; in the first seconds; switched off */
	seen()[0] = e->head_seen = 493;
	CHECK(!er_put_off(e, 500));
	seen()[0] = e->head_seen = 494;
	CHECK(er_put_off(e, 500));
	e->er_off = 0;
	seen()[0] = e->head_seen = 496;
	CHECK(!er_put_off(e, ER_FROM));
	/* behind for a late frame, to be put level: the same */
	e->direct_is = 1;
	CHECK(er_put_off(e, 500));
	e->er_off = 0;
	e->direct_is = DIRECT_RELEVEL;
	CHECK(er_put_off(e, 500));
	e->er_off = 0;
	/* behind to stay: a refresh more, 6 loops at 3.5 ms fit, and 8 ms after their line they do not */
	e->direct_is = 8;
	seen()[0] = e->head_seen = 494;
	CHECK(!er_put_off(e, 500));
	e->in_poll = 0;
	e->off_tb = (u32)timebase() - 8000 * 61;
	CHECK(er_put_off(e, 500));
	e->er_off = 0;
	/* step 1: 8 ms more */
	e->direct_is = 5;
	e->in_poll = 1;
	e->poll_us = 15000;	/* (POLL_ANSWER_BEFORE) */
	CHECK(er_put_off(e, 500));
	e->er_off = 0;
	seen()[0] = e->head_seen = 495;
	CHECK(!er_put_off(e, 500));
	seen()[0] = e->head_seen = 496;
	e->poll_us = 7000;
	e->poll_cb = 0;
	CHECK(!er_put_off(e, 500));
	e->poll_cb = 1;
	*SCRATCH_WORD(T_INPUT_WAIT) = 0;
	CHECK(!er_put_off(e, 500) && !e->er_off);

	/* early: the retrace after the last read has come 1 ms ago, the next read is 9.7 ms after it */
	for (k = 0; k < 13; k++) {
		const int go = k == 0 || k == 8 || k >= 10;
		/* (12: one frame to run again, and the input for the new one to come 5 ms after the read: at once all the same) */
		*SCRATCH_WORD(T_REMOTE_HEAD) = 499;
		*SCRATCH_WORD(T_REMOTE_LATE) = 5000;
		*SCRATCH_WORD(T_INPUT_WAIT) = k == 1 ? 0 : ER_ON | INPUT_WAIT_THROUGH | 11000;
		*(u32 *)(uintptr_t)(ODB_AT + ODB_FRAME) = 500;
		*active = k == 2;
		*queue = k == 3;
		*renew = 0;
		e->er_frame = 0;
		e->er_tb = 0;
		e->poll_cb = 1;
		e->direct_is = k == 4 ? 1 : 5;
		seen()[0] = e->head_seen = k == 5 ? 498 : 496;
		*SCRATCH_WORD(T_REMOTE_CHANGED) = k == 6 ? 500 : k >= 12 ? 499 : 498;
		/* (9: 3 ms before the read, 5 loops of 3.2 ms: no room, left for er_put_off; 10: 5 ms before it there is; 11: put
		 * off the last two frames, so now, room or not) */
		e->loop_us = k >= 9 ? 3200 : 3500;
		e->er_off = k == 11 ? 499 : 0;
		e->er_off_run = 2;
		if (k >= 9)
			seen()[0] = e->head_seen = k == 12 ? 498 : 495;
		e->last_retrace_tb = (u32)timebase() - (k == 9 || k == 11 ? FIELD_US - 7000 - 3000 : k == 10 ? FIELD_US - 7000 - 5000 : k == 7 ? FIELD_US - 7000 - ER_LEAST_US + 100 : k == 8 ? FIELD_US - 7000 - ER_LEAST_US - 100 : 1000) * 61;
		e->poll_tb = e->last_retrace_tb - 7000 * 61;
		rb_idle(e);
		if (*renew != go || e->er_frame != (go ? 500 : 0)) {
			printf("early rollback, case %d: renewed %d (frame %d)\n", k, *renew, (int)e->er_frame);
			return 1;
		}
	}
	/* (the retrace has not come: the frame before is not up yet) */
	e->er_frame = 0;
	*renew = 0;
	e->er_tb = 0;
	e->poll_tb = (u32)timebase() - 1000 * 61;
	e->last_retrace_tb = e->poll_tb - 9700 * 61;
	rb_idle(e);
	CHECK(!*renew && !e->er_frame);

	*SCRATCH_WORD(T_INPUT_WAIT) = word0;
	*SCRATCH_WORD(T_REMOTE_CHANGED) = changed0;
	*SCRATCH_WORD(T_REMOTE_HEAD) = head0;
	*SCRATCH_WORD(T_REMOTE_LATE) = 0;
	*renew = renew0;
	*active = active0;
	*queue = queue0;
	*(u32 *)(uintptr_t)(ODB_AT + ODB_FRAME) = frame0;
	printf("early rollback and the put-off: %s\n", direct_fails ? "FAILED" : "ok");
	return direct_fails != 0;
}

static int test_refresh(void)
{
	static Engine engine;
	Engine *e = &engine;
	u8 p1[12], p2[12], p3[12], same[12];
	s32 L = 1000;
	int checks = direct_checks, fails = direct_fails;
	e->scratch_ok = 1;
	rf_pad(p1, 1);
	rf_pad(p2, 2);
	rf_pad(p3, 3);
	memcpy(same, p1, 12);
	same[8] ^= 0x55;	/* the same inputs, other random bits */

	/* mode 0, or no rollback, or its load still to come: nothing */
	rf_setup(0, L, L + 3, -1);
	rf_put(L + 1, p2);
	CHECK(rf_frame(e, L, L + 1, NULL) && rf()->checked == 0);
	rf_setup(1, L, L + 3, -1);
	rf_put(L + 1, p2);
	*(u8 *)(uintptr_t)(RF_ODB + ODB_ROLLBACK_IS_ACTIVE) = 0;
	CHECK(rf_frame(e, L, L + 1, NULL) && rf()->checked == 0);
	*(u8 *)(uintptr_t)(RF_ODB + ODB_ROLLBACK_IS_ACTIVE) = 1;
	*(u8 *)(uintptr_t)(RF_ODB + ODB_ROLLBACK_SHOULD_LOAD_STATE) = 1;
	CHECK(rf_frame(e, L, L + 1, NULL) && rf()->checked == 0);
	*(u8 *)(uintptr_t)(RF_ODB + ODB_ROLLBACK_SHOULD_LOAD_STATE) = 0;

	/* the answer's own frames, and frames past the rollback's end: nothing */
	CHECK(rf_frame(e, L, L, NULL) && rf_frame(e, L, L - 2, NULL) && rf()->checked == 0);
	CHECK(rf_frame(e, L, L + 4, NULL) && rf()->checked == 0);
	/* the countdown, a game over, two opponents where the kernel's words are one's: nothing */
	CHECK(rf_frame(e, 40, 41, NULL) && rf()->checked == 0);
	*(u8 *)(uintptr_t)(RF_ODB + ODB_IS_GAME_OVER) = 1;
	CHECK(rf_frame(e, L, L + 1, NULL) && rf()->checked == 0);
	*(u8 *)(uintptr_t)(RF_ODB + ODB_IS_GAME_OVER) = 0;
	*(u8 *)(uintptr_t)(RF_RXB + RXB_OPNT_COUNT) = 2;
	CHECK(rf_frame(e, L, L + 1, NULL) && rf()->checked == 0);
	*(u8 *)(uintptr_t)(RF_RXB + RXB_OPNT_COUNT) = 1;

	/* mode 1: a frame's own input goes into its prediction, only its own, and only that slot changes */
	CHECK(rf_frame(e, L, L + 1, p2));
	CHECK(rf()->checked == 1 && rf()->exact == 1 && rf()->changed == 1 && rf()->lo == L + 1 && rf()->hi == L + 1);
	CHECK(rf_frame(e, L, L + 2, NULL) && rf()->missing == 1 && rf()->newest == 0);	/* (mode 1: no newest) */
	/* the entry of a frame 16 before is not this frame's */
	rf_put(L + 3 - REFRESH_N, p3);
	CHECK(rf_frame(e, L, L + 3, NULL) && rf()->missing == 2);
	/* the same inputs, other random bits: written, not counted as changed */
	rf_setup(1, L, L + 3, -1);
	rf_put(L + 1, same);
	CHECK(rf_frame(e, L, L + 1, same) && rf()->exact == 1 && rf()->changed == 0 && rf()->hi == 0);

	/* mode 2: past the newest input come, that input, as Slippi predicts */
	rf_setup(2, L, L + 4, -1);
	rf_put(L + 1, p2);
	CHECK(rf_frame(e, L, L + 1, p2) && rf()->changed == 1);
	CHECK(rf_frame(e, L, L + 2, p2) && rf()->newest == 1);
	CHECK(rf_frame(e, L, L + 3, p2) && rf()->newest == 2 && rf()->lo == L + 1 && rf()->hi == L + 3);
	rf_put(L + 4, p3);	/* (one came meanwhile) */
	CHECK(rf_frame(e, L, L + 4, p3) && rf()->exact == 2 && rf()->changed == 2);
	/* but an input suggestion is kept */
	rf_setup(2, L, L + 4, 2);
	rf_put(L + 1, p2);
	CHECK(rf_frame(e, L, L + 2, p2) && rf()->newest == 1);
	CHECK(rf_frame(e, L, L + 3, NULL) && rf()->newest == 1);
	/* and with nothing newer than the answer's, nothing */
	rf_setup(2, L, L + 4, -1);
	rf_put(L, p2);
	CHECK(rf_frame(e, L, L + 2, NULL) && rf()->missing == 1);

	/* the receive thread's ring (early_put): a frame the queue's has not got */
	rf_setup(1, L, L + 3, -1);
	rf_put_early(L + 1, p2);
	CHECK(rf_frame(e, L, L + 1, p2) && rf()->exact == 1 && rf()->changed == 1 && rf()->early == 1);
	/* the queue's first, when both have it */
	rf_setup(1, L, L + 3, -1);
	rf_put_early(L + 1, p3);
	rf_put(L + 1, p2);
	CHECK(rf_frame(e, L, L + 1, p2) && rf()->exact == 1 && rf()->early == 0);
	/* an entry of a frame EARLY_N on is not this frame's */
	rf_setup(1, L, L + 3, -1);
	rf_put_early(L + 1 + EARLY_N, p3);
	CHECK(rf_frame(e, L, L + 1, NULL) && rf()->missing == 1 && rf()->early == 0);
	/* mode 2: the newest come, from either ring */
	rf_setup(2, L, L + 4, -1);
	rf_put(L + 1, p2);
	rf_put_early(L + 2, p3);
	CHECK(rf_frame(e, L, L + 1, p2) && rf()->early == 0);
	CHECK(rf_frame(e, L, L + 2, p3) && rf()->early == 1);
	CHECK(rf_frame(e, L, L + 3, p3) && rf()->newest == 1 && rf()->early == 2);
	rf_setup(2, L, L + 4, -1);
	rf_put_early(L + 1, p2);
	rf_put(L + 2, p3);	/* (the queue's newer than the receive thread's) */
	CHECK(rf_frame(e, L, L + 4, p3) && rf()->newest == 1 && rf()->early == 0);
	/* the receive thread's newest past this frame, this frame not among its entries: the queue's newest */
	rf_setup(2, L, L + 7, -1);
	rf_put(L + 1, p2);
	rf_put_early(L + 7, p3);
	CHECK(rf_frame(e, L, L + 2, p2) && rf()->newest == 1 && rf()->early == 0);
	/* a torn entry there is not taken either */
	rf_setup(1, L, L + 3, -1);
	rf_put_early(L + 1, p2);
	*SCRATCH_WORD(T_EARLY + ((u32)(L + 1) % EARLY_N) * 16) = REFRESH_NONE;
	CHECK(rf_frame(e, L, L + 1, NULL) && rf()->missing == 1);

	/* a rollback's frames wait for their inputs while there is time; the wait is none of the pass's work */
	rf_setup(1, L, L + 2, -1);
	seen()[0] = e->head_seen = L;
	e->pass_start = e->pass_from = 5000;
	e->input_waits = e->input_arrived = 0;
	e->rerun_us = 2000;
	rf()->loads = e->loads - 1;
	*SCRATCH_WORD(T_REMOTE_LATE) = 0;
	rf()->read_tb = (u32)timebase() - 5000 * 61;
	e->wait_end = ((u32)timebase() + 4000 * 61) | 1;
	CHECK(rf_frame(e, L, L + 1, NULL) && e->wait_end && e->input_waits == 1 && !e->input_arrived);	/* (2 ms: the new one needs the rest) */
	CHECK(e->pass_start == e->pass_from && e->pass_start >= 5000 + 1900 * 61 && e->pass_start < 5000 + 2500 * 61 && e->head_seen == L);
	rf()->read_tb = (u32)timebase() - 1000 * 61;	/* (its own: a ms ago) */
	CHECK(rf_frame(e, L, L + 2, NULL) && !e->wait_end && e->input_waits == 2 && !e->input_arrived && rf()->missing == 2);
	CHECK(e->rerun_us < 2000 && e->rerun_us >= 1750);	/* (the time between the two, none here, not the wait) */
	{	int k;	/* frame L + 1, the new one `more` on: when the pad is read and the new frame is to begin, us from now; how late the
		 * inputs come after a read; a frame run again; `in`: that input is in a ring */
		static const struct { s32 more, read, end, late, rerun; u8 in, waits; } wait[] = {
			{ 1, 8000, 16000, 14000, 2350, 0, 1 },	/* 60 ms of ping, early: it comes in 5.3 ms, the new frame's own is not waited for */
			{ 1, 8000, 16000, 14000, 2350, 1, 0 },
			{ 1, 8000, 16000, 21000, 2350, 0, 1 },	/* in 12.3 ms, 4.3 after the read: the new one begins at 6.7 */
			{ 1, 8000, 16000, 21000, 4000, 0, 0 },	/* a heavy game: it would begin at 8.3 */
			{ 2, 8000, 16000, 35500, 2350, 0, 1 },	/* 80 ms and 8 ahead: in 10.1 ms */
			{ 2, 8000, 15000, 35500, 2350, 0, 0 },	/* and frames that take long lately */
			{ 0, 0, 8000, 5000, 2350, 0, 1 },	/* the new frame's own, 46 ms, at the read */
			{ 0, 0, 8000, 7500, 2350, 0, 0 },
			{ 0, 0, -100, 5000, 2350, 0, 0 },	/* the time is over */
		};
		for (k = 0; k < (int)(sizeof(wait) / sizeof(wait[0])); k++) {
			u32 now;
			rf_setup(1, L, L + 1 + wait[k].more, -1);
			if (wait[k].in)
				rf_put_early(L + 1, p2);
			e->input_waits = 0;
			e->rerun_us = (u16)wait[k].rerun;
			*SCRATCH_WORD(T_REMOTE_LATE) = (u32)wait[k].late;
			now = (u32)timebase();
			rf()->loads = e->loads - 1;
			rf()->read_tb = now + (u32)(wait[k].read * 61);
			e->wait_end = (now + (u32)(wait[k].end * 61)) | 1;
			refresh_wait(e, L + 1, wait[k].more);
			if (e->input_waits != wait[k].waits) {
				printf("a wait in a rollback, case %d: %d\n", k, (int)e->input_waits);
				return 1;
			}
		}
		*SCRATCH_WORD(T_REMOTE_LATE) = 0;
	}
	rf_setup(1, L, L + 1, -1);
	seen()[0] = e->head_seen = L;
	rf_put_early(L + 1, p2);	/* (it is in: no wait, and no rollback to come for it) */
	e->input_waits = 1;
	e->wait_end = ((u32)timebase() + 2000 * 61) | 1;
	CHECK(rf_frame(e, L, L + 1, p2) && !e->wait_end && e->input_waits == 1 && e->head_seen == L + 1);

	/* the answer to a usual poll, the frame's input come since: in its prediction; nothing in a rollback, nor for a
	 * frame whose input is not in, nor (mode 0) with the rings off */
	rf_setup(2, L, L - 5, -1);
	*(u8 *)(uintptr_t)(RF_ODB + ODB_ROLLBACK_IS_ACTIVE) = 0;
	*(u32 *)(uintptr_t)(RF_ODB + ODB_FRAME) = (u32)(L + 1);
	seen()[0] = e->head_seen = L;
	refresh_answer(e, L + 1);
	CHECK(!rf()->exact && !rf()->newest && e->head_seen == L);
	rf_put_early(L + 1, p2);
	*(u8 *)(uintptr_t)(RF_ODB + ODB_ROLLBACK_IS_ACTIVE) = 1;
	refresh_answer(e, L + 1);
	refresh_answer(e, 0);
	CHECK(!rf()->exact);
	*(u8 *)(uintptr_t)(RF_ODB + ODB_ROLLBACK_IS_ACTIVE) = 0;
	SCRATCH_WORD(T_REFRESH)[0] = 0;
	refresh_answer(e, L + 1);
	CHECK(!rf()->exact);
	SCRATCH_WORD(T_REFRESH)[0] = 2;
	refresh_answer(e, L + 1);
	CHECK(rf()->exact == 1 && rf()->changed == 1 && e->head_seen == L + 1 &&
		!memcmp((void *)(uintptr_t)(RF_RXB + RXB_OPNT_PREDICTED_INPUTS), p2, 12));

	/* past the answer's 7 predictions: section 10 predicts with the newest input itself */
	rf_setup(2, L, L + 9, -1);
	rf_put(L + 8, p2);
	CHECK(rf_frame(e, L, L + 8, NULL) && rf()->out == 1);

	/* a rollback back to a frame a refresh changed counts as "again"; one from before it does not */
	rf_setup(1, L, L + 3, -1);
	rf_put(L + 2, p2);
	CHECK(rf_frame(e, L, L + 2, p2) && rf()->lo == L + 2);
	e->loads++;
	{
		Rf keep = *rf();
		rf_setup(1, L + 1, L + 5, -1);
		*rf() = keep;
	}
	CHECK(rf_frame(e, L + 1, L + 2, NULL) && rf()->again == 1 && rf()->hi == 0);
	e->loads++;
	rf()->lo = L + 4;
	rf()->hi = L + 4;
	CHECK(rf_frame(e, L + 1, L + 3, NULL) && rf()->again == 1);

	/* (and with the scratch not the engine's, nothing at all) */
	e->scratch_ok = 0;
	rf_setup(2, L, L + 3, -1);
	rf_put(L + 1, p2);
	CHECK(rf_frame(e, L, L + 1, NULL) && rf()->checked == 0);

	*(u32 *)(uintptr_t)(SDA_BASE + OFST_R13_ODB_ADDR) = ODB_AT;	/* (r13's ODB pointer back: the main test's) */
	printf("refresh: %d checks, %d failed\n", direct_checks - checks, direct_fails - fails);
	return direct_fails != fails;
}
#else
static int test_refresh(void)
{
	return 0;
}
#endif
/* skip_capture's frame asked for when the frame before it cannot be run again: here the opponent's input
 * for it is out of the RXB (7 back from the newest). The state is lost: the engine says so, as on a miss,
 * and leaves memory as it is. (sk_fall_back's other checks are the same kind.) */
static int test_skip_lost(Engine *e, Data *d, u8 *req, const u32 *list, s32 from)
{
	s32 f = (from > SK_FROM ? from : SK_FROM) + 10;
	u16 skips0, lost0 = e->sk_lost;
	u32 misses0 = e->misses, first = 0, bad;
	u8 *was = malloc(MEM1_SIZE);
	rb_frame(e, WRAPPER_AT, d, 0);
	play_frame(list);
	slippi_capture(f, 0);
	ssrb(req, 0xB1, f);
	rb_exi(e, req, 33, 1);
	slippi_load(f, f + 2, f, f - 1);	/* (a load: the pass of 3 loops starts) */
	ssrb(req, 0xB2, f);
	rb_exi(e, req, 33, 1);
	skips0 = e->sk_skips[1];
	for (f++; f <= (from > SK_FROM ? from : SK_FROM) + 12; f++) {
		rb_frame(e, WRAPPER_AT, d, 0);
		play_frame(list);
		slippi_capture(f, f - ((from > SK_FROM ? from : SK_FROM) + 10) == 2 ? f : f + 1);
		ssrb(req, 0xB1, f);
		rb_exi(e, req, 33, 1);
	}
	f--;
	if (e->sk_skips[1] != skips0 + 1 || e->sk_frame != f) {
		printf("skip: frame %d's capture not left out (%u, %d)\n", (int)f, e->sk_skips[1] - skips0, (int)e->sk_frame);
		return 1;
	}
	play_frame(list);
	memcpy(was, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	slippi_load(f, f + 1, f - 1 + ROLLBACK_MAX_FRAME_COUNT, f - 1);
	ssrb(req, 0xB2, f);
	rb_exi(e, req, 33, 1);
	bad = saved_diff(was, req + 5, &first);
	if (e->sk_lost != lost0 + 1 || e->misses != misses0 + 1 || e->sk_falls[1] == 0xFFFF || bad || e->sk_frame) {
		printf("skip: frame %d asked for, out of reach: lost %u, misses %u, %u bytes changed\n", (int)f, e->sk_lost - lost0,
			e->misses - misses0, bad);
		return 1;
	}
	free(was);
	printf("skip: a frame left out and out of reach when asked for: lost, said, memory left as it was\n");
	return 0;
}

#ifdef RB_NEXT
/* ---- rollback_skipcap 2 with rb_refresh itself ---------------------------------------------------- */

static u32 sa_widx;	/* the opponent's prediction write index (section 10's) */

/* Frame `frame`'s renewal in a rollback from `latest` (the answer's newest input) to `end`: rb_refresh, then
 * section 10 (the frame's prediction, the answer's slot, into the ODB's history with section 11's mark) */
static void sa_renew(Engine *e, s32 frame, s32 latest, s32 end, int mark)
{
	u32 at, k = (u32)(frame - latest - 1);
	odb32(ODB_RXB_ADDR, (s32)RXB_AT);	/* (play_frame's writes can land on the test's ODB: seed 8, 1000 frames) */
	odb32(ODB_FRAME, frame);
	odb32(ODB_ROLLBACK_END_FRAME, end);
	odb8(ODB_ROLLBACK_IS_ACTIVE, 1);
	odb8(ODB_ROLLBACK_SHOULD_LOAD_STATE, 0);
	odb8(ODB_DELAY_FRAMES, 1);
	odb8(ODB_IS_GAME_OVER, 0);
	rf_be32(RXB_AT + RXB_OPNT_FRAME_NUMS, (u32)latest);
	rb_refresh(e);
	at = ODB_AT + ODB_ROLLBACK_PREDICTED_INPUTS + sa_widx * PAD_REPORT_SIZE;
	memcpy((void *)(uintptr_t)at, (void *)(uintptr_t)(RXB_AT + RXB_OPNT_PREDICTED_INPUTS + k * PAD_REPORT_SIZE), PAD_REPORT_SIZE);
	*(u8 *)(uintptr_t)(at + PAD_RNG_ROLLBACK_MARKER) = (u8)mark;
	sa_widx = (sa_widx + 1) % PREDICTED_INPUTS_COUNT;
	odb8(ODB_ROLLBACK_PREDICTED_INPUTS_WRITE_IDXS, (u8)sa_widx);
}

/* The prediction section 10 wrote `back` renewals ago: Slippi's section 9 against the input that came, as it
 * compares (here: the 8 bytes, and the mark): 1 if it rolls back to that frame */
static int sa_wrong(u32 back, const u8 *input)
{
	u32 i = (sa_widx + PREDICTED_INPUTS_COUNT - back) % PREDICTED_INPUTS_COUNT;
	const u8 *p = (const u8 *)(uintptr_t)(ODB_AT + ODB_ROLLBACK_PREDICTED_INPUTS + i * PAD_REPORT_SIZE);
	return p[PAD_RNG_ROLLBACK_MARKER] || memcmp(p, input, 8) != 0;
}

/* A pass of 3 loops from x: x captured, loaded, x+1 renewed (how: 0 its own input come, mode 1; 1 the newest
 * input's prediction, mode 2; 2 its own input, marked for its random bits) and captured, x+2 the same with no
 * input come. Memory at x+1's capture in snap1, the random state before its writes in *rng1. 1 if wrong. */
static int sa_pass(Engine *e, Data *d, u8 *req, const u32 *list, s32 x, int how, u8 *snap0, u8 *snap1, u32 *rng1,
		   const u8 *p1, const u8 *p2)
{
	u16 sk0 = e->sk_skips[0], sk1 = e->sk_skips[1];
	s32 latest = how == 1 ? x - 1 : x;	/* (mode 2: the newest input come, x, past the answer's) */
	int k;
	rb_frame(e, WRAPPER_AT, d, 0);
	play_frame(list);
	slippi_capture(x, 0);
	ssrb(req, 0xB1, x);
	rb_exi(e, req, 33, 1);
	memcpy(snap0, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	play_frame(list);
	slippi_load(x, x + 2, x, x - 1);
	ssrb(req, 0xB2, x);
	rb_exi(e, req, 33, 1);
	/* the answer: newest input p1, its 7 predictions p1; the kernel's ring: x+1's input p2 (or x's) */
	memcpy((void *)(uintptr_t)(RXB_AT + RXB_OPNT_INPUTS), p1, 12);
	for (k = 0; k < ROLLBACK_MAX_FRAME_COUNT; k++)
		memcpy((void *)(uintptr_t)(RXB_AT + RXB_OPNT_PREDICTED_INPUTS + k * PAD_REPORT_SIZE), p1, 12);
	SCRATCH_WORD(T_REFRESH)[0] = how == 1 ? 2 : 1;
	rf_put(how == 1 ? x : x + 1, p2);
	*rng1 = rng;
	rb_frame(e, WRAPPER_AT, d, 0);
	play_frame(list);
	sa_renew(e, x + 1, latest, x + 2, how == 2);
	/* (rb_refresh's way: its own input, or the newest's prediction; either way p2 the prediction now) */
	if ((rf()->own == x + 1) != (how != 1) || sa_wrong(1, p2) != (how == 2)) {
		printf("skip adaptive (%d): X+1 refreshed own %d\n", how, rf()->own == x + 1);
		return 1;
	}
	slippi_capture(x + 1, x + 2);
	ssrb(req, 0xB1, x + 1);
	rb_exi(e, req, 33, 1);
	memcpy(snap1, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	rb_frame(e, WRAPPER_AT, d, 0);
	play_frame(list);
	sa_renew(e, x + 2, latest, x + 2, 0);
	slippi_capture(x + 2, x + 2);
	ssrb(req, 0xB1, x + 2);
	rb_exi(e, req, 33, 1);
	/* left out: X+1's when its input was its own and not marked, else X+2's; never both */
	if (how == 0 ? e->sk_skips[0] != sk0 + 1 || e->sk_skips[1] != sk1 || e->sk_frame != x + 1 :
		       e->sk_skips[0] != sk0 || e->sk_skips[1] != sk1 + 1 || e->sk_frame != x + 2) {
		printf("skip adaptive (%d): X+1 left out %u, X+2 %u, frame %d\n", how, e->sk_skips[0] - sk0, e->sk_skips[1] - sk1,
			(int)e->sk_frame);
		return 1;
	}
	return 0;
}

static int test_skip_adapt(Engine *e, Data *d, u8 *req, const u32 *list, s32 from)
{
	u8 *snap0 = malloc(MEM1_SIZE), *snap1 = malloc(MEM1_SIZE), *was = malloc(MEM1_SIZE), p1[12], p2[12], p3[12];
	s32 x = (from > SK_FROM ? from : SK_FROM) + 30, asked, told;
	u32 rng1, first = 0, bad, misses0 = e->misses, lost0 = e->sk_lost;
	u16 falls0 = e->sk_falls[0] + e->sk_falls[1];
	int how;
	rf_pad(p1, 1);
	rf_pad(p2, 2);
	rf_pad(p3, 3);
	for (how = 0; how < 3; how++, x += 10) {
		if (sa_pass(e, d, req, list, x, how, snap0, snap1, &rng1, p1, p2))
			return 1;
		/* section 9 at the next renewal, X+1's input p2 come (mode 2's: p3, the newest's prediction wrong), and
		 * X+2's p3: the oldest predicted wrong is asked for */
		asked = sa_wrong(2, how == 1 ? p3 : p2) ? x + 1 : sa_wrong(1, p3) ? x + 2 : 0;
		if (asked != (how ? x + 1 : x + 2)) {
			printf("skip adaptive (%d): Slippi asks for %d\n", how, (int)asked);
			return 1;
		}
		/* which it has: X+2 (X+1 left out), or X+1 (X+2 left out) */
		play_frame(list);
		slippi_load(asked, x + 3, x + 2, x);
		ssrb(req, 0xB2, asked);
		rb_exi(e, req, 33, 1);
		if (e->sk_falls[0] + e->sk_falls[1] != falls0 || e->misses != misses0 || e->poll_loaded != (x + 3 - asked >= 2 ? 2 : 1) ||
		    (how && saved_diff(snap1, req + 5, &first))) {
			printf("skip adaptive (%d): load of %d: falls %u/%u, misses %u, depth %u\n", how, (int)asked, e->sk_falls[0],
				e->sk_falls[1], e->misses, e->poll_loaded);
			return 1;
		}
	}
	/* X+1 left out, and asked for all the same: X loaded, Slippi told, and X run again is X+1, to the byte. At
	 * how 0 the rollback ends 3 frames on; at 1, 8 on, one more than Slippi's own ever do: its newest frame run
	 * is then put back so that its ring of sounds (7 frames) is not left at its start */
	for (how = 0; how < 2; how++, x += 10) {
		s32 end = x + (how ? 1 + ROLLBACK_MAX_FRAME_COUNT : 3), newest;
		if (sa_pass(e, d, req, list, x, 0, snap0, snap1, &rng1, p1, p2))
			return 1;
		falls0 = e->sk_falls[0];
		play_frame(list);
		slippi_load(x + 1, end, x + 2, x - 1);
		odb32(ODB_LATEST_FRAME, end - 1);
		memcpy(was, (void *)(uintptr_t)MEM1, MEM1_SIZE);
		ssrb(req, 0xB2, x + 1);
		rb_exi(e, req, 33, 1);
		told = odb_rd(ODB_SAVESTATE_FRAME);
		memcpy(was + ODB_AT + ODB_SAVESTATE_FRAME - MEM1, &told, 4);	/* (the engine's word in the ODB) */
		newest = odb_rd(ODB_LATEST_FRAME);
		memcpy(was + ODB_AT + ODB_LATEST_FRAME - MEM1, &newest, 4);
		if (newest != (how ? x + ROLLBACK_MAX_FRAME_COUNT - 1 : end - 1)) {
			printf("skip adaptive: the newest frame run %d after a load of %d for a rollback to %d\n", (int)newest, (int)x, (int)end);
			return 1;
		}
		if (e->sk_falls[0] != falls0 + 1 || e->sk_lost != lost0 || e->misses != misses0 || told != x || e->poll_loaded != 2 ||
		    !check_load(x, was, snap0, req + 5)) {
			printf("skip adaptive: X+1 asked for: falls %u, lost %u, told %d, depth %u\n", e->sk_falls[0] - falls0, e->sk_lost,
				(int)told, e->poll_loaded);
			return 1;
		}
		rng = rng1;
		play_frame(list);
		bad = saved_diff(snap1, req + 5, &first);
		if (bad) {
			printf("skip adaptive: X run again, %u bytes not X+1's, the first at %08x\n", bad, first);
			return 1;
		}
	}
	free(snap0);
	free(snap1);
	free(was);
	printf("skip adaptive: X+1 with its own input left out and not asked for; the newest's prediction and a marked one keep "
	       "it; asked for all the same, X loaded and run again to X+1's bytes\n");
	return 0;
}

/* ---- Experiment 2: late-arrival preceding-frame match in skip_capture (sk_prev_matched) -------- */

/* Clear both refresh rings (T_REFRESH and T_EARLY) to REFRESH_NONE with mode enabled. */
static void slm_clear_rings(u32 mode)
{
	int i;
	SCRATCH_WORD(T_REFRESH)[0] = mode;
	SCRATCH_WORD(T_REFRESH)[1] = REFRESH_NONE;
	for (i = 0; i < REFRESH_N; i++)
		SCRATCH_WORD(T_REFRESH + 32 + i * 16)[0] = REFRESH_NONE;
	*SCRATCH_WORD(T_EARLY_HEAD) = REFRESH_NONE;
	for (i = 0; i < EARLY_N; i++)
		SCRATCH_WORD(T_EARLY + i * 16)[0] = REFRESH_NONE;
}

/* Run one 3-loop pass from `x`: X captured & loaded; X+1 runs with predicted pad `pred1` (not in ring yet,
 * RNG marker `mark1`) and is captured; then optionally `late_pad` arrives in ring (`ring`: 0 none, 1 T_REFRESH,
 * 2 T_EARLY, 3 torn T_REFRESH, 4 torn T_EARLY, 5 stale frame in T_REFRESH); then X+2 runs with pass elapsed
 * `elapsed_us` and attempts capture. Memory at X+2's capture saved to `snap2`. Returns 1 if X+2 was KEPT, 0 if skipped. */
static int slm_pass(Engine *e, Data *d, u8 *req, const u32 *list, s32 x, const u8 *pred1, int mark1,
		    const u8 *late_pad, int ring, u32 elapsed_us, u8 *snap2)
{
	u16 sk1 = e->sk_skips[1];
	int k;
	rb_frame(e, WRAPPER_AT, d, 0);
	play_frame(list);
	slippi_capture(x, 0);
	ssrb(req, 0xB1, x);
	rb_exi(e, req, 33, 1);
	play_frame(list);
	slippi_load(x, x + 2, x, x - 1);
	ssrb(req, 0xB2, x);
	rb_exi(e, req, 33, 1);
	/* RXB predicts with pred1 for X+1 and X+2; rings empty when X+1 runs so X+1 is captured */
	memcpy((void *)(uintptr_t)(RXB_AT + RXB_OPNT_INPUTS), pred1, 12);
	for (k = 0; k < ROLLBACK_MAX_FRAME_COUNT; k++)
		memcpy((void *)(uintptr_t)(RXB_AT + RXB_OPNT_PREDICTED_INPUTS + k * PAD_REPORT_SIZE), pred1, 12);
	slm_clear_rings(1);
	rb_frame(e, WRAPPER_AT, d, 0);
	play_frame(list);
	sa_renew(e, x + 1, x, x + 2, mark1);
	slippi_capture(x + 1, x + 2);
	ssrb(req, 0xB1, x + 1);
	rb_exi(e, req, 33, 1);
	/* Between X+1 and X+2, opponent's exact pad for X+1 arrives (or tears / misses) */
	if (late_pad) {
		if (ring == 1) {
			rf_put(x + 1, late_pad);
		} else if (ring == 2) {
			rf_put_early(x + 1, late_pad);
		} else if (ring == 3) {
			rf_put(x + 1, late_pad);
			*SCRATCH_WORD(T_REFRESH + 32 + ((u32)(x + 1) % REFRESH_N) * 16) = REFRESH_NONE;
		} else if (ring == 4) {
			rf_put_early(x + 1, late_pad);
			*SCRATCH_WORD(T_EARLY + ((u32)(x + 1) % EARLY_N) * 16) = REFRESH_NONE;
		} else if (ring == 5) {
			rf_put(x + 1 - REFRESH_N, late_pad);
		}
	}
	rb_frame(e, WRAPPER_AT, d, 0);
	play_frame(list);
	sa_renew(e, x + 2, x, x + 2, 0);
	/* Set pass_start so elapsed at skip_capture(X+2) is elapsed_us */
	e->pass_start = (u32)tb - elapsed_us * 61u;
	slippi_capture(x + 2, x + 2);
	ssrb(req, 0xB1, x + 2);
	rb_exi(e, req, 33, 1);
	memcpy(snap2, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	return e->sk_skips[1] == sk1;
}

static int check_store_invariants(Engine *e);

static int test_skip_late_match(Engine *e, Data *d, u8 *req, const u32 *list, s32 from)
{
	u8 *snap2 = malloc(MEM1_SIZE), *was = malloc(MEM1_SIZE);
	u8 p1[12], p2[12], p_mod[12];
	s32 x = (from > SK_FROM ? from : SK_FROM) + 200;
	u32 kept0, misses0 = e->misses, bad, first = 0;
	u16 falls0;
	int kept;
	/* Base predicted pad: triggers within deadzone (L=10, R=42) */
	rf_pad(p1, 1);
	p1[6] = 10;
	p1[7] = 42;
	rf_pad(p2, 2);

	/* 1. Late exact arrival in T_REFRESH matching consumed prediction within budget -> KEPT, direct load of X+2 */
	kept0 = rf()->sk_kept;
	falls0 = e->sk_falls[0] + e->sk_falls[1];
	kept = slm_pass(e, d, req, list, x, p1, 0, p1, 1, SK_KEEP_US - 1500, snap2);
	if (!kept || rf()->sk_kept != kept0 + 1 || e->sk_frame != 0) {
		printf("skip late match (1: exact T_REFRESH): kept %d, sk_kept +%u, sk_frame %d\n", kept, rf()->sk_kept - kept0,
			(int)e->sk_frame);
		return 1;
	}
	play_frame(list);
	slippi_load(x + 2, x + 3, x + 2, x);
	memcpy(was, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	ssrb(req, 0xB2, x + 2);
	rb_exi(e, req, 33, 1);
	bad = saved_diff(snap2, req + 5, &first);
	if (e->sk_falls[0] + e->sk_falls[1] != falls0 || e->misses != misses0 || bad || !check_load(x + 2, was, snap2, req + 5) ||
	    !check_store_invariants(e)) {
		printf("skip late match (1: load X+2): falls +%u, misses +%u, diff %u\n",
			e->sk_falls[0] + e->sk_falls[1] - falls0, e->misses - misses0, bad);
		return 1;
	}

	/* 2. Late exact arrival in T_EARLY (receive thread ring) matching within budget -> KEPT */
	x += 10;
	kept0 = rf()->sk_kept;
	falls0 = e->sk_falls[0] + e->sk_falls[1];
	kept = slm_pass(e, d, req, list, x, p1, 0, p1, 2, SK_KEEP_US - 1000, snap2);
	if (!kept || rf()->sk_kept != kept0 + 1 || e->sk_frame != 0) {
		printf("skip late match (2: exact T_EARLY): kept %d, sk_kept +%u\n", kept, rf()->sk_kept - kept0);
		return 1;
	}
	play_frame(list);
	slippi_load(x + 2, x + 3, x + 2, x);
	ssrb(req, 0xB2, x + 2);
	rb_exi(e, req, 33, 1);
	if (e->sk_falls[0] + e->sk_falls[1] != falls0 || e->misses != misses0 || saved_diff(snap2, req + 5, &first) ||
	    !check_store_invariants(e)) {
		printf("skip late match (2: load X+2): unexpected fallback or mismatch\n");
		return 1;
	}

	/* 3a. Slippi Section 9 masks & deadzone: ignored button bits (0xE0/0x80), RNG byte 8, triggers both <= 42 -> MATCH & KEPT */
	x += 10;
	memcpy(p_mod, p1, 12);
	p_mod[0] ^= 0xE0;
	p_mod[1] ^= 0x80;
	p_mod[6] = 42;
	p_mod[7] = 0;
	p_mod[8] ^= 0xAA;
	p_mod[9] = 0x55;
	kept0 = rf()->sk_kept;
	kept = slm_pass(e, d, req, list, x, p1, 0, p_mod, 1, SK_KEEP_US - 500, snap2);
	if (!kept || rf()->sk_kept != kept0 + 1) {
		printf("skip late match (3a: masked bits + trigger deadzone): kept %d, sk_kept +%u\n", kept, rf()->sk_kept - kept0);
		return 1;
	}

	/* 3b. Trigger crossing deadzone (42 -> 43): MISMATCH -> STILL SKIPPED */
	x += 10;
	memcpy(p_mod, p1, 12);
	p_mod[7] = 43;
	kept0 = rf()->sk_kept;
	kept = slm_pass(e, d, req, list, x, p1, 0, p_mod, 1, SK_KEEP_US - 500, snap2);
	if (kept || rf()->sk_kept != kept0 || e->sk_frame != x + 2) {
		printf("skip late match (3b: trigger 42 vs 43): kept %d, sk_kept +%u\n", kept, rf()->sk_kept - kept0);
		return 1;
	}

	/* 3c. Active button bit differs (byte 0 bit 0): MISMATCH -> STILL SKIPPED */
	x += 10;
	memcpy(p_mod, p1, 12);
	p_mod[0] ^= 0x01;
	kept0 = rf()->sk_kept;
	kept = slm_pass(e, d, req, list, x, p1, 0, p_mod, 1, SK_KEEP_US - 500, snap2);
	if (kept || rf()->sk_kept != kept0 || e->sk_frame != x + 2) {
		printf("skip late match (3c: button diff): kept %d\n", kept);
		return 1;
	}

	/* 3d. Stick byte differs (byte 2 left-stick X): MISMATCH -> STILL SKIPPED */
	x += 10;
	memcpy(p_mod, p1, 12);
	p_mod[2] ^= 0x01;
	kept0 = rf()->sk_kept;
	kept = slm_pass(e, d, req, list, x, p1, 0, p_mod, 1, SK_KEEP_US - 500, snap2);
	if (kept || rf()->sk_kept != kept0 || e->sk_frame != x + 2) {
		printf("skip late match (3d: stick diff): kept %d\n", kept);
		return 1;
	}

	/* 4. Late arrival NOT matching consumed prediction (p2 vs p1) -> STILL SKIPPED */
	x += 10;
	kept0 = rf()->sk_kept;
	kept = slm_pass(e, d, req, list, x, p1, 0, p2, 1, SK_KEEP_US - 500, snap2);
	if (kept || rf()->sk_kept != kept0 || e->sk_frame != x + 2) {
		printf("skip late match (4: mismatch p2 vs p1): kept %d\n", kept);
		return 1;
	}

	/* 5. Late arrival matching, but PAD_RNG_ROLLBACK_MARKER set on X+1 -> STILL SKIPPED */
	x += 10;
	kept0 = rf()->sk_kept;
	kept = slm_pass(e, d, req, list, x, p1, 1, p1, 1, SK_KEEP_US - 500, snap2);
	if (kept || rf()->sk_kept != kept0 || e->sk_frame != x + 2) {
		printf("skip late match (5: RNG marker set): kept %d\n", kept);
		return 1;
	}

	/* 6. Torn ring reads (REFRESH_NONE in T_REFRESH and T_EARLY) and stale modulo slot -> STILL SKIPPED */
	x += 10;
	kept0 = rf()->sk_kept;
	if (slm_pass(e, d, req, list, x, p1, 0, p1, 3, SK_KEEP_US - 500, snap2) || rf()->sk_kept != kept0) {
		printf("skip late match (6a: torn T_REFRESH): falsely kept\n");
		return 1;
	}
	x += 10;
	if (slm_pass(e, d, req, list, x, p1, 0, p1, 4, SK_KEEP_US - 500, snap2) || rf()->sk_kept != kept0) {
		printf("skip late match (6b: torn T_EARLY): falsely kept\n");
		return 1;
	}
	x += 10;
	if (slm_pass(e, d, req, list, x, p1, 0, p1, 5, SK_KEEP_US - 500, snap2) || rf()->sk_kept != kept0) {
		printf("skip late match (6c: stale slot): falsely kept\n");
		return 1;
	}

	/* 7. Pass already over budget (> SK_KEEP_US) despite exact match -> STILL SKIPPED */
	x += 10;
	kept0 = rf()->sk_kept;
	kept = slm_pass(e, d, req, list, x, p1, 0, p1, 1, SK_KEEP_US + 200, snap2);
	if (kept || rf()->sk_kept != kept0 || e->sk_frame != x + 2) {
		printf("skip late match (7: over budget): kept %d, sk_kept +%u\n", kept, rf()->sk_kept - kept0);
		return 1;
	}

	/* 8. WRITE_IDXS wraparound (X+1 at slot 13 -> WRITE_IDXS=1; X+1 at slot 12 -> WRITE_IDXS=0) -> KEPT */
	x += 10;
	sa_widx = PREDICTED_INPUTS_COUNT - 1;
	kept0 = rf()->sk_kept;
	kept = slm_pass(e, d, req, list, x, p1, 0, p1, 1, SK_KEEP_US - 500, snap2);
	if (!kept || rf()->sk_kept != kept0 + 1) {
		printf("skip late match (8a: wrap write_idx=1): kept %d\n", kept);
		return 1;
	}
	x += 10;
	sa_widx = PREDICTED_INPUTS_COUNT - 2;
	kept0 = rf()->sk_kept;
	kept = slm_pass(e, d, req, list, x, p1, 0, p1, 1, SK_KEEP_US - 500, snap2);
	if (!kept || rf()->sk_kept != kept0 + 1) {
		printf("skip late match (8b: wrap write_idx=0): kept %d\n", kept);
		return 1;
	}

	free(snap2);
	free(was);
	printf("skip late match: T_REFRESH/T_EARLY match within budget keeps X+2 (0 fallback); masks, trigger deadzone (42/43), "
	       "mismatch, RNG mark, torn/stale ring, over-budget, and wraparound all verified\n");
	return 0;
}

/* ---- rollback_skipcap 2: a pass of 4 loops ------------------------------------------------------------ */

/* A pass of 4 loops from x (X loaded, X+1, X+2 run again, X+3 the new frame), the frames in `own` (bit k: X+k)
 * renewed with their own input come (rb_refresh mode 1), the rest with the answer's prediction; those in
 * `marks` marked by section 11 for their random bits. Memory at each
 * capture in m[k] (m[0]: X's), the random state before the writes that lead to it in r[k]. The new frame's capture
 * comes `us` into the pass. The frames left out: bit k for X+k. */
static u32 sd_pass(Engine *e, Data *d, u8 *req, const u32 *list, s32 x, u32 own, u32 marks, u32 us, u8 **m, u32 *r, const u8 *p1)
{
	u16 sk0 = e->sk_skips[0] + e->sk_skips[1];
	u32 left = 0;
	int k;
	rb_frame(e, WRAPPER_AT, d, 0);
	r[0] = rng;
	play_frame(list);
	slippi_capture(x, 0);
	ssrb(req, 0xB1, x);
	rb_exi(e, req, 33, 1);
	memcpy(m[0], (void *)(uintptr_t)MEM1, MEM1_SIZE);
	play_frame(list);
	slippi_load(x, x + 3, x, x - 1);
	ssrb(req, 0xB2, x);
	rb_exi(e, req, 33, 1);
	memcpy((void *)(uintptr_t)(RXB_AT + RXB_OPNT_INPUTS), p1, 12);
	for (k = 0; k < ROLLBACK_MAX_FRAME_COUNT; k++)
		memcpy((void *)(uintptr_t)(RXB_AT + RXB_OPNT_PREDICTED_INPUTS + k * PAD_REPORT_SIZE), p1, 12);
	SCRATCH_WORD(T_REFRESH)[0] = 1;
	for (k = 1; k <= 3; k++) {
		u8 pk[12];
		u16 was = e->sk_skips[0] + e->sk_skips[1];
		rf_pad(pk, (u8)(10 + k));
		if (own >> k & 1)
			rf_put(x + k, pk);
		rb_frame(e, WRAPPER_AT, d, 0);
		r[k] = rng;
		play_frame(list);
		sa_renew(e, x + k, x, x + 3, (int)(marks >> k & 1));
		slippi_capture(x + k, x + 3);
		e->pass_start = (u32)tb - (k == 3 ? us : us / 2) * 61u;
		ssrb(req, 0xB1, x + k);
		rb_exi(e, req, 33, 1);
		memcpy(m[k], (void *)(uintptr_t)MEM1, MEM1_SIZE);
		if (e->sk_skips[0] + e->sk_skips[1] != was)
			left |= 1u << k;
	}
	if ((u32)(e->sk_skips[0] + e->sk_skips[1] - sk0) != (u32)__builtin_popcount(left))
		return 0xFF;
	return left;
}

/* Slippi asks for frame `asked` of sd_pass's, left out: the frame before loaded, Slippi told, and that frame run
 * again is the frame asked for, to the byte. 1 if wrong. */
static int sd_ask(Engine *e, u8 *req, const u32 *list, s32 x, s32 asked, u8 **m, const u32 *r, const char *what)
{
	u8 *was = malloc(MEM1_SIZE);
	u16 falls0 = e->sk_falls[0] + e->sk_falls[1];
	u32 lost0 = e->sk_lost, misses0 = e->misses, bad, first = 0;
	s32 told;
	int k = (int)(asked - x);
	play_frame(list);
	slippi_load(asked, x + 4, asked, asked - 2);
	memcpy(was, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	ssrb(req, 0xB2, asked);
	rb_exi(e, req, 33, 1);
	told = odb_rd(ODB_SAVESTATE_FRAME);
	memcpy(was + ODB_AT + ODB_SAVESTATE_FRAME - MEM1, &told, 4);	/* (the engine's word in the ODB) */
	if (e->sk_falls[0] + e->sk_falls[1] != falls0 + 1 || e->sk_lost != lost0 || e->misses != misses0 || told != asked - 1 ||
	    !check_load(asked - 1, was, m[k - 1], req + 5)) {
		printf("skip deep: %s: X+%d asked for: falls %u, lost %u, misses %u, told %d\n", what, k,
			e->sk_falls[0] + e->sk_falls[1] - falls0, e->sk_lost - lost0, e->misses - misses0, (int)told);
		return 1;
	}
	rng = r[k];
	play_frame(list);
	bad = saved_diff(m[k], req + 5, &first);
	free(was);
	if (bad) {
		printf("skip deep: %s: X+%d run again, %u bytes not its own, the first at %08x\n", what, k - 1, bad, first);
		return 1;
	}
	return 0;
}

static int test_skip_deep(Engine *e, Data *d, u8 *req, const u32 *list, s32 from)
{
	static const struct {
		u32 own, marks, us, left;
		const char *what;
	} cases[] = {
		{ 0, 0, SK_LATE_US + 200, 1u << 3, "none final, late" },
		{ 0, 0, SK_LATE_US - 200, 0, "none final, on time" },
		{ 1u << 1, 0, SK_LATE_US + 4000, 1u << 3, "X+1 final, late" },
		{ 1u << 1, 0, SK_LATE_US - 4000, 0, "X+1 final, on time" },
		{ 1u << 2, 0, SK_LATE_US + 4000, 0, "X+2 final, late" },	/* (X+3 is the one asked for) */
		{ 1u << 1 | 1u << 2, 1u << 2, SK_LATE_US + 4000, 0, "X+2 final and marked, late" },	/* (the mark is not read: the safe side) */
	};
	u8 *m[4], p1[12];
	u32 r[4], left, i, misses0 = e->misses;
	s32 x = (from > SK_FROM ? from : SK_FROM) + 100;
	int k;
	for (k = 0; k < 4; k++)
		m[k] = malloc(MEM1_SIZE);
	rf_pad(p1, 1);
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++, x += 10) {
		left = sd_pass(e, d, req, list, x, cases[i].own, cases[i].marks, cases[i].us, m, r, p1);
		if (left != cases[i].left) {
			printf("skip deep: %s: left out %02x (want %02x)\n", cases[i].what, left, cases[i].left);
			return 1;
		}
		if (left) {	/* Slippi asks for it: X+2 loaded, run again to X+3 */
			if (e->sk_frame != x + 3 || sd_ask(e, req, list, x, x + 3, m, r, cases[i].what))
				return 1;
		} else {	/* taken: loaded as itself */
			u8 *was = malloc(MEM1_SIZE);
			u16 falls0 = e->sk_falls[0] + e->sk_falls[1];
			play_frame(list);
			slippi_load(x + 3, x + 4, x + 3, x + 1);
			memcpy(was, (void *)(uintptr_t)MEM1, MEM1_SIZE);
			ssrb(req, 0xB2, x + 3);
			rb_exi(e, req, 33, 1);
			if (e->sk_falls[0] + e->sk_falls[1] != falls0 || e->misses != misses0 || !check_load(x + 3, was, m[3], req + 5)) {
				printf("skip deep: %s: X+3 asked for: falls %u, misses %u\n", cases[i].what,
					e->sk_falls[0] + e->sk_falls[1] - falls0, e->misses - misses0);
				return 1;
			}
			free(was);
		}
	}
	for (k = 0; k < 4; k++)
		free(m[k]);
	printf("skip deep: a pass of 4 loops leaves out its new frame's capture when it runs late, and not after a frame run "
	       "with its own input; asked for, the frame before is loaded and run again to its bytes\n");
	return 0;
}
#else
static int test_skip_adapt(Engine *e, Data *d, u8 *req, const u32 *list, s32 from)
{
	(void)e; (void)d; (void)req; (void)list; (void)from;
	return 0;
}

static int test_skip_late_match(Engine *e, Data *d, u8 *req, const u32 *list, s32 from)
{
	(void)e; (void)d; (void)req; (void)list; (void)from;
	return 0;
}

static int test_skip_deep(Engine *e, Data *d, u8 *req, const u32 *list, s32 from)
{
	(void)e; (void)d; (void)req; (void)list; (void)from;
	return 0;
}
#endif

/* ---- MEM1 primary store: invariants, discovery, reservation, lifecycle ------- */

static void setup_audio_heap(void)
{
	/* region C as in a game: the OS heaps' descriptors (6), a small heap 0, the
	 * audio heap (1) as two cells, an allocated one and a free one */
	*(u32 *)(uintptr_t)0x804D7360 = 0x8065CC00;
	*(u32 *)(uintptr_t)0x804D7364 = 6;
	*(u32 *)(uintptr_t)0x804D6018 = 1;
	*(u32 *)(uintptr_t)0x8065CC0C = 0x80000;	/* heap 1: size, free, allocated */
	*(u32 *)(uintptr_t)0x8065CC10 = 0x80690000;
	*(u32 *)(uintptr_t)0x8065CC14 = 0x80660000;
	*(u32 *)(uintptr_t)0x80660000 = 0;	/* its cells: prev, next, size */
	*(u32 *)(uintptr_t)0x80660004 = 0;
	*(u32 *)(uintptr_t)0x80660008 = 0x30000;
	*(u32 *)(uintptr_t)0x80690000 = 0;
	*(u32 *)(uintptr_t)0x80690004 = 0;
	*(u32 *)(uintptr_t)0x80690008 = 0x50000;
}

static void setup_mem1_heap(u32 cell_addr, u32 cell_size)
{
	setup_audio_heap();
	test_heap_cell = cell_addr;
	*(u32 *)(uintptr_t)OS_CURRENT_HEAP = 2;
	*(u32 *)(uintptr_t)(0x8065CC00u + 2 * 12 + 0) = HEAP_HI - HEAP_LO;
	*(u32 *)(uintptr_t)(0x8065CC00u + 2 * 12 + 4) = cell_addr;
	*(u32 *)(uintptr_t)(0x8065CC00u + 2 * 12 + 8) = 0;
	if (cell_addr) {
		*(u32 *)(uintptr_t)(cell_addr + 0) = 0;
		*(u32 *)(uintptr_t)(cell_addr + 4) = 0;
		*(u32 *)(uintptr_t)(cell_addr + 8) = cell_size;
	}
}

/* Verifies 0 store collisions, 0 leaked MEM1/MEM2 slots, exact mem1_base_n, and MEM1 pool exclusion. */
static int check_store_invariants(Engine *e)
{
	static u8 seen[STORES + MEM1_MAX_SLOTS];
	u32 total = STORES + e->mem1_n, i, ci, m1_base = 0, m1_caps = 0, m2_used = 0;
	u16 *track = t16(T_TRACK), *base = t16(T_BASE);
	memset(seen, 0, total);
	for (i = 0; i < e->tracked; i++) {
		u32 s = base[track[i]];
		if (s >= total || seen[s]) {
			printf("STORE INVARIANT: base[%u]=%u invalid or duplicate (seen=%u, total=%u)\n", track[i], s, s < total ? seen[s] : 99, total);
			return 0;
		}
		seen[s] = 1;
		if (s >= STORES)
			m1_base++;
		else
			m2_used++;
	}
	if (m1_base != e->mem1_base_n) {
		printf("STORE INVARIANT: mem1_base_n=%u != actual %u\n", e->mem1_base_n, m1_base);
		return 0;
	}
	for (ci = 0; ci < e->caps; ci++) {
		u32 slot = (e->cap_first + ci) % CAPS, r = e->cap[slot].first, cm1 = 0;
		while (r != NONE) {
			u32 s = t16(T_REC_STORE)[r];
			if (s >= total || seen[s]) {
				printf("STORE INVARIANT: rec %u store %u invalid or duplicate\n", r, s);
				return 0;
			}
			seen[s] = 2;
			if (s >= STORES) {
				m1_caps++;
				cm1++;
			} else {
				m2_used++;
			}
			r = t16(T_REC_NEXT)[r];
		}
		if (cm1 && !(m1s()->cap_has_m1 & (1u << slot))) {
			printf("STORE INVARIANT: cap[%u] has %u MEM1 stores but cap_has_m1 bit clear\n", slot, cm1);
			return 0;
		}
	}
	if (e->tracked && m1s()->base_cur >= e->tracked) {
		printf("STORE INVARIANT: base_cur=%u >= tracked=%u\n", m1s()->base_cur, e->tracked);
		return 0;
	}
	for (i = 0; i < e->free_stores; i++) {
		u32 s = t16(T_FREE)[i];
		if (s >= STORES || seen[s]) {
			printf("STORE INVARIANT: T_FREE[%u]=%u invalid or duplicate\n", i, s);
			return 0;
		}
		seen[s] = 3;
	}
	for (i = 0; i < e->mem1_free_n; i++) {
		u32 s = STORES + t16(T_MEM1_FREE)[i];
		if (s >= total || seen[s]) {
			printf("STORE INVARIANT: T_MEM1_FREE[%u]=%u invalid or duplicate\n", i, s - STORES);
			return 0;
		}
		seen[s] = 4;
	}
	if (m1_base + m1_caps + e->mem1_free_n != e->mem1_n) {
		printf("STORE INVARIANT: MEM1 leak! base %u + caps %u + free %u != %u\n", m1_base, m1_caps, e->mem1_free_n, e->mem1_n);
		return 0;
	}
	if (m2_used + e->free_stores != STORES) {
		printf("STORE INVARIANT: MEM2 leak! used %u + free %u != %u\n", m2_used, e->free_stores, STORES);
		return 0;
	}
	for (i = 0; i < total; i++) {
		if (!seen[i]) {
			printf("STORE INVARIANT: store %u missing (leaked)!\n", i);
			return 0;
		}
	}
	if (e->mem1_phys) {
		u32 p0 = e->mem1_phys >> 12, n = ((m1s()->end - MEM1) >> 12) - p0;
		if ((e->htab & 0xFFFF) || (host_hot & (HOT_SIZE - 1)) || (host_hot & 0x7FFFFFFF) < e->mem1_phys + ((u32)e->mem1_n << 12) ||
		    host_hot + HOT_SIZE > m1s()->end || e->htab < e->mem1_phys + ((u32)e->mem1_n << 12) ||
		    M2(e->htab) + 0x10000 > m1s()->end || (M2(e->htab) < host_hot + HOT_SIZE && M2(e->htab) + 0x10000 > host_hot)) {
			printf("the tables at %08x, the page table at %08x: not above the pool (%u pages from %08x), apart\n", host_hot, e->htab,
				e->mem1_n, e->mem1_phys);
			return 0;
		}
		for (i = 0; i < n; i++) {
			if (t8(T_CLASS)[p0 + i] != 0) {
				printf("STORE INVARIANT: MEM1 pool page %u has T_CLASS=%u\n", p0 + i, t8(T_CLASS)[p0 + i]);
				return 0;
			}
		}
	}
	return 1;
}

static int mem1_run_mini_game(Engine *e, Data *d, u32 cell_addr, u32 cell_size, u32 expect_slots, u32 expect_new_sz,
			      int call_reset, int keep_heap, u32 *out_phys)
{
	u8 req[64], *snap0 = malloc(MEM1_SIZE), *before = malloc(MEM1_SIZE);
	u32 list[2 * LIST_PAIRS], n, i;
	if (!keep_heap)
		setup_mem1_heap(cell_addr, cell_size);
	else
		setup_audio_heap();
	*(u8 *)(uintptr_t)0x80479D30 = 8;
	*(u8 *)(uintptr_t)0x80479D33 = 2;
	rb_frame(e, WRAPPER_AT, d, 0);
	if (!e->active || e->mem1_n != expect_slots || t32(T_MEM1_STAT)[0] != expect_slots) {
		printf("mem1 lifecycle: expected %u slots, got mem1_n=%u stat=%u active=%u\n", expect_slots, e->mem1_n,
			t32(T_MEM1_STAT)[0], e->active);
		free(snap0); free(before);
		return 1;
	}
	if (cell_addr && *(u32 *)(uintptr_t)(cell_addr + 8) != expect_new_sz) {
		printf("mem1 lifecycle: cell size=%08x, expected %08x\n", *(u32 *)(uintptr_t)(cell_addr + 8), expect_new_sz);
		free(snap0); free(before);
		return 1;
	}
	if (out_phys)
		*out_phys = e->mem1_phys;
	memcpy(list, t32(T_LIST), sizeof(list));
	memset(saved, 0, MEM1_SIZE);
	for (n = 0; n < 4; n++)
		memset(saved + list[2 * n] - MEM1, 1, list[2 * n + 1] - list[2 * n]);
	for (n = 8; list[n]; n += 2)
		memset(saved + list[n] - MEM1, 0, list[n + 1] - list[n]);
	if (expect_slots) {
		u32 lo = MEM1 | e->mem1_phys, hi = lo + (expect_slots << 12);
		for (i = lo; i < hi; i += 4096) {
			if (saved[i - MEM1] || t8(T_CLASS)[(i - MEM1) >> 12]) {
				printf("mem1 lifecycle: pool page %08x not excluded!\n", i);
				free(snap0); free(before);
				return 1;
			}
		}
	}
	/* Capture 4 frames, then load frame 3 (2-deep target) and verify byte-identical restore + store invariants */
	for (i = 1; i <= 4; i++) {
		rb_frame(e, WRAPPER_AT, d, 0);
		play_frame(list);
		slippi_capture((s32)i, 0);
		ssrb(req, 0xB1, (s32)i);
		rb_exi(e, req, 33, 1);
		if (i == 3)
			memcpy(snap0, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	}
	play_frame(list);
	slippi_load(3, 5, 4, 2);
	memcpy(before, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	ssrb(req, 0xB2, 3);
	rb_exi(e, req, 33, 1);
	if (!check_load(3, before, snap0, req + 5) || !check_store_invariants(e)) {
		free(snap0); free(before);
		return 1;
	}
	if (expect_slots == 0 && (t32(T_MEM1_STAT)[1] != 0 || t32(T_MEM1_STAT)[2] != 0)) {
		printf("mem1 lifecycle: 0-slot fallback used MEM1 (%u/%u)\n", t32(T_MEM1_STAT)[1], t32(T_MEM1_STAT)[2]);
		free(snap0); free(before);
		return 1;
	}
	if (expect_slots > 0 && (t32(T_MEM1_STAT)[1] == 0 || t32(T_MEM1_STAT)[2] == 0)) {
		printf("mem1 lifecycle: %u-slot game had 0 MEM1 hits (%u/%u)\n", expect_slots, t32(T_MEM1_STAT)[1], t32(T_MEM1_STAT)[2]);
		free(snap0); free(before);
		return 1;
	}
	if (call_reset) {
		rb_heaps_reset(e);
		if (e->mem1_n || *(u32 *)(uintptr_t)(cell_addr + 8) != expect_new_sz) {	/* (a heap that is gone: not written) */
			printf("mem1 lifecycle: rb_heaps_reset left %u pages, or wrote the heap\n", e->mem1_n);
			free(snap0); free(before);
			return 1;
		}
	}
	/* End game (!in_game) */
	*(u8 *)(uintptr_t)0x80479D33 = 1;
	rb_frame(e, WRAPPER_AT, d, 0);
	/* (its heap still there: whole again) */
	if (e->mem1_n || *(u32 *)(uintptr_t)(cell_addr + 8) != (call_reset ? expect_new_sz : cell_size)) {
		printf("mem1 lifecycle: at the game's end %u pages, the cell of %x\n", e->mem1_n, *(u32 *)(uintptr_t)(cell_addr + 8));
		free(snap0); free(before);
		return 1;
	}
	free(snap0);
	free(before);
	return 0;
}

static int test_mem1_lifecycle(Engine *e, Data *d)
{
	u32 phys1 = 0, phys2 = 0, phys3 = 0;
	/* End main test game first cleanly */
	rb_heaps_reset(e);
	*(u8 *)(uintptr_t)0x80479D33 = 1;
	rb_frame(e, WRAPPER_AT, d, 0);

	/* 1. Tight free cell (< 512 KiB reserve -> 0 slots, 100% MEM2 fallback, cell size untouched) */
	if (mem1_run_mini_game(e, d, 0x80F00000u, 0x70000u, 0, 0x70000u, 1, 0, NULL))
		return 1;
	/* 2. Medium free cell (1,380 KiB -> 160 slots, the tables and the page table above them, cell shrunk to 0x80000) */
	if (mem1_run_mini_game(e, d, 0x80F00000u, 0x159000u, 160, 0x80000u, 1, 0, NULL))
		return 1;
	/* 3. Large free cell (3.0 MiB -> capped at 512 slots, the page table and the tables above them, cell shrunk to 0xD0000), NO rb_heaps_reset */
	if (mem1_run_mini_game(e, d, 0x80EC0000u, 0x300000u, 512, 0xD0000u, 0, 0, &phys1))
		return 1;
	/* 4. The same heap again: whole after game 3, so the same pool from it (the cell not shrunk twice), then rb_heaps_reset */
	if (mem1_run_mini_game(e, d, 0x80EC0000u, 0x300000u, 512, 0xD0000u, 1, 1, &phys2))
		return 1;
	if (phys1 != phys2) {
		printf("mem1 lifecycle: same-heap reuse changed phys (%08x -> %08x)\n", phys1, phys2);
		return 1;
	}
	/* 5. Fresh heap after rb_heaps_reset: re-discovers a different cell cleanly (208 slots) */
	if (mem1_run_mini_game(e, d, 0x80F40000u, 0x180000u, 208, 0x80000u, 1, 0, &phys3))
		return 1;
	if (phys3 != (0x80FC0000u & 0x3FFFFFFFu)) {
		printf("mem1 lifecycle: post-reset phys=%08x, expected %08x\n", phys3, 0x80FC0000u & 0x3FFFFFFFu);
		return 1;
	}
	printf("mem1 lifecycle: tight(0/fallback), medium(160), large(512 cap), same heap again(whole, then the same 512), rb_heaps_reset(re-discover 208): ok\n");
	return 0;
}

/* Realistic Melee hot-set rollback stress test: 160 hot pages written every frame + 15 random cold pages,
 * with active depth 1-2 rollbacks (matching 70-85 ms netplay). Verifies byte-identical full-memory restores,
 * 0 leaked MEM1 slots, 0 store collisions, and >70% MEM1 load hit rate! */
static int test_mem1_hot_stress(Engine *e, Data *d)
{
	u8 req[64], *before = malloc(MEM1_SIZE);
	u32 list[2 * LIST_PAIRS], hot_pages[160], n, i, nhot = 0, loads = 0;
	int step, f = 1, hs = 0;
	u8 *hsnap[CAPS];
	s32 hframe[CAPS];
	for (i = 0; i < CAPS; i++)
		hsnap[i] = malloc(MEM1_SIZE);
	setup_mem1_heap(0x80EC0000u, 0x300000u);	/* 512 MEM1 slots */
	*(u8 *)(uintptr_t)0x80479D30 = 8;
	*(u8 *)(uintptr_t)0x80479D33 = 2;
	rb_frame(e, WRAPPER_AT, d, 0);
	if (!e->active || e->mem1_n != MEM1_MAX_SLOTS || !check_store_invariants(e)) {
		printf("mem1 hot: startup failed (mem1_n=%u)\n", e->mem1_n);
		return 1;
	}
	memcpy(list, t32(T_LIST), sizeof(list));
	memset(saved, 0, MEM1_SIZE);
	for (n = 0; n < 4; n++)
		memset(saved + list[2 * n] - MEM1, 1, list[2 * n + 1] - list[2 * n]);
	for (n = 8; list[n]; n += 2)
		memset(saved + list[n] - MEM1, 0, list[n + 1] - list[n]);
	/* Pick 160 hot whole pages from region 3 (the scene heap, below our MEM1 pool) */
	for (i = (HEAP_LO - MEM1) >> 12; i < ((0x80EC0000u - MEM1) >> 12) && nhot < 160; i++)
		if (t8(T_CLASS)[i] == 1 && (MEM1 + (i << 12)) > HEAP_LO + 0x4000)
			hot_pages[nhot++] = MEM1 + (i << 12);
	for (step = 0; step < 240; step++) {
		/* Write every hot page + 15 random pages */
		rb_frame(e, WRAPPER_AT, d, 0);
		for (i = 0; i < nhot; i++)
			game_write(hot_pages[i] + rnd(4080), 8);
		for (i = 0; i < 15; i++) {
			u32 r = rnd(4), lo = list[2 * r], hi = list[2 * r + 1];
			game_write(lo + rnd(hi - lo), 4);
		}
		slippi_predicting(f - 1);
		slippi_capture(f, 0);
		ssrb(req, 0xB1, f);
		rb_exi(e, req, 33, 1);
		if (hs == CAPS) {
			u8 *old = hsnap[0];
			memmove(hsnap, hsnap + 1, sizeof(hsnap[0]) * (CAPS - 1));
			memmove(hframe, hframe + 1, sizeof(hframe[0]) * (CAPS - 1));
			hsnap[CAPS - 1] = old;
			hs--;
		}
		memcpy(hsnap[hs], (void *)(uintptr_t)MEM1, MEM1_SIZE);
		hframe[hs++] = f;
		if (hs >= 3 && rnd(4) == 0) {
			/* 1-frame or 2-frame rollback (loads hsnap[hs-1] or hsnap[hs-2]) */
			int depth = 1 + (int)rnd(2);
			int s = hs - depth;
			s32 at = hframe[s];
			for (i = 0; i < nhot; i++)
				game_write(hot_pages[i] + rnd(4080), 8);
			slippi_load(at, f + 1, at + 1, at - 1);
			memcpy(before, (void *)(uintptr_t)MEM1, MEM1_SIZE);
			ssrb(req, 0xB2, at);
			rb_exi(e, req, 33, 1);
			loads++;
			if (!check_load(at, before, hsnap[s], req + 5) || !check_store_invariants(e)) {
				printf("mem1 hot: load failed at step %d frame %d\n", step, (int)at);
				return 1;
			}
			hs = s + 1;
			/* Re-run frames at+1 .. f inside rollback pass */
			{
				s32 rf;
				for (rf = at + 1; rf <= f; rf++) {
					u32 cap0 = e->captures;
					rb_frame(e, WRAPPER_AT, d, 0);
					for (i = 0; i < nhot; i++)
						game_write(hot_pages[i] + rnd(4080), 8);
					slippi_capture(rf, f);
					ssrb(req, 0xB1, rf);
					rb_exi(e, req, 33, 1);
					if (e->captures != cap0) {
						if (hs == CAPS) {
							u8 *old = hsnap[0];
							memmove(hsnap, hsnap + 1, sizeof(hsnap[0]) * (CAPS - 1));
							memmove(hframe, hframe + 1, sizeof(hframe[0]) * (CAPS - 1));
							hsnap[CAPS - 1] = old;
							hs--;
						}
						memcpy(hsnap[hs], (void *)(uintptr_t)MEM1, MEM1_SIZE);
						hframe[hs++] = rf;
					}
				}
			}
		}
		f++;
	}
	{
		u32 m1_slots = m1s()->slots, m1_cap = m1s()->cap, m1_ld = m1s()->ld, m1_recl = m1s()->recl;
		double hit_pct = e->load_pages ? (100.0 * m1_ld / e->load_pages) : 0.0;
		printf("mem1 hot stress: %u loads, slots %u, cap %u/%u (%.1f%%), ld %u/%u (%.1f%%), recl %u, 0 leaks\n",
			loads, m1_slots, m1_cap, e->cap_pages, e->cap_pages ? 100.0 * m1_cap / e->cap_pages : 0.0,
			m1_ld, e->load_pages, hit_pct, m1_recl);
		if (!check_store_invariants(e) || hit_pct < 70.0) {
			printf("mem1 hot stress: FAILED (hit_pct=%.1f%%)\n", hit_pct);
			return 1;
		}
	}
	rb_heaps_reset(e);
	*(u8 *)(uintptr_t)0x80479D33 = 1;
	rb_frame(e, WRAPPER_AT, d, 0);
	for (i = 0; i < CAPS; i++)
		free(hsnap[i]);
	free(before);
	return 0;
}

/* The same at 100 ms: every pass loads the first frame that ran with a predicted input and runs 4 loops, 3 of them
 * captured, and the idle time between keeps the next one's copies in MEM1 (mem1_wanted): what part of the pages
 * loaded comes from MEM1. ODB_SAVESTATE_FRAME as Slippi keeps it. */
static int mem1_run_deep_case(Engine *e, Data *d, u32 cell_addr, u32 cell_size, u32 slots, u32 hot, double least)
{
	u8 req[64], *before = malloc(MEM1_SIZE), *snap[4];
	u32 hot_pages[200], i, nhot = 0, rng_save = rng, step, it;
	s32 f = 1, k;
	double pct;
	rng = 12345;
	for (i = 0; i < 4; i++)
		snap[i] = malloc(MEM1_SIZE);
	setup_mem1_heap(cell_addr, cell_size);
	*(u8 *)(uintptr_t)0x80479D30 = 8;
	*(u8 *)(uintptr_t)0x80479D33 = 2;
	rb_frame(e, WRAPPER_AT, d, 0);
	if (!e->active || e->mem1_n != slots) {
		printf("mem1 deep(%u): %u slots\n", slots, e->mem1_n);
		return 1;
	}
	for (i = (HEAP_LO - MEM1) >> 12; i < ((cell_addr - MEM1) >> 12) && nhot < hot; i++)
		if (t8(T_CLASS)[i] == 1 && (MEM1 + (i << 12)) > HEAP_LO + 0x4000)
			hot_pages[nhot++] = MEM1 + (i << 12);
	for (step = 0; step < 200; step++, f++) {
		s32 at = f - 3;
		if (at >= 1) {	/* (snap[k]: the state of frame at + k) */
			for (i = 0; i < nhot; i++)
				game_write(hot_pages[i] + rnd(4080), 8);
			slippi_load(at, f, at + 1, at - 1);
			memcpy(before, (void *)(uintptr_t)MEM1, MEM1_SIZE);
			ssrb(req, 0xB2, at);
			rb_exi(e, req, 33, 1);
			if (!check_load(at, before, snap[0], req + 5) || !check_store_invariants(e)) {
				printf("mem1 deep(%u): the load of frame %d\n", slots, (int)at);
				return 1;
			}
		}
		for (k = at >= 1 ? at + 1 : f; k <= f; k++) {
			rb_frame(e, WRAPPER_AT, d, 0);
			for (i = 0; i < nhot; i++)
				game_write(hot_pages[i] + rnd(4080), 8);
			slippi_capture(k, at >= 1 ? f : 0);
			ssrb(req, 0xB1, k);
			rb_exi(e, req, 33, 1);
			memcpy(snap[at >= 1 ? k - at - 1 : k - 1], (void *)(uintptr_t)MEM1, MEM1_SIZE);
		}
		slippi_predicting(at >= 1 ? at + 1 : 1);
		e->busy = 0;
		for (it = 0; it < 24 && !m1s()->idle_done; it++)
			mem1_idle_reclaim(e);
		if (!check_store_invariants(e))
			return 1;
	}
	slippi_predicting(0);
	pct = 100.0 * m1s()->ld / e->load_pages;
	printf("mem1 deep(%u slots, %u pages a frame): %.1f%% of the pages loaded from MEM1, %u copies moved a frame\n", slots, hot + e->low,
		pct, m1s()->recl / step);
	rb_heaps_reset(e);
	*(u8 *)(uintptr_t)0x80479D33 = 1;
	rb_frame(e, WRAPPER_AT, d, 0);
	for (i = 0; i < 4; i++)
		free(snap[i]);
	free(before);
	rng = rng_save;
	return pct < least;
}

/* Realistic 72-85 ms 2-deep/3-deep heavy-set benchmark (185 hot pages/capture, both 512 and 224 slots):
 * exercises restore-aware eviction, O(1) rotating base/capture cursors, bounded calm-frame capture reclaim
 * (<= MEM1_RECLAIM_CALM_MAX), and idle-time headroom reclaim via rb_idle() with safety-guard checks. */
static int mem1_run_eviction_case(Engine *e, Data *d, u32 cell_addr, u32 cell_size, u32 expect_slots, int use_idle,
				  double *out_hit_pct, double *out_calm_avg, u32 *out_calm_max)
{
	u8 req[64], *before = malloc(MEM1_SIZE);
	u32 list[2 * LIST_PAIRS], hot_pages[190], n, i, nhot = 0, loads = 0;
	u32 calm_frames = 0, calm_recl_sum = 0, calm_recl_max = 0, idle_recl_sum = 0;
	int step, f = 1, hs = 0, burst = 0;
	u8 *hsnap[CAPS];
	s32 hframe[CAPS];
	u32 rng_save = rng;
	rng = 12345;
	for (i = 0; i < CAPS; i++)
		hsnap[i] = malloc(MEM1_SIZE);
	setup_mem1_heap(cell_addr, cell_size);
	*(u8 *)(uintptr_t)0x80479D30 = 8;
	*(u8 *)(uintptr_t)0x80479D33 = 2;
	rb_frame(e, WRAPPER_AT, d, 0);
	if (!e->active || e->mem1_n != expect_slots || !check_store_invariants(e)) {
		printf("mem1 bench(%u): startup failed (mem1_n=%u)\n", expect_slots, e->mem1_n);
		return 1;
	}
	memcpy(list, t32(T_LIST), sizeof(list));
	memset(saved, 0, MEM1_SIZE);
	for (n = 0; n < 4; n++)
		memset(saved + list[2 * n] - MEM1, 1, list[2 * n + 1] - list[2 * n]);
	for (n = 8; list[n]; n += 2)
		memset(saved + list[n] - MEM1, 0, list[n + 1] - list[n]);
	/* 172 hot heap pages + e->low (~14) = ~186 hot pages/capture (matches Melee IC/Peach 185-195p) */
	for (i = (HEAP_LO - MEM1) >> 12; i < ((cell_addr - MEM1) >> 12) && nhot < 172; i++)
		if (t8(T_CLASS)[i] == 1 && (MEM1 + (i << 12)) > HEAP_LO + 0x4000)
			hot_pages[nhot++] = MEM1 + (i << 12);
	for (step = 0; step < 300; step++) {
		int do_rb = 0;
		if (hs >= 4) {
			if (burst > 0) {
				do_rb = 1;
				burst--;
			} else if (rnd(100) < 25) {
				do_rb = 1;
				burst = (int)rnd(3);
			}
		}
		if (!do_rb) {
			u32 r0 = m1s()->recl, rc;
			rb_frame(e, WRAPPER_AT, d, 0);
			for (i = 0; i < nhot; i++)
				game_write(hot_pages[i] + rnd(4080), 8);
			slippi_predicting(f - 1);
			slippi_capture(f, 0);
			ssrb(req, 0xB1, f);
			rb_exi(e, req, 33, 1);
			rc = m1s()->recl - r0;
			calm_frames++;
			calm_recl_sum += rc;
			if (rc > calm_recl_max)
				calm_recl_max = rc;
			if (hs == CAPS) {
				u8 *old = hsnap[0];
				memmove(hsnap, hsnap + 1, sizeof(hsnap[0]) * (CAPS - 1));
				memmove(hframe, hframe + 1, sizeof(hframe[0]) * (CAPS - 1));
				hsnap[CAPS - 1] = old;
				hs--;
			}
			memcpy(hsnap[hs], (void *)(uintptr_t)MEM1, MEM1_SIZE);
			hframe[hs++] = f;
			if (use_idle) {
				if (step == 10) {
					u32 g0 = m1s()->recl;
					e->busy = 1;
					mem1_idle_reclaim(e);
					e->busy = 0;
					if (m1s()->recl != g0) {
						printf("mem1 bench(%u): mem1_idle_reclaim bypassed safety guard (+%u)!\n", expect_slots, m1s()->recl - g0);
						return 1;
					}
				}
				e->busy = 0;
				{
					u32 ir0 = m1s()->recl, it;
					for (it = 0; it < 20 && !m1s()->idle_done; it++)
						mem1_idle_reclaim(e);
					idle_recl_sum += m1s()->recl - ir0;
				}
			}
			f++;
		} else {
			/* Real Slippi 77ms RTT: 80% 2-deep (load f-2), 20% 3-deep (load f-3); fall back 1 if skipped */
			int depth = rnd(100) < 80 ? 2 : 3;
			s32 want_f = f - depth;
			int s = hs - 1;
			while (s > 0 && hframe[s] > want_f)
				s--;
			{
				s32 at = hframe[s];
				for (i = 0; i < nhot; i++)
					game_write(hot_pages[i] + rnd(4080), 8);
				slippi_load(at, f, at + 1, at - 1);
				memcpy(before, (void *)(uintptr_t)MEM1, MEM1_SIZE);
				ssrb(req, 0xB2, at);
				rb_exi(e, req, 33, 1);
				loads++;
				if (!check_load(at, before, hsnap[s], req + 5) || !check_store_invariants(e)) {
					printf("mem1 bench(%u): load failed at step %d frame %d\n", expect_slots, step, (int)at);
					return 1;
				}
				hs = s + 1;
				{
					s32 rf;
					for (rf = at + 1; rf <= f; rf++) {
						u32 cap0 = e->captures;
						rb_frame(e, WRAPPER_AT, d, 0);
						for (i = 0; i < nhot; i++)
							game_write(hot_pages[i] + rnd(4080), 8);
						slippi_capture(rf, f);
						ssrb(req, 0xB1, rf);
						rb_exi(e, req, 33, 1);
						if (e->captures != cap0) {
							if (hs == CAPS) {
								u8 *old = hsnap[0];
								memmove(hsnap, hsnap + 1, sizeof(hsnap[0]) * (CAPS - 1));
								memmove(hframe, hframe + 1, sizeof(hframe[0]) * (CAPS - 1));
								hsnap[CAPS - 1] = old;
								hs--;
							}
							memcpy(hsnap[hs], (void *)(uintptr_t)MEM1, MEM1_SIZE);
							hframe[hs++] = rf;
						}
					}
				}
			}
			if (use_idle) {
				e->busy = 0;
				slippi_predicting(f - 1);
				{
					u32 ir0 = m1s()->recl, it;
					for (it = 0; it < 20 && !m1s()->idle_done; it++)
						mem1_idle_reclaim(e);
					idle_recl_sum += m1s()->recl - ir0;
				}
			}
			f++;
		}
	}
	{
		double hit_pct = e->load_pages ? (100.0 * m1s()->ld / e->load_pages) : 0.0;
		double calm_avg = calm_frames ? (double)calm_recl_sum / calm_frames : 0.0;
		printf("mem1 bench(%u slots, %s): %u loads, ld %u/%u (%.1f%%), calm_recl %.1f/f (max %u), idle_recl %u, 0 leaks\n",
			expect_slots, use_idle ? "after" : "before", loads, m1s()->ld, e->load_pages, hit_pct,
			calm_avg, calm_recl_max, idle_recl_sum);
		if (!check_store_invariants(e))
			return 1;
		*out_hit_pct = hit_pct;
		*out_calm_avg = calm_avg;
		*out_calm_max = calm_recl_max;
	}
	rb_heaps_reset(e);
	*(u8 *)(uintptr_t)0x80479D33 = 1;
	rb_frame(e, WRAPPER_AT, d, 0);
	for (i = 0; i < CAPS; i++)
		free(hsnap[i]);
	free(before);
	rng = rng_save;
	return 0;
}

/* Each pool's loads before and after the eviction's change, and passes as deep as they get. `which`: a bit a case */
static int bench_pair(Engine *e, Data *d, u32 cell, u32 size, u32 slots, double gain, double least, double most_reclaimed)
{
	double hit_b, hit_a, cr_b, cr_a;
	u32 cm_b, cm_a;
	if (mem1_run_eviction_case(e, d, cell, size, slots, 0, &hit_b, &cr_b, &cm_b) ||
	    mem1_run_eviction_case(e, d, cell, size, slots, 1, &hit_a, &cr_a, &cm_a))
		return 1;
	if (hit_a <= hit_b + gain || hit_a < least || cr_a >= cr_b * most_reclaimed) {
		printf("mem1 bench(%u): FAILED before(%.1f%%, %.1f/f) -> after(%.1f%%, %.1f/f)\n", slots, hit_b, cr_b, hit_a, cr_a);
		return 1;
	}
	return 0;
}

static int test_mem1_eviction_bench(Engine *e, Data *d, u32 which)
{
	return ((which & 1) && bench_pair(e, d, 0x80EC0000u, 0x300000u, 512, 10.0, 75.0, 0.5)) ||
	       ((which & 2) && bench_pair(e, d, 0x80F00000u, 0x190000u, 224, 0.0, 0.0, 1.0)) ||
	       ((which & 4) && mem1_run_deep_case(e, d, 0x80EC0000u, 0x300000u, 512, 125, 90)) ||
	       ((which & 8) && mem1_run_deep_case(e, d, 0x80EC0000u, 0x300000u, 512, 172, 90)) ||
	       ((which & 16) && mem1_run_deep_case(e, d, 0x80F00000u, 0x159000u, 160, 100, 90));
}

/* ---- the game's heap runs out: the pool's pages go back to it (rb_heap_short) ----------------
 *
 * A game that allocates and frees on the heap the pool was cut from, by the SDK's own rules, in frames
 * played, rolled back and run again. Beside it the same heap with no pool cut from it (gb_ref): every
 * block must be where it would have been, and there must be no memory only when there would have been none
 * then. After every load each byte is the frame's, the pages given back since included: as they were when
 * they were given, and in the free list. */

#define GB_HD (0x8065CC00u + 2 * 12)	/* the heap's descriptor (setup_mem1_heap) */
#define GB_TAB (HEAP_LO + 0x8000u)	/* the game's own list of its blocks: how many, then the address and size of each */
#define GB_MOST 500
#define GB_ROUNDS 3

/* A word of the game's memory (img null), or of a copy of it */
static u32 gb_rd(const u8 *img, u32 a) { return img ? *(const u32 *)(img + (a - MEM1)) : rd32(a); }
static void gb_wr(u8 *img, u32 a, u32 v)
{
	if (img)
		*(u32 *)(img + (a - MEM1)) = v;
	else
		host_w32(a, v);
}

/* DLInsert (0x80343E44): a cell into a free list in order of address, one with those it touches */
static u32 gb_insert(u8 *img, u32 list, u32 cell)
{
	u32 next = list, prev = 0;
	while (next && cell > next) {
		prev = next;
		next = gb_rd(img, next + 4);
	}
	gb_wr(img, cell + 4, next);
	gb_wr(img, cell, prev);
	if (next) {
		gb_wr(img, next, cell);
		if (cell + gb_rd(img, cell + 8) == next) {
			gb_wr(img, cell + 8, gb_rd(img, cell + 8) + gb_rd(img, next + 8));
			next = gb_rd(img, next + 4);
			gb_wr(img, cell + 4, next);
			if (next)
				gb_wr(img, next, cell);
		}
	}
	if (!prev)
		return cell;
	gb_wr(img, prev + 4, cell);
	if (prev + gb_rd(img, prev + 8) == cell) {
		gb_wr(img, prev + 8, gb_rd(img, prev + 8) + gb_rd(img, cell + 8));
		gb_wr(img, prev + 4, next);
		if (next)
			gb_wr(img, next, prev);
	}
	return list;
}

u32 host_dl_insert(u32 list, u32 cell)
{
	over_tables(cell);	/* (its first two words) */
	return gb_insert(0, list, cell);
}

static u32 gb_extract(u8 *img, u32 list, u32 cell)
{
	u32 prev = gb_rd(img, cell), next = gb_rd(img, cell + 4);
	if (next)
		gb_wr(img, next, prev);
	if (!prev)
		return next;
	gb_wr(img, prev + 4, next);
	return list;
}

/* OSAllocFromHeap (0x80343EF0) in two halves: the first free cell of `want` bytes or more, then its taking.
 * Returns the bytes taken. */
static u32 gb_find(const u8 *img, u32 want)
{
	u32 cell = gb_rd(img, GB_HD + 4);
	while (cell && (s32)want > (s32)gb_rd(img, cell + 8))
		cell = gb_rd(img, cell + 4);
	return cell;
}

static u32 gb_take(u8 *img, u32 cell, u32 want)
{
	u32 size = gb_rd(img, cell + 8), left = size - want, rest = cell + want, prev = gb_rd(img, cell), next = gb_rd(img, cell + 4);
	if (left < 64) {
		gb_wr(img, GB_HD + 4, gb_extract(img, gb_rd(img, GB_HD + 4), cell));
	} else {
		size = want;
		gb_wr(img, cell + 8, want);
		gb_wr(img, rest + 8, left);
		gb_wr(img, rest, prev);
		gb_wr(img, rest + 4, next);
		if (next)
			gb_wr(img, next, rest);
		gb_wr(img, prev ? prev + 4 : GB_HD + 4, rest);
	}
	next = gb_rd(img, GB_HD + 8);
	gb_wr(img, cell + 4, next);
	gb_wr(img, cell, 0);
	if (next)
		gb_wr(img, next, cell);
	gb_wr(img, GB_HD + 8, cell);
	return size;
}

static void gb_release(u8 *img, u32 cell)	/* OSFreeToHeap (0x80343FEC) */
{
	gb_wr(img, GB_HD + 8, gb_extract(img, gb_rd(img, GB_HD + 8), cell));
	gb_wr(img, GB_HD + 4, gb_insert(img, gb_rd(img, GB_HD + 4), cell));
}

/* The frames captured, as the engine should have them: memory, the heap with no pool, and where the pool began.
 * What a page given back since held then is not asked of a load, but what it held when it was given (gb_short). */
static struct { u8 *mem, *ref; s32 frame; u32 edge; } gb_snap[CAPS];
static int gb_snaps, gb_heavy;
static u8 *gb_ref, *gb_want, *gb_before;
static u32 gb_lo, gb_hi;	/* the heap: one free cell at the game's start */
static struct { u32 games, gives, nulls, blocks, loads, across, across2, again, retired, tracked; } gb_n;

static u32 gb_edge(const Engine *e) { return e->mem1_phys ? MEM1 | e->mem1_phys : gb_hi; }

/* Copies made by hand where the engine drops captures for room */
static void gb_drop(Engine *e)
{
	while (gb_snaps > (int)e->caps) {
		u8 *mem = gb_snap[0].mem, *ref = gb_snap[0].ref;
		memmove(gb_snap, gb_snap + 1, sizeof(gb_snap[0]) * (CAPS - 1));
		gb_snap[CAPS - 1].mem = mem;
		gb_snap[CAPS - 1].ref = ref;
		gb_snaps--;
		gb_n.retired++;
	}
}

/* alloc_short.s: 1 look again, 0 no memory, -1 wrong */
static int gb_short(Engine *e)
{
	u32 n = e->mem1_n, c = n < MEM1_GIVE ? n : MEM1_GIVE, lo = gb_edge(e), gives = m1s()->gives, next;
	int i;
	if (rb_heap_short(e, GB_HD - 12)) {	/* (another heap out of memory: not ours to help) */
		printf("give back: pages given to another heap\n");
		return -1;
	}
	if (!rb_heap_short(e, GB_HD)) {
		if (n || e->mem1_phys || m1s()->gives != gives) {
			printf("give back: none given with %u left (or the tables' place)\n", n);
			return -1;
		}
		return 0;
	}
	next = n ? lo + (c << 12) : gb_hi;	/* (last, the tables' own place) */
	if (lo == gb_hi || e->mem1_n != n - c || gb_edge(e) != next || m1s()->gives != gives + 1) {
		printf("give back: %u of %u pages, %u left, from %08x to %08x\n", c, n, e->mem1_n, lo, gb_edge(e));
		return -1;
	}
	gb_n.gives++;
	memset(saved + (lo - MEM1), 1, next - lo);	/* (the game's from here on: the heap's last page in part too) */
	if (gb_heavy)
		gb_drop(e);
	if (gb_snaps != (int)e->caps) {
		printf("give back: %u captures of %d left\n", e->caps, gb_snaps);
		return -1;
	}
	for (i = 0; i < gb_snaps; i++) {	/* (the first page's as saved before it became a free cell) */
		memcpy(gb_snap[i].mem + (lo - MEM1), (void *)(uintptr_t)lo, next - lo);
		memcpy(gb_snap[i].mem + (lo - MEM1), (void *)(uintptr_t)M2(store_phys(e, t16(T_BASE)[(lo - MEM1) >> 12])), 12);
	}
	return 1;
}

/* The game asks for memory: its address, 0 none, 1 wrong */
static u32 gb_alloc(Engine *e, u32 size)
{
	u32 want = (size + 63) & ~31u, cell, ref;
	while (!(cell = gb_find(0, want))) {
		int again = gb_short(e);
		if (again < 0)
			return 1;
		if (!again)
			break;
	}
	ref = gb_find(gb_ref, want);
	if (cell != ref) {
		printf("give back: a block of %u at %08x, with no pool at %08x\n", want, cell, ref);
		return 1;
	}
	if (!cell)
		return 0;
	/* (a cell's last bytes go with it when they are under 64: at the pool's edge, up to 32 more than with no pool) */
	gb_take(gb_ref, cell, gb_take(0, cell, want));
	gb_n.blocks++;
	return cell + 32;
}

/* The heap in one piece: cells in order, linked both ways, no two that touch, every byte in one list or the
 * other; and the free ones those of the heap with no pool, less the pool */
static int gb_heap_ok(const Engine *e)
{
	u32 cell, ref = gb_rd(gb_ref, GB_HD + 4), prev = 0, sum = 0, n = 0, end = 0, edge = gb_edge(e);
	for (cell = rd32(GB_HD + 4); cell; prev = cell, end = cell + rd32(cell + 8), cell = rd32(cell + 4)) {
		u32 size = rd32(cell + 8), rsize = ref ? gb_rd(gb_ref, ref + 8) : 0;
		if (cell < gb_lo || cell + size > edge || rd32(cell) != prev || (prev && cell <= end) || ++n > 4096) {
			printf("give back: the free list is broken at %08x (size %x, after %08x)\n", cell, size, prev);
			return 0;
		}
		if (ref != cell || (ref + rsize < edge ? rsize : edge - ref) != size) {
			printf("give back: a free cell at %08x of %x, with no pool at %08x of %x\n", cell, size, ref, rsize);
			return 0;
		}
		ref = gb_rd(gb_ref, ref + 4);
		sum += size;
	}
	if (ref && ref < edge) {
		printf("give back: the free cell at %08x is missing\n", ref);
		return 0;
	}
	for (cell = rd32(GB_HD + 8), prev = 0; cell; prev = cell, cell = rd32(cell + 4)) {
		if (cell < gb_lo || cell >= edge || rd32(cell) != prev || ++n > 8192) {
			printf("give back: the blocks' list is broken at %08x\n", cell);
			return 0;
		}
		sum += rd32(cell + 8);
	}
	if (sum != edge - gb_lo) {
		printf("give back: %x bytes in the heap's lists, of %x\n", sum, edge - gb_lo);
		return 0;
	}
	return 1;
}

/* A frame of the game: some blocks freed, some asked for (more than freed while `grow`), and writes in them
 * and elsewhere */
static int gb_frame(Engine *e, const u32 *list, int grow)
{
	u32 n = rd32(GB_TAB), i, k;
	for (k = rnd(grow ? 2 : 4); k && n; k--) {
		i = rnd(n--);
		gb_release(gb_ref, rd32(GB_TAB + 8 + i * 8) - 32);
		gb_release(0, rd32(GB_TAB + 8 + i * 8) - 32);
		host_w32(GB_TAB + 8 + i * 8, rd32(GB_TAB + 8 + n * 8));
		host_w32(GB_TAB + 12 + i * 8, rd32(GB_TAB + 12 + n * 8));
	}
	for (k = rnd(grow ? 5 : 4); k && n < GB_MOST; k--) {
		u32 size = rnd(3) ? 1 + rnd(3000) : rnd(20) ? 4096 + rnd(30000) : 100000 + rnd(700000), at = gb_alloc(e, size);
		if (at == 1)
			return 0;
		if (!at) {	/* (the game stops here, with or without a pool; this one goes on without) */
			gb_n.nulls++;
			if (e->mem1_n) {
				printf("give back: no memory with %u pages in the pool\n", e->mem1_n);
				return 0;
			}
			continue;
		}
		host_w32(GB_TAB + 8 + n * 8, at);
		host_w32(GB_TAB + 12 + n * 8, size);
		n++;
		game_write(at, size < 64 ? size : 64);
		game_write(at + size - 1, 1);
	}
	host_w32(GB_TAB, n);
	for (k = 10 + rnd(30) + (gb_heavy ? 600 : 0); k && n; k--) {
		i = rnd(n);
		game_write(rd32(GB_TAB + 8 + i * 8) + rnd(rd32(GB_TAB + 12 + i * 8)), 1);
	}
	for (k = 20 + rnd(60); k; k--) {
		u32 r = rnd(4), at = r == 3 ? HEAP_LO + 0x10000 + rnd(gb_lo - HEAP_LO - 0x10000) : list[2 * r] + rnd(list[2 * r + 1] - list[2 * r]);
		if (at < 0x8065C000u || at >= 0x8071B000u)	/* (not the heaps' descriptors) */
			game_write(at, 1);
	}
	return 1;
}

static int gb_capture(Engine *e, u8 *req, s32 frame)
{
	slippi_capture(frame, 0);
	ssrb(req, 0xB1, frame);
	rb_exi(e, req, 33, 1);
	if (gb_snaps == CAPS || gb_heavy) {
		int caps = e->caps;
		e->caps--;	/* (the new one is not in gb_snap yet) */
		gb_drop(e);
		e->caps = (u8)caps;
	}
	memcpy(gb_snap[gb_snaps].mem, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	memcpy(gb_snap[gb_snaps].ref, gb_ref, MEM1_SIZE);
	gb_snap[gb_snaps].frame = frame;
	gb_snap[gb_snaps++].edge = gb_edge(e);
	if (gb_snaps != (int)e->caps || e->misses || e->errors || e->failed) {
		printf("give back: frame %d: %u captures of %d; misses %u, errors %u, failed %u\n", (int)frame, e->caps, gb_snaps, e->misses,
			e->errors, e->failed);
		return 0;
	}
	return check_store_invariants(e) && gb_heap_ok(e);
}

/* MEM1 against what it should be: the saved bytes `want`'s, the rest `before`'s; the pool is the engine's */
static int gb_same(const Engine *e, const u8 *want, const u8 *before, const u8 *blocks)
{
	u32 p, i, k, bad = 0, first = 0;
	memset(keep_map, 0, MEM1_SIZE);
	for (k = 0; k < 3; k++)
		memset(keep_map + be32(blocks + k * 8) - MEM1, 1, be32(blocks + k * 8 + 4));
	for (p = 0; p < PAGES; p++) {
		const u8 *now = (const u8 *)(uintptr_t)(MEM1 + (p << 12));
		u8 cls = t8(T_CLASS)[p];
		if (e->mem1_phys && p >= e->mem1_phys >> 12 && p < (m1s()->end - MEM1) >> 12)
			continue;
		if ((cls == 1 || cls == 3 || cls == 4) && !memcmp(now, want + (p << 12), 4096))
			continue;
		if (!cls && !memchr(saved + (p << 12), 1, 4096) && !memcmp(now, before + (p << 12), 4096))
			continue;	/* (with a byte of the game's in it, class 0 is wrong: the heap's last page in part) */
		for (i = p << 12; i < (p + 1) << 12; i++) {
			u8 should = (saved[i] || cls == 3 || cls == 4) && !keep_map[i] ? want[i] : before[i];
			if (!reserved(MEM1 + i) && now[i & 4095] != should && !bad++)
				first = i;
		}
	}
	if (bad)
		printf("give back: %u bytes wrong, the first at %08x (class %u, saved %u: now %02x, frame's %02x, before %02x)\n", bad,
			MEM1 + first, t8(T_CLASS)[first >> 12], saved[first], *(u8 *)(uintptr_t)(MEM1 + first), want[first], before[first]);
	return !bad;
}

static int gb_load(Engine *e, u8 *req, int s, s32 end)
{
	u32 edge = gb_snap[s].edge, now = gb_edge(e);
	slippi_load(gb_snap[s].frame, end, gb_snap[s].frame + 1, gb_snap[s].frame - 1);
	memcpy(gb_before, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	memcpy(gb_want, gb_snap[s].mem, MEM1_SIZE);
	memcpy(gb_ref, gb_snap[s].ref, MEM1_SIZE);
	if (edge != now) {	/* the pages given back since, in the frame's free list */
		gb_wr(gb_want, edge + 8, now - edge);
		gb_wr(gb_want, GB_HD + 4, gb_insert(gb_want, gb_rd(gb_want, GB_HD + 4), edge));
		gb_n.across++;
		gb_n.across2 += now - edge > MEM1_GIVE << 12;
	}
	ssrb(req, 0xB2, gb_snap[s].frame);
	rb_exi(e, req, 33, 1);
	gb_n.loads++;
	gb_snaps = s + 1;
	if (gb_snaps != (int)e->caps || e->misses || e->errors || !gb_same(e, gb_want, gb_before, req + 5) || !gb_heap_ok(e) ||
	    !check_store_invariants(e)) {
		printf("give back: the load of frame %d (the pool from %08x then, %08x now; misses %u, errors %u)\n", (int)gb_snap[s].frame,
			edge, now, e->misses, e->errors);
		return 0;
	}
	return 1;
}

/* A game's start on a heap of one free cell, `reserve` of it left to the game, and `more` pages of blocks
 * below what a game has. 0: not set up. */
static int gb_start(Engine *e, Data *d, u32 lo, u32 size, u32 reserve, u32 more)
{
	u32 list[2 * LIST_PAIRS], n;
	setup_mem1_heap(lo, size);
	test_heap_cell = 0;
	gb_lo = lo;
	gb_hi = lo + size;
	gb_snaps = 0;
	*(u32 *)(uintptr_t)GB_TAB = 0;
	memcpy(gb_ref, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	test_reserve = reserve;
	*(u8 *)(uintptr_t)0x80479D30 = 8;
	*(u8 *)(uintptr_t)0x80479D33 = 2;
	*(u32 *)(uintptr_t)0x804D76B8 = HEAP_LO - (more << 12);
	rb_frame(e, WRAPPER_AT, d, 0);
	*(u32 *)(uintptr_t)0x804D76B8 = HEAP_LO;
	test_reserve = MEM1_RESERVE_REAL;
	if (e->active != 1)
		return 0;
	memcpy(list, t32(T_LIST), sizeof(list));
	memset(saved, 0, MEM1_SIZE);
	for (n = 0; n < 4; n++)
		memset(saved + list[2 * n] - MEM1, 1, list[2 * n + 1] - list[2 * n]);
	for (n = 8; list[n]; n += 2)
		memset(saved + list[n] - MEM1, 0, list[n + 1] - list[n]);
	gb_n.games++;
	return 1;
}

static void gb_end(Engine *e, Data *d)
{
	*(u8 *)(uintptr_t)0x80479D33 = 1;
	rb_frame(e, WRAPPER_AT, d, 0);
}

/* One game: the heap filled until there is no memory left at all, and on from there for a while, with a
 * rollback of up to 7 frames after one frame in two. `hooked` 0: no write faults (the DSI vector not the OS's). */
static int gb_game(Engine *e, Data *d, u32 lo, u32 size, u32 reserve, u32 more, int hooked)
{
	u8 req[64];
	u32 list[2 * LIST_PAIRS], slots, low, p, nulls = gb_n.nulls;
	int f, i, top = 0, after = 0;
	if (!gb_start(e, d, lo, size, reserve, more) || !e->mem1_n) {
		printf("give back: the game was not set up (%u pages)\n", e->mem1_n);
		return 0;
	}
	slots = e->mem1_n;
	low = gb_edge(e) - gb_lo;
	m1s()->ends = (u8)e->ends;	/* (or one game in 256 misses its first look: only the count's low byte is compared) */
	if (!hooked) {
		wp()->hooked = 0;
		for (p = FIRST; p < PAGES; p++)
			if (t8(T_CLASS)[p] == 3) {
				t8(T_CLASS)[p] = 0;
				wp_set_pte(p, 0);
			}
	}
	memcpy(list, t32(T_LIST), sizeof(list));
	for (f = 1; after < 25; f++) {
		u32 cell, tail;
		int grow = gb_n.nulls == nulls;
		after += !grow;
		rb_frame(e, WRAPPER_AT, d, 0);
		if (!gb_frame(e, list, grow) || !gb_capture(e, req, f))
			return 0;
		/* the frame's idle time: the pool's part, and the least the heap had free below the pool */
		e->ends++;
		e->busy = 0;
		tail = gb_edge(e);
		for (cell = rd32(GB_HD + 4); cell && cell + rd32(cell + 8) != tail; cell = rd32(cell + 4))
			;
		if (e->mem1_n && (cell ? rd32(cell + 8) : 0) < low)
			low = cell ? rd32(cell + 8) : 0;
		for (i = 0; i < 20; i++)
			mem1_idle_reclaim(e);
		if (m1s()->low != low || m1s()->slots != slots) {
			printf("give back: frame %d: low %u of %u, slots %u of %u\n", f, m1s()->low, low, m1s()->slots, slots);
			return 0;
		}
		if (f <= top)	/* (a frame run again; once at the newest, back again one time in two) */
			continue;
		top = f;
		if (gb_snaps > 1 && rnd(2)) {
			int s;
			if (!gb_frame(e, list, grow))	/* (a frame cut short: pages may go back in it too) */
				return 0;
			if (gb_heavy)
				gb_drop(e);
			s = gb_snaps - 1 - (int)rnd(gb_snaps);
			f = (int)gb_snap[s].frame;
			gb_n.again += (u32)(top - f);
			if (!gb_load(e, req, s, top + 1))
				return 0;
			if (rnd(8) == 0) {	/* back to the same frame again at once */
				if (!gb_frame(e, list, grow))
					return 0;
				if (gb_heavy)
					gb_drop(e);
				if (!gb_load(e, req, gb_snaps - 1, top + 1))
					return 0;
			}
		}
	}
	if (e->mem1_n || e->mem1_phys || m1s()->gives != (slots + MEM1_GIVE - 1) / MEM1_GIVE + 1 || gb_n.nulls == nulls) {
		printf("give back: %u pages of %u still in the pool at the end, %u times given, %u times no memory\n", e->mem1_n, slots,
			m1s()->gives, gb_n.nulls - nulls);
		return 0;
	}
	/* the heap's last bytes, in a page it has only a part of, are the game's now as all the others are */
	rb_frame(e, WRAPPER_AT, d, 0);
	game_write(gb_hi - 64, 64);
	if (!gb_capture(e, req, top + 1))
		return 0;
	game_write(gb_hi - 64, 64);
	if (gb_heavy)
		gb_drop(e);
	if (!gb_load(e, req, gb_snaps - 1, top + 2)) {
		printf("give back: the heap's end, %08x\n", gb_hi);
		return 0;
	}
	if (e->tracked > gb_n.tracked)
		gb_n.tracked = e->tracked;
	gb_end(e, d);
	return 1;
}

/* A game set up whose heaps go (rb_heaps_reset) before it is seen to be over: no capture nor load any more, and
 * its report whole */
static int gb_heaps_gone(Engine *e, Data *d)
{
	u8 req[64];
	u32 list[2 * LIST_PAIRS], caps, loads;
	int f, k, n = 0, on = 0, m1 = 0;
	if (!gb_start(e, d, 0x80EC0000u, 0x300000u, 0x1000u, 0))
		return 0;
	memcpy(list, t32(T_LIST), sizeof(list));
	for (f = 1; f < 12; f++) {
		rb_frame(e, WRAPPER_AT, d, 0);
		if (!gb_frame(e, list, 1) || !gb_capture(e, req, f))
			return 0;
	}
	caps = e->captures;
	loads = e->loads;
	rb_heaps_reset(e);
	/* (another scene's heaps, where the savestates and the pool were) */
	for (f = 0; f < 200000; f++)
		*(u8 *)(uintptr_t)(HEAP_LO + 0x10000 + rnd(HEAP_HI - HEAP_LO - 0x10000)) = (u8)rnd(256);
	memcpy(gb_before, (void *)(uintptr_t)MEM1, MEM1_SIZE);
	for (f = 8; f < 14; f++)
		for (k = 0xB1; k <= 0xB2; k++) {
			ssrb(req, (u8)k, f);
			if (rb_exi(e, req, 33, 1) != 1) {
				printf("heaps gone: a %02x went on to the kernel\n", k);
				return 0;
			}
		}
	mem1_idle_reclaim(e);
	if (rb_heap_short(e, GB_HD) || e->captures != caps || e->loads != loads || e->misses || e->errors || e->caps || e->mem1_n ||
	    memcmp(gb_before + 0x192000, (void *)(uintptr_t)(MEM1 + 0x192000), MEM1_SIZE - 0x192000)) {
		printf("heaps gone: captures %u (%u before), loads %u (%u), %u kept, %u pages, or memory changed\n", e->captures, caps,
			e->loads, loads, e->caps, e->mem1_n);
		return 0;
	}
	said_n = 0;
	gb_end(e, d);
	for (k = 0; k < said_n && k < SAID_MOST; k++) {
		const char *a = strstr(said[k], " on="), *b = strstr(said[k], " m1=");
		u32 v[6];
		n += !strncmp(said[k], "rb ", 3);
		if (a)
			on = atoi(a + 4);
		if (b)
			m1 = sscanf(b, " m1=%u/%u/%u/%u/%u/%u", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6 && v[0] == 512 && v[1] > 0;
	}
	if (n < 8 || on != 1 || !m1 || e->active) {
		printf("heaps gone: the report has %d lines, on=%d, its m1 %d\n", n, on, m1);
		return 0;
	}
	return 1;
}

/* A game that cannot be set up (more pages than there is room for) leaves the heap as it was */
static int gb_no_setup(Engine *e, Data *d)
{
	const u32 lo = 0x80EC0000u, size = 0x2FFFE0u;
	int up;
	up = gb_start(e, d, lo, size, MEM1_RESERVE_REAL, 0x400);
	if (up || e->mem1_n || m1s()->slots != 512 || rd32(GB_HD + 4) != lo || rd32(lo) || rd32(lo + 4) || rd32(lo + 8) != size) {
		printf("no setup: set up %d, %u pages, the free cell at %08x of %x\n", up, e->mem1_n, rd32(GB_HD + 4), rd32(lo + 8));
		return 0;
	}
	gb_end(e, d);
	return 1;
}

/* A game over with every page given back but the tables' own place: they leave it before it is the heap's again */
static int gb_tables_last(Engine *e, Data *d, u32 lo, u32 size)
{
	if (!gb_start(e, d, lo, size, 0x1000u, 0))
		return 0;
	table_writes = 0;
	while (e->mem1_n)
		rb_heap_short(e, GB_HD);
	if (!e->mem1_phys || table_writes) {
		printf("tables last: nothing left to give, or %d writes over the tables already\n", table_writes);
		return 0;
	}
	gb_end(e, d);
	if (table_writes || e->mmu || e->mem1_phys || rd32(GB_HD + 4) != lo || rd32(lo + 4) || rd32(lo + 8) != size) {
		printf("tables last: %d writes over the tables in use; the free cell %08x of %x\n", table_writes, rd32(GB_HD + 4), rd32(lo + 8));
		return 0;
	}
	return 1;
}

static int test_give_back(Engine *e, Data *d)
{
	const u32 skip = t32(T_INPUT_WAIT)[0];
	int i;
	t32(T_INPUT_WAIT)[0] = 0;	/* (every capture taken: skip_capture has its own tests) */
	gb_ref = malloc(MEM1_SIZE);
	gb_want = malloc(MEM1_SIZE);
	gb_before = malloc(MEM1_SIZE);
	for (i = 0; i < CAPS; i++) {
		gb_snap[i].mem = malloc(MEM1_SIZE);
		gb_snap[i].ref = malloc(MEM1_SIZE);
	}
	/* (the page table above the tables, then below them) */
	if (!gb_tables_last(e, d, 0x80EC0000u, HEAP_HI - 0x80EC0000u) || !gb_tables_last(e, d, 0x80EC0000u, 0x300000u))
		return 1;
	for (i = 0; i < GB_ROUNDS; i++) {
		/* a pool of 512 pages; of 287 (a small heap's, that ends inside a page); of 160 (the heap left as much
		 * as in play); of 512 with less left out of it (64 KiB); with no write faults; up to the heap's own end, as
		 * in play: its last page is the game's only in part, and all of that part was the pool's */
		if (!gb_game(e, d, 0x80EC0000u, 0x300000u, 0x1000u, 0, 1) || !gb_game(e, d, 0x80F00000u, 0x15AFE0u, 0x1000u, 0, 1) ||
		    !gb_game(e, d, 0x80F00000u, 0x15B020u, MEM1_RESERVE_REAL, 0, 1) ||
		    !gb_game(e, d, 0x80EC0000u, 0x300000u, 0x10000u, 0, 1) || !gb_game(e, d, 0x80EC0000u, 0x300000u, 0x1000u, 0, 0) ||
		    !gb_game(e, d, 0x80EC0000u, HEAP_HI - 0x80EC0000u, 0x1000u, 0, 1))
			return 1;
		/* and with about as many pages saved from the start as there may be, and more written a frame than 8
		 * captures have room for: the oldest make room */
		gb_heavy = 1;
		if (!gb_game(e, d, 0x80EC0000u, 0x300000u, 0x1000u, 0x1E0, 1))
			return 1;
		gb_heavy = 0;
	}
	if (!gb_heaps_gone(e, d) || !gb_no_setup(e, d))
		return 1;
	if (gb_n.across < 20 || !gb_n.across2 || gb_n.tracked <= STORES / 2) {
		printf("give back: only %u loads across one, %u across more, %u pages saved at most\n", gb_n.across, gb_n.across2, gb_n.tracked);
		return 1;
	}
	for (i = 0; i < CAPS; i++) {
		free(gb_snap[i].mem);
		free(gb_snap[i].ref);
	}
	free(gb_ref);
	free(gb_want);
	free(gb_before);
	t32(T_INPUT_WAIT)[0] = skip;
	printf("give back: %u games, %u blocks, pages given back %u times, %u times no memory left; %u loads, %u across a give-back, "
	       "%u across more than one, %u frames run again, up to %u pages saved, %u captures dropped for room; heaps gone: ok; no setup: ok\n",
		gb_n.games, gb_n.blocks, gb_n.gives, gb_n.nulls, gb_n.loads, gb_n.across, gb_n.across2, gb_n.again, gb_n.tracked, gb_n.retired);
	return 0;
}

/* The first game since boot one the kernel turns down (Teams, Party): the engine's tables are mapped by no game yet,
 * and its end and report must not look for them (a crash at such a game's end, 2026-12-26). */
static int test_first_game_waits(Engine *e, Data *d)
{
	int i;
	if (host_hot) {
		printf("first game waits: the tables are mapped already\n");
		return 1;
	}
	kernel_no = 1;
	said_n = 0;
	for (i = 0; i < 40; i++) {
		rb_frame(e, WRAPPER_AT, d, 0);
		mem1_idle_reclaim(e);
	}
	if (e->active || e->mmu || rb_heap_short(e, 0x8065CC00u + 2 * 12)) {
		printf("first game waits: set up all the same\n");
		return 1;
	}
	rb_heaps_reset(e);
	*(u8 *)(uintptr_t)0x80479D33 = 1;
	rb_frame(e, WRAPPER_AT, d, 0);
	*(u8 *)(uintptr_t)0x80479D33 = 2;
	kernel_no = 0;
	for (i = 0; i < said_n && strncmp(said[i], "rb n=", 5); i++)
		;
	if (i == said_n || e->was_in_game) {	/* (the kernel takes that line for the game's end: so_exi.c) */
		printf("first game waits: %d lines at its end, none of them rb n=\n", said_n);
		return 1;
	}
	printf("first game waits: ok\n");
	return 0;
}

static int part_is(const char *name)
{
	const char *part = getenv("RB_PART");
	return part && !strcmp(part, name);
}

int main(int argc, char **argv)
{
	if (test_poll_lines())
		return 1;
	if (test_late_flip())
		return 1;
	int frames = argc > 1 ? atoi(argv[1]) : 3000, f, loads = 0, captures = 0, i, skips = 0, falls = 0;
	int pass_first = 0, x1_final = 0, x1_skips = 0, x1_forced = 0;	/* (rollback_skipcap 2: X+1's capture) */
	int deep_skips = 0;	/* (in passes of 4 loops or more) */
	s32 pass_at = 0;	/* the frame the last load was asked for: frames left out after it are the ones Slippi can ask for */
	s32 end_frame = 0;	/* the rollback's end frame (Slippi's ODB_ROLLBACK_END_FRAME): the new frame of a pass of 3 loops */
	Engine *e;
	Data *d;
	u8 *before, req[64];
	u32 list[2 * LIST_PAIRS], n;
	rng = argc > 2 ? (u32)atoi(argv[2]) : 1;

	map(MEM1, MEM1_SIZE);
	map(0x91000000u, 0x02000000u);	/* MEM2: the scratch */
	/* MEM2 outlives a reboot, and after a power cut holds anything: the engine's tables and rings are
	 * junk until the engine sets them, but for the words the kernel clears before the game runs
	 * (so_exi.c, so_exi_scratch_boot). (T_MARK was trusted as found: a bit set there was a page no load
	 * took from a later capture, 2026-11-10.) */
	memset((void *)(uintptr_t)M2(RB_SCRATCH), 0xA5, 0x60000);
	{
		static const u32 kernel_clears[] = { T_SLOW_FRAME, T_INPUT_WAIT, T_POLL_EARLY, T_SYNC_EARLY, T_DIRECT,
		                                     T_REMOTE_HEAD, T_NET_LATE, T_REMOTE_CHANGED, T_EVENTS, T_HANG_RING
#ifdef RB_NEXT
		                                     , T_REFRESH
#endif
		};
		for (i = 0; i < (int)(sizeof(kernel_clears) / sizeof(kernel_clears[0])); i++)
			t32(kernel_clears[i])[0] = 0;
		for (i = 64; i <= 100; i += 4)	/* T_HANG_DIAG and the DMA wait's HID2 */
			t32(T_GAME_FRAMES + i)[0] = 0;
	}
	map(LC, 0x4000);
	map(0xCC000000u, 0x10000);	/* PI: the GPU FIFO's bounds */
	*(u32 *)(uintptr_t)0xCC00300C = 0x0061CC00;
	*(u32 *)(uintptr_t)0xCC003010 = 0x0065CBE0;
	for (i = 0; i < (int)(MEM1_SIZE / 4); i++)
		((u32 *)(uintptr_t)MEM1)[i] = rng = rng * 1664525u + 1013904223u;
	for (i = 0; i < (int)MEM1_SIZE; i++)
		if (reserved(MEM1 + i))
			*(u8 *)(uintptr_t)(MEM1 + i) = 0;
	*(u8 *)(uintptr_t)0x80479D30 = 8;	/* online, in game */
	*(u8 *)(uintptr_t)0x80479D33 = 2;
	*(u32 *)(uintptr_t)0x804D76B8 = HEAP_LO;
	*(u32 *)(uintptr_t)0x804D76BC = HEAP_HI;
	/* (the arena from region C's end, ARENA_LO, to __OSArenaHi) */
	/* (RB_ARENA_HI=0x80BE7000: more file pages than there is room for: refused, then left as they are) */
	*(u32 *)(uintptr_t)OS_ARENA_HI = getenv("RB_ARENA_HI") ? (u32)strtoul(getenv("RB_ARENA_HI"), 0, 16) : ARENA_HI;
	*(u32 *)(uintptr_t)EXI_BRANCH = 0x48000100;	/* Slippi's branch */
	/* region C as in a game: the OS heaps' descriptors (6), a small heap 0, the
	 * audio heap (1) as two cells, an allocated one and a free one */
	*(u32 *)(uintptr_t)0x804D7360 = 0x8065CC00;
	*(u32 *)(uintptr_t)0x804D7364 = 6;
	*(u32 *)(uintptr_t)0x804D6018 = 1;
	*(u32 *)(uintptr_t)0x8065CC0C = 0x80000;	/* heap 1: size, free, allocated */
	*(u32 *)(uintptr_t)0x8065CC10 = 0x80690000;
	*(u32 *)(uintptr_t)0x8065CC14 = 0x80660000;
	*(u32 *)(uintptr_t)0x80660000 = 0;	/* its cells: prev, next, size */
	*(u32 *)(uintptr_t)0x80660004 = 0;
	*(u32 *)(uintptr_t)0x80660008 = 0x30000;
	*(u32 *)(uintptr_t)0x80690000 = 0;
	*(u32 *)(uintptr_t)0x80690004 = 0;
	*(u32 *)(uintptr_t)0x80690008 = 0x50000;
	/* OSAlloc main scene heap (heap 2): 3.0 MiB free cell at top of [HEAP_LO, HEAP_HI) -> 512 MEM1 slots */
	setup_mem1_heap(0x80EC0000u, 0x300000u);

	e = (Engine *)(uintptr_t)ENGINE_AT;
	d = (Data *)(uintptr_t)DATA_AT;
	memset(e, 0, sizeof(*e));
	memcpy(d->list, DATA_LIST, sizeof(DATA_LIST));

	game_engine = e;
	e->scratch_ok = 1;
	if (test_first_game_waits(e, d))
		return 1;
	/* skip_capture as the kernel's rollback_skipcap (one opponent): RB_SKIPCAP=0 off, 1 the new frame's, 2 (the
	 * default) X+1's when its input is final, and in passes of more loops the new frame's when they run late */
	t32(T_INPUT_WAIT)[0] = !getenv("RB_SKIPCAP") || atoi(getenv("RB_SKIPCAP")) >= 2 ? SK_ON | SK_ADAPT :
		atoi(getenv("RB_SKIPCAP")) ? SK_ON : 0;
	*(u32 *)(uintptr_t)(SDA_BASE + OFST_R13_ODB_ADDR) = ODB_AT;	/* (r13's ODB pointer) */
	rb_frame(e, WRAPPER_AT, d, 0);	/* the game's first frame: the base */
	if (!e->active) {
		printf("the engine did not start (failed %u, errors %u)\n", e->failed, e->errors);
		return 1;
	}
	if (e->mem1_n != MEM1_MAX_SLOTS || !check_store_invariants(e)) {
		printf("MEM1 startup failed (mem1_n=%u)\n", e->mem1_n);
		return 1;
	}

	/* the savestate's bytes, as the engine's list says (with region C's parts
	 * found at run time): the regions less the excludes */
	memcpy(list, t32(T_LIST), sizeof(list));
	if (list[6] != HEAP_LO || list[7] != HEAP_HI) {
		printf("the heap is not in the list\n");
		return 1;
	}
	saved = calloc(MEM1_SIZE, 1);
	keep_map = calloc(MEM1_SIZE, 1);
	before = malloc(MEM1_SIZE);
	for (n = 0; n < 4; n++)
		memset(saved + list[2 * n] - MEM1, 1, list[2 * n + 1] - list[2 * n]);
	for (n = 8; list[n]; n += 2)
		memset(saved + list[n] - MEM1, 0, list[n + 1] - list[n]);
	/* RB_PART: one of the parts that begin with a game of their own, alone (run.py: all of them at once) */
	if (part_is("pool"))
		return test_mem1_lifecycle(e, d) || test_mem1_hot_stress(e, d);
	if (getenv("RB_PART") && !strncmp(getenv("RB_PART"), "bench", 5))	/* (bench0 to bench4) */
		return test_mem1_lifecycle(e, d) || test_mem1_eviction_bench(e, d, 1u << atoi(getenv("RB_PART") + 5));
	if (part_is("heap")) {
		rb_heaps_reset(e);
		gb_end(e, d);
		return test_give_back(e, d);
	}
	for (n = 0x8065C000; n < 0x8071B000;) {	/* region C: what is saved */
		u32 m = n;
		while (n < 0x8071B000 && saved[n - MEM1] == saved[m - MEM1])
			n++;
		printf("region C %08x-%08x %s\n", m, n, saved[m - MEM1] ? "saved" : "left out");
	}
	for (i = 0; i < CAPS; i++)
		snap[i] = malloc(MEM1_SIZE);
	for (f = 2; f < frames; f++) {
		u32 rng_before = rng;
		u16 sk0 = e->sk_skips[0] + e->sk_skips[1], sk1 = e->sk_skips[0];
		int exact = 0, marked = 0, x1, late, newest = snaps - 1;
		rb_frame(e, WRAPPER_AT, d, 0);
		play_frame(list);
		os_alarms();
		/* Slippi: a capture each predicted frame, a load now and then of one
		 * of the last 7, then the frames again from there. A load starts a
		 * pass of 3 loops (its rollback ends 2 frames on): the second capture
		 * after it is the new frame's, which skip_capture leaves out. */
		slippi_capture(f, end_frame);
#ifdef RB_NEXT
		{	/* a frame run again (X+1, X+2 in deeper passes): its prediction its own input, as rb_refresh leaves
			 * its record, half the time; one in 6 of those marked by section 11 for its random bits, in the
			 * prediction before the write index */
			u32 w = rnd(PREDICTED_INPUTS_COUNT);
			exact = (pass_first || f < end_frame) && rnd(2);
			marked = exact && !rnd(6);
			rf()->own = exact ? f : 0;
			rf()->own_loads = e->loads;
			odb8(ODB_ROLLBACK_PREDICTED_INPUTS_WRITE_IDXS, (u8)w);
			memset((void *)(uintptr_t)(ODB_AT + ODB_ROLLBACK_PREDICTED_INPUTS), 0, PREDICTED_INPUTS_COUNT * PAD_REPORT_SIZE);
			odb8(ODB_ROLLBACK_PREDICTED_INPUTS + ((w ? w : PREDICTED_INPUTS_COUNT) - 1) * PAD_REPORT_SIZE +
				PAD_RNG_ROLLBACK_MARKER, (u8)marked);
		}
#endif
		late = rnd(2);
		e->pass_start = (u32)tb - (late ? SK_LATE_US + 100 : SK_LATE_US / 2) * 61u;
		ssrb(req, 0xB1, f);
		rb_exi(e, req, 33, 1);
		captures++;
		x1 = e->sk_skips[0] != sk1;
		x1_final += exact && !marked && f == end_frame - 1 && f >= SK_FROM;
		x1_skips += x1;
		while (newest >= 0 && snap_skipped[newest])	/* (the engine's newest capture: not one left out) */
			newest--;
		/* X+1's left out only when final, and then whenever it can be: the frame before (X, loaded) the newest
		 * capture, a pass of 3 loops */
		if (x1 ? !(exact && !marked && f == end_frame - 1) :
		    (exact && !marked && pass_first && f == end_frame - 1 && f >= SK_FROM && newest >= 0 &&
		     snap_frame[newest] == f - 1 && (t32(T_INPUT_WAIT)[0] & SK_ADAPT))) {
			printf("frame %d: X+1's capture left out %d, its input final %d, marked %d (end %d)\n", f, x1, exact, marked,
				end_frame);
			return 1;
		}
		/* the new frame of a pass of 4 loops or more: left out when the pass runs late, and only then */
		if (f == end_frame && end_frame - pass_at >= 3 && f >= SK_FROM && newest >= 0 &&
		    snap_frame[newest] == f - 1 && snap_frame[newest] > pass_at + 1 && (t32(T_INPUT_WAIT)[0] & SK_ADAPT) &&
		    (e->sk_skips[0] + e->sk_skips[1] != sk0) != late) {
			printf("frame %d: a deep pass's new frame (from %d), late %d: left out %d\n", f, (int)pass_at, late, !late);
			return 1;
		}
		pass_first = 0;
		if (snaps == CAPS) {	/* the engine keeps 8: the oldest goes */
			u8 *oldest = snap[0];
			memmove(snap, snap + 1, sizeof(snap[0]) * (CAPS - 1));
			memmove(snap_frame, snap_frame + 1, sizeof(snap_frame[0]) * (CAPS - 1));
			memmove(snap_skipped, snap_skipped + 1, sizeof(snap_skipped[0]) * (CAPS - 1));
			memmove(snap_final, snap_final + 1, sizeof(snap_final[0]) * (CAPS - 1));
			memmove(snap_rng, snap_rng + 1, sizeof(snap_rng[0]) * (CAPS - 1));
			snap[CAPS - 1] = oldest;
			snaps--;
		}
		memcpy(snap[snaps], (void *)(uintptr_t)MEM1, MEM1_SIZE);
		snap_skipped[snaps] = e->sk_skips[0] + e->sk_skips[1] != sk0;
		snap_final[snaps] = exact && !marked;
		snap_rng[snaps] = rng_before;
		skips += snap_skipped[snaps];
		deep_skips += snap_skipped[snaps] && f <= end_frame && end_frame - pass_at >= 3;
		snap_frame[snaps++] = f;
		if (snap_skipped[snaps - 1] && ((f != end_frame && !x1) || f < SK_FROM)) {
			printf("frame %d's capture left out, not a pass's new frame (end %d)\n", f, end_frame);
			return 1;
		}
		if (snap_skipped[snaps - 1] && snaps > 1 && snap_skipped[snaps - 2] && snap_frame[snaps - 2] == f - 1) {
			printf("frames %d and %d both left out\n", f - 1, f);
			return 1;
		}
		if (snaps > 1 && rnd(3) == 0) {
			int back = 1 + rnd(snaps - 1 < 7 ? snaps - 1 : 7);	/* frames back */
			int s = snaps - 1 - back, fell;
			s32 at = snap_frame[s];
			u16 falls0 = e->sk_falls[0] + e->sk_falls[1], x1_falls0 = e->sk_falls[0];
			s32 loaded;
			/* (a frame left out before the last load, which Slippi cannot ask for; or whose frame before is
			 * no longer the test's to check: another) */
			if (snap_skipped[s] && (at <= pass_at || !s || snap_frame[s - 1] != at - 1))
				continue;
			/* (Slippi does not ask for a frame whose input was final; one time in 4 here all the same: forced) */
			if (snap_final[s] && rnd(4))
				continue;
			play_frame(list);	/* written since the last capture */
			os_alarms();
			/* the opponent's newest input from `at` to 5 past it, the finalized frame sent before it */
			slippi_load(at, f, at + (s32)rnd(6), at - 1 - (s32)rnd(2));
			memcpy(before, (void *)(uintptr_t)MEM1, MEM1_SIZE);
			ssrb(req, 0xB2, at);
			rb_exi(e, req, 33, 1);
			loads++;
			fell = e->sk_falls[0] + e->sk_falls[1] != falls0;
			x1_forced += e->sk_falls[0] != x1_falls0;
			pass_first = 1;
			/* the depth poll_early_track gets: the rollback's frames, by its end frame, from the frame loaded */
			loaded = fell ? at - 1 : at;
			if (e->poll_loaded != (f - loaded >= 2 ? 2 : 1)) {
				printf("LOAD of frame %d (loaded %d, end %d): depth %u\n", (int)at, (int)loaded, f, e->poll_loaded);
				return 1;
			}
			if (fell != snap_skipped[s] || e->sk_lost) {
				printf("LOAD of frame %d: left out %d, fallen back %d, lost %u\n", (int)at, snap_skipped[s], fell, e->sk_lost);
				return 1;
			}
			if (fell) {	/* the frame before loaded, Slippi told to run from it */
				s32 told = odb_rd(ODB_SAVESTATE_FRAME), newest_run = odb_rd(ODB_LATEST_FRAME);
				u32 first = 0, bad;
				memcpy(before + ODB_AT + ODB_SAVESTATE_FRAME - MEM1, &told, 4);	/* (the engine's words in the ODB) */
				memcpy(before + ODB_AT + ODB_LATEST_FRAME - MEM1, &newest_run, 4);
				if (told != at - 1 || !check_load(at - 1, before, snap[s - 1], req + 5) || !check_alarms(before, snap[s - 1]) ||
				    !check_store_invariants(e)) {
					printf("FALLBACK for frame %d: told %d (after %d captures, %d loads)\n", (int)at, (int)told, captures, loads);
					return 1;
				}
				/* and Slippi's frame run again from there is the frame left out, to the byte */
				rng = snap_rng[s];
				play_frame(list);
				bad = saved_diff(snap[s], req + 5, &first);
				if (bad) {
					printf("FALLBACK for frame %d: run again, %u bytes not the frame's, the first at %08x\n", (int)at, bad, first);
					return 1;
				}
				falls++;
				snaps = s;	/* (the engine's newest: the frame before) */
			} else {
				if (!check_load(at, before, snap[s], req + 5) || !check_alarms(before, snap[s]) ||
				    !check_store_invariants(e)) {
					printf("after %d captures, %d loads (frame %d, %d back; misses %u, errors %u)\n", captures, loads, f, back,
						e->misses, e->errors);
					return 1;
				}
				snaps = s + 1;
			}
			f = at;	/* Slippi runs the frames again */
			/* (a pass of 3 loops, or one time in 4 of 4 to 7: frames run again past X+1) */
			end_frame = at + 2 + (rnd(4) ? 0 : 1 + (s32)rnd(4));
			pass_at = at;
		}
	}
	if (e->verify_bad) {
		printf("VERIFY: %u differences, the first at %08x\n", e->verify_bad, e->verify_at);
		return 1;
	}
	if (e->unmarked) {	/* every write here sets its page's C bit */
		printf("VERIFY: %u pages changed unmarked, the first at %08x\n", e->unmarked, 0x80000000u + ((u32)e->unmarked_lo[0] << 12));
		return 1;
	}
	{
		/* The check itself: a write that sets no C bit (a DMA's) into a
		 * saved page, after a capture, must be what the next load's
		 * all-pages check (every 16th load) reports. */
		const u32 at = HEAP_LO + 0x20001;
		slippi_capture(f, 0);	/* (no rollback: a capture skip_capture leaves out would make the load a fallback) */
		ssrb(req, 0xB1, f);
		rb_exi(e, req, 33, 1);
		*(volatile u8 *)(uintptr_t)at ^= 0xFF;
		e->loads = (e->loads + 15) & ~15u;
		ssrb(req, 0xB2, f);
		rb_exi(e, req, 33, 1);
		if (e->unmarked != 1 || e->unmarked_at[0] != at) {
			printf("VERIFY: a write without a C bit at %08x was not found (%u found, the first at %08x)\n", at,
				e->unmarked, e->unmarked_at[0]);
			return 1;
		}
		/* (reported, not repaired: the byte back as the captures hold it, or a later load's check meets it) */
		*(volatile u8 *)(uintptr_t)at ^= 0xFF;
	}
	printf("write faults: hooked %u, spurious %u\n", wp()->hooked, wp()->spurious);
	if (test_direct())
		return 1;
	if (test_refresh())
		return 1;
	if (test_lobby())
		return 1;
	if (test_early())
		return 1;
	printf("file pages: %u protected, %u saved from their first write, %u refused\n", t32(T_FILEW)[2], t32(T_FILEW)[0],
		t32(T_FILEW)[1]);
	if (!t32(T_FILEW)[2] || (frames > 100 && !t32(T_FILEW)[0])) {
		printf("the file pages were not protected, or none was saved\n");
		return 1;
	}
	if ((t32(T_INPUT_WAIT)[0] & SK_ON) && test_skip_lost(e, d, req, list, f))
		return 1;
	if ((t32(T_INPUT_WAIT)[0] & SK_ADAPT) && test_skip_adapt(e, d, req, list, f))
		return 1;
	if ((t32(T_INPUT_WAIT)[0] & SK_ADAPT) && test_skip_late_match(e, d, req, list, f))
		return 1;
	if ((t32(T_INPUT_WAIT)[0] & SK_ADAPT) && test_skip_deep(e, d, req, list, f))
		return 1;
	if ((t32(T_INPUT_WAIT)[0] & SK_ADAPT) && frames >= 500 && !x1_skips) {
		printf("no X+1 left out (%d final)\n", x1_final);
		return 1;
	}
	if (((t32(T_INPUT_WAIT)[0] & SK_ADAPT) != 0) != (deep_skips != 0) && frames >= 500) {
		printf("captures left out in passes of 4 loops or more: %d\n", deep_skips);
		return 1;
	}
	{
		u32 m1_slots = t32(T_MEM1_STAT)[0], m1_cap = t32(T_MEM1_STAT)[1], m1_ld = t32(T_MEM1_STAT)[2];
		double cap_pct = e->cap_pages ? (100.0 * m1_cap / e->cap_pages) : 0.0;
		double hit_pct = e->load_pages ? (100.0 * m1_ld / e->load_pages) : 0.0;
		printf("mem1 uniform stress: slots %u, cap %u/%u (%.1f%%), ld %u/%u (%.1f%%), free %u, base_m1 %u\n",
			m1_slots, m1_cap, e->cap_pages, cap_pct, m1_ld, e->load_pages, hit_pct, e->mem1_free_n, e->mem1_base_n);
		if (!check_store_invariants(e) || !m1_cap || (e->load_pages && !m1_ld))
			return 1;
	}
	if (part_is("frames"))
		goto done;
	if (test_mem1_lifecycle(e, d))
		return 1;
	if (test_mem1_hot_stress(e, d))
		return 1;
	if (test_mem1_eviction_bench(e, d, ~0u))
		return 1;
	if (test_give_back(e, d))
		return 1;
done:
	printf("ok: %d frames, %d captures, %d loads; misses %u, errors %u; pages tracked %u; write faults %u; "
	       "captures left out %d, asked for %d (one frame more each); X+1's: %d final, %d left out, %d asked for (forced); "
	       "deep passes: %d left out\n",
		frames, captures, loads, e->misses, e->errors, e->tracked, dsi_faults, skips, falls, x1_final, x1_skips, x1_forced,
		deep_skips);
	return 0;
}
