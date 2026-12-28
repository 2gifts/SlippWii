/* Host tests for Ranked's replay capture (task 11, docs/RANKED_PLAN.md invariant 8): so_replay_reader,
 * so_ranked_replay (its RAM pool) and so_gzip, on synthetic games written through a simulated ring that
 * behaves as SlippiMemoryWrite (copy, then advance the cursor). The games use the real 0x35 table of
 * a Wii replay (Recording.s's sizes) and payloads with 0x35 bytes in them. Real replays and zlib's
 * decompression are checked by tools/test_ranked_replay.py. */
#include <stdio.h>
#include <stdlib.h>
#include "so_ranked_replay.h"
#include "so_ranked_upload.h"
#include "so_logfile.h"
#include "so_alloc.h"
#include "so_http.h"
#include "so_platform.h"
#include "so_config.h"
#include "host_platform.h"
#include "so_util.h"
#include "string.h"
#include "../../../common/include/Metadata.h"	/* SLIPPWII_VERSION */
#include "inflate.h"
#include "test.h"

static const u8 table[] = {
	0x36, 0x03, 0x3C, 0x37, 0x00, 0x42, 0x38, 0x00, 0x5C, 0x39, 0x00, 0x06, 0x3A, 0x00, 0x0C, 0x3B, 0x00, 0x2C,
	0x3C, 0x00, 0x08, 0x3D, 0xE0, 0xD8, 0x10, 0x02, 0x04, 0x3F, 0x00, 0x09, 0x40, 0x00, 0x05, 0x41, 0x00, 0x08,
};

/* (0x3D, the Gecko list, as older codesets size it: 57,560, above a piece; it comes split in 0x10s) */
static const char MATCH[] = "mode.ranked-test-0001";

/* ---- a game ---------------------------------------------------------------------------------- */

typedef struct {
	u8 *b;
	u32 n, cap;
	u32 cmd_at[1 << 18];	/* each command's offset */
	u32 ncmd;
	u32 rng;
} Game;

static u32 rnd(Game *g)
{
	g->rng = g->rng * 1103515245u + 12345u;
	return g->rng >> 8;
}

static u8 *put_cmd(Game *g, u8 cmd, u32 payload)
{
	u8 *p;
	u32 i;
	if (g->n + payload + 1 > g->cap) {
		g->cap = (g->n + payload + 1) * 2;
		g->b = (u8 *)realloc(g->b, g->cap);
	}
	g->cmd_at[g->ncmd++] = g->n;
	p = g->b + g->n;
	p[0] = cmd;
	for (i = 1; i <= payload; i++)
		p[i] = (u8)(i % 7 == 0 ? 0x35 : rnd(g));	/* (a 0x35 inside payloads: never a boundary) */
	g->n += payload + 1;
	return p;
}

static void put_be32(u8 *p, u32 v)
{
	p[0] = (u8)(v >> 24);
	p[1] = (u8)(v >> 16);
	p[2] = (u8)(v >> 8);
	p[3] = (u8)v;
}

/* A game: its table, Game Start with the identity, 131 split messages, `frames` frames (players 2 or
 * 4 as Ice Climbers, items, a rollback re-run now and then), Game End. */
static void make_game(Game *g, u32 seed, u32 frames, u32 game, u32 tiebreak, const char *match)
{
	u32 f, i, k;
	u8 *p;
	g->ncmd = 0;
	g->n = 0;
	g->rng = seed;
	g->cmd_at[g->ncmd++] = 0;
	g->cap = 1 << 16;
	g->b = (u8 *)malloc(g->cap);
	g->b[0] = 0x35;
	g->b[1] = sizeof(table) + 1;
	memcpy(g->b + 2, table, sizeof(table));
	g->n = 2 + sizeof(table);
	p = put_cmd(g, 0x36, 828);
	memset(p + 0x2BE, 0, 51);
	memcpy(p + 0x2BE, match, strlen(match) < 51 ? strlen(match) : 51);	/* (resize(51): no NUL past 50) */
	put_be32(p + 0x2F1, game);
	put_be32(p + 0x2F5, tiebreak);
	for (i = 0; i < 131; i++)
		put_cmd(g, 0x10, 516);
	for (f = 0; f < frames; f++) {
		u32 reruns = rnd(g) % 5 == 0 ? 1 + rnd(g) % 3 : 0, players = seed & 1 ? 4 : 2;
		for (k = 0; k <= reruns; k++) {
			put_cmd(g, 0x3A, 12);
			for (i = 0; i < players; i++)
				put_cmd(g, 0x37, 66);
			for (i = 0; i < players; i++)
				put_cmd(g, 0x38, 92);
			for (i = rnd(g) % 6; i; i--)
				put_cmd(g, 0x3B, 44);
			if (f % 97 == 0)
				put_cmd(g, 0x3F, 9);
			put_cmd(g, 0x3C, 8);
		}
	}
	put_cmd(g, 0x39, 6);
}

static void free_game(Game *g)
{
	free(g->b);
	g->b = NULL;
}

/* ---- the ring, as SlippiMemoryWrite ---------------------------------------------------------- */

typedef struct {
	u8 *mem;
	u32 size;
	u64 cursor;
	SoRrStarts starts;
	SoRing ring;
	/* a write that lands while the reader copies: at the cursor read number `at`, its bytes go in
	 * (the cursor not advanced yet); at the next read, the cursor advances */
	const u8 *pend;
	u32 pend_len, reads, at, stage, complete;
} Sim;

static void sim_copy(Sim *s, const u8 *p, u32 n)
{
	u32 o = (u32)(s->cursor % s->size), first = s->size - o;
	if (first >= n) {
		memcpy(s->mem + o, p, n);
	} else {
		memcpy(s->mem + o, p, first);
		memcpy(s->mem, p + first, n - first);
	}
}

static SoRrStarts *sim_latch;	/* SlippiMemory.c's latch when armed (so_rup_starts): else the sim's own */

static void sim_write(Sim *s, const u8 *p, u32 n)
{
	sim_copy(s, p, n);
	if (p[0] == 0x35)
		so_rr_note_start(sim_latch ? sim_latch : &s->starts, s->cursor);
	s->cursor += n;
}

static u64 sim_cursor(void *ctx)
{
	Sim *s = (Sim *)ctx;
	s->reads++;
	if (s->pend && s->stage == 1) {
		s->cursor += s->pend_len;
		s->pend = NULL;
		s->stage = 0;
	} else if (s->pend && s->reads == s->at) {
		sim_copy(s, s->pend, s->pend_len);	/* in progress: copied, the cursor not yet moved */
		if (s->complete) {
			s->cursor += s->pend_len;
			s->pend = NULL;
		} else {
			s->stage = 1;
		}
	}
	return s->cursor;
}

static void sim_init(Sim *s, u32 size, u32 guard)
{
	memset(s, 0, sizeof(*s));
	s->mem = (u8 *)calloc(1, size);
	s->size = size;
	s->ring.base = s->mem;
	s->ring.size = size;
	s->ring.guard = guard;
	s->ring.cursor = sim_cursor;
	s->ring.ctx = s;
	s->ring.starts = &s->starts;
	if (sim_latch)
		memset(sim_latch, 0, sizeof(*sim_latch));	/* (a new ring: its cursor from 0 again) */
}

/* Writes game commands [from, to) as the producers would: 0x35 and 0x36 in one write, then
 * `batch` 0: one command a write (direct), else up to `batch` bytes (the engine's queue). */
static SoRepCapture *live;	/* drained after every write (a reader keeping up) */
static void drain_all(SoRepCapture *c, Sim *s);

static void write_cmds(Sim *s, const Game *g, u32 from, u32 to, u32 batch)
{
	u32 i = from;
	while (i < to) {
		u32 j = i + 1, start = g->cmd_at[i];
		if (i == 0 && to > 1)
			j = 2;
		else if (batch)
			while (j < to && (j < g->ncmd ? g->cmd_at[j] : g->n) - start < batch)
				j++;
		{
			u32 end = j < g->ncmd ? g->cmd_at[j] : g->n;
			sim_write(s, g->b + start, end - start);
			if (live)
				drain_all(live, s);
		}
		i = j;
	}
}

/* ---- the capture's helpers -------------------------------------------------------------------- */

static SoRepCapture cap;
static u8 *pool;
static u32 pool_size;
static const u8 foot[13] = {'U', 8, 'm', 'e', 't', 'a', 'd', 'a', 't', 'a', '{', '}', '}'};

static void drain_all(SoRepCapture *c, Sim *s)
{
	int guard = 0;
	while (so_rep_drain(c, &s->ring) && ++guard < 10000000)
		;
}

/* A fresh pool of `size` bytes (filled with what the disc cache left: not zeros) */
static void open_pool(u32 size)
{
	free(pool);
	pool = (u8 *)malloc(size);
	memset(pool, 0xA5, size);
	pool_size = size;
}
#define open_mem() open_pool(4653056)	/* (the Wii's) */

#define BEGIN(match) so_rep_begin(&cap, pool, pool_size, (match), sim.cursor, SO_REP_CAPTURE)

/* A game's span of the pool, copied out (it may wrap at the pool's end) */
static u8 *span_of(const SoRepGame *s)
{
	u8 *b = (u8 *)malloc(s->gz_len + 1);
	u32 i;
	for (i = 0; i < s->gz_len; i++)
		b[i] = pool[(s->at + i) % pool_size];
	return b;
}

static u32 tcrc(u32 crc, const u8 *p, u32 n)
{
	u32 k;
	crc = ~crc;
	while (n--) {
		crc ^= *p++;
		for (k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

/* Slippi's wrapper around a game's raw events (queue.rs add_slp_header_and_footer) */
static u8 *wrapped(const Game *g, u32 *n)
{
	u8 *w = (u8 *)malloc(g->n + 28);
	memcpy(w, "{U\003raw[$U#l", 11);
	put_be32(w + 11, g->n);
	memcpy(w + 15, g->b, g->n);
	memcpy(w + 15 + g->n, foot, 13);
	*n = g->n + 28;
	return w;
}

/* The game's span decodes to exactly the game's events and the footer; its CRC-32s are right; it holds
 * its stream's bytes in the pool */
static int slot_is(u32 slot, const Game *g)
{
	const SoRepGame *s = &cap.g[slot];
	u8 *b, *out, *w;
	u32 used = 0, wn;
	long n;
	int ok;
	if (slot >= cap.ng || s->state != SO_REP_DONE || s->raw_len != g->n || s->held != s->gz_len)
		return 0;
	b = span_of(s);
	out = (u8 *)malloc(g->n + 64);
	n = test_inflate(b, s->gz_len, out, g->n + 64, &used);
	ok = n == (long)(g->n + 13) && used == s->gz_len && !memcmp(out, g->b, g->n) && !memcmp(out + g->n, foot, 13);
	ok = ok && s->gz_crc == tcrc(0, b, s->gz_len);
	w = wrapped(g, &wn);
	ok = ok && s->crc == tcrc(0, w, wn);
	free(w);
	free(out);
	free(b);
	return ok;
}

static int ready_slot(SoRepCapture *c, int ticket)
{
	u32 slot = 0xFFFF;
	return so_rep_ticket(c, ticket, &slot) == SO_REP_READY ? (int)slot : -1;
}

/* A ticket's whole body as the PUT sends it, read back and checked first: SO_REP_B_DONE, or the error */
static u8 *body;
static u32 body_len;

static int body_all(int ticket)
{
	static u8 piece[SO_REP_PIECE];
	SoRepBody b;
	int r = so_rep_body(&b, &cap, ticket), n;
	body_len = 0;
	if (r < 0)
		return r;
	CHECK(so_rep_body_next(&b, piece, sizeof(piece)) < 0);	/* (nothing before the check) */
	while ((r = so_rep_body_check(&b)) == SO_REP_B_MORE)
		;
	if (r < 0)
		return r;
	free(body);
	body = (u8 *)malloc(b.len + SO_REP_PIECE);
	while ((n = so_rep_body_next(&b, body + body_len, SO_REP_PIECE)) > 0)
		body_len += (u32)n;
	return n < 0 ? n : body_len == b.len ? SO_REP_B_DONE : SO_REP_B_INVALID;
}

/* The body is one gzip member of exactly Slippi's wrapper around the game: its header, a stored block
 * with the wrapper's head, the stream, the trailer's CRC-32 and size */
static int body_is(int ticket, const Game *g)
{
	static const u8 gz_head[10] = {0x1F, 0x8B, 8, 0, 0, 0, 0, 0, 0, 255};
	u8 *out, *w;
	u32 used = 0, wn;
	long n;
	int ok;
	if (body_all(ticket) != SO_REP_B_DONE || body_len < 18 + 20 || body_len > SO_REP_PUT_LIMIT)
		return 0;
	w = wrapped(g, &wn);
	out = (u8 *)malloc(wn + 64);
	n = test_inflate(body + 10, body_len - 18, out, wn + 64, &used);
	ok = !memcmp(body, gz_head, 10) && n == (long)wn && used == body_len - 18 && !memcmp(out, w, wn) &&
	     (body[body_len - 8] | body[body_len - 7] << 8 | body[body_len - 6] << 16 | (u32)body[body_len - 5] << 24) ==
		     tcrc(0, w, wn) &&
	     (body[body_len - 4] | body[body_len - 3] << 8 | body[body_len - 2] << 16 | (u32)body[body_len - 1] << 24) == wn;
	free(out);
	free(w);
	return ok;
}

/* ---- the tests -------------------------------------------------------------------------------- */

static Game ga, gb, gc, gd;
static Sim sim;

/* Three games, each kind of producer, the reader keeping up; BD after, before and long before 0x39. */
static void test_replay_games(void)
{
	int t1, t2, t3, s;
	u32 batch;
	for (batch = 0; batch <= 0x4000; batch += 0x2000) {
		sim_init(&sim, 0x40000, 0x4000);
		open_mem();
		make_game(&ga, 11, 900, 1, 0, MATCH);
		make_game(&gb, 12, 700, 2, 0, MATCH);
		make_game(&gc, 14, 40, 3, 0, MATCH);
		BEGIN(MATCH);
		live = &cap;
		/* game 1: drained as it goes, BD after its 0x39 */
		write_cmds(&sim, &ga, 0, ga.ncmd, batch);
		drain_all(&cap, &sim);
		t1 = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
		/* game 2: BD before its 0x39 */
		write_cmds(&sim, &gb, 0, gb.ncmd - 1, batch);
		drain_all(&cap, &sim);
		t2 = so_rep_report(&cap, &sim.starts, 2, 0, sim.cursor);
		CHECK_INT(so_rep_ticket(&cap, t2, (u32 *)&s), SO_REP_WAIT);	/* (no 0x39 yet) */
		live = NULL;
		write_cmds(&sim, &gb, gb.ncmd - 1, gb.ncmd, batch);
		/* game 3 written and reported before the reader reads any of game 2's end */
		write_cmds(&sim, &gc, 0, gc.ncmd, batch);
		t3 = so_rep_report(&cap, &sim.starts, 3, 0, sim.cursor);
		CHECK_INT(so_rep_ticket(&cap, t3, (u32 *)&s), SO_REP_WAIT);
		drain_all(&cap, &sim);
		CHECK_INT(ready_slot(&cap, t1), 0);
		CHECK_INT(ready_slot(&cap, t2), 1);
		CHECK_INT(ready_slot(&cap, t3), 2);
		CHECK(slot_is(0, &ga));
		CHECK(slot_is(1, &gb));
		CHECK(slot_is(2, &gc));
		CHECK_INT(cap.rd.overruns + cap.rd.malformed, 0);
		CHECK(body_is(t2, &gb));
		CHECK(body_is(t1, &ga));
		CHECK(body_is(t1, &ga));	/* (again: the slot is read, never changed) */
		free_game(&ga);
		free_game(&gb);
		free_game(&gc);
		free(sim.mem);
	}
}

/* A small ring wrapping many times, the reader reading every few writes. */
static void test_replay_wrap(void)
{
	int t, k;
	u32 i;
	sim_init(&sim, 0x8000, 0x1000);
	open_mem();
	make_game(&ga, 21, 2000, 1, 0, MATCH);	/* (2.3 MB of bot inputs: over 1 MiB compressed) */
	BEGIN(MATCH);
	for (i = 0; i < ga.ncmd; i += 7) {
		write_cmds(&sim, &ga, i, i + 7 < ga.ncmd ? i + 7 : ga.ncmd, 0);
		for (k = 0; k < 3; k++)
			so_rep_drain(&cap, &sim.ring);
	}
	drain_all(&cap, &sim);
	t = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
	CHECK(sim.cursor > 20 * sim.size);
	CHECK_INT(ready_slot(&cap, t), 0);
	CHECK(slot_is(0, &ga));
	free_game(&ga);
	free(sim.mem);
}

/* Fallen a ring behind: that game is lost (no upload); the next, from a latched start, is whole. */
static void test_replay_overrun(void)
{
	int t1, t2, s;
	sim_init(&sim, 0x40000, 0x4000);
	open_mem();
	make_game(&ga, 31, 400, 1, 0, MATCH);
	make_game(&gb, 32, 30, 2, 0, MATCH);
	BEGIN(MATCH);
	write_cmds(&sim, &ga, 0, 200, 0);
	drain_all(&cap, &sim);
	write_cmds(&sim, &ga, 200, ga.ncmd, 0x4000);	/* (much more than the ring, unread) */
	t1 = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
	write_cmds(&sim, &gb, 0, gb.ncmd, 0);
	t2 = so_rep_report(&cap, &sim.starts, 2, 0, sim.cursor);
	drain_all(&cap, &sim);
	CHECK_INT(cap.rd.overruns, 1);
	CHECK_INT(cap.rd.resyncs, 1);
	CHECK_INT(so_rep_ticket(&cap, t1, (u32 *)&s), SO_REP_NONE);
	CHECK_INT(ready_slot(&cap, t2), 1);
	CHECK(slot_is(1, &gb));
	CHECK_INT(body_all(t1), SO_REP_B_INVALID);	/* no body for the lost game */
	free_game(&ga);
	free_game(&gb);
	free(sim.mem);
}

/* Writes while the reader copies. One in progress (copied, the cursor not yet moved) half a ring
 * behind leaves the copy whole; one that completes while the reader is within the guard of being
 * lapped makes the game lost. */
static void test_replay_lap_during_copy(void)
{
	int t, s;
	u32 i, j;
	static u8 junk[0x400];
	memset(junk, 0x3C, sizeof(junk));
	for (j = 0; j < 2; j++) {
		sim_init(&sim, 0x40000, 0x4000);
		open_mem();
		make_game(&ga, 41, 600, 1, 0, MATCH);
		BEGIN(MATCH);
		write_cmds(&sim, &ga, 0, 140, 0);
		drain_all(&cap, &sim);
		for (i = 140; sim.cursor - cap.rd.pos < (j ? 0x40000 - 0x4000 - 0x200 : 0x20000); i++)
			write_cmds(&sim, &ga, i, i + 1, 0);
		sim.reads = 0;
		if (!j) {
			u32 k = i;
			while (ga.cmd_at[k + 1] - ga.cmd_at[i] <= 0x4000)
				k++;
			sim.pend = ga.b + ga.cmd_at[i];
			sim.pend_len = ga.cmd_at[k] - ga.cmd_at[i];
			sim.at = 1;	/* in progress from the read's first look */
			sim.complete = 0;
			i = k;
		} else {
			sim.pend = junk;
			sim.pend_len = sizeof(junk);
			sim.at = 2;	/* completed during the copy */
			sim.complete = 1;
		}
		so_rep_drain(&cap, &sim.ring);
		live = &cap;
		if (!j)
			write_cmds(&sim, &ga, i, ga.ncmd, 0);
		drain_all(&cap, &sim);
		live = NULL;
		t = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
		if (j) {
			CHECK_INT(so_rep_ticket(&cap, t, (u32 *)&s), SO_REP_NONE);
			make_game(&gb, 42, 20, 2, 0, MATCH);
			write_cmds(&sim, &gb, 0, gb.ncmd, 0);
			drain_all(&cap, &sim);
			CHECK_INT(ready_slot(&cap, so_rep_report(&cap, &sim.starts, 2, 0, sim.cursor)), 1);
			free_game(&gb);
		}
		CHECK_INT(cap.rd.overruns, j);
		if (!j) {
			CHECK_INT(ready_slot(&cap, t), 0);
			CHECK(slot_is(0, &ga));
		} else {
			CHECK_INT(cap.g[0].state, SO_REP_BAD);
			CHECK_INT(so_rep_ticket(&cap, t, (u32 *)&s), SO_REP_NONE);
		}
		free_game(&ga);
		free(sim.mem);
	}
}

/* Tiebreaks and a repeated key: each BD to the newest game started before it, checked by identity. */
static void test_replay_identity(void)
{
	static const u32 id[6][2] = {{1, 0}, {2, 0}, {2, 1}, {2, 1}, {2, 2}, {3, 0}};
	static Game g[6];
	int t[6], s, i;
	sim_init(&sim, 0x100000, 0x4000);
	open_mem();
	BEGIN(MATCH);
	for (i = 0; i < 6; i++) {
		make_game(&g[i], 50 + (u32)i, 60, id[i][0], id[i][1], MATCH);
		write_cmds(&sim, &g[i], 0, g[i].ncmd, 0x1000);
		/* the first (2, 1) has no BD (its game was replayed); the rest do */
		t[i] = i == 2 ? -1 : so_rep_report(&cap, &sim.starts, id[i][0], id[i][1], sim.cursor);
	}
	drain_all(&cap, &sim);
	for (i = 0; i < 6; i++)
		if (i != 2) {
			CHECK_INT(ready_slot(&cap, t[i]), i);
			CHECK(slot_is((u32)i, &g[i]));
		}
	CHECK_INT(cap.g[2].has_bd, 0);
	/* a second BD for one game, a BD naming another game, a BD with no game before it */
	CHECK_INT(so_rep_ticket(&cap, so_rep_report(&cap, &sim.starts, 3, 0, sim.cursor), (u32 *)&s), SO_REP_NONE);
	for (i = 0; i < 6; i++)
		free_game(&g[i]);
	free(sim.mem);

	sim_init(&sim, 0x100000, 0x4000);
	open_mem();
	BEGIN(MATCH);
	t[0] = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);	/* before any game */
	make_game(&ga, 61, 40, 2, 0, MATCH);
	make_game(&gb, 62, 40, 3, 0, "mode.ranked-other-0002");
	write_cmds(&sim, &ga, 0, ga.ncmd, 0);
	t[1] = so_rep_report(&cap, &sim.starts, 2, 1, sim.cursor);	/* the stream says tiebreak 0 */
	write_cmds(&sim, &gb, 0, gb.ncmd, 0);
	t[2] = so_rep_report(&cap, &sim.starts, 3, 0, sim.cursor);	/* another set's match ID */
	drain_all(&cap, &sim);
	CHECK_INT(so_rep_ticket(&cap, t[0], (u32 *)&s), SO_REP_NONE);
	CHECK_INT(so_rep_ticket(&cap, t[1], (u32 *)&s), SO_REP_NONE);
	CHECK_INT(so_rep_ticket(&cap, t[2], (u32 *)&s), SO_REP_NONE);
	CHECK_INT(body_all(t[1]), SO_REP_B_INVALID);	/* (a BD, not its own) */
	free_game(&ga);
	free_game(&gb);
	free(sim.mem);

	/* An ID of 51 bytes or more: the Game Start has its first 51 and no NUL, and all 51 count (one
	 * differing only in the 51st is another set's) */
	{
		static const char longer[] = "mode.ranked-2026-12-13T21:05:03.123456789Z-0123456789abcdef";
		char other[sizeof(longer)];
		memcpy(other, longer, sizeof(longer));
		other[50] = 'X';
		sim_init(&sim, 0x100000, 0x4000);
		open_mem();
		BEGIN(longer);
		make_game(&ga, 63, 40, 1, 0, longer);
		make_game(&gb, 64, 40, 2, 0, other);
		write_cmds(&sim, &ga, 0, ga.ncmd, 0);
		t[0] = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
		write_cmds(&sim, &gb, 0, gb.ncmd, 0);
		t[1] = so_rep_report(&cap, &sim.starts, 2, 0, sim.cursor);
		drain_all(&cap, &sim);
		CHECK_INT(ready_slot(&cap, t[0]), 0);
		CHECK_INT(so_rep_ticket(&cap, t[1], (u32 *)&s), SO_REP_NONE);
		free_game(&ga);
		free_game(&gb);
		free(sim.mem);
	}
}

/* Framing: a game with no 0x39, a command no table sizes (or bigger than a piece), bad tables,
 * stray bytes, partial writes. */
static void test_replay_framing(void)
{
	int t1, t2, t3, s, v;
	for (v = 0; v < 2; v++) {
	sim_init(&sim, 0x100000, 0x4000);
	open_mem();
	BEGIN(MATCH);
	make_game(&ga, 71, 50, 1, 0, MATCH);
	make_game(&gb, 72, 50, 2, 0, MATCH);
	make_game(&gc, 73, 50, 3, 0, MATCH);
	write_cmds(&sim, &ga, 0, ga.ncmd - 1, 0);	/* no 0x39 */
	t1 = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
	write_cmds(&sim, &gb, 0, 300, 0);
	sim_write(&sim, (const u8 *)(v ? "\x3D\x01\x02" : "\x77\x01\x02"), 3);	/* not in the table; too big */
	write_cmds(&sim, &gb, 300, gb.ncmd, 0);
	t2 = so_rep_report(&cap, &sim.starts, 2, 0, sim.cursor);
	write_cmds(&sim, &gc, 0, gc.ncmd, 0);
	t3 = so_rep_report(&cap, &sim.starts, 3, 0, sim.cursor);
	drain_all(&cap, &sim);
	CHECK_INT(so_rep_ticket(&cap, t1, (u32 *)&s), SO_REP_NONE);
	CHECK_INT(so_rep_ticket(&cap, t2, (u32 *)&s), SO_REP_NONE);
	CHECK_INT(ready_slot(&cap, t3), 2);
	CHECK(slot_is(2, &gc));
	CHECK_INT(cap.rd.malformed, 2);
	free_game(&ga);
	free_game(&gb);
	free(sim.mem);
	}

	/* bad tables: no 0x39 named, a size of 0, a command twice, a length not 3n + 1 */
	{
		static const u8 bad_tables[4][8] = {
			{0x35, 4, 0x36, 0x00, 0x10},
			{0x35, 7, 0x39, 0x00, 0x06, 0x36, 0x00, 0x00},
			{0x35, 7, 0x39, 0x00, 0x06, 0x39, 0x00, 0x06},
			{0x35, 3, 0x39, 0x00},
		};
		static const u32 lens[4] = {5, 8, 8, 4};
		int i;
		for (i = 0; i < 4; i++) {
			sim_init(&sim, 0x100000, 0x4000);
			open_mem();
			BEGIN(MATCH);
			sim_write(&sim, bad_tables[i], lens[i]);
			write_cmds(&sim, &gc, 0, gc.ncmd, 0);
			t3 = so_rep_report(&cap, &sim.starts, 3, 0, sim.cursor);
			drain_all(&cap, &sim);
			CHECK_INT(cap.rd.malformed, 1);
			CHECK_INT(ready_slot(&cap, t3), 0);	/* (the bad 0x35 had no slot) */
			free(sim.mem);
		}
	}

	/* stray commands between games are passed over; a write cut short waits for the rest */
	sim_init(&sim, 0x100000, 0x4000);
	open_mem();
	BEGIN(MATCH);
	make_game(&ga, 74, 50, 1, 0, MATCH);
	write_cmds(&sim, &ga, 0, ga.ncmd, 0);
	drain_all(&cap, &sim);
	t1 = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
	sim_write(&sim, gc.b + gc.cmd_at[5], 9);	/* (a bookend's worth: 0x3C is 9 bytes) */
	sim.mem[(sim.cursor - 9) % sim.size] = 0x3C;
	sim_write(&sim, gc.b, 1);	/* half a 0x35 ... */
	drain_all(&cap, &sim);
	CHECK_INT(cap.rd.stray, 1);
	CHECK_INT(cap.ng, 1);
	sim_write(&sim, gc.b + 1, gc.cmd_at[2] - 1);	/* ... and the rest */
	write_cmds(&sim, &gc, 2, gc.ncmd, 0);
	t3 = so_rep_report(&cap, &sim.starts, 3, 0, sim.cursor);
	drain_all(&cap, &sim);
	CHECK_INT(ready_slot(&cap, t1), 0);
	CHECK_INT(ready_slot(&cap, t3), 1);
	CHECK(slot_is(1, &gc));
	CHECK_INT(cap.rd.malformed + cap.rd.overruns, 0);
	free_game(&ga);
	free_game(&gc);
	free(sim.mem);
}

/* Writes the reader cannot size between games (outside 0x35..0x39: a command no table has) cost
 * no game: before the first, between a game's 0x39 and its BD, after the last, and between every
 * game of a 15-game set. */
static void test_replay_between_games(void)
{
	static const u8 junk[3] = {0x8A, 0x01, 0x02};
	int t[15], i, s;
	sim_init(&sim, 0x100000, 0x4000);
	open_mem();
	BEGIN(MATCH);
	live = &cap;
	sim_write(&sim, junk, sizeof(junk));
	for (i = 0; i < 15; i++) {
		make_game(&ga, 200 + (u32)i, 20, 1 + (u32)i / 5, (u32)i % 5, MATCH);
		write_cmds(&sim, &ga, 0, ga.ncmd, 0x800);
		sim_write(&sim, junk, sizeof(junk));
		drain_all(&cap, &sim);
		t[i] = so_rep_report(&cap, &sim.starts, 1 + (u32)i / 5, (u32)i % 5, sim.cursor);
		if (i == 14)
			sim_write(&sim, junk, sizeof(junk));
		drain_all(&cap, &sim);
		CHECK_INT(ready_slot(&cap, t[i]), i);
		CHECK(slot_is((u32)i, &ga));
		free_game(&ga);
	}
	live = NULL;
	CHECK_INT(cap.rd.malformed, 16);	/* (the last two in one lost stretch) */
	CHECK(!cap.full);
	for (i = 0; i < 15; i++)
		CHECK_INT(so_rep_ticket(&cap, t[i], (u32 *)&s), SO_REP_READY);
	free(sim.mem);
}

/* The stream length game g compresses to (a pool big enough) */
static u32 gz_len_of(const Game *g)
{
	u32 n;
	sim_init(&sim, 0x100000, 0x4000);
	open_pool(8u << 20);
	BEGIN(MATCH);
	write_cmds(&sim, g, 0, g->ncmd, 0);
	so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
	drain_all(&cap, &sim);
	n = cap.g[0].state == SO_REP_DONE ? cap.g[0].gz_len : 0;
	free(sim.mem);
	return n;
}

/* Games a, b, c (game indices 1, 2, 3) written and drained one after the other, each BD after its 0x39 */
static int tk[3];
static void play3(const Game *a, const Game *b, const Game *c)
{
	const Game *g[3] = {a, b, c};
	int i;
	for (i = 0; i < 3 && g[i]; i++) {
		write_cmds(&sim, g[i], 0, g[i]->ncmd, 0x1000);
		drain_all(&cap, &sim);
		tk[i] = so_rep_report(&cap, &sim.starts, 1 + (u32)i, 0, sim.cursor);
		drain_all(&cap, &sim);
	}
}

/* The pool: a corrupt byte caught before anything is sent; its exact capacity; a game with no room lost and
 * the next captured once space came back (capture order); spans that wrap at the pool's end; the space given
 * back game by game, in capture order only; a game never paired, a lost one, one never finished. */
static void test_replay_pool(void)
{
	u32 la, lb, lc, i;
	int s;
	make_game(&ga, 81, 200, 1, 0, MATCH);
	make_game(&gb, 82, 120, 2, 0, MATCH);
	make_game(&gc, 83, 60, 3, 0, MATCH);
	la = gz_len_of(&ga);
	lb = gz_len_of(&gb);
	lc = gz_len_of(&gc);
	CHECK(la > lb && lb > lc && lc > SO_REP_PIECE);

	/* a byte of the span changed (the pool written over): the check catches it, nothing to send */
	sim_init(&sim, 0x100000, 0x4000);
	open_mem();
	BEGIN(MATCH);
	play3(&ga, NULL, NULL);
	CHECK_INT(ready_slot(&cap, tk[0]), 0);
	pool[cap.g[0].at + SO_REP_PIECE + 100] ^= 0x40;
	CHECK_INT(body_all(tk[0]), SO_REP_B_CHECK);
	pool[cap.g[0].at + SO_REP_PIECE + 100] ^= 0x40;
	CHECK(body_is(tk[0], &ga));
	pool[cap.g[0].gz_len] ^= 0x40;	/* (past its span: not its) */
	CHECK(body_is(tk[0], &ga));
	CHECK(so_rep_body(&(SoRepBody){0}, &cap, 7) < 0);	/* no such ticket */
	free(sim.mem);

	/* exactly the room: kept; a byte less: lost (FULL), its span back at once, play goes on */
	for (s = 0; s < 2; s++) {
		sim_init(&sim, 0x100000, 0x4000);
		open_pool(la - (u32)s);
		BEGIN(MATCH);
		play3(&ga, NULL, NULL);
		if (!s) {
			CHECK(slot_is(0, &ga) && body_is(tk[0], &ga));
			CHECK(so_rep_in_use(&cap) == la && cap.peak == la && !cap.fulls);
		} else {
			CHECK_INT(cap.g[0].state, SO_REP_BAD);
			CHECK_INT(cap.g[0].why, SO_REP_W_FULL);
			CHECK_INT(so_rep_ticket(&cap, tk[0], &i), SO_REP_NONE);
			CHECK(so_rep_in_use(&cap) == 0 && cap.g[0].held == 0 && cap.fulls == 1 && cap.peak < la);
			CHECK_INT(body_all(tk[0]), SO_REP_B_INVALID);
		}
		free(sim.mem);
	}

	/* a and b held; c finds no room: lost; a given back: the next game (d, as c) is whole, its span wrapping */
	sim_init(&sim, 0x100000, 0x4000);
	open_pool(la + lb + lc - 1);
	BEGIN(MATCH);
	play3(&ga, &gb, &gc);
	CHECK(slot_is(0, &ga) && slot_is(1, &gb));
	CHECK_INT(cap.g[2].why, SO_REP_W_FULL);
	CHECK_INT(so_rep_in_use(&cap), la + lb);
	so_rep_release(&cap, tk[1]);	/* (b first: a still held, nothing comes back) */
	CHECK_INT(so_rep_in_use(&cap), la + lb);
	CHECK_INT(cap.tail, 0);
	so_rep_release(&cap, tk[0]);	/* (a: a's and b's back; c's was at once) */
	CHECK_INT(so_rep_in_use(&cap), 0);
	CHECK_INT(cap.tail, 3);
	make_game(&gd, 85, 90, 4, 0, MATCH);	/* (longer than c: it must wrap) */
	write_cmds(&sim, &gd, 0, gd.ncmd, 0);
	drain_all(&cap, &sim);
	s = so_rep_report(&cap, &sim.starts, 4, 0, sim.cursor);
	drain_all(&cap, &sim);
	CHECK_INT(ready_slot(&cap, s), 3);
	CHECK(cap.g[3].at % pool_size + cap.g[3].gz_len > pool_size);	/* (it wraps) */
	CHECK(slot_is(3, &gd));
	CHECK(body_is(s, &gd));
	CHECK(cap.g[3].gz_len >= lc && so_rep_in_use(&cap) == cap.g[3].gz_len);
	free_game(&gd);
	free(sim.mem);

	/* a game that is not the set's (its BD paired, never uploadable) and one with no BD, the set settled:
	 * both given back without a release; an unfinished one (a new 0x35 before its 0x39): lost at once */
	sim_init(&sim, 0x100000, 0x4000);
	open_mem();
	BEGIN(MATCH);
	write_cmds(&sim, &ga, 0, ga.ncmd - 1, 0);	/* (no 0x39) */
	make_game(&gd, 84, 40, 9, 0, MATCH);
	write_cmds(&sim, &gd, 0, gd.ncmd, 0);
	tk[0] = so_rep_report(&cap, &sim.starts, 2, 0, sim.cursor);	/* (names game 2: it is game 9) */
	write_cmds(&sim, &gc, 0, gc.ncmd, 0);	/* (no BD) */
	drain_all(&cap, &sim);
	CHECK(cap.g[0].state == SO_REP_BAD && cap.g[0].why == SO_REP_W_LOST && cap.g[0].held == 0);	/* (the reader drops it) */
	CHECK(cap.g[1].state == SO_REP_DONE && cap.g[2].state == SO_REP_DONE);
	so_rep_reclaim(&cap);
	CHECK_INT(cap.tail, 2);	/* (game 9's back: its ticket can never upload it; c's waits for the set's end) */
	so_rep_settle(&cap);
	so_rep_reclaim(&cap);
	CHECK_INT(cap.tail, 3);
	CHECK_INT(so_rep_in_use(&cap), 0);
	free_game(&gd);
	free(sim.mem);

	/* the discard arm's control: every game compressed and its CRCs made, nothing kept, nothing uploadable */
	sim_init(&sim, 0x100000, 0x4000);
	open_mem();
	so_rep_begin(&cap, NULL, 0, MATCH, sim.cursor, SO_REP_DISCARD);
	play3(&ga, &gb, NULL);
	CHECK(cap.g[0].state == SO_REP_BAD && cap.g[0].why == SO_REP_W_DISCARDED && cap.g[0].gz_len == la);
	CHECK(cap.g[1].why == SO_REP_W_DISCARDED && cap.g[1].gz_len == lb && cap.g[1].gz_crc != 0 && cap.g[1].crc != 0);
	CHECK(cap.alloc == 0 && cap.peak == 0 && cap.ended == 2);
	CHECK_INT(so_rep_ticket(&cap, tk[0], &i), SO_REP_NONE);
	for (i = 0; i < pool_size && pool[i] == 0xA5; i++)
		;
	CHECK_INT(i, pool_size);	/* (the pool untouched) */
	free(sim.mem);
	free_game(&ga);
	free_game(&gb);
	free_game(&gc);
}

/* The PUT's limit, framing counted: a body of exactly the limit is kept, one byte more is refused (the
 * game not uploaded); a real game too big for it (incompressible, 13 MB) stops at the limit and never
 * writes past its slot. */
static void test_replay_limit(void)
{
	int t, s;
	u32 exact;
	CHECK_INT(SO_REP_PUT_LIMIT, 10000000);	/* (Slippi's X-Goog-Content-Length-Range: 0,10000000) */
	sim_init(&sim, 0x100000, 0x4000);
	open_mem();
	make_game(&ga, 91, 400, 1, 0, MATCH);
	BEGIN(MATCH);
	write_cmds(&sim, &ga, 0, ga.ncmd, 0x4000);
	t = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
	drain_all(&cap, &sim);
	CHECK_INT(ready_slot(&cap, t), 0);
	CHECK(body_is(t, &ga));
	exact = body_len;
	CHECK_INT(exact, cap.g[0].gz_len + SO_REP_FRAMING);
	free(sim.mem);
	for (s = 0; s < 2; s++) {
		sim_init(&sim, 0x100000, 0x4000);
		open_mem();
		BEGIN(MATCH);
		cap.limit = exact - (u32)s;
		write_cmds(&sim, &ga, 0, ga.ncmd, 0x4000);
		t = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
		drain_all(&cap, &sim);
		if (s == 0) {
			CHECK(body_is(t, &ga));
			CHECK_INT(body_len, exact);
		} else {
			CHECK_INT(so_rep_ticket(&cap, t, (u32 *)&exact), SO_REP_NONE);
			CHECK_INT(cap.g[0].why, SO_REP_W_OVERSIZE);
			CHECK_INT(body_all(t), SO_REP_B_INVALID);
		}
		free(sim.mem);
	}
	free_game(&ga);

	/* 10,000,000 bytes the real limit: a game whose body would be over it */
	sim_init(&sim, 0x100000, 0x4000);
	open_pool(12u << 20);	/* (past the PUT's limit: the limit, not the room, stops it) */
	make_game(&ga, 93, 13000, 1, 0, MATCH);
	CHECK(ga.n > 12000000);
	BEGIN(MATCH);
	live = &cap;
	write_cmds(&sim, &ga, 0, ga.ncmd, 0x4000);
	live = NULL;
	t = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
	drain_all(&cap, &sim);
	CHECK_INT(so_rep_ticket(&cap, t, (u32 *)&s), SO_REP_NONE);
	CHECK_INT(cap.g[0].why, SO_REP_W_OVERSIZE);
	CHECK(cap.g[0].gz_len <= SO_REP_PUT_LIMIT - SO_REP_FRAMING && cap.g[0].gz_len > SO_REP_PUT_LIMIT - SO_REP_FRAMING - SO_GZ_OUT);
	CHECK(cap.alloc == 0 && cap.g[0].held == 0 && cap.peak > 9000000);	/* (its span back at once) */
	free_game(&ga);
	free(sim.mem);
}

/* More games than slots: a BD after the table is full is never paired with an older game; the capture
 * off (a test's control) writes nothing and pairs no game. */
static void test_replay_slots_full(void)
{
	int t = -1, s, i;
	for (s = 0; s < 2; s++) {
		sim_init(&sim, 0x100000, 0x4000);
		open_mem();
		so_rep_begin(&cap, pool, pool_size, MATCH, sim.cursor, s ? SO_REP_OFF : SO_REP_CAPTURE);
		for (i = 0; i < SO_REP_SLOTS + 2; i++) {
			make_game(&ga, 100 + (u32)i, 3, 1, 0, MATCH);
			write_cmds(&sim, &ga, 0, ga.ncmd, 0);
			free_game(&ga);
			drain_all(&cap, &sim);
			if (i == SO_REP_SLOTS || (s && i == 0))
				t = so_rep_report(&cap, &sim.starts, 1, 0, sim.cursor);
			drain_all(&cap, &sim);
			if (s && i == 0)
				CHECK_INT(so_rep_ticket(&cap, t, (u32 *)&i), SO_REP_NONE);
		}
		CHECK(cap.full);
		CHECK_INT(so_rep_ticket(&cap, t, (u32 *)&i), SO_REP_NONE);
		CHECK_INT(cap.ng, SO_REP_SLOTS);
		CHECK_INT(cap.ended, SO_REP_SLOTS);
		CHECK(s ? cap.peak == 0 : cap.alloc >= SO_REP_SLOTS);
		CHECK_INT(cap.g[3].why, s ? SO_REP_W_OFF : 0);
		free(sim.mem);
	}
}

/* The encoder's own bytes: a raw stream (no gzip framing), an empty input, a failing sink; the CRC-32
 * and its combination as zlib's. */
static SoGz gz;
static u8 gz_out[1 << 16];
static u32 gz_n;

static int gz_sink(void *ctx, const u8 *d, u32 n)
{
	if (gz_n + n > sizeof(gz_out))
		return -1;
	memcpy(gz_out + gz_n, d, n);
	gz_n += n;
	return 0;
}

static int gz_fail(void *ctx, const u8 *d, u32 n)
{
	return -1;
}

static void test_replay_gzip(void)
{
	static u8 big[20000], back[20100];
	u32 i, used;
	gz_n = 0;
	so_gz_init(&gz, gz_sink, NULL);
	CHECK_INT(so_gz_finish(&gz), 0);
	CHECK(gz_n >= 1 && gz_n < 8 && test_inflate(gz_out, gz_n, back, sizeof(back), &used) == 0 && used == gz_n);
	CHECK(so_gz_write(&gz, big, 1) < 0);	/* (finished) */
	CHECK_INT(so_gz_crc32(0, (const u8 *)"123456789", 9), 0xCBF43926u);
	/* the combination: crc(A then B) from crc(A), crc(B) and B's length, as zlib's crc32_combine */
	CHECK_INT(so_gz_crc32_combine(so_gz_crc32(0, (const u8 *)"1234", 4), so_gz_crc32(0, (const u8 *)"56789", 5), 5),
		0xCBF43926u);
	for (i = 0; i < sizeof(big); i++)
		big[i] = (u8)(i * 2654435761u >> 13);
	CHECK_INT(so_gz_crc32_combine(tcrc(0, big, 15), tcrc(0, big + 15, sizeof(big) - 15), sizeof(big) - 15), tcrc(0, big, sizeof(big)));
	CHECK_INT(so_gz_crc32_combine(0x12345678u, 0, 0), 0x12345678u);
	/* a failing sink: latched, nothing after */
	so_gz_init(&gz, gz_fail, NULL);
	CHECK(so_gz_write(&gz, big, sizeof(big)) < 0);
	CHECK(so_gz_finish(&gz) < 0);
	/* pseudo-random bytes and zeros: decoded exactly, their CRC and size kept */
	gz_n = 0;
	so_gz_init(&gz, gz_sink, NULL);
	CHECK_INT(so_gz_write(&gz, big, sizeof(big)), 0);
	CHECK_INT(so_gz_finish(&gz), 0);
	CHECK(test_inflate(gz_out, gz_n, back, sizeof(back), &used) == (long)sizeof(big) && used == gz_n &&
	      !memcmp(back, big, sizeof(big)));
	CHECK_INT(gz.crc, tcrc(0, big, sizeof(big)));
	memset(big, 0, sizeof(big));
	gz_n = 0;
	so_gz_init(&gz, gz_sink, NULL);
	CHECK_INT(so_gz_write(&gz, big, sizeof(big)), 0);
	CHECK_INT(so_gz_finish(&gz), 0);
	CHECK(gz_n < 200);
	CHECK(test_inflate(gz_out, gz_n, back, sizeof(back), &used) == (long)sizeof(big) && !memcmp(back, big, sizeof(big)));
	CHECK_INT(gz.isize, sizeof(big));
	CHECK_INT(gz.total_out, gz_n);
}

/* ---- so_ranked_upload: the drain, the BDs, the upload job ----------------------------------- */

void test_http_script(const char *answer);	/* test_http.c */
const char *test_http_sent(u32 *len, int *opens, int *resumes);

static int quiet_calls, quiet_after, quiet_prio_ok;
static int quiet_test(void)
{
	quiet_prio_ok &= host_priority == SO_CPU_WORK_PRIORITY;
	return ++quiet_calls > quiet_after;
}

/* Between games, but each look costs the host's clock 30 s: a PUT as slow as one out of a set
 * (J1213-033: the main loop's 20 us passes leave the worker 26-33 KB/s) */
static int slow_quiet(void)
{
	so_sleep_us(30000000);
	return 1;
}

static int play_calls, play_after;
static int play_test(void)
{
	return ++play_calls > play_after;
}

static const char *const test_hosts[] = {"upload.slippwii.test"};
#define URL "https://upload.slippwii.test:8443/ranked-replays/ab12.slp?X-Goog-Signature=a%2Fb+c%3D&x=1"
#define OK_ANSWER "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n"

static SoRupUpload opts(void)
{
	SoRupUpload o;
	memset(&o, 0, sizeof(o));
	o.hosts = test_hosts;
	o.nhosts = 1;
	o.addr = 0x7F000001;
	o.test_port = 8443;
	o.deadline_ms = so_time_ms() + 3600000;
	return o;
}

static void drain_until_idle(SoRup *u)
{
	int guard = 0;
	while (so_rup_drain_step(u) && ++guard < 1000000)
		;
}

/* The PUT just sent: its head as Slippi Dolphin's, its body gzip of exactly the wrapper around g */
static int put_is(const Game *g)
{
	const char *sent;
	char head[512], want[512];
	u8 *w, *out;
	u32 len, hl, used = 0, wn, n;
	int opens, resumes, ok;
	long got;
	sent = test_http_sent(&len, &opens, &resumes);
	for (hl = 0; hl + 4 <= len && memcmp(sent + hl, "\r\n\r\n", 4); hl++)
		;
	hl += 4;
	if (opens != 1 || hl >= sizeof(head) || hl > len)
		return 0;
	memcpy(head, sent, hl);
	head[hl] = '\0';
	so_snprintf(want, sizeof(want), "PUT /ranked-replays/ab12.slp?X-Goog-Signature=a%%2Fb+c%%3D&x=1 HTTP/1.1\r\n"
		"Host: upload.slippwii.test:8443\r\n" "User-Agent: SlippWii/%s (slippi: " SO_APP_VERSION_DEFAULT ") (o: Wii)\r\n"
		"Content-Type: application/octet-stream\r\nContent-Encoding: gzip\r\n"
		"X-Goog-Content-Length-Range: 0,10000000\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
		SLIPPWII_VERSION, (unsigned)(len - hl));
	CHECK_STR(head, want);
	n = len - hl;
	if (n < 38)
		return 0;
	w = wrapped(g, &wn);
	out = (u8 *)malloc(wn + 64);
	got = test_inflate((const u8 *)sent + hl + 10, n - 18, out, wn + 64, &used);
	ok = !strcmp(head, want) && got == (long)wn && used == n - 18 && !memcmp(out, w, wn) &&
	     !memcmp(sent + hl, "\x1F\x8B\x08", 3);
	free(out);
	free(w);
	return ok;
}

/* A set of three games through the drain (BDs after a 0x39 and before one); each game's PUT as soon as
 * its replay is whole, the set still going: its exact head and body, one connection; a PUT the next
 * game stops (not its attempt: made again, whole); every way an upload is refused or fails, none
 * sending more than its one PUT and the worker's priority always given back. */
static void test_rup_set(void)
{
	static u8 arena[256 * 1024];
	SoRup *u;
	SoRupUpload o = opts();
	SoRupStats st;
	u32 len, i;
	int opens, resumes, t1, t2, t3, before;
	volatile int cancel = 0;
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	u = so_rup_new();
	CHECK(u != NULL);
	if (!u)
		return;
	CHECK_INT(so_rup_drain_thread(u), -1);	/* (no threads on the host: the steps are called here) */
	sim_init(&sim, 1u << 20, SO_RUP_RING_GUARD);
	sim_latch = so_rup_starts();
	make_game(&ga, 11, 40, 1, 0, MATCH);
	make_game(&gb, 12, 30, 2, 0, MATCH);
	make_game(&gd, 15, 300, 3, 0, MATCH);
	write_cmds(&sim, &ga, 0, 3, 0);	/* (a game before the set: not the set's) */
	open_mem();
	so_rup_begin_set(u, &sim.ring, MATCH, SO_REP_CAPTURE, pool, pool_size);
	CHECK_INT(so_rup_note_bd(u, 9, 0), 0);	/* (a BD for no game of the set: ticket 0, never uploadable) */
	write_cmds(&sim, &ga, 3, ga.ncmd, 512);	/* (its end: the set's first write is no 0x35) */
	make_game(&gc, 13, 40, 1, 0, MATCH);
	write_cmds(&sim, &gc, 0, gc.ncmd, 0);
	drain_until_idle(u);
	t1 = so_rup_note_bd(u, 1, 0);	/* game 1: its BD after its 0x39 */
	CHECK_INT(so_rup_ready(u, t1), SO_REP_WAIT);	/* (queued: the drain has not taken it yet) */
	CHECK_INT(so_rup_upload(u, t1, URL, &o, NULL, NULL, &cancel), SO_RUP_NOT_READY);
	write_cmds(&sim, &gb, 0, gb.ncmd - 1, 4096);
	t2 = so_rup_note_bd(u, 2, 0);	/* game 2: its BD before its 0x39 */
	drain_until_idle(u);
	CHECK(t1 == 1 && t2 == 2);
	CHECK_INT(so_rup_ready(u, t1), SO_REP_READY);
	CHECK_INT(so_rup_ready(u, t2), SO_REP_WAIT);
	CHECK_INT(so_rup_ready(u, 0), SO_REP_NONE);
	CHECK(!so_rup_settled(u));

	/* game 1's PUT in the set, between games: after three waits for quiet */
	before = host_priority_changes;
	quiet_calls = 0;
	quiet_after = 3;
	quiet_prio_ok = 1;
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, t1, URL, &o, quiet_test, NULL, &cancel), SO_RUP_OK);
	CHECK(quiet_prio_ok && host_priority == 0x30 && host_priority_changes == before + 2);
	so_rup_stats(u, &st);
	CHECK(st.waits == 3 && st.last_http == 0 && st.body_len > 38);
	CHECK(put_is(&gc));
	CHECK_INT(so_rup_upload(u, t1, URL, &o, NULL, NULL, &cancel), SO_RUP_ALREADY);	/* (one attempt a game) */
	CHECK_INT(so_rup_upload(u, t2, URL, &o, NULL, NULL, &cancel), SO_RUP_NOT_READY);	/* (no 0x39 yet) */

	write_cmds(&sim, &gb, gb.ncmd - 1, gb.ncmd, 0);
	write_cmds(&sim, &gd, 0, gd.ncmd, 0x4000);
	t3 = so_rup_note_bd(u, 3, 0);
	drain_until_idle(u);
	CHECK_INT(so_rup_ready(u, t3), SO_REP_READY);
	CHECK(so_rup_game(u, 2) && so_rup_game(u, 2)->gz_len > 2 * SO_REP_PIECE);	/* (a body of several pieces) */

	/* game 3: the next game comes in its read-back (nothing sent), then in its body (the PUT stops): neither
	 * is its attempt; then whole */
	play_calls = 0;
	play_after = 0;
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, t3, URL, &o, NULL, play_test, &cancel), SO_RUP_CUT);
	test_http_sent(&len, &opens, &resumes);
	CHECK(opens == 0 && host_priority == 0x30);
	play_calls = 0;
	play_after = (int)(so_rup_game(u, 2)->gz_len / SO_REP_PIECE) + 4;	/* (past the read-back's pieces and the PUT's start: in the body) */
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, t3, URL, &o, NULL, play_test, &cancel), SO_RUP_CUT);
	test_http_sent(&len, &opens, &resumes);
	CHECK(opens == 1 && host_priority == 0x30);
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, t3, URL, &o, NULL, NULL, &cancel), SO_RUP_OK);
	CHECK(put_is(&gd));
	CHECK_INT(so_rup_upload(u, t3, URL, &o, NULL, NULL, &cancel), SO_RUP_ALREADY);

	so_rup_end_set(u);
	write_cmds(&sim, &ga, 0, 3, 0);	/* (the next game, after the set: never read) */
	drain_until_idle(u);
	CHECK(so_rup_settled(u));
	CHECK_INT(so_rup_note_bd(u, 4, 0), -1);	/* (after the set) */
	so_rup_stats(u, &st);
	CHECK_INT(st.bds, 4);
	CHECK_INT(st.bds_dropped, 1);
	CHECK(st.pieces > 0 && !st.overruns);
	CHECK_INT(so_rup_ended(u), 3);

	/* game 2: the PUT fails (the connection closes, no answer): that is all, nothing more is sent */
	test_http_script(NULL);
	CHECK_INT(so_rup_upload(u, t2, URL, &o, NULL, NULL, &cancel), SO_RUP_PUT_FAILED);
	so_rup_stats(u, &st);
	CHECK(st.last_http == SO_HTTP_LOST);
	test_http_sent(&len, &opens, &resumes);
	CHECK(opens == 1 && host_priority == 0x30);
	CHECK_INT(so_rup_upload(u, t2, URL, &o, NULL, NULL, &cancel), SO_RUP_ALREADY);

	/* ticket 0 (a BD whose game is not the set's) and tickets never given */
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, 0, URL, &o, NULL, NULL, &cancel), SO_RUP_NO_REPLAY);
	CHECK_INT(so_rup_upload(u, 7, URL, &o, NULL, NULL, &cancel), SO_RUP_NO_REPLAY);
	CHECK_INT(so_rup_upload(u, -1, URL, &o, NULL, NULL, &cancel), SO_RUP_NO_REPLAY);
	test_http_sent(&len, &opens, &resumes);
	CHECK(opens == 0 && host_priority == 0x30);
	so_rup_free(u);
	for (i = 0; i < 4; i++)
		free_game(i == 0 ? &ga : i == 1 ? &gb : i == 2 ? &gc : &gd);
	free(sim.mem);
}

/* A set's fifteen games (the most a set has: SO_REP_SLOTS), each uploaded between games as it ends,
 * each PUT exactly its game */
static void test_rup_fifteen(void)
{
	static Game gs[SO_REP_SLOTS];
	SoRup *u;
	SoRupUpload o = opts();
	volatile int cancel = 0;
	int i, t;
	u = so_rup_new();
	sim_init(&sim, 1u << 20, SO_RUP_RING_GUARD);
	open_mem();
	so_rup_begin_set(u, &sim.ring, MATCH, SO_REP_CAPTURE, pool, pool_size);
	for (i = 0; i < SO_REP_SLOTS; i++) {
		make_game(&gs[i], 300 + (u32)i, 30 + (u32)i * 7, 1 + (u32)i, 0, MATCH);
		write_cmds(&sim, &gs[i], 0, gs[i].ncmd, i % 2 ? 4096 : 0);
		t = so_rup_note_bd(u, 1 + (u32)i, 0);
		CHECK_INT(t, i);
		drain_until_idle(u);
		CHECK_INT(so_rup_ready(u, t), SO_REP_READY);
		test_http_script(OK_ANSWER);
		CHECK_INT(so_rup_upload(u, t, URL, &o, NULL, NULL, &cancel), SO_RUP_OK);
		CHECK(put_is(&gs[i]));
	}
	so_rup_end_set(u);
	drain_until_idle(u);
	CHECK(so_rup_settled(u));
	CHECK_INT(so_rup_ended(u), SO_REP_SLOTS);
	for (i = 0; i < SO_REP_SLOTS; i++)
		free_game(&gs[i]);
	so_rup_free(u);
	free(sim.mem);
}

extern void (*test_http_on_read)(void);	/* test_http.c */
static SoRup *wait_u;
static u32 wait_ms;
static int wait_seen;

static void note_wait(void)
{
	if (!wait_seen++)
		wait_ms = so_rup_answer_wait_ms(wait_u);
}

/* URLs that are refused before anything is done, then no deadline, a cancel and a deadline. */
static void test_rup_refusals(void)
{
	SoRup *u;
	SoRupUpload o = opts();
	SoRupStats st;
	u32 len;
	int opens, resumes, t, i;
	volatile int cancel = 0;
	static const char *const bad[] = {
		"http://upload.slippwii.test:8443/x",	/* not https */
		"https://upload.slippwii.test:8444/x",	/* another port */
		"https://upload.slippwii.test/x",	/* (443: allowed, and sent) */
		"https://evil.slippwii.test:8443/x",
		"https://upload.slippwii.test.evil:8443/x",
		"https://user@upload.slippwii.test:8443/x",
		"https://UPLOAD.slippwii.test:8443/x",
		"https://upload.slippwii.test:8443/x#frag",
		"https://storage.googleapis.com/x",	/* (not in this test's list) */
	};
	u = so_rup_new();
	sim_init(&sim, 1u << 20, SO_RUP_RING_GUARD);
	open_mem();
	so_rup_begin_set(u, &sim.ring, MATCH, SO_REP_CAPTURE, pool, pool_size);
	for (i = 0; i < 9; i++) {
		make_game(&ga, 21, 20, 1 + (u32)i, 0, MATCH);	/* (each its own game number: its BD's) */
		write_cmds(&sim, &ga, 0, ga.ncmd, 0);
		free_game(&ga);
		CHECK_INT(so_rup_note_bd(u, 1 + (u32)i, 0), i);
		drain_until_idle(u);	/* (the drain keeps up: a game's start still in the latch at its BD) */
	}
	so_rup_end_set(u);
	drain_until_idle(u);
	CHECK(so_rup_settled(u));
	for (i = 0; i < 9; i++) {
		test_http_script(OK_ANSWER);
		t = so_rup_upload(u, i, bad[i], &o, NULL, NULL, &cancel);
		test_http_sent(&len, &opens, &resumes);
		CHECK_INT(t, i == 2 ? SO_RUP_OK : SO_RUP_BAD_URL);
		CHECK_INT(opens, i == 2);
		CHECK(host_priority == 0x30);
	}
	CHECK(so_rup_host_ok("storage.googleapis.com", 443, &(SoRupUpload){.hosts = so_rup_hosts, .nhosts = 1}));
	CHECK(!so_rup_host_ok("storage.googleapis.com", 8443, &(SoRupUpload){.hosts = so_rup_hosts, .nhosts = 1}));
	CHECK(!so_rup_host_ok("storage.googleapis.com.", 443, &(SoRupUpload){.hosts = so_rup_hosts, .nhosts = 1}));
	so_rup_free(u);
	free(sim.mem);

	/* no deadline: refused, nothing done (the waits for quiet would have no end); the deadline passing
	 * while it waits for the console to be between games; a cancel: nothing sent */
	u = so_rup_new();
	sim_init(&sim, 1u << 20, SO_RUP_RING_GUARD);
	open_mem();
	so_rup_begin_set(u, &sim.ring, MATCH, SO_REP_CAPTURE, pool, pool_size);
	make_game(&gb, 22, 20, 1, 0, MATCH);
	make_game(&gc, 23, 20, 2, 0, MATCH);
	make_game(&gd, 24, 20, 3, 0, MATCH);
	write_cmds(&sim, &gb, 0, gb.ncmd, 0);
	CHECK_INT(so_rup_note_bd(u, 1, 0), 0);
	write_cmds(&sim, &gc, 0, gc.ncmd, 0);
	CHECK_INT(so_rup_note_bd(u, 2, 0), 1);
	write_cmds(&sim, &gd, 0, gd.ncmd, 0);
	CHECK_INT(so_rup_note_bd(u, 3, 0), 2);
	so_rup_end_set(u);
	drain_until_idle(u);
	o.deadline_ms = 0;
	CHECK_INT(so_rup_upload(u, 2, URL, &o, NULL, NULL, &cancel), SO_RUP_TIMED_OUT);
	test_http_script(OK_ANSWER);
	quiet_calls = 0;
	quiet_after = 1000000;
	quiet_prio_ok = 1;
	o.deadline_ms = so_time_ms() + 1000;	/* (the host's clock moves only in sleeps: 20 ms a wait) */
	CHECK_INT(so_rup_upload(u, 0, URL, &o, quiet_test, NULL, &cancel), SO_RUP_TIMED_OUT);
	CHECK(quiet_calls >= 49 && quiet_calls <= 51 && quiet_prio_ok && host_priority == 0x30);
	o.deadline_ms = so_time_ms() + 3600000;
	cancel = 1;
	CHECK_INT(so_rup_upload(u, 1, URL, &o, NULL, NULL, &cancel), SO_RUP_CANCELLED);
	test_http_sent(&len, &opens, &resumes);
	CHECK(opens == 0 && host_priority == 0x30);
	so_rup_free(u);
	free_game(&gb);
	free_game(&gc);
	free_game(&gd);
	free(sim.mem);

	/* the PUT's budget is the URL's life, not a fixed 45 s: a slow PUT (over 45 s) whose URL lasts goes up
	 * whole; one whose URL runs out under it is given up */
	u = so_rup_new();
	sim_init(&sim, 1u << 20, SO_RUP_RING_GUARD);
	open_mem();
	so_rup_begin_set(u, &sim.ring, MATCH, SO_REP_CAPTURE, pool, pool_size);
	make_game(&gb, 25, 20, 1, 0, MATCH);
	make_game(&gc, 26, 20, 2, 0, MATCH);
	write_cmds(&sim, &gb, 0, gb.ncmd, 0);
	CHECK_INT(so_rup_note_bd(u, 1, 0), 0);
	write_cmds(&sim, &gc, 0, gc.ncmd, 0);
	CHECK_INT(so_rup_note_bd(u, 2, 0), 1);
	so_rup_end_set(u);
	drain_until_idle(u);
	cancel = 0;
	test_http_script(OK_ANSWER);
	o.deadline_ms = so_time_ms() + 3600000;
	CHECK_INT(so_rup_upload(u, 0, URL, &o, slow_quiet, NULL, &cancel), SO_RUP_OK);
	so_rup_stats(u, &st);
	CHECK(st.put_ms > 45000 && st.last_status == 200);
	CHECK(put_is(&gb));
	test_http_script(OK_ANSWER);
	/* (the read-back's looks and the head's, about a piece each: within it; the body's: past it) */
	o.deadline_ms = so_time_ms() + ((st.body_len + 4095) / 4096 + 1) * 30000 + 15000;
	t = so_rup_upload(u, 1, URL, &o, slow_quiet, NULL, &cancel);
	CHECK(t == SO_RUP_PUT_FAILED || t == SO_RUP_TIMED_OUT);
	so_rup_stats(u, &st);
	CHECK(t == SO_RUP_TIMED_OUT || st.last_status == 0);
	CHECK(host_priority == 0x30);
	so_rup_free(u);
	free_game(&gb);
	free_game(&gc);
	free(sim.mem);

	/* the wait for the answer, read in the millisecond the body's last byte went: 0, not 0xFFFFFFFF (its time
	 * is kept |1, a millisecond ahead on an even clock: run 20261215-143312 gave an upload up then, its
	 * answer 10 s late by that count) */
	u = so_rup_new();
	sim_init(&sim, 1u << 20, SO_RUP_RING_GUARD);
	open_mem();
	so_rup_begin_set(u, &sim.ring, MATCH, SO_REP_CAPTURE, pool, pool_size);
	make_game(&gb, 27, 20, 1, 0, MATCH);
	write_cmds(&sim, &gb, 0, gb.ncmd, 0);
	CHECK_INT(so_rup_note_bd(u, 1, 0), 0);
	so_rup_end_set(u);
	drain_until_idle(u);
	test_set_time_us(4000000);
	test_http_script(OK_ANSWER);
	o.deadline_ms = so_time_ms() + 3600000;
	wait_u = u;
	wait_seen = 0;
	test_http_on_read = note_wait;
	CHECK_INT(so_rup_upload(u, 0, URL, &o, NULL, NULL, &cancel), SO_RUP_OK);
	test_http_on_read = NULL;
	CHECK(wait_seen == 1);	/* (first read: the clock where the body ended, 4000 ms, even) */
	CHECK(wait_ms < 1000);
	so_rup_free(u);
	free_game(&gb);
	free(sim.mem);
	sim_latch = NULL;
}

/* A quiet() that, at its Nth call, stops the upload as the network thread does: so_rup_cut for a game coming
 * (the worker's cancel too only when it says so: nothing of the body sent yet), or the cancel alone (a search
 * taking the worker) */
static SoRup *quiet_u;
static volatile int *quiet_cancel;
static int quiet_cut;
static int quiet_stop(void)
{
	if (++quiet_calls == quiet_after) {
		if (!quiet_cut || so_rup_cut(quiet_u))
			*quiet_cancel = 1;
	}
	return 1;
}

/* A quiet() that stops quiet_u for a game as the network thread does once part of its body has gone */
static int quiet_in_body(void)
{
	SoRupStats st;
	so_rup_stats(quiet_u, &st);
	if (st.sent > 0 && st.sent < st.body_len && so_rup_cut(quiet_u))
		*quiet_cancel = 1;
	return 1;
}

/* An in_play() true once quiet_u's body has all gone (a game coming while its answer is waited for) */
static int play_after_body(void)
{
	SoRupStats st;
	so_rup_stats(quiet_u, &st);
	return st.body_len && st.sent == st.body_len;
}

/* The RAM pool through the upload: fifteen games through a pool of about two, each given back once its
 * PUT is made; a game with no room lost while the one before waits for its URL, the next whole once that one
 * went up; a stop for a game in the TLS setup (nothing sent: made again at once, whole), a search's cancel in
 * the body (its attempt), a body sent whole whose answer is lost (its attempt). */
static void test_rup_pool(void)
{
	static Game gs[SO_REP_SLOTS];
	SoRup *u;
	SoRupUpload o = opts();
	SoRupStats st;
	volatile int cancel = 0;
	u32 len, big = 0;
	int i, t, t1, t2, t3, opens, resumes;
	for (i = 0; i < SO_REP_SLOTS; i++) {
		make_game(&gs[i], 400 + (u32)i, 60 + (u32)(i % 4) * 40, 1 + (u32)i, 0, MATCH);
		big = gs[i].n > big ? gs[i].n : big;
	}
	u = so_rup_new();
	sim_latch = so_rup_starts();	/* (SlippiMemory.c's latch, as the kernel's) */
	sim_init(&sim, 1u << 20, SO_RUP_RING_GUARD);
	open_pool(big);	/* (a game's raw size: room for about two to four compressed) */
	so_rup_begin_set(u, &sim.ring, MATCH, SO_REP_CAPTURE, pool, pool_size);
	for (i = 0; i < SO_REP_SLOTS; i++) {
		write_cmds(&sim, &gs[i], 0, gs[i].ncmd, i % 2 ? 4096 : 0);
		t = so_rup_note_bd(u, 1 + (u32)i, 0);
		drain_until_idle(u);
		CHECK_INT(so_rup_ready(u, t), SO_REP_READY);
		test_http_script(OK_ANSWER);
		CHECK_INT(so_rup_upload(u, t, URL, &o, NULL, NULL, &cancel), SO_RUP_OK);
		CHECK(put_is(&gs[i]));
		so_rup_release(u, t);
		so_rup_stats(u, &st);
		CHECK_INT(st.pool_in_use, 0);	/* (every game given back as it went up) */
	}
	so_rup_stats(u, &st);
	CHECK(st.pool_fulls == 0 && st.pool_peak <= pool_size && st.pool_peak > 0 && st.pool_size == pool_size);
	so_rup_end_set(u);
	drain_until_idle(u);
	CHECK(so_rup_settled(u));
	so_rup_free(u);
	free(sim.mem);

	/* a pool of one game: game 1 held (its URL not back), game 2 finds no room: lost; game 1 up and given
	 * back: game 3 whole */
	make_game(&ga, 21, 60, 1, 0, MATCH);
	make_game(&gb, 22, 60, 2, 0, MATCH);
	make_game(&gc, 23, 40, 3, 0, MATCH);
	len = gz_len_of(&ga) + gz_len_of(&gb) / 2;
	u = so_rup_new();
	sim_init(&sim, 1u << 20, SO_RUP_RING_GUARD);
	open_pool(len);
	so_rup_begin_set(u, &sim.ring, MATCH, SO_REP_CAPTURE, pool, pool_size);
	write_cmds(&sim, &ga, 0, ga.ncmd, 0);
	t1 = so_rup_note_bd(u, 1, 0);
	drain_until_idle(u);
	write_cmds(&sim, &gb, 0, gb.ncmd, 0);
	t2 = so_rup_note_bd(u, 2, 0);
	drain_until_idle(u);
	CHECK_INT(so_rup_ready(u, t1), SO_REP_READY);
	CHECK_INT(so_rup_ready(u, t2), SO_REP_NONE);
	CHECK_INT(so_rup_game(u, 1)->why, SO_REP_W_FULL);
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, t2, URL, &o, NULL, NULL, &cancel), SO_RUP_NO_REPLAY);
	test_http_sent(&len, &opens, &resumes);
	CHECK_INT(opens, 0);
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, t1, URL, &o, NULL, NULL, &cancel), SO_RUP_OK);
	CHECK(put_is(&ga));
	so_rup_release(u, t1);
	so_rup_release(u, t2);
	write_cmds(&sim, &gc, 0, gc.ncmd, 0);
	t3 = so_rup_note_bd(u, 3, 0);
	drain_until_idle(u);
	CHECK_INT(so_rup_ready(u, t3), SO_REP_READY);

	/* game 3: a game comes while its TLS connection is set up (the network thread: so_rup_cut, then the
	 * worker's cancel): nothing sent, not its attempt; made again at once: whole */
	quiet_u = u;
	quiet_cancel = &cancel;
	quiet_cut = 1;
	quiet_calls = 0;
	quiet_after = (int)((so_rup_game(u, 2)->gz_len + SO_REP_PIECE - 1) / SO_REP_PIECE) + 1;	/* (the PUT's start) */
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, t3, URL, &o, quiet_stop, NULL, &cancel), SO_RUP_CUT);
	test_http_sent(&len, &opens, &resumes);
	so_rup_stats(u, &st);
	CHECK(opens == 0 && st.sent == 0 && host_priority == 0x30);
	cancel = 0;
	/* a game comes in the body: no cancel (so_rup_cut says the body has begun), the PUT stops at its next
	 * piece: CUT, part sent, not its attempt */
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, t3, URL, &o, quiet_in_body, NULL, &cancel), SO_RUP_CUT);
	so_rup_stats(u, &st);
	CHECK(cancel == 0 && st.sent > 0 && st.sent < st.body_len);
	/* made again, a game coming once the body is all sent: its answer still waited for, OK (a whole body is
	 * never thrown away for a game) */
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, t3, URL, &o, NULL, play_after_body, &cancel), SO_RUP_OK);
	so_rup_stats(u, &st);
	CHECK(st.sent == st.body_len && put_is(&gc));
	so_rup_release(u, t3);
	so_rup_end_set(u);
	drain_until_idle(u);
	so_rup_reclaim(u);
	so_rup_stats(u, &st);
	CHECK_INT(st.pool_in_use, 0);
	so_rup_free(u);
	free(sim.mem);

	/* a search's cancel in the body (no game): the attempt, not made again; a body sent whole, its answer
	 * lost: the attempt too */
	u = so_rup_new();
	sim_init(&sim, 1u << 20, SO_RUP_RING_GUARD);
	open_mem();
	so_rup_begin_set(u, &sim.ring, MATCH, SO_REP_CAPTURE, pool, pool_size);
	write_cmds(&sim, &gc, 0, gc.ncmd, 0);
	t1 = so_rup_note_bd(u, 3, 0);
	write_cmds(&sim, &gb, 0, gb.ncmd, 0);
	t2 = so_rup_note_bd(u, 2, 0);
	so_rup_end_set(u);
	drain_until_idle(u);
	quiet_u = u;
	quiet_cut = 0;
	quiet_calls = 0;
	quiet_after = (int)((so_rup_game(u, 0)->gz_len + SO_REP_PIECE - 1) / SO_REP_PIECE) + 4;	/* (in the body) */
	cancel = 0;
	test_http_script(OK_ANSWER);
	CHECK_INT(so_rup_upload(u, t1, URL, &o, quiet_stop, NULL, &cancel), SO_RUP_CANCELLED);
	so_rup_stats(u, &st);
	CHECK(st.sent > 0 && st.sent < st.body_len);
	cancel = 0;
	CHECK_INT(so_rup_upload(u, t1, URL, &o, NULL, NULL, &cancel), SO_RUP_ALREADY);
	test_http_script(NULL);
	CHECK_INT(so_rup_upload(u, t2, URL, &o, NULL, NULL, &cancel), SO_RUP_PUT_FAILED);
	so_rup_stats(u, &st);
	CHECK(st.sent == st.body_len && st.last_http == SO_HTTP_LOST);
	so_rup_free(u);
	free(sim.mem);
	free_game(&ga);
	free_game(&gb);
	free_game(&gc);
	for (i = 0; i < SO_REP_SLOTS; i++)
		free_game(&gs[i]);
	sim_latch = NULL;
}

void test_replay(void)
{
	RUN(test_replay_gzip);
	RUN(test_replay_games);
	RUN(test_replay_wrap);
	RUN(test_replay_overrun);
	RUN(test_replay_lap_during_copy);
	RUN(test_replay_identity);
	RUN(test_replay_framing);
	RUN(test_replay_between_games);
	RUN(test_replay_pool);
	RUN(test_replay_limit);
	RUN(test_replay_slots_full);
	RUN(test_rup_set);
	RUN(test_rup_fifteen);
	RUN(test_rup_refusals);
	RUN(test_rup_pool);
	free(pool);
	pool = NULL;
	free(body);
	body = NULL;
}
