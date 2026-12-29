/* slippi_online/so_ranked_job.c
 * Ranked, end to end (so_ranked_job.h): the admission, the set's start, and the worker's jobs.
 */
#define SO_FILE_ID "rkjob"
#include "so_ranked_job.h"
#if !SO_NO_RANKED
#include "so_alloc.h"
#include "so_client.h"
#include "so_disc.h"
#include "so_exi.h"
#include "so_exi_ranked.h"
#include "so_files.h"
#include "so_ranked_upload.h"
#include "so_http.h"
#include "so_platform.h"
#include "so_report.h"
#include "so_socket.h"
#include "so_util.h"
#include "string.h"

#define ACCOUNT 1		/* the sign-in's generation: one account a boot */
#define WORKER_PRIORITY 0x30	/* so_mm_ws.c's, given back after the job */
#define STATUS_MS 5000		/* a status: one attempt (game-reporter queue.rs report_match_status) */
#define GAME_MS 5000		/* a game report's attempt, of up to SO_RKJ_GAME_ATTEMPTS (slippi-gg-api lib.rs's 5 s) */
#define STOP_MS 450		/* abandoned at the kernel's exit: within so_client_stop's 500 ms */
#define WATCH_S 30		/* the hung-game watchdog: past every legal wait (the setup's 3-5 s load to its first
				 * poll, a PC's 7 s give-up, the start watch's 20 s) */
#define BODY_MAX 3072		/* so_report_game_json's largest */
#define ANSWER_MAX 4096		/* a report's answer with its signed URL: one too long for URL_MAX still reads */
/* Slippi's uploadUrls are GCS V4 signed URLs: a service account's credential, a 512-hex signature and the
 * object's path, about 1.1 KB (1.9.0-beta.1's 1024 took none of them). One longer than this is no upload, its
 * report standing, and said (so_rkj_url_said). so_ranked_upload.c's URL_TARGET holds its path and query. */
#define URL_MAX 2560
#define UPLOAD_WAIT_MS 90000	/* a Ranked search waits this long for the last set's uploads */

enum { PH_IDLE, PH_SET, PH_ENDED };

typedef struct {
	SoXr *xr;
	SoRup *rup;		/* once a boot */
	SoRing ring;
	u8 *pool;		/* the replays' RAM: the disc cache's top, lent while Ranked goes on (so_ranked_pool_lend) */
	u32 pool_size;
	u8 lent;
	u8 phase;		/* PH_*: no set's capture, a set's, a set over (its uploads, then its close) */
	u8 mode;		/* SO_REP_CAPTURE, or a test's control: _OFF (test_ranked_no_capture), _DISCARD
				 * (test_ranked_discard); neither lends a pool or uploads */
	volatile u8 uploads_pending;	/* a set's uploads still to make (so_rkj_uploads_pending) */
	u8 armed;		/* the rank lookup sends (so_rank_reset) */
	u8 stop, stop_tried;	/* the kernel's exit: abandoned only, once */
	u8 yield;		/* a search wants the worker: the job ends after what it is doing */
	u8 doing;		/* what the job is doing (SO_RKJ_*) */
	u8 answer_given_up;	/* the upload under way: its answer waited for SO_RUP_ANSWER_LIMIT_MS, cancelled */
	u8 test;		/* a test build: every destination local */
	char uid[64], key[64];	/* the account (a dummy's: so_config_ranked_not_local's test build) */
	char host[64], target[64];	/* the GraphQL API */
	u16 port;
	u32 addr, storage_addr;	/* looked up at the admission, never in a game */
	const u8 *root;		/* tests: test_tls_root */
	u32 rank_tag;		/* a rank request to send (so_rank's tag), 0: none */
	char rank_match[SO_MATCH_ID_MAX];
	char *url[SO_RANKED_MAX_REPORTS];	/* each report's uploadUrl, by report slot, on the heap */
	u32 url_deadline[SO_RANKED_MAX_REPORTS];	/* so_time_ms by which it is used (so_rkj_url_life_ms) */
	u8 url_plays[SO_RANKED_MAX_REPORTS];	/* plays begun when it came (plays) */
	/* the worker's own, copied under the lock */
	SoRankedEvent ev;
	char match_id[SO_RANKED_MATCH_ID_MAX];
	u8 bd[SO_RANKED_BD_LEN];
	char uids[SO_REPORT_PLAYERS][64];
	u8 iso[16], has_iso;
	char body[BODY_MAX];
	u8 answer[ANSWER_MAX];
	char got_url[URL_MAX];
	char host_buf[64];
} Rk;

static Rk *rk;	/* on the online heap from the first admission */
static volatile u8 search_waits;	/* so_rkj_search_waits */

/* The rank E3 shows: on the heap until a Ranked admission, then rk->xr->rank. Under the client lock. */
static SoRankState *shown;
static u32 pf_due;	/* the profile's next attempt, not before (so_time_ms) */
static volatile u8 pf_on, pf_asked;	/* its job is on the worker; the menu or the CSS asked since the last */
static u8 pf_done, pf_tries;	/* no more of it: loaded, or a set's lookup has gone since; attempts failed */

/* The set's plays begun so far (tiebreaks too): under the client lock */
static u8 plays(void)
{
	const SoRanked *s = &rk->xr->set;
	return s->game ? (u8)((s->game - 1) * SO_RANKED_PLAYS_PER_GAME + s->tiebreak + 1) : 0;
}

/* ---- under the client lock ---------------------------------------------------------------------- */

static int rank_send(void *ctx, const char *match_id, u32 tag)
{
	(void)ctx;
	if (rk->rank_tag || rk->stop)
		return -1;	/* (offered again at the next tick) */
	rk->rank_tag = tag;
	strlcpy(rk->rank_match, match_id, sizeof(rk->rank_match));
	return 0;
}

static void drop_url(int i)
{
	if (rk->url[i]) {
		memset(rk->url[i], 0, strlen(rk->url[i]));
		so_free(rk->url[i]);
		rk->url[i] = NULL;
	}
}

/* The uploads left (a URL whose game's replay is not given up), and in *ready those whose replay is whole now;
 * *best the one of those whose URL is the oldest (it expires first). A URL whose replay will never be whole
 * is dropped, and said. */
static int uploads_left(int *ready, int *best)
{
	int i, n = 0, state[SO_RANKED_MAX_REPORTS];
	so_rup_reclaim(rk->rup);	/* (games done with since: their pool space back, in capture order) */
	for (i = 0; i < SO_RANKED_MAX_REPORTS; i++) {
		state[i] = -1;
		if (!rk->url[i])
			continue;
		state[i] = so_rup_ready(rk->rup, rk->xr->ticket[i]);
		if (state[i] == SO_REP_NONE) {
			so_log("ranked: game %d.%d's replay was not captured whole: not uploaded", i / SO_RANKED_PLAYS_PER_GAME + 1,
				i % SO_RANKED_PLAYS_PER_GAME);
			drop_url(i);
			so_rup_release(rk->rup, rk->xr->ticket[i]);
		}
	}
	*best = so_rkj_next_upload(state, rk->url_deadline, SO_RANKED_MAX_REPORTS, ready, &n);
	return n;
}

/* A game is on its way or playing: an upload stops for it (an event of the set waits for the upload) */
static int in_play(void)
{
	return so_rup_in_play && so_rup_in_play();
}

static int between_games(void)
{
	return so_rup_quiet && so_rup_quiet() && !in_play();
}

static int pick(void)
{
	int ended = rk->phase == PH_ENDED, ready = 0, best, left = 0;
	if ((rk->stop && rk->stop_tried) || rk->yield)
		return SO_RKJ_NONE;
	if (rk->phase != PH_IDLE)
		left = uploads_left(&ready, &best);
	if (!between_games())
		ready = 0;	/* (never in a game: each game's replay goes up between games) */
	return so_rkj_pick(&rk->xr->set, rk->stop, rk->rank_tag != 0, ended, ended && so_rup_settled(rk->rup), ready,
		left, !between_games(), &rk->ev);
}

/* ---- the worker's jobs ------------------------------------------------------------------------ */

static int post(SoHttpRequest *r, SoHttpAnswer *a, volatile int *cancel, u32 len, u32 ms, int attempts)
{
	memset(r, 0, sizeof(*r));
	memset(a, 0, sizeof(*a));
	r->host = rk->host;
	r->addr = rk->addr;
	r->port = rk->port;
	r->test_root = rk->root;
	r->method = SO_HTTP_POST_JSON;
	r->target = rk->target;
	r->body = (const u8 *)rk->body;
	r->body_len = len;
	r->answer = rk->answer;
	r->answer_size = sizeof(rk->answer);
	r->time_ms = ms;
	return so_http_send(r, a, cancel, attempts);
}

static int send_event(volatile int *cancel)
{
	SoHttpRequest r;
	SoHttpAnswer a;
	SoReportGame g;
	SoReportIdent id;
	const SoRankedEvent *ev = &rk->ev;
	int len, res, out, i, game = ev->kind == SO_RANKED_EV_GAME_REPORT, read = 0, tries, wait;
	u32 ms = rk->stop ? STOP_MS : game ? GAME_MS : STATUS_MS, life = 0;
	if (game) {
		memset(&id, 0, sizeof(id));
		id.uid = rk->uid;
		id.play_key = rk->key;
		id.match_id = rk->match_id;
		for (i = 0; i < SO_REPORT_PLAYERS; i++)
			id.player_uids[i] = rk->uids[i];
		id.iso_md5 = rk->has_iso ? rk->iso : NULL;
		len = so_report_decode(&g, rk->bd, sizeof(rk->bd)) < 0 ? -1 :
			so_report_game_json(rk->body, sizeof(rk->body), &g, &id);
	} else {
		len = so_report_status_json(rk->body, sizeof(rk->body), rk->match_id, rk->uid, rk->key,
			so_ranked_event_name(ev->kind));
	}
	/* One payload, sent again as it is until an attempt's answer is a success (so_rkj_retry_ms); between attempts
	 * the worker gives way to a game coming (the retry waits for the gap after it, as an upload does), a search
	 * that wants it and a call-off: the slot stays pending with its attempts counted (none of them anew) */
	for (;;) {
		if (len < 0) {
			res = SO_HTTP_INVALID;
			memset(&a, 0, sizeof(a));
		} else {
			res = post(&r, &a, cancel, (u32)len, ms, 1);
		}
		out = so_rkj_outcome(ev->kind, res, a.status, *cancel, rk->answer, a.length, rk->got_url, sizeof(rk->got_url));
		so_client_lock();
		tries = so_ranked_tried(&rk->xr->set, ev->gen, ev->slot);
		so_client_unlock();
		if (out < 0 || !(wait = so_rkj_retry_ms(ev->kind, out, res, tries, rk->stop)))
			break;
		so_log("ranked: game report %u.%u: attempt %d failed (%d, HTTP %d), again in %d ms", (unsigned)ev->game,
			(unsigned)ev->tiebreak, tries, res, a.status, wait);
		for (; wait > 0 && !*cancel && !rk->yield && between_games(); wait -= 10)
			so_sleep_us(10000);
		if (wait > 0) {
			out = -1;	/* (still to send: again between games, or after the search) */
			break;
		}
	}
	memset(rk->body, 0, sizeof(rk->body));	/* (the play key) */
	so_client_lock();
	if (out >= 0 && game && ev->game >= 1 && ev->tiebreak < SO_RANKED_PLAYS_PER_GAME) {
		i = (ev->game - 1) * SO_RANKED_PLAYS_PER_GAME + ev->tiebreak;
		drop_url(i);
		if (out == SO_RANKED_SENT && rk->got_url[0] && (rk->url[i] = (char *)so_malloc(strlen(rk->got_url) + 1)) != NULL) {
			strcpy(rk->url[i], rk->got_url);
			life = so_rkj_url_life_ms(rk->got_url, &read);
			rk->url_deadline[i] = so_time_ms() + life;
			rk->url_plays[i] = plays();
		} else {
			so_rup_release(rk->rup, rk->xr->ticket[i]);	/* (no URL: its replay's pool space back) */
		}
	}
	if (out >= 0)
		so_ranked_done(&rk->xr->set, ev->gen, ev->slot, out);
	so_client_unlock();
	if (game && out == SO_RANKED_SENT) {
		u32 n;
		int said = so_rkj_url_said(rk->answer, a.length, rk->got_url, &n);
		/* (its length only, never the URL) */
		if (said == SO_RKJ_URL_STRING || said == SO_RKJ_URL_TOO_LONG)
			so_log("ranked: game report %u.%u's uploadUrl: %u characters%s", (unsigned)ev->game, (unsigned)ev->tiebreak,
				(unsigned)n, said == SO_RKJ_URL_TOO_LONG ? ", too long: no upload" : "");
		else
			so_log("ranked: game report %u.%u's uploadUrl: %s", (unsigned)ev->game, (unsigned)ev->tiebreak,
				said == SO_RKJ_URL_ABSENT ? "absent" : said == SO_RKJ_URL_NULL ? "null: no upload" : "not a string");
	}
	memset(rk->got_url, 0, sizeof(rk->got_url));
	memset(rk->answer, 0, sizeof(rk->answer));	/* (its signed URL) */
	so_log("ranked: %s %u.%u: %s (%d, HTTP %d)", game ? "game report" : so_ranked_event_name(ev->kind), (unsigned)ev->game,
		(unsigned)ev->tiebreak, out == SO_RANKED_SENT ? "sent" : out == SO_RANKED_DENIED ? "denied" :
		out == SO_RANKED_FAILED ? "failed" : "called off, still to send", res, a.status);
	if (life || read)	/* (its life only, never the URL) */
		so_log("ranked: game %u.%u's upload URL: %u s to use it (%s)", (unsigned)ev->game, (unsigned)ev->tiebreak,
			(unsigned)(life / 1000), read ? "its X-Goog-Expires, less 30 s" : "none read: 570 s, modelled");
	return out;
}

static void send_rank(volatile int *cancel)
{
	SoHttpRequest r;
	SoHttpAnswer a;
	u32 tag;
	int len, res;
	so_client_lock();
	tag = rk->rank_tag;
	strlcpy(rk->match_id, rk->rank_match, sizeof(rk->match_id));
	so_client_unlock();
	memset(&a, 0, sizeof(a));
	len = so_report_rank_json(rk->body, sizeof(rk->body), rk->match_id, rk->uid, rk->key);
	res = len < 0 ? SO_HTTP_INVALID : post(&r, &a, cancel, (u32)len, SO_RANK_ATTEMPT_MS, 1);
	memset(rk->body, 0, sizeof(rk->body));
	so_client_lock();
	res = so_rank_answer(&rk->xr->rank, tag, res, rk->answer, a.length, so_time_ms());	/* (once, a call-off too) */
	if (rk->rank_tag == tag)
		rk->rank_tag = 0;
	so_client_unlock();
	so_log("ranked: the rank's lookup answered (%d, HTTP %d)", res, a.status);
}

static int ends_with(const char *s, const char *tail)
{
	u32 n = strlen(s), m = strlen(tail);
	return n > m && !strcmp(s + n - m, tail);
}

static void upload(volatile int *cancel)
{
	SoRupUpload o;
	SoRupStats st;
	const char *test_host[1];
	char *url = NULL;
	u16 port;
	int i, ticket = -1, res, ready;
	u32 deadline = 0, now;
	const char *when;
	so_client_lock();
	uploads_left(&ready, &i);
	if (i >= 0) {
		url = rk->url[i];
		rk->url[i] = NULL;	/* (the job's now: one attempt) */
		ticket = rk->xr->ticket[i];
		deadline = rk->url_deadline[i];
	}
	so_client_unlock();
	if (!url)
		return;
	memset(&o, 0, sizeof(o));
	now = so_time_ms();
	if ((s32)(deadline - now) > SO_RKJ_URL_MODEL_MS)
		deadline = now + SO_RKJ_URL_MODEL_MS;	/* (the PUT's budget, its answer's wait too: never more than the model's) */
	o.deadline_ms = deadline | 1;	/* (0 is none: so_rup_upload) */
	if (rk->test) {
		/* (a test build: only the local fake's storage host, at the API's address and port) */
		if (so_http_split_url(url, rk->host_buf, sizeof(rk->host_buf), &port, rk->got_url, sizeof(rk->got_url)) < 0)
			rk->host_buf[0] = '\0';
		memset(rk->got_url, 0, sizeof(rk->got_url));
		test_host[0] = rk->host_buf;
		o.hosts = test_host;
		o.nhosts = rk->host_buf[0] && ends_with(rk->host_buf, ".test");
		o.addr = rk->addr;
		o.test_root = rk->root;
		o.test_port = rk->port;
	} else {
		o.hosts = so_rup_hosts;
		o.nhosts = so_rup_nhosts;
		o.addr = rk->storage_addr;
	}
	rk->answer_given_up = 0;
	res = so_rup_upload(rk->rup, ticket, url, &o, so_rup_quiet, in_play, cancel);
	so_set_my_priority(SO_CPU_WORK_PRIORITY);	/* (so_rup_upload gave the worker's back) */
	so_client_lock();
	when = rk->phase == PH_ENDED ? "after the set" : plays() == rk->url_plays[i] ? "before the next game" :
		"after a later game";
	if (res == SO_RUP_CUT && !rk->url[i]) {
		rk->url[i] = url;	/* (again between the next games, while its URL lasts) */
		url = NULL;
	} else {
		so_rup_release(rk->rup, ticket);	/* (its one attempt made: its pool space back) */
	}
	so_client_unlock();
	if (url) {
		memset(url, 0, strlen(url));
		so_free(url);
	}
	so_rup_stats(rk->rup, &st);
	so_log("ranked: game %d.%d's replay %s (%d): %u bytes (%u sent), checked in %u ms, %u waits between games, PUT %u ms"
		" (%u KB/s; %d, HTTP %d); %s", i / SO_RANKED_PLAYS_PER_GAME + 1, i % SO_RANKED_PLAYS_PER_GAME, res == SO_RUP_OK ?
		"uploaded" : res == SO_RUP_CUT ? "stopped for the next game, again later" : "not uploaded", res,
		(unsigned)st.body_len, (unsigned)st.sent, (unsigned)st.check_ms, (unsigned)st.waits, (unsigned)st.put_ms,
		(unsigned)(st.put_ms ? st.sent / st.put_ms : 0), st.last_http, st.last_status, when);
	/* (its own line: the one above already passes the Wii's 160-character log lines) */
	so_log("ranked: game %d.%d's PUT: TLS suite %04x%s", i / SO_RANKED_PLAYS_PER_GAME + 1, i % SO_RANKED_PLAYS_PER_GAME,
		st.suite, st.resumed ? ", resumed" : "");
}

/* The set's capture over: the drain stopped (nothing reads or writes the pool for the set any more). */
static void end_capture(void)
{
	SoRupStats st;
	SoAllocStats mem;
	so_xr_upload(rk->xr, NULL);
	so_rup_stop(rk->rup);
	so_rup_stats(rk->rup, &st);
	so_alloc_stats(&mem);
	so_log("ranked: the set's replay pool: peak %u of %u KB, %u games without room; the online heap: peak %u KB, %u failed",
		(unsigned)(st.pool_peak >> 10), (unsigned)(st.pool_size >> 10), (unsigned)st.pool_fulls, (unsigned)(mem.peak >> 10),
		(unsigned)mem.failures);
}

static void close_set(volatile int *cancel)
{
	(void)cancel;
	so_client_lock();
	end_capture();
	rk->phase = PH_IDLE;
	so_client_unlock();
	so_log("ranked: the set is over");
}

static void job(void *ctx, volatile int *cancel)
{
	int what, i;
	(void)ctx;
	so_set_my_priority(SO_CPU_WORK_PRIORITY);
	while (!*cancel) {
		so_client_lock();
		what = rk->doing = (u8)pick();
		if (what == SO_RKJ_EVENT) {
			if (rk->stop)
				rk->stop_tried = 1;
			strlcpy(rk->match_id, rk->ev.match_id, sizeof(rk->match_id));
			if (rk->ev.report)
				memcpy(rk->bd, rk->ev.report, sizeof(rk->bd));
			for (i = 0; i < SO_REPORT_PLAYERS; i++)
				strlcpy(rk->uids[i], i < SO_MAX_PLAYERS ? rk->xr->players.uid[i] : "", sizeof(rk->uids[i]));
			memcpy(rk->iso, rk->xr->set.iso_md5, sizeof(rk->iso));
			for (rk->has_iso = 0, i = 0; i < 16; i++)
				rk->has_iso |= rk->iso[i] != 0;
			rk->ev.match_id = NULL;
			rk->ev.report = NULL;	/* (the copies are the job's) */
		}
		so_client_unlock();
		if (what == SO_RKJ_EVENT) {
			if (send_event(cancel) < 0)
				break;
		} else if (what == SO_RKJ_RANK) {
			send_rank(cancel);
		} else if (what == SO_RKJ_UPLOAD) {
			upload(cancel);
		} else if (what == SO_RKJ_CLOSE) {
			close_set(cancel);
		} else {
			break;
		}
	}
	rk->doing = SO_RKJ_NONE;
	so_set_my_priority(WORKER_PRIORITY);
}

/* The player's profile, for its rank (R overwrite_from_server) */
static void profile_job(void *ctx, volatile int *cancel)
{
	struct { char host[64], path[32], target[176]; u8 answer[ANSWER_MAX]; } *p = so_malloc(sizeof(*p));
	const char *uid = so_client_user()->uid, *u = uid;
	SoHttpRequest r;
	SoHttpAnswer a;
	SoRankedDest d;
	int res = SO_HTTP_INVALID;
	so_set_my_priority(SO_CPU_WORK_PRIORITY);
	memset(&r, 0, sizeof(r));
	memset(&a, 0, sizeof(a));
	so_config_ranked_dest((const SoConfig *)ctx, &d);
	while ((*u >= '0' && *u <= '9') || ((*u | 32) >= 'a' && (*u | 32) <= 'z') || *u == '-' || *u == '_')
		u++;
	if (p && !*u && !so_http_split_url(d.users_url, p->host, sizeof(p->host), &r.port, p->path, sizeof(p->path))) {
		so_snprintf(p->target, sizeof(p->target), "%s/%s?additionalFields=chatMessages,rank", p->path, uid);
		r.host = p->host;
		r.addr = d.addr;
		r.test_root = d.test_root;
		r.method = SO_HTTP_GET;
		r.target = p->target;
		r.answer = p->answer;
		r.answer_size = sizeof(p->answer);
		r.time_ms = SO_RANK_ATTEMPT_MS;
		res = so_http_request(&r, &a, cancel);
	}
	so_client_lock();
	if (!res)
		res = so_rank_profile(shown, ACCOUNT, p->answer, a.length);
	if (!res) {
		pf_done = 1;
	} else if (shown->live || shown->tag) {
		pf_done = 1;	/* (a set's own lookup since: its state is not touched) */
	} else if (*cancel) {
		pf_asked = 1;	/* (called off: again once there is no search or game) */
	} else {
		shown->status = SO_RANK_ERROR;
		pf_due = so_time_ms() + 5000 * ++pf_tries;
	}
	pf_on = 0;
	so_client_unlock();
	if (p)
		so_free(p);
	so_log("ranked: the profile's rank: %s (%d, HTTP %d)", res ? "none" : "read", res, a.status);
	so_set_my_priority(WORKER_PRIORITY);
}

/* ---- the network thread's ------------------------------------------------------------------------ */

/* The profile's fetch, when its time has come: no search, match, set or game, and the worker free */
static void profile_service(const SoConfig *config)
{
	SoClientState st = so_client_state();
	if (pf_on) {
		if (in_play())
			so_worker_cancel();
		return;
	}
	if (pf_done)
		return;
	if (!shown) {
		if (so_config_ranked_refused(config, so_client_user()) || !(shown = (SoRankState *)so_malloc(sizeof(*shown)))) {
			pf_done = 1;
			return;
		}
		memset(shown, 0, sizeof(*shown));
		so_rank_reset(shown, ACCOUNT, rank_send, NULL);
		shown->status = SO_RANK_FETCHING;
	}
	if (shown->live || shown->tag) {
		pf_done = 1;	/* (a set's own lookup is newer) */
		return;
	}
	if (!pf_asked || (st != SO_CLIENT_IDLE && st != SO_CLIENT_ERROR) || !between_games() ||
	    (rk && rk->phase != PH_IDLE) || (s32)(so_time_ms() - pf_due) < 0 || so_worker_busy())
		return;
	pf_asked = 0;
	pf_on = 1;
	shown->status = SO_RANK_FETCHING;
	if (so_worker_post(profile_job, (void *)config) < 0) {
		pf_on = 0;
		pf_asked = 1;
	}
}

/* A search comes: the profile's fetch called off (the client lock not held) */
static void profile_off(void)
{
	int waited;
	if (!pf_on)
		return;
	so_worker_cancel();
	for (waited = 0; so_worker_busy() && waited < 300; waited++)
		so_sleep_us(10000);
}

void so_rkj_want_rank(void)
{
	pf_asked = 1;
}

int so_rkj_e3(u8 *out, u32 size)
{
	if (!shown || size < SO_RANK_E3_LEN)
		return 0;
	pf_asked = 1;
	so_rank_e3(shown, SO_RANK_SHOW_BOTH, out, size);
	return 1;
}

void so_rkj_quiesce(void)
{
	int waited;
	profile_off();
	if (!rk)
		return;
	/* a delivery under way ends first (called off, one may or may not have arrived: failed for good);
	 * anything else is called off now */
	so_client_lock();
	rk->yield = 1;
	if (rk->doing != SO_RKJ_EVENT)
		so_worker_cancel();
	so_client_unlock();
	for (waited = 0; so_worker_busy() && waited < (GAME_MS + 1000) / 10; waited++)
		so_sleep_us(10000);
	so_worker_cancel();
	for (waited = 0; so_worker_busy() && waited < 300; waited++)
		so_sleep_us(10000);
}

/* The last set's capture closed now, its uploads given up (no job runs: so_rkj_quiesce), each said. */
static void drop_set(void)
{
	int i, waited, n = 0;
	if (rk->phase == PH_IDLE)
		return;
	if (rk->phase == PH_SET) {
		so_client_lock();
		if (rk->xr->set.state == SO_RANKED_CLOSED)
			rk->phase = PH_ENDED;
		so_client_unlock();
		if (rk->phase == PH_SET)
			return;	/* (the set goes on: so_ranked_can_search said no) */
		so_rup_end_set(rk->rup);
	}
	for (waited = 0; !so_rup_settled(rk->rup) && waited < 200; waited++)
		so_sleep_us(10000);
	so_client_lock();
	for (i = 0; i < SO_RANKED_MAX_REPORTS; i++) {
		n += rk->url[i] != NULL;
		drop_url(i);
	}
	end_capture();
	so_client_unlock();
	rk->phase = PH_IDLE;
	so_log("ranked: the last set's uploads given up for a new search: %d replays not uploaded", n);
}

static int refuse(char *why, int why_size, const char *text)
{
	strlcpy(why, text, why_size);
	return -1;
}

int so_rkj_admit(const SoConfig *config, const SoUser *user, volatile u8 *cancel, char *why, int why_size,
	void (*pump)(void))
{
	SoRankedPrereq pre;
	const u8 *gct;
	int res, can, failed, waited, uploads;
	u32 t0;
	SoRankedDest dest;
	const char *bad = so_config_ranked_refused(config, user);
	if (bad) {
		so_log("ranked: refused (%s)", bad);	/* (a setting's name or the account's kind, never a value) */
		return refuse(why, why_size, "Ranked is not available on SlippWii");
	}
	profile_off();
	memset(&pre, 0, sizeof(pre));
	pre.disc = so_disc_current();
	pre.file_size = so_files_size;
	pre.test_files = config->test_files_root[0] && !so_config_test_build();	/* (a test's files: --next runs) */
	pre.codeset_len = so_files_gct(&gct);
	pre.rollback = config->rollback;
	pre.scratch_free = so_ppc_scratch_free;
	res = so_ranked_prereq(&pre);
	{
		char said[96];
		so_disc_say(pre.disc, said, sizeof(said));
		so_log("ranked: the disc: %s", said);	/* (never the digest) */
	}
	if (res != SO_PREREQ_OK) {
		so_log("ranked: refused: prerequisite %d", res);
		return refuse(why, why_size, so_ranked_prereq_text(res));
	}
	if (!rk) {
		Rk *n = (Rk *)so_malloc(sizeof(Rk));
		if (!n)
			return refuse(why, why_size, "Ranked: not enough memory");
		memset(n, 0, sizeof(*n));
		so_client_lock();
		n->xr = (SoXr *)so_exi_ranked();
		so_client_unlock();
		if (!n->xr) {
			so_free(n);
			return refuse(why, why_size, "Ranked: not enough memory");
		}
		rk = n;
	}
	/* The last set's work first: its events (a search would cut one short), and its uploads (one pool for
	 * a set's capture), while the player waits on the search screen; given up after UPLOAD_WAIT_MS. */
	t0 = so_time_ms();
	uploads = rk->uploads_pending;
	for (waited = 0; waited < UPLOAD_WAIT_MS / 10 && !*cancel; waited++) {
		so_client_lock();
		rk->yield = 0;
		can = so_ranked_can_search(&rk->xr->set);
		if ((can && rk->phase == PH_IDLE && !so_worker_busy()) || rk->xr->set.denied) {	/* (denied: no wait) */
			so_client_unlock();
			break;
		}
		if (!so_worker_busy() && pick() != SO_RKJ_NONE)
			so_worker_post(job, rk);
		search_waits = rk->uploads_pending;
		so_client_unlock();
		pump();
		so_sleep_us(10000);
	}
	search_waits = 0;
	if (waited && uploads)	/* (the wait for events alone is not the uploads') */
		so_log("ranked: the search waited %u ms for the last set's uploads (%s)", (unsigned)(so_time_ms() - t0),
			waited >= UPLOAD_WAIT_MS / 10 ? "given up" : *cancel ? "called off" : "done");
	so_rkj_quiesce();	/* (the worker is the search's) */
	so_client_lock();
	can = so_ranked_can_search(&rk->xr->set);
	failed = rk->xr->set.denied;	/* (a delivery that failed for good is no bar: queue.rs goes on) */
	so_client_unlock();
	if (failed)
		return refuse(why, why_size, "Ranked is off until SlippWii restarts");
	if (!can)
		return refuse(why, why_size, "Sending the last set's results: try again");
	drop_set();
	if (rk->phase != PH_IDLE)
		return refuse(why, why_size, "Sending the last set's results: try again");

	/* the services: their addresses now, never in a game */
	rk->test = (u8)so_config_test_build();
	strlcpy(rk->uid, user->uid, sizeof(rk->uid));
	strlcpy(rk->key, user->play_key, sizeof(rk->key));
	/* (a release: Slippi's API as compiled, its roots only; a test build: its local services) */
	so_config_ranked_dest(config, &dest);
	if (so_http_split_url(dest.url, rk->host, sizeof(rk->host), &rk->port, rk->target, sizeof(rk->target)) < 0)
		return refuse(why, why_size, "Could not reach the Slippi server");
	rk->root = dest.test_root;
	if (rk->test) {
		rk->addr = dest.addr;
		rk->storage_addr = 0;	/* (no storage but the fake's: upload) */
	} else if (so_resolve(rk->host, &rk->addr) < 0 || so_resolve(so_rup_hosts[0], &rk->storage_addr) < 0) {
		so_log("ranked: refused: the services' names were not found");
		return refuse(why, why_size, "Could not reach the Slippi server");
	}

	/* the replay capture (once a boot), and its RAM: the disc cache's top, lent now (no set's capture runs:
	 * drop_set) and kept while Ranked goes on; nothing on the card */
	if (!rk->rup) {
		if (!(rk->rup = so_rup_new()))
			return refuse(why, why_size, "Ranked: not enough memory");
		so_replay_view(&rk->ring, so_rup_starts(), SO_RUP_RING_GUARD);
	}
	rk->mode = config->test_ranked_no_capture ? SO_REP_OFF : config->test_ranked_discard ? SO_REP_DISCARD :
		SO_REP_CAPTURE;
	if (rk->mode == SO_REP_CAPTURE && !rk->lent) {
		if (so_ranked_pool_lend(&rk->pool, &rk->pool_size) < 0)
			return refuse(why, why_size, "Ranked: not enough memory");
		rk->lent = 1;
	}
	so_client_lock();
	if (!rk->armed) {
		so_rank_reset(&rk->xr->rank, ACCOUNT, rank_send, rk);
		if (shown) {	/* (the profile's, or its fetch still to come) */
			rk->xr->rank = *shown;
			so_free(shown);
		}
		shown = &rk->xr->rank;
		rk->armed = 1;
	}
	so_client_unlock();
	so_log("ranked: admitted");
	return 0;
}

int so_rkj_assign(const SoMatchResult *m)
{
	SoRankedAssign a;
	const SoDisc *d = so_disc_current();
	int res, i;
	if (!rk || !rk->rup || rk->phase != PH_IDLE)
		return -1;
	memset(&a, 0, sizeof(a));
	a.match_id = m->match_id;
	a.account_gen = ACCOUNT;
	a.local_port = (u8)(m->local_player_index + 1);
	a.is_host = m->is_host;
	a.stage_count = m->stage_count;
	for (i = 0; i < m->stage_count && i < SO_RANKED_MAX_STAGES; i++)
		a.stages[i] = m->stages[i];
	if (d && d->status == DISC_HANDOFF_OK)
		memcpy(a.iso_md5, d->digest, sizeof(a.iso_md5));	/* (else none: an empty isoHash, as Dolphin's failed check) */
	res = so_xr_assign(rk->xr, &a);
	if (res < 0) {
		so_log("ranked: the match could not open a set (%d)", res);
		return res;
	}
	so_rup_begin_set(rk->rup, &rk->ring, m->match_id, rk->mode, rk->lent ? rk->pool : NULL, rk->lent ? rk->pool_size : 0);
	so_xr_upload(rk->xr, rk->rup);
	if (so_rup_drain_thread(rk->rup) < 0)
		so_log("ranked: no replay drain: the set's replays will not upload");
	rk->phase = PH_SET;
	so_log("ranked: a set opens (port %u%s)%s", (unsigned)a.local_port, a.is_host ? ", the decider" : "",
		rk->mode == SO_REP_OFF ? "; no replay captured (a test's control)" : rk->mode == SO_REP_DISCARD ?
		"; replays compressed and discarded (a test's control)" : "");
	return 0;
}

void so_rkj_leave(void)
{
	if (!rk || !rk->lent)
		return;
	drop_set();	/* (the drain stopped, the last set's uploads given up) */
	if (rk->phase != PH_IDLE)
		return;	/* (a set still on: the pool is its) */
	if (so_worker_busy()) {
		/* (so_rkj_quiesce gave up on a job: an upload may still read the pool. Kept, lent until the next
		 * leaving; the disc cache a little smaller meanwhile) */
		so_log("ranked: the replay pool kept: the worker is still busy");
		return;
	}
	rk->lent = 0;
	rk->pool = NULL;
	rk->pool_size = 0;
	so_ranked_pool_return();
}

/* The set closed (its events may still go out): its capture ends, the worker may close it */
static void set_ended(void)
{
	if (rk->phase == PH_SET && rk->xr->set.state == SO_RANKED_CLOSED) {
		so_rup_end_set(rk->rup);
		rk->phase = PH_ENDED;
	}
}

void so_rkj_connect_failed(void)
{
	if (!rk || !so_xr_live(rk->xr))
		return;
	so_xr_cleanup(rk->xr);	/* (the set closes; its events still go out) */
	set_ended();	/* (now: the new search's admission, on this thread, waits for the set's close) */
}

void so_rkj_other_mode(void)
{
	int i, n = 0;
	if (!rk)
		return;
	for (i = 0; i < SO_RANKED_MAX_REPORTS; i++) {
		n += rk->url[i] != NULL;
		drop_url(i);	/* (the uploads given up: the worker's slot is the search's) */
	}
	if (n)
		so_log("ranked: another mode's search: %d replays of the last set not uploaded", n);
}

static void set_service(void)
{
	if (!rk)
		return;
	so_rank_tick(&rk->xr->rank, so_time_ms());
	set_ended();
	if (rk->doing == SO_RKJ_UPLOAD && in_play() && !rk->stop && so_rup_cut(rk->rup))
		so_worker_cancel();	/* (a game coming: the PUT stops now, its TLS setup too: only a cancel stops it; a
				 * body sent whole is answered. An event of the set waits for the PUT) */
	if (rk->doing == SO_RKJ_UPLOAD && !rk->stop && !rk->answer_given_up &&
	    so_rup_answer_wait_ms(rk->rup) >= SO_RUP_ANSWER_LIMIT_MS) {
		rk->answer_given_up = 1;
		so_log("ranked: an upload's answer has not come %u s after its body: given up, not sent again",
			(unsigned)(SO_RUP_ANSWER_LIMIT_MS / 1000));
		so_worker_cancel();	/* (only a cancel stops that wait; its one attempt made) */
	}
	{
		int i, n = rk->doing == SO_RKJ_UPLOAD;
		for (i = 0; i < SO_RANKED_MAX_REPORTS && rk->phase != PH_IDLE; i++)
			n |= rk->url[i] != NULL;
		rk->uploads_pending = (u8)(n && rk->phase != PH_IDLE);
	}
	if (rk->stop && so_worker_busy() && !rk->stop_tried) {
		so_worker_cancel();	/* (abandoned goes first: the exit's 500 ms) */
		return;
	}
	if (!so_worker_busy()) {
		rk->yield = 0;	/* (the search that wanted the worker has it, or is over) */
		if (pick() != SO_RKJ_NONE)
			so_worker_post(job, rk);
	}
}

void so_rkj_service(const SoConfig *config)
{
	set_service();	/* (a set's events before the profile) */
	profile_service(config);
}

/* The game's progress (so_exi_progress_age_ms), and the disc's, for a live set that is not over */
void so_rkj_watch(const SoConfig *config)
{
	u32 limit, age;
	int live;
	if (!rk)
		return;
	limit = (config->test_ranked_watch_s ? config->test_ranked_watch_s : WATCH_S) * 1000u;
	so_client_lock();
	live = so_xr_live(rk->xr) && rk->xr->set.state != SO_RANKED_CLOSED && rk->xr->set.state != SO_RANKED_IDLE;
	so_client_unlock();
	if (!live)
		return;
	age = so_exi_progress_age_ms();
	if (age < limit || so_disc_idle_ms() < limit)
		return;
	so_log("ranked: the game has not moved for %u s in a set (the disc idle as long): stopped", (unsigned)(age / 1000));
	so_exi_ranked_stop("the game stopped answering");
}

int so_rkj_search_waits(void)
{
	return search_waits;
}

int so_rkj_uploads_pending(void)
{
	return pf_on || (rk && rk->uploads_pending);
}

void so_rkj_stop(void)
{
	pf_done = 1;
	if (pf_on)
		so_worker_cancel();
	if (rk)
		rk->stop = 1;
}

int so_rkj_stop_done(void)
{
	int i;
	if (pf_on)
		return 0;
	if (!rk || rk->stop_tried)
		return !rk || !so_worker_busy();
	for (i = 0; i < SO_RANKED_SLOTS; i++)
		if (rk->xr->set.slot[i].state == SO_RANKED_SLOT_PENDING && rk->xr->set.slot[i].kind == SO_RANKED_EV_ABANDONED)
			return 0;
	return 1;
}
#endif
