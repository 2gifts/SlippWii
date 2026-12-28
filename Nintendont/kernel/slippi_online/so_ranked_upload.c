/* slippi_online/so_ranked_upload.c
 * Ranked's replay from the ring to the upload URL (so_ranked_upload.h).
 */
#define SO_FILE_ID "rup"
#include "so_ranked_upload.h"
#include "so_alloc.h"
#include "so_http.h"
#include "so_logfile.h"
#include "so_platform.h"
#include "string.h"

#define URL_HOST 64
#define URL_TARGET 2560	/* a V4 signed URL's path and query (~1 KB): any so_ranked_job.c's URL_MAX holds */
#define ANSWER 256	/* the storage's answer to a PUT (none, or a short error) */
#define WORKER_PRIORITY 0x30	/* so_mm_ws.c's, given back after the job */

typedef struct {
	u32 game, tiebreak, hi, lo;
} Bd;

struct SoRup {
	SoRepCapture cap;	/* (first: its aligned buffers) */
	SoRepBody body;
	SoRing ring;
	SoRrStarts *starts;
	Bd bd[SO_RUP_BDS];
	volatile u32 bd_head, bd_tail;	/* the EXI handler adds at head, the drain takes at tail */
	volatile u8 capturing, ending, settled;
	volatile u8 cut;	/* the PUT stopped for the next game (so_rup_cut, put_piece) */
	volatile u32 sent_all_ms;	/* when the body's last byte went (|1: never 0), 0 before (so_rup_answer_wait_ms) */
	u64 end_cursor;
	u8 tried[SO_REP_TICKETS];
	u32 logged, game_us;	/* games logged; the drain's work at the current game's start */
	u16 port;
	char host[URL_HOST], target[URL_TARGET];
	u8 answer[ANSWER];
	SoRupStats st;
};

/* The drain thread's: once a boot, on the heap (its stack too). */
typedef struct {
	u8 stack[SO_RUP_DRAIN_STACK];
	SoRup *volatile u;
	volatile u8 busy;
} Drain;
static Drain *drain;

/* The producer's latched game starts (SlippiMemory.c's SlipMemStarts): on the heap from the first
 * Ranked set, for the boot (the main thread may be writing into them at any time). */
static SoRrStarts *starts;

const char *const so_rup_hosts[] = {"storage.googleapis.com"};
const u32 so_rup_nhosts = sizeof(so_rup_hosts) / sizeof(so_rup_hosts[0]);

int (*so_rup_quiet)(void);
int (*so_rup_in_play)(void);

SoRup *so_rup_new(void)
{
	SoRup *u;
	if (!starts && (starts = (SoRrStarts *)so_malloc(sizeof(SoRrStarts))) != NULL)
		memset((void *)starts, 0, sizeof(SoRrStarts));
	if (!starts)
		return NULL;
	u = (SoRup *)so_malloc(sizeof(SoRup));
	if (!u)
		return NULL;
	memset(u, 0, sizeof(*u));
	u->starts = starts;
	return u;
}

void so_rup_free(SoRup *u)
{
	if (!u)
		return;
	so_rup_stop(u);
	memset(u, 0, sizeof(*u));
	so_free(u);
}

SoRrStarts *so_rup_starts(void)
{
	return starts;
}

void so_rup_begin_set(SoRup *u, const SoRing *ring, const char *match_id, int mode, u8 *pool, u32 size)
{
	u->capturing = 0;
	u->ring = *ring;
	u->ring.starts = u->starts;
	so_rep_begin(&u->cap, pool, size, match_id, ring->cursor(ring->ctx), mode);
	u->bd_head = u->bd_tail = 0;
	u->ending = u->settled = 0;
	u->logged = u->game_us = 0;
	memset(u->tried, 0, sizeof(u->tried));
	memset(&u->st, 0, sizeof(u->st));
	u->capturing = 1;
}

int so_rup_note_bd(SoRup *u, u32 game, u32 tiebreak)
{
	u32 n = u->bd_head;
	u64 c;
	Bd *b;
	if (!u->capturing || n >= SO_RUP_BDS) {
		u->st.bds_dropped++;
		return -1;
	}
	c = u->ring.cursor(u->ring.ctx);
	b = &u->bd[n];
	b->game = game;
	b->tiebreak = tiebreak;
	b->hi = (u32)(c >> 32);
	b->lo = (u32)c;
	__asm__ volatile("" ::: "memory");	/* (the entry before the count: one writer) */
	u->bd_head = n + 1;
	return (int)n;
}

void so_rup_end_set(SoRup *u)
{
	u->end_cursor = u->ring.cursor(u->ring.ctx);
	__asm__ volatile("" ::: "memory");
	u->ending = 1;
}

int so_rup_settled(const SoRup *u)
{
	return u->settled;
}

int so_rup_ready(const SoRup *u, int ticket)
{
	u32 slot;
	if (ticket >= 0 && (u32)ticket >= u->cap.nt && (u32)ticket < u->bd_head && !u->settled)
		return SO_REP_WAIT;	/* (its BD still queued for the drain) */
	return so_rep_ticket(&u->cap, ticket, &slot);
}

void so_rup_release(SoRup *u, int ticket)
{
	so_rep_release(&u->cap, ticket);
}

void so_rup_reclaim(SoRup *u)
{
	so_rep_reclaim(&u->cap);
}

int so_rup_cut(SoRup *u)
{
	u->cut = 1;
	return u->st.sent == 0;	/* (nothing of the body yet: its TLS setup or check, which only a cancel stops) */
}

u32 so_rup_answer_wait_ms(const SoRup *u)
{
	u32 t = u->sent_all_ms, now;
	if (!t)
		return 0;
	/* (t carries |1, a millisecond ahead of the clock when it was even: read in that same millisecond, now - t
	 * was 0xFFFFFFFF, and an upload was given up the moment its body went, run 20261215-143312, set 2) */
	now = so_time_ms();
	return now > t ? now - t : 0;
}

u32 so_rup_ended(const SoRup *u)
{
	return u->cap.ended;
}

const SoRepGame *so_rup_game(const SoRup *u, u32 k)
{
	return k < u->cap.ng ? &u->cap.g[k] : NULL;
}

/* Each game's numbers as it ends (the drain's thread: a game's end is between frames' work) */
static void log_ended(SoRup *u)
{
	while (u->logged < u->cap.ng && u->cap.g[u->logged].state != SO_REP_OPEN) {
		const SoRepGame *g = &u->cap.g[u->logged];
		so_log("ranked: game %u's replay %s (%u): %u bytes raw -> %u, encoder %u ms, step max %u us, lag max %u; "
			"pool %u KB in use, peak %u of %u KB, %u without room",
			(unsigned)u->logged + 1, g->state == SO_REP_DONE ? "captured" : "NOT captured", (unsigned)g->why,
			(unsigned)g->raw_len, (unsigned)g->gz_len, (unsigned)((u->st.work_us - u->game_us) / 1000),
			(unsigned)u->st.steps_max_us, (unsigned)u->st.lag_max, (unsigned)(so_rep_in_use(&u->cap) >> 10),
			(unsigned)(u->cap.peak >> 10), (unsigned)(u->cap.size >> 10), (unsigned)u->cap.fulls);
		u->game_us = u->st.work_us;
		u->st.steps_max_us = u->st.lag_max = 0;	/* (each game's own) */
		u->logged++;
	}
}

int so_rup_drain_step(SoRup *u)
{
	SoReplayReader *rd = &u->cap.rd;
	u64 c;
	u32 t0, lag;
	int did = 0;
	if (!u->capturing)
		return 0;
	t0 = (u32)so_time_us();
	while (u->bd_tail != u->bd_head) {	/* (each BD paired with the start before its cursor) */
		Bd *b = &u->bd[u->bd_tail];
		so_rep_report(&u->cap, u->starts, b->game, b->tiebreak, (u64)b->hi << 32 | b->lo);
		u->bd_tail++;
		u->st.bds++;
		did = 1;
	}
	if (u->ending && (rd->state == SO_RR_LOST || (rd->state == SO_RR_IDLE && rd->pos >= u->end_cursor))) {
		/* everything of the set is read (or can't be): the capture is final */
		so_rep_settle(&u->cap);
		log_ended(u);
		u->st.overruns = rd->overruns;
		u->st.malformed = rd->malformed;
		u->capturing = 0;
		__asm__ volatile("" ::: "memory");
		u->settled = 1;
		return did;
	}
	c = u->ring.cursor(u->ring.ctx);
	lag = c - rd->pos > 0xFFFFFFFFu ? 0xFFFFFFFFu : (u32)(c - rd->pos);
	if (lag > u->st.lag_max)
		u->st.lag_max = lag;
	if (so_rep_drain(&u->cap, &u->ring)) {
		did = 1;
		u->st.pieces++;
	}
	u->st.overruns = rd->overruns;
	u->st.malformed = rd->malformed;
	t0 = (u32)so_time_us() - t0;
	if (did) {
		u->st.work_us += t0;
		if (t0 > u->st.steps_max_us)
			u->st.steps_max_us = t0;
	}
	log_ended(u);
	return did;
}

static u32 drain_main(void *arg)
{
	Drain *d = (Drain *)arg;
	for (;;) {
		SoRup *u = d->u;
		int did = 0;
		if (u) {
			d->busy = 1;
			if (d->u == u)
				did = so_rup_drain_step(u);
			d->busy = 0;
		}
		/* (a step reads at most 4 KiB: every 2 ms while there is work is ~2 MB/s, far above the
		 * stress case's 146 KiB/s; idle, a look every 20 ms) */
		so_sleep_us(did ? 2000 : 20000);
	}
	return 0;
}

int so_rup_drain_thread(SoRup *u)
{
	if (!drain) {
		Drain *d = (Drain *)so_malloc(sizeof(Drain));
		if (!d)
			return -1;
		memset(d, 0, sizeof(*d));
		if (so_thread_start(drain_main, d, d->stack + SO_RUP_DRAIN_STACK, SO_RUP_DRAIN_STACK,
			SO_CPU_WORK_PRIORITY) < 0) {
			so_free(d);
			return -1;
		}
		drain = d;
	}
	drain->u = u;
	return 0;
}

void so_rup_stop(SoRup *u)
{
	u->capturing = 0;
	if (drain && drain->u == u) {
		drain->u = NULL;
		while (drain->busy)
			so_sleep_us(1000);	/* (one step: a piece compressed and copied) */
	}
}

/* ---- the upload ------------------------------------------------------------------------------ */

int so_rup_host_ok(const char *host, u16 port, const SoRupUpload *o)
{
	u32 i;
	if (port != 443 && !(o->test_port && port == o->test_port))
		return 0;
	for (i = 0; i < o->nhosts; i++)
		if (o->hosts[i] && !strcmp(host, o->hosts[i]))
			return 1;
	return 0;
}

typedef struct {
	SoRup *u;
	const SoRupUpload *o;
	int (*quiet)(void);
	int (*in_play)(void);
	volatile int *cancel;
} Put;

static int past(u32 deadline)
{
	return (s32)(so_time_ms() - deadline) >= 0;
}

/* Waits while the console is not between games: 0, or an error (called off, the deadline, a game). */
static int wait_quiet(const Put *p)
{
	for (;;) {
		/* (a game first: the network thread cancels the worker for one, so_rup_cut) */
		if (p->u->cut || (p->in_play && p->in_play()))
			return SO_RUP_CUT;
		if (p->cancel && *p->cancel)
			return SO_RUP_CANCELLED;
		if (past(p->o->deadline_ms))
			return SO_RUP_TIMED_OUT;
		if (!p->quiet || p->quiet())
			return 0;
		p->u->st.waits++;
		so_sleep_us(20000);
	}
}

/* The PUT's body, a piece at a time (so_http's buffer, 32-byte aligned): between games only. */
static int put_piece(void *ctx, u8 *buf, u32 size)
{
	Put *p = (Put *)ctx;
	int n;
	if (p->u->st.sent >= p->u->body.len)
		return 0;	/* (the body is all sent: its answer is waited for, even with a game coming) */
	if (wait_quiet(p) == SO_RUP_CUT)
		p->u->cut = 1;	/* (the body is not all sent: the PUT ends unanswered) */
	if (p->u->cut || (p->cancel && *p->cancel) || past(p->o->deadline_ms))
		return -1;
	n = so_rep_body_next(&p->u->body, buf, size);
	if (n > 0)
		p->u->st.sent += (u32)n;
	if (n > 0 && p->u->st.sent >= p->u->body.len)
		p->u->sent_all_ms = so_time_ms() | 1;
	return n;
}

static int upload(Put *p, int ticket)
{
	SoRup *u = p->u;
	SoHttpRequest req;
	SoHttpAnswer ans;
	u32 t0;
	int r;
	if (so_rep_body(&u->body, &u->cap, ticket) < 0)
		return SO_RUP_NO_REPLAY;
	u->st.body_len = u->body.len;
	/* what the pool holds is what was written: its CRC-32 made again before anything is sent */
	t0 = so_time_ms();
	do {
		if ((r = wait_quiet(p)) < 0)
			return r;
		r = so_rep_body_check(&u->body);
	} while (r == SO_REP_B_MORE);
	u->st.check_ms = so_time_ms() - t0;
	if (r < 0)
		return SO_RUP_CHECK_FAILED;
	if ((r = wait_quiet(p)) < 0)
		return r;
	memset(&req, 0, sizeof(req));
	req.host = u->host;
	req.addr = p->o->addr;
	req.port = u->port;	/* (443, or a test host's: so_rup_host_ok) */
	req.test_root = p->o->test_root;
	req.method = SO_HTTP_PUT_GZIP;
	req.target = u->target;
	req.body_len = u->body.len;
	req.more = put_piece;
	req.ctx = p;
	req.answer = u->answer;
	req.answer_size = ANSWER;
	req.time_ms = p->o->deadline_ms - so_time_ms();	/* (the URL's life left: the PUT's whole budget) */
	if ((s32)req.time_ms <= 0)
		return SO_RUP_TIMED_OUT;
	t0 = so_time_ms();
	r = so_http_request(&req, &ans, p->cancel);	/* (one attempt: as Dolphin's reporter) */
	u->st.put_ms = so_time_ms() - t0;
	u->st.last_http = r;
	u->st.last_status = ans.status;
	u->st.suite = ans.suite;
	u->st.resumed = ans.resumed;
	if (r == 0)
		return SO_RUP_OK;
	/* stopped for a game before the body had all gone (in the TLS setup, or the body): never a whole request */
	if (u->st.sent < u->body.len && (u->cut || (p->in_play && p->in_play())))
		return SO_RUP_CUT;
	if (u->st.sent < u->body.len && p->cancel && *p->cancel)
		return SO_RUP_CANCELLED;
	return SO_RUP_PUT_FAILED;	/* (a body sent whole, its answer lost or not 2xx: the attempt) */
}

int so_rup_upload(SoRup *u, int ticket, const char *url, const SoRupUpload *o, int (*quiet)(void),
	int (*in_play)(void), volatile int *cancel)
{
	Put p;
	int r;
	if (ticket < 0 || ticket >= SO_REP_TICKETS)
		return SO_RUP_NO_REPLAY;
	if (u->tried[ticket])
		return SO_RUP_ALREADY;
	r = so_rup_ready(u, ticket);
	if (r != SO_REP_READY)
		return r == SO_REP_WAIT ? SO_RUP_NOT_READY : SO_RUP_NO_REPLAY;
	u->cut = 0;	/* (a cut is this upload's from here on: so_rup_cut) */
	u->sent_all_ms = 0;
	u->st.body_len = u->st.check_ms = u->st.waits = u->st.put_ms = u->st.sent = 0;
	u->st.last_http = u->st.last_status = 0;
	u->st.suite = u->st.resumed = 0;
	p.u = u;
	p.o = o;
	p.quiet = quiet;
	p.in_play = in_play;
	p.cancel = cancel;
	if (!o->deadline_ms) {
		r = SO_RUP_TIMED_OUT;	/* (none given: the waits for quiet would have no end) */
	} else if (!url || so_http_split_url(url, u->host, sizeof(u->host), &u->port, u->target, sizeof(u->target)) < 0 ||
	    !so_rup_host_ok(u->host, u->port, o)) {
		r = SO_RUP_BAD_URL;
	} else {
		so_set_my_priority(SO_CPU_WORK_PRIORITY);
		r = upload(&p, ticket);
		so_set_my_priority(WORKER_PRIORITY);	/* (every way out of the job, a cancel's too) */
	}
	if (r != SO_RUP_CUT)
		u->tried[ticket] = 1;	/* (one attempt: a cut one was never a whole request) */
	u->cut = 0;
	u->sent_all_ms = 0;
	memset(u->host, 0, sizeof(u->host));	/* (the signed URL) */
	memset(u->target, 0, sizeof(u->target));
	memset(u->answer, 0, sizeof(u->answer));
	return r;
}

void so_rup_stats(const SoRup *u, SoRupStats *out)
{
	*out = u->st;
	out->pool_size = u->cap.size;
	out->pool_peak = u->cap.peak;
	out->pool_fulls = u->cap.fulls;
	out->pool_in_use = so_rep_in_use(&u->cap);
}
