/* slippi_online/so_ranked_replay.c
 * Ranked's replay capture and its upload body (so_ranked_replay.h).
 */
#include "so_ranked_replay.h"
#include "string.h"

static const u8 wrap_head[11] = {'{', 'U', 3, 'r', 'a', 'w', '[', '$', 'U', '#', 'l'};
static const u8 wrap_foot[SO_REP_WRAP_FOOT] = {'U', 8, 'm', 'e', 't', 'a', 'd', 'a', 't', 'a', '{', '}', '}'};
/* the gzip header (deflate, no name, no time, unknown system), then a stored block's start: not
 * final, its 3 bits padded to the byte, LEN 15 and NLEN (RFC 1951 3.2.4) */
static const u8 gz_head[15] = {0x1F, 0x8B, 8, 0, 0, 0, 0, 0, 0, 255, 0, 15, 0, 0xF0, 0xFF};

#define BARRIER() __asm__ volatile("" ::: "memory")

void so_rep_begin(SoRepCapture *c, u8 *pool, u32 size, const char *match_id, u64 start, int mode)
{
	u32 i;
	memset(c, 0, sizeof(*c));
	so_rr_init(&c->rd, start);
	c->first = start;
	c->pool = pool;
	c->size = pool ? size : 0;
	c->mode = (u8)mode;
	c->limit = SO_REP_PUT_LIMIT;
	for (i = 0; i < SO_RR_MATCH_ID_LEN && match_id[i]; i++)
		c->match_id[i] = match_id[i];
	c->cur = -1;
}

/* The wrapper's head for raw_len bytes of events. */
static void head_of(u8 *out, u32 raw_len)
{
	memcpy(out, wrap_head, sizeof(wrap_head));
	out[11] = (u8)(raw_len >> 24);
	out[12] = (u8)(raw_len >> 16);
	out[13] = (u8)(raw_len >> 8);
	out[14] = (u8)raw_len;
}

static void put32le(u8 *p, u32 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
	p[2] = (u8)(v >> 16);
	p[3] = (u8)(v >> 24);
}

u32 so_rep_in_use(const SoRepCapture *c)
{
	return c->alloc - c->freed;
}

/* The current game lost: its span given back at once (it is the newest: nothing after it). */
static void bad(SoRepCapture *c, u8 why)
{
	SoRepGame *g = &c->g[c->cur];
	if (g->state == SO_REP_OPEN) {
		c->alloc -= g->held;
		g->held = 0;
		g->why = why;
		BARRIER();	/* (held is final before the state says BAD: so_rep_reclaim reads it) */
		g->state = SO_REP_BAD;
		c->ended++;
	}
}

/* n bytes into the pool at the place of stream byte `at` (a span wraps at the pool's end) */
static void pool_put(SoRepCapture *c, u32 at, const u8 *p, u32 n)
{
	u32 o = at % c->size, first = c->size - o;
	if (first >= n) {
		memcpy(c->pool + o, p, n);
	} else {
		memcpy(c->pool + o, p, first);
		memcpy(c->pool, p + first, n - first);
	}
}

/* The encoder's output (at most SO_GZ_OUT bytes a call): copied into the game's span. */
static int sink(void *ctx, const u8 *data, u32 len)
{
	SoRepCapture *c = (SoRepCapture *)ctx;
	SoRepGame *g = &c->g[c->cur];
	u32 used;
	if (len > c->limit - SO_REP_FRAMING - g->gz_len) {
		g->why = SO_REP_W_OVERSIZE;
		return -1;
	}
	if (c->mode == SO_REP_CAPTURE) {
		if (len > c->size - so_rep_in_use(c)) {
			g->why = SO_REP_W_FULL;	/* (the pool full: this game lost, the next one goes on) */
			c->fulls++;
			return -1;
		}
		pool_put(c, g->at + g->held, data, len);
		g->held += len;
		c->alloc += len;
		used = so_rep_in_use(c);
		if (used > c->peak)
			c->peak = used;
	}
	g->gz_crc = so_gz_crc32(g->gz_crc, data, len);
	g->gz_len += len;
	return 0;
}

static SoRepGame *new_slot(SoRepCapture *c, u64 at, u32 seq)
{
	SoRepGame *g;
	if (c->ng == SO_REP_SLOTS) {
		c->full = 1;	/* (its BD finds no game at its start: not uploadable) */
		return NULL;
	}
	c->cur = (int)c->ng;
	g = &c->g[c->ng];
	memset(g, 0, sizeof(*g));
	g->start = at;
	g->seq = seq;
	g->at = c->alloc;
	g->state = SO_REP_OPEN;
	BARRIER();	/* (its fields before the count: so_rep_reclaim reads the games below ng) */
	c->ng++;
	if (c->mode == SO_REP_OFF)
		bad(c, SO_REP_W_OFF);
	else
		so_gz_init(&c->gz, sink, c);
	return g;
}

/* The game's end: the footer, the last block; the trailer's CRC-32 from the head's and the stream's. */
static void finish(SoRepCapture *c, SoRepGame *g)
{
	u8 head[SO_REP_WRAP_HEAD];
	if (so_gz_write(&c->gz, wrap_foot, SO_REP_WRAP_FOOT) < 0 || so_gz_finish(&c->gz) < 0 ||
	    c->gz.isize != g->raw_len + SO_REP_WRAP_FOOT) {
		bad(c, g->why ? g->why : SO_REP_W_LOST);
		return;
	}
	head_of(head, g->raw_len);
	g->crc = so_gz_crc32_combine(so_gz_crc32(0, head, SO_REP_WRAP_HEAD), c->gz.crc, c->gz.isize);
	if (c->mode == SO_REP_DISCARD) {
		bad(c, SO_REP_W_DISCARDED);	/* (compressed and its CRCs made, as a capture's: nothing kept) */
		return;
	}
	BARRIER();	/* (every field final before the state says DONE: the worker reads it) */
	g->state = SO_REP_DONE;
	c->ended++;
}

static int id_matches(const SoRepGame *g, const SoRepTicket *t)
{
	return g->id_known && g->id_ok && g->game == t->game && g->tiebreak == t->tiebreak;
}

/* Each waiting BD to the game whose 0x35 is its start, once the reader has reached that start. */
static void resolve(SoRepCapture *c)
{
	u64 passed = c->rd.state == SO_RR_LOST ? c->rd.lost_at : c->rd.pos;
	u32 i;
	for (i = 0; i < c->nt; i++) {
		SoRepTicket *t = &c->t[i];
		int k, found = -1;
		if (t->state != SO_REP_T_WAIT)
			continue;
		for (k = (int)c->ng - 1; k >= 0; k--)
			if (c->g[k].start == t->start) {
				found = k;
				break;
			}
		if (found < 0) {
			if (passed > t->start)
				t->state = SO_REP_T_NONE;	/* its game was never read (lost, or no descriptor) */
			continue;
		}
		if (c->g[found].has_bd) {
			t->state = SO_REP_T_NONE;	/* a second BD for one game */
			continue;
		}
		c->g[found].has_bd = 1;
		t->slot = (u8)found;
		BARRIER();
		t->state = SO_REP_T_PAIRED;
	}
}

int so_rep_drain(SoRepCapture *c, const SoRing *ring)
{
	SoRrPiece pc;
	SoRepGame *g;
	if (!so_rr_read(&c->rd, ring, c->rbuf, sizeof(c->rbuf), &pc)) {
		resolve(c);
		return 0;
	}
	if (pc.flags & SO_RR_BEGIN) {
		if (c->cur >= 0)
			bad(c, SO_REP_W_UNFINISHED);	/* (a game whose 0x39 never came: its span back before the next) */
		c->cur = -1;
		new_slot(c, pc.at, pc.seq);
	}
	if (c->cur >= 0 && c->g[c->cur].seq != pc.seq)
		c->cur = -1;	/* (cannot happen: a new game always BEGINs) */
	if (c->cur >= 0 && (pc.flags & SO_RR_DROP)) {
		bad(c, SO_REP_W_LOST);
		c->cur = -1;
	}
	if (c->cur >= 0) {
		g = &c->g[c->cur];
		if (pc.len) {
			g->raw_len += pc.len;
			if (g->state == SO_REP_OPEN && so_gz_write(&c->gz, c->rbuf, pc.len) < 0)
				bad(c, g->why ? g->why : SO_REP_W_LOST);
		}
		if (pc.flags & SO_RR_ID) {
			g->id_known = 1;
			g->game = c->rd.game_index;
			g->tiebreak = c->rd.tiebreak;
			g->id_ok = c->match_id[0] && !strcmp(c->rd.match_id, c->match_id);
		}
		if (pc.flags & SO_RR_END) {
			if (g->state == SO_REP_OPEN)
				finish(c, g);
			c->cur = -1;
		}
	}
	resolve(c);
	return 1;
}

int so_rep_report(SoRepCapture *c, const SoRrStarts *starts, u32 game, u32 tiebreak, u64 cursor_at_bd)
{
	SoRepTicket *t;
	u32 n = starts->count, k;
	int have = 0;
	if (c->nt == SO_REP_TICKETS)
		return -1;
	t = &c->t[c->nt];
	/* the newest game start before the BD (the producer's latch: the same thread as the BD) */
	for (k = n >= SO_RR_STARTS ? n - SO_RR_STARTS : 0; k != n; k++) {
		u64 at = (u64)starts->hi[k % SO_RR_STARTS] << 32 | starts->lo[k % SO_RR_STARTS];
		if (at < cursor_at_bd && (!have || at > t->start)) {
			t->start = at;
			have = 1;
		}
	}
	t->game = game;
	t->tiebreak = tiebreak;
	t->state = have && t->start >= c->first ? SO_REP_T_WAIT : SO_REP_T_NONE;
	BARRIER();
	c->nt++;
	resolve(c);
	return (int)c->nt - 1;
}

void so_rep_settle(SoRepCapture *c)
{
	u32 i;
	resolve(c);
	for (i = 0; i < c->nt; i++)
		if (c->t[i].state == SO_REP_T_WAIT)
			c->t[i].state = SO_REP_T_NONE;
	if (c->cur >= 0)
		bad(c, SO_REP_W_UNFINISHED);	/* (its 0x39 never came) */
	c->cur = -1;
	BARRIER();
	c->settled = 1;
}

int so_rep_ticket(const SoRepCapture *c, int ticket, u32 *slot)
{
	const SoRepTicket *t;
	const SoRepGame *g;
	if (ticket < 0 || (u32)ticket >= c->nt)
		return SO_REP_NONE;
	t = &c->t[ticket];
	if (t->state == SO_REP_T_WAIT)
		return SO_REP_WAIT;
	if (t->state != SO_REP_T_PAIRED)
		return SO_REP_NONE;
	g = &c->g[t->slot];
	if (g->state == SO_REP_OPEN)
		return g->id_known && !id_matches(g, t) ? SO_REP_NONE : SO_REP_WAIT;
	if (g->state != SO_REP_DONE || !id_matches(g, t))
		return SO_REP_NONE;
	*slot = t->slot;
	return SO_REP_READY;
}

/* ---- the pool's space given back ------------------------------------------------------------------ */

void so_rep_release(SoRepCapture *c, int ticket)
{
	if (ticket >= 0 && ticket < SO_REP_TICKETS)
		c->released[ticket] = 1;
	so_rep_reclaim(c);
}

/* A DONE game no upload will read: a released ticket paired with it, a paired ticket that can never
 * upload it (another game's identity), or the set settled with none paired. */
static int done_with(const SoRepCapture *c, u32 k)
{
	u32 i, nt = c->nt, slot;
	int paired = 0;
	for (i = 0; i < nt; i++) {
		const SoRepTicket *t = &c->t[i];
		if (t->state != SO_REP_T_PAIRED || t->slot != k)
			continue;
		paired = 1;
		if (c->released[i] || so_rep_ticket(c, (int)i, &slot) == SO_REP_NONE)
			return 1;
	}
	return !paired && c->settled;
}

void so_rep_reclaim(SoRepCapture *c)
{
	while (c->tail < c->ng) {
		const SoRepGame *g = &c->g[c->tail];
		u8 st = g->state;
		BARRIER();
		if (st == SO_REP_OPEN || (st == SO_REP_DONE && !done_with(c, c->tail)))
			break;
		c->freed += g->held;	/* (a BAD game's is 0: given back when it went BAD) */
		c->tail++;
	}
}

/* ---- the upload body ------------------------------------------------------------------------- */

int so_rep_body(SoRepBody *b, const SoRepCapture *c, int ticket)
{
	u32 slot = 0;
	const SoRepGame *g;
	memset(b, 0, sizeof(*b));
	if (so_rep_ticket(c, ticket, &slot) != SO_REP_READY)
		return SO_REP_B_INVALID;
	g = &c->g[slot];
	if (g->raw_len < 2 || g->gz_len > SO_REP_PUT_LIMIT - SO_REP_FRAMING || !c->pool || g->held != g->gz_len)
		return SO_REP_B_INVALID;
	b->pool = c->pool;
	b->size = c->size;
	b->at = g->at;
	b->gz_len = g->gz_len;
	b->gz_crc = g->gz_crc;
	b->len = SO_REP_FRAMING + g->gz_len;
	memcpy(b->head, gz_head, sizeof(gz_head));
	head_of(b->head + sizeof(gz_head), g->raw_len);
	put32le(b->tail, g->crc);
	put32le(b->tail + 4, g->raw_len + SO_REP_WRAP_HEAD + SO_REP_WRAP_FOOT);	/* (ISIZE) */
	return 0;
}

/* The stream's bytes from stream offset `at` on that lie together in the pool, at most to the next piece */
static u32 span(const SoRepBody *b, u32 at, const u8 **p)
{
	u32 o = (b->at + at) % b->size, n = b->gz_len - at;
	if (n > SO_REP_PIECE - (at & (SO_REP_PIECE - 1)))
		n = SO_REP_PIECE - (at & (SO_REP_PIECE - 1));
	if (n > b->size - o)
		n = b->size - o;
	*p = b->pool + o;
	return n;
}

int so_rep_body_check(SoRepBody *b)
{
	const u8 *p;
	u32 n;
	if (!b->pool)
		return SO_REP_B_INVALID;
	if (b->off < b->gz_len) {
		n = span(b, b->off, &p);
		b->crc = so_gz_crc32(b->crc, p, n);	/* (the encoder's own, a nibble at a time: 2026-12-17, 4 times the
						 * bit-at-a-time loop's speed before every attempt) */
		b->off += n;
	}
	if (b->off < b->gz_len)
		return SO_REP_B_MORE;
	if (b->crc != b->gz_crc)
		return SO_REP_B_CHECK;
	b->checked = 1;
	b->off = 0;
	return SO_REP_B_DONE;
}

int so_rep_body_next(SoRepBody *b, u8 *buf, u32 room)
{
	const u8 *p;
	u32 n;
	if (!b->checked || room < SO_REP_PIECE)
		return SO_REP_B_INVALID;
	if (b->off < SO_REP_PREFIX) {
		n = SO_REP_PREFIX - b->off;
		memcpy(buf, b->head + b->off, n);
	} else if (b->off < SO_REP_PREFIX + b->gz_len) {
		n = span(b, b->off - SO_REP_PREFIX, &p);
		memcpy(buf, p, n);
	} else {
		n = b->len - b->off;
		memcpy(buf, b->tail + (b->off - SO_REP_PREFIX - b->gz_len), n);
	}
	b->off += n;
	return (int)n;
}
