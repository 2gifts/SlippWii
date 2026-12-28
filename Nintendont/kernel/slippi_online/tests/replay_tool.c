/* A PC driver of Ranked's replay capture for tools/test_ranked_replay.py (task 11): real games'
 * raw events through a simulated ring (as SlippiMemoryWrite: copy, then advance the cursor),
 * compressed as they are read into a pool of RAM as the Wii's, then each upload body that is ready
 * (its CRC-32 made again first, as the Wii does) to a file, for Python's zlib to check.
 * Reads and writes only the files it is given; prints numbers only.
 *
 *   replay_tool gz IN OUT
 *       IN compressed by so_gzip (the body's encoder: raw DEFLATE) to OUT.
 *   replay_tool capture DIR RING GUARD BATCH EVERY LIMIT SEED GAME... (GAME: FILE:INDEX:TIEBREAK:BD)
 *       Each FILE (one game's raw events) written in order through a ring of RING bytes, in writes
 *       of one command (BATCH 0) or of up to BATCH bytes (random sizes from SEED); the reader drains
 *       after every EVERY writes. BD: 'a' its report after the game's 0x39, 'b' before it, '-' none.
 *       The match ID is "mode.ranked-local-test". The pool is POOL bytes ($REPLAY_TOOL_POOL, default
 *       the Wii's 4,653,056); DIR/N.gz game N's body when it is ready. One line a game: "game N ready LEN" or "game N none CODE"; then
 *       "reader overruns N malformed N resyncs N".
 */
#include <stdio.h>
#include <stdlib.h>
#include "so_ranked_replay.h"
#include "string.h"

#define MATCH "mode.ranked-local-test"
#define MAX_GAMES 15

static u8 *slurp(const char *path, u32 *n)
{
	FILE *f = fopen(path, "rb");
	u8 *b;
	long len;
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	b = (u8 *)malloc((size_t)len + 1);
	*n = (u32)fread(b, 1, (size_t)len, f);
	fclose(f);
	return b;
}

static int sink_file(void *ctx, const u8 *d, u32 n)
{
	return fwrite(d, 1, n, (FILE *)ctx) == n ? 0 : -1;
}

static SoGz gz;

static int do_gz(const char *in, const char *out)
{
	u32 n, i;
	u8 *b = slurp(in, &n);
	FILE *f = fopen(out, "wb");
	if (!b || !f)
		return 2;
	so_gz_init(&gz, sink_file, f);
	for (i = 0; i < n; i += 4096)
		if (so_gz_write(&gz, b + i, n - i < 4096 ? n - i : 4096) < 0)
			return 1;
	if (so_gz_finish(&gz) < 0)
		return 1;
	fclose(f);
	free(b);
	printf("in %u out %u state %u\n", (unsigned)gz.isize, (unsigned)gz.total_out, (unsigned)sizeof(SoGz));
	return 0;
}

typedef struct {
	u8 *mem;
	u32 size;
	u64 cursor;
	SoRrStarts starts;
} Ring;

static u64 ring_cursor(void *ctx)
{
	return ((Ring *)ctx)->cursor;
}

static void ring_write(Ring *r, const u8 *p, u32 n)
{
	u32 o = (u32)(r->cursor % r->size), first = r->size - o;
	if (first >= n) {
		memcpy(r->mem + o, p, n);
	} else {
		memcpy(r->mem + o, p, first);
		memcpy(r->mem, p + first, n - first);
	}
	if (p[0] == 0x35)
		so_rr_note_start(&r->starts, r->cursor);
	r->cursor += n;
}

static SoRepCapture cap;
static u32 rng;

static u32 rnd(void)
{
	rng = rng * 1103515245u + 12345u;
	return rng >> 8;
}

/* Command boundaries of a raw stream by its own 0x35 table (the producer knows them). */
static u32 cmd_len(const u8 *b, u32 at, const u16 *sizes)
{
	return (u32)sizes[b[at]] + 1;
}

int main(int argc, char **argv)
{
	Ring ring;
	SoRing view;
	char path[1024];
	u8 *pool;
	u32 pool_size;
	u32 ring_size, guard, batch, every, limit, i, writes = 0;
	int ngames, tickets[MAX_GAMES];
	u8 *raw[MAX_GAMES];
	u32 rawn[MAX_GAMES], gi[MAX_GAMES], tb[MAX_GAMES];
	char bd[MAX_GAMES];
	if (argc == 4 && !strcmp(argv[1], "gz"))
		return do_gz(argv[2], argv[3]);
	if (argc < 10 || strcmp(argv[1], "capture"))
		return 2;
	ring_size = (u32)strtoul(argv[3], NULL, 0);
	guard = (u32)strtoul(argv[4], NULL, 0);
	batch = (u32)strtoul(argv[5], NULL, 0);
	every = (u32)strtoul(argv[6], NULL, 0);
	limit = (u32)strtoul(argv[7], NULL, 0);
	rng = (u32)strtoul(argv[8], NULL, 0);
	ngames = argc - 9;
	if (ngames > MAX_GAMES || !every)
		return 2;
	for (i = 0; i < (u32)ngames; i++) {
		char *spec = argv[9 + i], *c1 = strrchr(spec, ':'), *c2, *c3;
		if (!c1)
			return 2;
		bd[i] = c1[1];
		*c1 = 0;
		c2 = strrchr(spec, ':');
		*c2 = 0;
		c3 = strrchr(spec, ':');
		*c3 = 0;
		gi[i] = (u32)strtoul(c3 + 1, NULL, 0);
		tb[i] = (u32)strtoul(c2 + 1, NULL, 0);
		raw[i] = slurp(spec, &rawn[i]);
		if (!raw[i] || rawn[i] < 2 || raw[i][0] != 0x35)
			return 2;
		tickets[i] = -1;
	}
	memset(&ring, 0, sizeof(ring));
	ring.size = ring_size;
	ring.mem = (u8 *)calloc(1, ring_size);
	view.base = ring.mem;
	view.size = ring_size;
	view.guard = guard;
	view.cursor = ring_cursor;
	view.ctx = &ring;
	view.starts = &ring.starts;
	pool_size = getenv("REPLAY_TOOL_POOL") ? (u32)strtoul(getenv("REPLAY_TOOL_POOL"), NULL, 0) : 4653056u;
	pool = (u8 *)malloc(pool_size);
	so_rep_begin(&cap, pool, pool_size, MATCH, ring.cursor, SO_REP_CAPTURE);
	cap.limit = limit;
	for (i = 0; i < (u32)ngames; i++) {
		u16 sizes[256];
		u32 k, at, len = raw[i][1], last;
		const u8 *b = raw[i];
		memset(sizes, 0, sizeof(sizes));
		sizes[0x35] = (u16)len;
		for (k = 2; k + 3 <= len + 1; k += 3)
			sizes[b[k]] = (u16)(b[k + 1] << 8 | b[k + 2]);
		/* the 0x39 is the stream's last command */
		last = rawn[i] - ((u32)sizes[0x39] + 1);
		at = 0;
		while (at < rawn[i]) {
			u32 end = at + cmd_len(b, at, sizes), cap_bytes = batch ? 1 + rnd() % batch : 0;
			if (at == 0)
				end += cmd_len(b, end, sizes);	/* (0x35 and 0x36 in one write, as SendGameInfo) */
			while (cap_bytes && end < rawn[i] && end != last && end - at + cmd_len(b, end, sizes) <= cap_bytes)
				end += cmd_len(b, end, sizes);
			if (end == last + (u32)sizes[0x39] + 1 && at < last)
				end = last;	/* (the 0x39 in its own write) */
			if (at == last && bd[i] == 'b')
				tickets[i] = so_rep_report(&cap, &ring.starts, gi[i], tb[i], ring.cursor);
			ring_write(&ring, b + at, end - at);
			at = end;
			if (++writes % every == 0)
				while (so_rep_drain(&cap, &view))
					;
		}
		if (bd[i] == 'a')
			tickets[i] = so_rep_report(&cap, &ring.starts, gi[i], tb[i], ring.cursor);
	}
	while (so_rep_drain(&cap, &view))
		;
	for (i = 0; i < (u32)ngames; i++) {
		SoRepBody bo;
		u32 slot, len = 0;
		int st = tickets[i] < 0 ? SO_REP_NONE : so_rep_ticket(&cap, tickets[i], &slot), r = 0, n;
		if (st == SO_REP_READY && (r = so_rep_body(&bo, &cap, tickets[i])) == 0) {
			while ((r = so_rep_body_check(&bo)) == SO_REP_B_MORE)
				;
		}
		if (st == SO_REP_READY && r == SO_REP_B_DONE) {
			u8 *body = (u8 *)malloc(bo.len + SO_REP_PIECE);
			FILE *f;
			while ((n = so_rep_body_next(&bo, body + len, SO_REP_PIECE)) > 0)
				len += (u32)n;
			snprintf(path, sizeof(path), "%s/%u.gz", argv[2], (unsigned)i);
			f = fopen(path, "wb");
			if (n < 0 || len != bo.len || !f || fwrite(body, 1, len, f) != len)
				return 4;
			fclose(f);
			free(body);
			printf("game %u ready %u\n", (unsigned)i, (unsigned)len);
		} else {
			printf("game %u none %d\n", (unsigned)i, st == SO_REP_READY ? r : -10 - st);
		}
	}
	printf("reader overruns %u malformed %u resyncs %u writes %u\n", (unsigned)cap.rd.overruns,
	       (unsigned)cap.rd.malformed, (unsigned)cap.rd.resyncs, (unsigned)writes);
	free(pool);
	return 0;
}
