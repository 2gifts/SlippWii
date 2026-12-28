/* Ranked's worker, its pure part (so_ranked_send.c): what a delivery came to (so_rkj_outcome), from
 * so_http's result and the answer as the local fake (tools/sweep/ranked_fake.py) and Slippi's API give
 * it; and what the worker does next (so_rkj_pick). Dummy identities only. */
#include "test.h"
#include "so_ranked_job.h"
#include "so_ranked_replay.h"
#include "so_http.h"
#include <string.h>

static SoRanked r;

#define MATCH_ID "mode.ranked-2026-12-13T00:00:00.00000000000-test"
#define URL "https://storage.slippwii.test:8700/b/o?X-Goog-Signature=ab"

static int outcome(u8 kind, int res, int status, int cancelled, const char *body, char *url, u32 size)
{
	return so_rkj_outcome(kind, res, status, cancelled, (const u8 *)body, body ? (u32)strlen(body) : 0, url, size);
}

/* What the log says of a game report's uploadUrl (so_rkj_url_said): its length or its kind, never the URL */
static void test_url_said(void)
{
	static const char ok[] = "{\"data\":{\"reportOnlineGame\":{\"success\":true,\"uploadUrl\":\"" URL "\"}}}";
	char url[128];
	u32 n;
	CHECK_INT(outcome(SO_RANKED_EV_GAME_REPORT, 0, 200, 0, ok, url, sizeof(url)), SO_RANKED_SENT);
	CHECK_INT(so_rkj_url_said((const u8 *)ok, sizeof(ok) - 1, url, &n), SO_RKJ_URL_STRING);
	CHECK_INT(n, strlen(URL));
	CHECK_INT(outcome(SO_RANKED_EV_GAME_REPORT, 0, 200, 0, ok, url, 16), SO_RANKED_SENT);	/* (too long for it) */
	CHECK_INT(so_rkj_url_said((const u8 *)ok, sizeof(ok) - 1, url, &n), SO_RKJ_URL_TOO_LONG);
	CHECK_INT(n, strlen(URL));
#define SAID(body, want) \
	CHECK_INT(so_rkj_url_said((const u8 *)(body), (u32)strlen(body), "", &n), want)
	SAID("{\"data\":{\"reportOnlineGame\":{\"success\":true,\"uploadUrl\":null}}}", SO_RKJ_URL_NULL);
	SAID("{\"data\":{\"reportOnlineGame\":{\"success\":true}}}", SO_RKJ_URL_ABSENT);
	SAID("{\"data\":{\"reportOnlineGame\":{\"success\":true,\"uploadUrl\":7}}}", SO_RKJ_URL_OTHER);
	SAID("{\"data\":{\"reportOnlineGame\":{\"success\":true,\"uploadUrl\":\"\"}}}", SO_RKJ_URL_STRING);
	CHECK_INT(n, 0);
	SAID("not json", SO_RKJ_URL_UNREAD);
#undef SAID
}

static void test_outcome(void)
{
	char url[128];
	const u8 st = SO_RANKED_EV_CONNECTING, game = SO_RANKED_EV_GAME_REPORT;
	/* a status */
	CHECK_INT(outcome(st, 0, 200, 0, "{\"data\":{\"reportOnlineMatchStatus\":true}}", url, sizeof(url)), SO_RANKED_SENT);
	CHECK_INT(outcome(st, 0, 200, 0, "{\"data\":{\"reportOnlineMatchStatus\":false}}", url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_INT(outcome(st, 0, 200, 0, "{\"data\":{\"reportOnlineMatchStatus\":null}}", url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_INT(outcome(st, 0, 200, 0, "{\"data\":{\"reportOnlineMatchStatus\":true},\"errors\":[{\"message\":\"x\"}]}",
		url, sizeof(url)), SO_RANKED_FAILED);	/* (errors win over data) */
	CHECK_INT(outcome(st, 0, 200, 0, "{\"data\":{\"reportOnlineMatchStatus\":true},\"errors\":[]}", url, sizeof(url)),
		SO_RANKED_SENT);
	CHECK_INT(outcome(st, 0, 200, 0, "not json", url, sizeof(url)), SO_RANKED_FAILED);
	/* the delivery */
	CHECK_INT(outcome(st, SO_HTTP_UNSENT, 0, 1, NULL, url, sizeof(url)), -1);	/* called off, nothing left: again */
	CHECK_INT(outcome(st, SO_HTTP_UNSENT, 0, 0, NULL, url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_INT(outcome(st, SO_HTTP_LOST, 0, 1, NULL, url, sizeof(url)), SO_RANKED_FAILED);	/* never blindly again */
	CHECK_INT(outcome(st, SO_HTTP_LOST, 0, 0, NULL, url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_INT(outcome(st, SO_HTTP_REFUSED, 500, 0, NULL, url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_INT(outcome(st, SO_HTTP_REFUSED, 307, 0, NULL, url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_INT(outcome(st, SO_HTTP_REFUSED, 401, 0, NULL, url, sizeof(url)), SO_RANKED_DENIED);
	CHECK_INT(outcome(st, SO_HTTP_REFUSED, 403, 0, NULL, url, sizeof(url)), SO_RANKED_DENIED);
	CHECK_INT(outcome(st, SO_HTTP_INVALID, 0, 0, NULL, url, sizeof(url)), SO_RANKED_FAILED);
	/* a game report and its URL */
	strcpy(url, "stale");
	CHECK_INT(outcome(game, 0, 200, 0, "{\"data\":{\"reportOnlineGame\":{\"success\":true,\"uploadUrl\":\"" URL "\"}}}",
		url, sizeof(url)), SO_RANKED_SENT);
	CHECK_STR(url, URL);
	CHECK_INT(outcome(game, 0, 200, 0, "{\"data\":{\"reportOnlineGame\":{\"success\":true,\"uploadUrl\":null}}}",
		url, sizeof(url)), SO_RANKED_SENT);
	CHECK_STR(url, "");
	CHECK_INT(outcome(game, 0, 200, 0, "{\"data\":{\"reportOnlineGame\":{\"success\":true}}}", url, sizeof(url)),
		SO_RANKED_SENT);
	CHECK_STR(url, "");
	CHECK_INT(outcome(game, 0, 200, 0, "{\"data\":{\"reportOnlineGame\":{\"success\":true,\"uploadUrl\":\"" URL "\"}}}",
		url, 16), SO_RANKED_SENT);	/* (too long for the room: no upload, the report stands) */
	CHECK_STR(url, "");
	CHECK_INT(outcome(game, 0, 200, 0, "{\"data\":{\"reportOnlineGame\":{\"success\":false,\"uploadUrl\":\"" URL "\"}}}",
		url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_STR(url, "");	/* (success false: its URL is not used) */
	CHECK_INT(outcome(game, 0, 200, 0, "{\"data\":{\"reportOnlineGame\":{\"success\":true,\"uploadUrl\":7}}}",
		url, sizeof(url)), SO_RANKED_SENT);
	CHECK_STR(url, "");
	CHECK_INT(outcome(game, 0, 200, 0, "{\"data\":{\"reportOnlineGame\":null}}", url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_INT(outcome(game, 0, 200, 0, "{\"data\":{\"reportOnlineMatchStatus\":true}}", url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_INT(outcome(game, 0, 200, 0, "{\"errors\":[{\"message\":\"x\"}]}", url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_INT(outcome(game, SO_HTTP_LOST, 0, 0, NULL, url, sizeof(url)), SO_RANKED_FAILED);
	strcpy(url, "stale");
	CHECK_INT(outcome(game, 0, 200, 0, "{\"data\":{\"reportOnlineGame\":{\"success\":true,\"uploadUrl\":\"" URL "\"}},"
		"\"errors\":[{\"message\":\"x\"}]}", url, sizeof(url)), SO_RANKED_FAILED);
	CHECK_STR(url, "");	/* (errors with data: the data's URL never used, nothing uploaded before a success) */
}

/* Which failures go again, and when (game-reporter queue.rs try_send_next_report: five attempts in all, 100 ms x
 * the attempts made between them; a status once; slippi-gg-api's errors all alike) */
static void test_retry(void)
{
	const u8 st = SO_RANKED_EV_GAME_SETUP_1, game = SO_RANKED_EV_GAME_REPORT;
	int k;
	/* a game report: each failure again, with its gap, until the fifth attempt */
	for (k = 1; k < SO_RKJ_GAME_ATTEMPTS; k++) {
		CHECK_INT(so_rkj_retry_ms(game, SO_RANKED_FAILED, SO_HTTP_REFUSED, k, 0), 100 * k);	/* 5xx, a redirect */
		CHECK_INT(so_rkj_retry_ms(game, SO_RANKED_FAILED, SO_HTTP_LOST, k, 0), 100 * k);	/* lost, timed out */
		CHECK_INT(so_rkj_retry_ms(game, SO_RANKED_FAILED, SO_HTTP_UNSENT, k, 0), 100 * k);
		CHECK_INT(so_rkj_retry_ms(game, SO_RANKED_FAILED, 0, k, 0), 100 * k);	/* errors, false, malformed */
	}
	CHECK_INT(so_rkj_retry_ms(game, SO_RANKED_FAILED, 0, SO_RKJ_GAME_ATTEMPTS, 0), 0);	/* (five in all) */
	CHECK_INT(so_rkj_retry_ms(game, SO_RANKED_FAILED, 0, SO_RKJ_GAME_ATTEMPTS + 1, 0), 0);
	/* never: a success, a denial, a call-off (still pending: its attempts kept), a body not made, the exit */
	CHECK_INT(so_rkj_retry_ms(game, SO_RANKED_SENT, 0, 1, 0), 0);
	CHECK_INT(so_rkj_retry_ms(game, SO_RANKED_DENIED, SO_HTTP_REFUSED, 1, 0), 0);
	CHECK_INT(so_rkj_retry_ms(game, -1, SO_HTTP_UNSENT, 1, 0), 0);
	CHECK_INT(so_rkj_retry_ms(game, SO_RANKED_FAILED, SO_HTTP_INVALID, 1, 0), 0);
	CHECK_INT(so_rkj_retry_ms(game, SO_RANKED_FAILED, SO_HTTP_LOST, 1, 1), 0);
	/* a status: one attempt (report_match_status) */
	CHECK_INT(so_rkj_retry_ms(st, SO_RANKED_FAILED, SO_HTTP_REFUSED, 1, 0), 0);
	CHECK_INT(so_rkj_retry_ms(SO_RANKED_EV_ABANDONED, SO_RANKED_FAILED, SO_HTTP_LOST, 1, 0), 0);
}

static u32 assign(void)
{
	SoRankedAssign a;
	u32 gen = 0;
	memset(&a, 0, sizeof(a));
	a.match_id = MATCH_ID;
	a.account_gen = 1;
	a.local_port = 1;
	CHECK_INT(so_ranked_assign(&r, &a, &gen), SO_RANKED_OK);
	return gen;
}

static void test_pick(void)
{
	SoRankedEvent ev;
	u32 gen;
	so_ranked_init(&r);
	/* (set, shutdown, rank_due, ended, settled, uploads_ready, uploads_left) */
	CHECK_INT(so_rkj_pick(&r, 0, 0, 0, 0, 0, 0, 0, &ev), SO_RKJ_NONE);
	CHECK_INT(so_rkj_pick(&r, 0, 1, 0, 0, 0, 0, 0, &ev), SO_RKJ_RANK);
	gen = assign();
	/* the events first, in order, ahead of a rank lookup and the uploads */
	CHECK_INT(so_ranked_on_status(&r, gen, 10), SO_RANKED_OK);	/* game_setup_1 */
	CHECK_INT(so_rkj_pick(&r, 0, 1, 1, 1, 1, 3, 0, &ev), SO_RKJ_EVENT);
	CHECK_INT(ev.kind, SO_RANKED_EV_CONNECTING);
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_SENT), SO_RANKED_OK);
	CHECK_INT(so_rkj_pick(&r, 0, 1, 1, 1, 1, 3, 0, &ev), SO_RKJ_EVENT);
	CHECK_INT(ev.kind, SO_RANKED_EV_GAME_SETUP_1);
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_SENT), SO_RANKED_OK);
	/* then the rank, then a replay ready (between games: the set still going), then the close */
	CHECK_INT(so_rkj_pick(&r, 0, 1, 1, 1, 1, 3, 0, &ev), SO_RKJ_RANK);
	CHECK_INT(so_rkj_pick(&r, 0, 0, 0, 0, 1, 3, 0, &ev), SO_RKJ_UPLOAD);	/* (mid-set: as soon as it is whole) */
	CHECK_INT(so_rkj_pick(&r, 0, 0, 1, 1, 0, 3, 0, &ev), SO_RKJ_NONE);	/* (uploads left, none ready: in a game) */
	CHECK_INT(so_rkj_pick(&r, 0, 0, 1, 0, 0, 0, 0, &ev), SO_RKJ_NONE);	/* (the capture not settled) */
	CHECK_INT(so_rkj_pick(&r, 0, 0, 0, 1, 0, 0, 0, &ev), SO_RKJ_NONE);	/* (the set not over) */
	CHECK_INT(so_rkj_pick(&r, 0, 0, 1, 1, 0, 0, 0, &ev), SO_RKJ_CLOSE);
	/* the exit: abandoned only, ahead of anything queued before it */
	CHECK_INT(so_ranked_on_status(&r, gen, 20), SO_RANKED_OK);	/* game_start_1 */
	CHECK_INT(so_rkj_pick(&r, 1, 1, 1, 1, 1, 3, 0, &ev), SO_RKJ_NONE);	/* (no abandoned: nothing at the exit) */
	CHECK_INT(so_ranked_on_exit(&r, gen), SO_RANKED_OK);
	CHECK_INT(so_rkj_pick(&r, 1, 1, 1, 1, 1, 3, 0, &ev), SO_RKJ_EVENT);
	CHECK_INT(ev.kind, SO_RANKED_EV_ABANDONED);
	CHECK(ev.report == NULL);
	CHECK_STR(ev.match_id, MATCH_ID);
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_SENT), SO_RANKED_OK);
	CHECK_INT(so_rkj_pick(&r, 1, 1, 1, 1, 1, 3, 0, &ev), SO_RKJ_NONE);
	/* without the exit, game_start_1 is next */
	CHECK_INT(so_rkj_pick(&r, 0, 0, 0, 0, 0, 0, 0, &ev), SO_RKJ_EVENT);
	CHECK_INT(ev.kind, SO_RANKED_EV_GAME_START_1);

	/* a game report's retry waits through a game (held), the events after it go; the set is not over meanwhile */
	so_ranked_init(&r);
	gen = assign();
	CHECK_INT(so_ranked_on_status(&r, gen, 10), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_status(&r, gen, 20), SO_RANKED_OK);
	while (so_rkj_pick(&r, 0, 0, 0, 0, 0, 0, 0, &ev) == SO_RKJ_EVENT)
		CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_SENT), SO_RANKED_OK);
	{
		u8 bd[SO_RANKED_BD_LEN];
		memset(bd, 0, sizeof(bd));
		bd[0] = 0xBD;
		bd[9] = 1;	/* game 1, tiebreak 0 (u32s at 6 and 10) */
		bd[15] = 2;	/* method 2 (mode 0: Ranked) */
		CHECK_INT(so_ranked_on_report(&r, gen, bd, sizeof(bd)), SO_RANKED_OK);
	}
	CHECK_INT(so_rkj_pick(&r, 0, 0, 0, 0, 0, 0, 1, &ev), SO_RKJ_EVENT);	/* (a first attempt: in a game too) */
	CHECK_INT(ev.kind, SO_RANKED_EV_GAME_REPORT);
	CHECK_INT(so_ranked_tried(&r, gen, ev.slot), 1);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 0), SO_RANKED_OK);
	CHECK_INT(so_rkj_pick(&r, 0, 0, 1, 1, 0, 0, 1, &ev), SO_RKJ_EVENT);
	CHECK_INT(ev.kind, SO_RANKED_EV_NORMAL_COMPLETION);
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_SENT), SO_RANKED_OK);
	CHECK_INT(so_rkj_pick(&r, 0, 0, 1, 1, 0, 0, 1, &ev), SO_RKJ_NONE);	/* (held, and not closed: it is pending) */
	CHECK_INT(so_rkj_pick(&r, 0, 0, 1, 1, 0, 0, 0, &ev), SO_RKJ_EVENT);	/* (between games: again) */
	CHECK_INT(ev.kind, SO_RANKED_EV_GAME_REPORT);
	CHECK_INT(so_ranked_tried(&r, gen, ev.slot), 2);	/* (its count goes on: no fresh budget) */
	CHECK_INT(so_rkj_pick(&r, 1, 0, 1, 1, 0, 0, 0, &ev), SO_RKJ_NONE);	/* (at the exit: abandoned only) */
}

/* The next upload: the ready replay whose URL expires first (the clock wrapping between them too); none
 * without a URL, a replay never whole not left, one still being captured left but not ready */
static void test_next_upload(void)
{
	int state[6] = { -1, SO_REP_READY, SO_REP_WAIT, SO_REP_READY, SO_REP_NONE, SO_REP_READY };
	u32 got[6] = { 1, 0xFFFFFF00u, 5, 0x00000010u, 0, 0xFFFFFFF0u };
	int ready, left;
	CHECK_INT(so_rkj_next_upload(state, got, 6, &ready, &left), 1);	/* (0xFFFFFF00 before 0xFFFFFFF0 and 0x10) */
	CHECK(ready == 3 && left == 4);
	state[1] = -1;
	CHECK_INT(so_rkj_next_upload(state, got, 6, &ready, &left), 5);
	state[5] = SO_REP_NONE;
	CHECK_INT(so_rkj_next_upload(state, got, 6, &ready, &left), 3);
	state[3] = SO_REP_WAIT;
	CHECK_INT(so_rkj_next_upload(state, got, 6, &ready, &left), -1);
	CHECK(ready == 0 && left == 2);
	CHECK_INT(so_rkj_next_upload(state, got, 0, &ready, &left), -1);
	CHECK(ready == 0 && left == 0);
	{
		/* a URL that came later but lives less goes first; of two deadlines alike, the first reported */
		int st2[3] = { SO_REP_READY, SO_REP_READY, SO_REP_READY };
		u32 got2 = 1000, dl[3];
		int read;
		dl[0] = got2 + so_rkj_url_life_ms("https://h/b/o?X-Goog-Date=20261214T000000Z&X-Goog-Expires=600", &read);
		dl[1] = got2 + 40000 + so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=120&X-Goog-Signature=ab", &read);
		dl[2] = dl[1];
		CHECK_INT(so_rkj_next_upload(st2, dl, 3, &ready, &left), 1);
		CHECK(ready == 3 && left == 3);
	}
}

/* An upload URL's life: its X-Goog-Expires, less 30 s, read strictly; else the 570 s model */
static void test_url_life(void)
{
	int read = 7;
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Algorithm=GOOG4-RSA-SHA256&X-Goog-Expires=600&X-Goog-Signature=ab",
		&read), 570000);
	CHECK_INT(read, 1);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=120", &read), 90000);
	CHECK_INT(read, 1);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=604800", &read), 604770000u);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=000045", &read), 15000);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=30", &read), 0);	/* (nothing left: expired at once) */
	CHECK_INT(read, 1);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=10", &read), 0);
	/* not read: the model */
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Signature=ab", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(read, 0);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms(NULL, &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=0", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=604801", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=4294967296", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=12x", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=-5", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=+5", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?X-Goog-Expires=60&X-Goog-Expires=60", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(read, 0);
	/* only a parameter of the query by that name */
	CHECK_INT(so_rkj_url_life_ms("https://h/X-Goog-Expires=60/o?a=X-Goog-Expires=60", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?x-goog-expires=60", &read), SO_RKJ_URL_MODEL_MS);
	CHECK_INT(so_rkj_url_life_ms("https://h/b/o?a=1&X-Goog-Expires=60", &read), 30000);
	CHECK_INT(read, 1);
}

void test_ranked_job(void)
{
	test_next_upload();
	test_url_life();
	test_outcome();
	test_url_said();
	test_retry();
	test_pick();
}
