/* slippi_online/so_replay_reader.c
 * The Ranked replay reader (so_replay_reader.h).
 */
#include "so_replay_reader.h"
#include "string.h"

#define GS_MATCH_ID 0x2BE	/* from the Game Start's command byte (SendGameInfo.asm) */
#define GS_GAME_INDEX 0x2F1
#define GS_TIEBREAK 0x2F5

void so_rr_note_start(SoRrStarts *s, u64 pos)
{
	u32 i = s->count % SO_RR_STARTS;
	s->hi[i] = (u32)(pos >> 32);
	s->lo[i] = (u32)pos;
	__asm__ volatile("" ::: "memory");	/* (the entry before the count: one core, one writer) */
	s->count = s->count + 1;
}

void so_rr_init(SoReplayReader *r, u64 start)
{
	memset(r, 0, sizeof(*r));
	r->pos = start;
	r->state = SO_RR_IDLE;
}

static int lapped(const SoRing *g, u64 cursor, u64 first)
{
	return cursor - first > (u64)(g->size - g->guard);
}

static u8 ring_byte(const SoRing *g, u64 at)
{
	return g->base[(u32)(at % g->size)];
}

static void ring_copy(const SoRing *g, u64 at, u8 *dst, u32 n)
{
	u32 o = (u32)(at % g->size), first = g->size - o;
	if (first >= n) {
		memcpy(dst, g->base + o, n);
	} else {
		memcpy(dst, g->base + o, first);
		memcpy(dst + first, g->base, n - first);
	}
}

static u32 be32(const u8 *p)
{
	return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}

static int is_known(const SoReplayReader *r, u8 cmd)
{
	return r->known[cmd >> 3] >> (cmd & 7) & 1;
}

/* The game's 0x35 (buf[0..n)): its table, or 0 if it is not one this reader can follow. */
static int parse_table(SoReplayReader *r, const u8 *buf, u32 n)
{
	u32 len = buf[1], i;
	memset(r->sizes, 0, sizeof(r->sizes));
	memset(r->known, 0, sizeof(r->known));
	r->have_table = 0;
	if (n != len + 1 || len < 1 || (len - 1) % 3)
		return 0;
	for (i = 2; i + 3 <= n; i += 3) {
		u8 cmd = buf[i];
		u32 size = (u32)buf[i + 1] << 8 | buf[i + 2];
		/* (a size above a piece is legal here: the Gecko list's 0x3D, 57,560 in older codesets,
		 * which only ever comes split into 0x10 messages; such a command in the stream is lost
		 * framing) */
		if (cmd == SO_RR_CMD_DESCRIPTIONS || is_known(r, cmd) || size == 0)
			return 0;
		r->sizes[cmd] = (u16)size;
		r->known[cmd >> 3] |= (u8)(1 << (cmd & 7));
	}
	if (!is_known(r, SO_RR_CMD_GAME_END))
		return 0;
	r->sizes[SO_RR_CMD_DESCRIPTIONS] = (u16)len;
	r->known[SO_RR_CMD_DESCRIPTIONS >> 3] |= (u8)(1 << (SO_RR_CMD_DESCRIPTIONS & 7));
	r->have_table = 1;
	return 1;
}

/* Framing is lost at pos: the game being read (if any) is dropped. */
static int lose(SoReplayReader *r, SoRrPiece *out, int overrun)
{
	int had_game = r->state == SO_RR_GAME;
	if (overrun)
		r->overruns++;
	else
		r->malformed++;
	r->state = SO_RR_LOST;
	r->lost_at = r->pos;
	r->have_table = 0;
	r->id_known = 0;
	if (!had_game)
		return 1;	/* (an empty piece: the state changed, read again) */
	out->seq = r->seq;
	out->flags = SO_RR_DROP;
	out->at = r->game_start;
	return 1;
}

/* Lost: resume at the oldest latched start after the loss that is still whole in the ring. */
static int resync(SoReplayReader *r, const SoRing *g, u64 c, SoRrPiece *out)
{
	u32 n0, k;
	if (!g->starts)
		return 0;
	n0 = g->starts->count;
	for (k = n0 >= SO_RR_STARTS ? n0 - SO_RR_STARTS : 0; k != n0; k++) {
		u32 i = k % SO_RR_STARTS;
		u64 cand = (u64)g->starts->hi[i] << 32 | g->starts->lo[i];
		__asm__ volatile("" ::: "memory");
		if (g->starts->count - k >= SO_RR_STARTS)
			continue;	/* (being overwritten) */
		if (cand <= r->lost_at || cand >= c || lapped(g, c, cand) || ring_byte(g, cand) != SO_RR_CMD_DESCRIPTIONS)
			continue;
		if (lapped(g, g->cursor(g->ctx), cand))
			continue;
		out->flags = SO_RR_GAP;
		out->at = r->lost_at;
		out->seq = r->seq;
		r->pos = cand;
		r->state = SO_RR_IDLE;
		r->resyncs++;
		return 1;
	}
	return 0;
}

static int read_start(SoReplayReader *r, const SoRing *g, u64 c, u8 *buf, SoRrPiece *out)
{
	u32 n;
	if (c - r->pos < 2)
		return 0;
	n = (u32)ring_byte(g, r->pos + 1) + 1;
	if (c - r->pos < n)
		return 0;
	ring_copy(g, r->pos, buf, n);
	if (lapped(g, g->cursor(g->ctx), r->pos))
		return lose(r, out, 1);
	r->seq++;
	r->state = SO_RR_GAME;
	r->game_start = r->pos;
	r->id_known = 0;
	if (!parse_table(r, buf, n))
		return lose(r, out, 0);
	r->pos += n;
	out->len = n;
	out->seq = r->seq;
	out->flags = SO_RR_BEGIN;
	out->at = r->game_start;
	return 1;
}

int so_rr_read(SoReplayReader *r, const SoRing *g, u8 *buf, u32 cap, SoRrPiece *out)
{
	u64 c;
	u32 n = 0, skipped = 0;
	int id_at = -1, end = 0;
	memset(out, 0, sizeof(*out));
	if (cap < SO_RR_PIECE)
		return 0;
	c = g->cursor(g->ctx);
	if (r->state == SO_RR_LOST)
		return resync(r, g, c, out);
	if (lapped(g, c, r->pos))
		return lose(r, out, 1);
	while (r->state == SO_RR_IDLE) {
		u8 cmd;
		u32 sz;
		if (r->pos == c)
			return 0;
		cmd = ring_byte(g, r->pos);
		if (cmd == SO_RR_CMD_DESCRIPTIONS)
			return read_start(r, g, c, buf, out);
		/* Between games nothing is expected; a command the last table sizes is passed over (it is
		 * no game's: Dolphin's reporter would not see it in a new game either), anything else is
		 * lost framing. */
		if (!r->have_table || !is_known(r, cmd) || (u32)r->sizes[cmd] + 1 > cap)
			return lose(r, out, 0);
		sz = (u32)r->sizes[cmd] + 1;
		if (c - r->pos < sz || skipped + sz > cap)
			return skipped != 0;
		r->pos += sz;
		skipped += sz;
		r->stray++;
	}
	while (n < cap) {
		u64 at = r->pos + n;
		u8 cmd;
		u32 sz;
		if (at == c)
			break;
		cmd = ring_byte(g, at);
		if (cmd == SO_RR_CMD_DESCRIPTIONS || !is_known(r, cmd) || (u32)r->sizes[cmd] + 1 > cap) {
			if (n)
				break;	/* (what came before first; then this) */
			if (cmd == SO_RR_CMD_DESCRIPTIONS) {
				/* a new game before this one's end: this one is incomplete, the next is fine */
				r->state = SO_RR_IDLE;
				r->malformed++;
				out->seq = r->seq;
				out->flags = SO_RR_DROP;
				out->at = r->game_start;
				return 1;
			}
			if (lapped(g, g->cursor(g->ctx), r->pos))
				return lose(r, out, 1);
			return lose(r, out, 0);
		}
		sz = (u32)r->sizes[cmd] + 1;
		if (c - at < sz || n + sz > cap)
			break;
		ring_copy(g, at, buf + n, sz);
		if (cmd == SO_RR_CMD_GAME_START && sz >= GS_TIEBREAK + 4)
			id_at = (int)n;
		n += sz;
		if (cmd == SO_RR_CMD_GAME_END) {
			end = 1;
			break;
		}
	}
	if (!n)
		return 0;
	if (lapped(g, g->cursor(g->ctx), r->pos))
		return lose(r, out, 1);
	if (id_at >= 0) {
		memcpy(r->match_id, buf + id_at + GS_MATCH_ID, SO_RR_MATCH_ID_LEN);
		r->match_id[SO_RR_MATCH_ID_LEN] = '\0';
		r->game_index = be32(buf + id_at + GS_GAME_INDEX);
		r->tiebreak = be32(buf + id_at + GS_TIEBREAK);
		r->id_known = 1;
		out->flags |= SO_RR_ID;
	}
	out->len = n;
	out->seq = r->seq;
	out->at = r->pos;
	r->pos += n;
	if (end) {
		out->flags |= SO_RR_END;
		r->state = SO_RR_IDLE;
	}
	return 1;
}
