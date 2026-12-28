/* Host tests for so_http.c and so_ws.c's upgrade (task 10, docs/RANKED_PLAN.md): the stream
 * (so_tls.h) is a script here, on the tests' hand-set clock, so split heads, slow drips, limits,
 * cancellation and lost answers are exact. Real TLS against local fakes: tests/pc/pc_http.c. */
#include <stdio.h>
#include <stdlib.h>
#include "so_alloc.h"
#include "so_http.h"
#include "so_platform.h"
#include "so_config.h"
#include "so_tcp.h"
#include "so_tls.h"
#include "so_util.h"
#include "so_ws.h"
#include "string.h"
#include "host_platform.h"
#include "test.h"
#include "../../../common/include/Metadata.h"	/* SLIPPWII_VERSION */

#define UA "User-Agent: SlippWii/" SLIPPWII_VERSION " (slippi: " SO_APP_VERSION_DEFAULT ") (o: Wii)\r\n"

/* ---- the scripted stream ----------------------------------------------------------- */

typedef struct {
	const char *data;	/* NULL: the stream closes here */
	u32 len;
	u32 delay_ms;	/* before its first byte */
} Piece;

static struct {
	Piece pieces[64];
	int count, at;
	u32 piece_used;
	u32 most;	/* bytes a read gives at most (0: all) */
	int open_res[8], opens, open_fail_left;	/* open_res: each open's result (0 past the 8th) */
	int chacha, chacha_open[8], tls_error;	/* so_tls_chacha asked for the next open; whether each open had it */
	u16 suite;	/* so_tls_stats' */
	u32 open_ms;	/* the connect and handshake's time */
	int closes, limits, resumes;
	u32 last_limit;
	const u8 *last_root;
	char last_host[64];
	volatile int *cancel;
	int cancel_after_reads, reads;
	char sent[1 << 19];	/* (a replay's PUT: test_replay.c's uploads) */
	u32 sent_len;
	int write_fail_after;	/* fail the write that would pass this many bytes (0: never) */
	int resolves, resolve_res;
	u32 resolve_ms;
} st;

static void script_reset(void)
{
	memset(&st, 0, sizeof(st));
}

static void add(const char *data, u32 delay_ms)
{
	Piece *p = &st.pieces[st.count++];
	p->data = data;
	p->len = data ? (u32)strlen(data) : 0;
	p->delay_ms = delay_ms;
}

static void add_n(const char *data, u32 len, u32 delay_ms)
{
	add(data, delay_ms);
	st.pieces[st.count - 1].len = len;
}

int so_tls_open(const char *host, u32 addr, u16 port, int secure, const u8 *test_root, u32 timeout_ms,
	volatile int *cancel)
{
	int res = st.open_fail_left > 0 ? SO_TCP_TIMEOUT : st.opens < 8 ? st.open_res[st.opens] : 0;
	(void)addr; (void)port; (void)secure; (void)timeout_ms;
	if (st.open_fail_left > 0)
		st.open_fail_left--;
	if (st.opens < 8)
		st.chacha_open[st.opens] = st.chacha;
	if (res < 0)
		st.chacha = 0;	/* (a failed open closes the stream: so_tls_close's) */
	st.opens++;
	st.cancel = cancel;
	st.last_root = test_root;
	strlcpy(st.last_host, host, sizeof(st.last_host));
	test_advance_us((u64)st.open_ms * 1000);
	return res;
}

void so_tls_resume(void)
{
	st.resumes++;
}

void so_tls_chacha(void)
{
	st.chacha = 1;
}

int so_tls_error(void)
{
	return st.tls_error;
}

void so_tls_stats(SoTlsStats *out)
{
	memset(out, 0, sizeof(*out));
	out->suite = st.suite;
}

void so_tls_limit(u32 ms)
{
	st.limits++;
	st.last_limit = ms;
}

int so_tls_write(const u8 *data, u32 len)
{
	if (st.write_fail_after && st.sent_len + len > (u32)st.write_fail_after)
		return SO_TCP_CLOSED;
	if (st.sent_len + len <= sizeof(st.sent)) {
		memcpy(st.sent + st.sent_len, data, len);
		st.sent_len += len;
	}
	return (int)len;
}

void (*test_http_on_read)(void);	/* (test_replay.c: what the worker's wait for an answer looks like) */

int so_tls_read(u8 *buf, u32 size, u32 timeout_ms)
{
	Piece *p;
	u32 n;
	st.reads++;
	if (test_http_on_read)
		test_http_on_read();
	if (st.cancel_after_reads && st.reads > st.cancel_after_reads && st.cancel)
		*st.cancel = 1;
	if (st.cancel && *st.cancel)
		return SO_TCP_CANCELLED;
	if (st.at >= st.count)
		return SO_TCP_CLOSED;
	p = &st.pieces[st.at];
	if (p->delay_ms > timeout_ms) {
		p->delay_ms -= timeout_ms;
		test_advance_us((u64)timeout_ms * 1000);
		return 0;
	}
	test_advance_us((u64)p->delay_ms * 1000);
	p->delay_ms = 0;
	if (!p->data)
		return SO_TCP_CLOSED;
	n = p->len - st.piece_used;
	if (n > size)
		n = size;
	if (st.most && n > st.most)
		n = st.most;
	memcpy(buf, p->data + st.piece_used, n);
	st.piece_used += n;
	if (st.piece_used == p->len) {
		st.at++;
		st.piece_used = 0;
	}
	return (int)n;
}

void so_tls_close(void)
{
	st.closes++;
	st.chacha = 0;
}

int so_resolve(const char *host, u32 *addr)
{
	(void)host;
	st.resolves++;
	test_advance_us((u64)st.resolve_ms * 1000);
	*addr = 0x7F000001;
	return st.resolve_res;
}

/* For test_replay.c's uploads (so_ranked_upload.c): the stream scripted to give `answer` (NULL: it
 * closes with nothing), and what was sent on it, its connections and resumption asks. */
void test_http_script(const char *answer)
{
	script_reset();
	add(answer, 0);
}

const char *test_http_sent(u32 *len, int *opens, int *resumes)
{
	*len = st.sent_len;
	*opens = st.opens;
	*resumes = st.resumes;
	return st.sent;
}

/* ---- helpers ------------------------------------------------------------------------ */

static u8 answer[256];

static SoHttpRequest post(const char *body)
{
	SoHttpRequest r;
	memset(&r, 0, sizeof(r));
	r.host = "internal.slippwii.test";
	r.addr = 0x7F000001;
	r.port = 8444;
	r.method = SO_HTTP_POST_JSON;
	r.target = "/graphql";
	r.body = (const u8 *)body;
	r.body_len = (u32)strlen(body);
	r.answer = answer;
	r.answer_size = sizeof(answer);
	r.time_ms = 5000;
	return r;
}

/* One POST against a scripted answer `text` (cut into `most`-byte reads): the result. */
static int exchange(const char *text, u32 most, SoHttpAnswer *a)
{
	SoHttpRequest r = post("{}");
	script_reset();
	st.most = most;
	add(text, 0);
	return so_http_request(&r, a, NULL);
}

static const char ok_head[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 11\r\n\r\n";

/* ---- the request ------------------------------------------------------------------ */

static void test_http_requests(void)
{
	static const char json[] = "{\"query\":\"q\",\"variables\":{}}";
	static const char reply[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	SoHttpRequest r = post(json);
	SoHttpAnswer a;
	char want[512];

	script_reset();
	add(reply, 0);
	CHECK_INT(so_http_request(&r, &a, NULL), 0);
	so_snprintf(want, sizeof(want), "POST /graphql HTTP/1.1\r\nHost: internal.slippwii.test:8444\r\n" UA
		"Content-Type: application/json\r\nContent-Length: %u\r\nConnection: close\r\n\r\n%s", (unsigned)strlen(json), json);
	st.sent[st.sent_len] = '\0';
	CHECK_STR(st.sent, want);
	CHECK_INT(a.status, 200);
	CHECK_INT(a.length, 2);
	CHECK(!memcmp(answer, "ok", 2));
	CHECK_INT(st.opens, 1);
	CHECK_INT(st.limits, 1);
	CHECK_INT(st.last_limit, 5000);
	CHECK_INT(st.closes, 1);
	CHECK(st.last_root == NULL);
	CHECK_STR(st.last_host, "internal.slippwii.test");
	CHECK_INT(st.resolves, 0);

	/* A GET: no body, no length, even with a body pointer by mistake; the scheme's port left out. */
	r = post(json);
	r.method = SO_HTTP_GET;
	r.host = "users.slippwii.test";
	r.port = 443;
	r.addr = 0;
	r.target = "/user/local-test-uid-p1?additionalFields=chatMessages,rank";
	script_reset();
	add(reply, 0);
	CHECK_INT(so_http_request(&r, &a, NULL), 0);
	st.sent[st.sent_len] = '\0';
	CHECK_STR(st.sent, "GET /user/local-test-uid-p1?additionalFields=chatMessages,rank HTTP/1.1\r\n"
		"Host: users.slippwii.test\r\n" UA "Connection: close\r\n\r\n");
	CHECK_INT(st.resolves, 1);	/* (addr 0: looked up) */

	/* A lookup that fails, one that takes all the time, a cancel before it starts: nothing sent,
	 * nothing opened. */
	script_reset();
	st.resolve_res = -1;
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_UNSENT);
	CHECK_INT(st.opens, 0);
	CHECK_INT(st.closes, 1);
	script_reset();
	st.resolve_ms = 6000;
	add(reply, 0);
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_UNSENT);
	CHECK_INT(st.opens, 0);
	script_reset();
	st.resolve_ms = 3000;
	add(reply, 0);
	CHECK_INT(so_http_request(&r, &a, NULL), 0);
	CHECK_INT(st.last_limit, 2000);	/* (what the lookup left) */
	{
		volatile int cancel = 1;
		script_reset();
		CHECK_INT(so_http_request(&r, &a, &cancel), SO_HTTP_UNSENT);
		CHECK_INT(st.opens, 0);
	}

	/* Requests it will not make: nothing opened. */
	{
		static const char *bad_targets[] = { "graphql", "/a b", "/a\r\nCookie: x", "/a#frag", "/\x7f", "" };
		static const char *bad_hosts[] = { "Internal.slippwii.test", "a:1", "", "user@host", "a b",
			"a234567890123456789012345678901234567890123456789012345678901234" };
		u32 i;
		for (i = 0; i < sizeof(bad_targets) / sizeof(bad_targets[0]); i++) {
			r = post(json);
			r.target = bad_targets[i];
			script_reset();
			CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_INVALID);
			CHECK_INT(st.opens, 0);
		}
		for (i = 0; i < sizeof(bad_hosts) / sizeof(bad_hosts[0]); i++) {
			r = post(json);
			r.host = bad_hosts[i];
			script_reset();
			CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_INVALID);
			CHECK_INT(st.opens, 0);
		}
		r = post(json);
		r.port = 0;
		CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_INVALID);
		r = post(json);
		r.body = NULL;
		CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_INVALID);
		r = post(json);
		r.answer = NULL;
		CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_INVALID);
		/* A head longer than the room (a target of 4 KB) */
		{
			static char target[4200];
			memset(target, 'a', sizeof(target) - 1);
			target[0] = '/';
			r = post(json);
			r.target = target;
			script_reset();
			CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_INVALID);
			CHECK_INT(st.opens, 0);
		}
	}

	/* A test root goes to the stream, for this request only. */
	{
		static const u8 root[65] = { 4 };
		r = post(json);
		r.test_root = root;
		script_reset();
		add(reply, 0);
		CHECK_INT(so_http_request(&r, &a, NULL), 0);
		CHECK(st.last_root == root);
		r.test_root = NULL;
		script_reset();
		add(reply, 0);
		CHECK_INT(so_http_request(&r, &a, NULL), 0);
		CHECK(st.last_root == NULL);
	}
}

/* ---- the upload ----------------------------------------------------------------- */

typedef struct {
	u32 total, given, extra;
	int fail_at;	/* a piece that fails (0: none) */
	int pieces;
	volatile int *cancel;	/* set after `cancel_at` pieces */
	int cancel_at;
} Upload;

static int upload_piece(void *ctx, u8 *buf, u32 size)
{
	Upload *u = (Upload *)ctx;
	u32 n = u->total + u->extra - u->given, i;
	++u->pieces;
	if (u->fail_at && u->pieces == u->fail_at)
		return -1;
	if (u->cancel && u->pieces == u->cancel_at)
		*u->cancel = 1;
	if (n > size)
		n = size;
	if (n > 1500)
		n = 1500;
	for (i = 0; i < n; i++)
		buf[i] = (u8)(u->given + i);
	u->given += n;
	return (int)n;
}

static void test_http_upload(void)
{
	SoHttpRequest r;
	SoHttpAnswer a;
	Upload u;
	const char *head;
	u32 i;
	int ok = 1;

	memset(&r, 0, sizeof(r));
	r.host = "storage.slippwii.test";
	r.addr = 0x7F000001;
	r.port = 443;
	r.method = SO_HTTP_PUT_GZIP;
	r.target = "/ranked-replays/x.slp.gz?X-Goog-Algorithm=GOOG4-RSA-SHA256&X-Goog-Signature=abc%2F";
	r.more = upload_piece;
	r.ctx = &u;
	r.time_ms = 45000;
	memset(&u, 0, sizeof(u));
	u.total = 5000;
	r.body_len = u.total;
	script_reset();
	add("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", 0);
	CHECK_INT(so_http_request(&r, &a, NULL), 0);
	head = "PUT /ranked-replays/x.slp.gz?X-Goog-Algorithm=GOOG4-RSA-SHA256&X-Goog-Signature=abc%2F HTTP/1.1\r\n"
		"Host: storage.slippwii.test\r\n" UA "Content-Type: application/octet-stream\r\nContent-Encoding: gzip\r\n"
		"X-Goog-Content-Length-Range: 0,10000000\r\nContent-Length: 5000\r\nConnection: close\r\n\r\n";
	CHECK_INT(st.sent_len, strlen(head) + 5000);
	CHECK(!memcmp(st.sent, head, strlen(head)));
	for (i = 0; i < 5000; i++)
		ok &= (u8)st.sent[strlen(head) + i] == (u8)i;
	CHECK(ok);
	CHECK(!strstr(st.sent, "Authorization") && !strstr(st.sent, "Cookie"));
	CHECK_INT(st.opens, 1);
	CHECK(st.chacha_open[0]);	/* (a PUT offers ChaCha20-Poly1305 only: so_tls_chacha) */

	/* ChaCha refused (a server without it: an alert, 256 + handshake_failure): opened again once, every
	 * suite, the body sent there; the suite agreed in the answer. */
	memset(&u, 0, sizeof(u));
	u.total = 5000;
	script_reset();
	st.open_res[0] = SO_TLS_FAILED;
	st.tls_error = 256 + 40;
	st.suite = 0xC02C;
	add("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", 0);
	CHECK_INT(so_http_request(&r, &a, NULL), 0);
	CHECK_INT(st.opens, 2);
	CHECK(st.chacha_open[0] && !st.chacha_open[1]);
	CHECK_INT(st.limits, 2);	/* (the time left set again: so_tls_close cleared it) */
	CHECK_INT(st.resumes, 2);
	CHECK_INT(st.sent_len, strlen(head) + 5000);
	CHECK_INT(a.suite, 0xC02C);
	/* Once only: refused again, the PUT is unsent (nothing of it left). */
	script_reset();
	st.open_res[0] = st.open_res[1] = SO_TLS_FAILED;
	st.tls_error = 256 + 40;
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_UNSENT);
	CHECK_INT(st.opens, 2);
	CHECK_INT(a.suite, 0);
	/* No fallback for a certificate (an X.509 error: the same under any suite), a timeout or a cancel. */
	script_reset();
	st.open_res[0] = SO_TLS_FAILED;
	st.tls_error = 56;
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_UNSENT);
	CHECK_INT(st.opens, 1);
	script_reset();
	st.open_res[0] = SO_TCP_TIMEOUT;
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_UNSENT);
	CHECK_INT(st.opens, 1);
	{
		volatile int cancel = 1;
		script_reset();
		st.open_res[0] = SO_TLS_FAILED;
		st.tls_error = 256 + 40;
		CHECK_INT(so_http_request(&r, &a, &cancel), SO_HTTP_UNSENT);
		CHECK_INT(st.opens, 0);	/* (called off before the open: none) */
	}
	/* A POST (a report): every suite, no fallback. */
	{
		SoHttpRequest p = post("{}");
		script_reset();
		st.open_res[0] = SO_TLS_FAILED;
		st.tls_error = 256 + 40;
		CHECK_INT(so_http_request(&p, &a, NULL), SO_HTTP_UNSENT);
		CHECK_INT(st.opens, 1);
		CHECK(!st.chacha_open[0]);
	}

	/* A body that ends short, runs long, or fails: never sent as if whole. */
	memset(&u, 0, sizeof(u));
	u.total = 5000;
	r.body_len = 6000;
	script_reset();
	add("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", 0);
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_LOST);
	memset(&u, 0, sizeof(u));
	u.total = 5000;
	u.extra = 1;
	r.body_len = 5000;
	script_reset();
	add("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", 0);
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_LOST);
	CHECK(st.sent_len <= strlen(head) + 5000);
	memset(&u, 0, sizeof(u));
	u.total = 5000;
	u.fail_at = 2;
	script_reset();
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_LOST);
	/* Called off while the body streams (a send that never blocks never looks): the piece taken
	 * then is the last, and lost. */
	{
		volatile int cancel = 0;
		memset(&u, 0, sizeof(u));
		u.total = 5000;
		u.cancel = &cancel;
		u.cancel_at = 2;
		script_reset();
		add("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", 0);
		CHECK_INT(so_http_request(&r, &a, &cancel), SO_HTTP_LOST);
		CHECK_INT(u.pieces, 2);
		CHECK(st.sent_len <= strlen(head) + 1500);
	}
	/* Over the URL's limit: not even opened. */
	r.body_len = SO_HTTP_PUT_MAX + 1;
	script_reset();
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_INVALID);
	CHECK_INT(st.opens, 0);
	r.body_len = 5000;
	r.more = NULL;
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_INVALID);
	/* A body to discard has nowhere to go: a 200 with a body and no room is not taken. */
	r.more = upload_piece;
	memset(&u, 0, sizeof(u));
	u.total = 5000;
	script_reset();
	add("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc", 0);
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_LOST);
}

/* ---- the answer -------------------------------------------------------------------- */

static void test_http_answers(void)
{
	static const char good[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 11\r\n\r\n{\"data\":{}}";
	static const char chunked[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4;ext=1\r\n{\"da\r\n7\r\nta\":{}}\r\n0\r\n\r\n";
	SoHttpAnswer a;
	char text[600];
	u32 split, n = (u32)strlen(good);
	int all = 1;

	/* Whole, then in reads of one byte, then cut at every byte into two reads. */
	CHECK_INT(exchange(good, 0, &a), 0);
	CHECK_INT(a.length, 11);
	CHECK(!memcmp(answer, "{\"data\":{}}", 11));
	CHECK_INT(exchange(good, 1, &a), 0);
	CHECK_INT(a.length, 11);
	for (split = 1; split < n; split++) {
		SoHttpRequest r = post("{}");
		script_reset();
		add_n(good, split, 0);
		add_n(good + split, n - split, 10);
		all &= so_http_request(&r, &a, NULL) == 0 && a.length == 11 && !memcmp(answer, "{\"data\":{}}", 11);
	}
	CHECK(all);
	CHECK_INT(exchange(chunked, 0, &a), 0);
	CHECK_INT(a.length, 11);
	CHECK(!memcmp(answer, "{\"data\":{}}", 11));
	CHECK_INT(exchange(chunked, 1, &a), 0);
	CHECK_INT(a.length, 11);
	CHECK_INT(exchange("HTTP/1.1 200 OK\r\nTransfer-Encoding: Chunked\r\n\r\nA\r\n0123456789\r\n0\r\n\r\n", 3, &a), 0);
	CHECK_INT(a.length, 10);
	CHECK_INT(exchange("HTTP/1.1 204 No Content\r\n\r\n", 0, &a), 0);
	CHECK_INT(a.length, 0);
	CHECK_INT(exchange("HTTP/1.0 200 OK\r\ncontent-length:  2 \r\nX-Long: "
		"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n\r\nok", 0, &a), 0);
	CHECK_INT(a.length, 2);

	/* Not answers this client reads: delivery unknown. */
	{
		static const char *lost[] = {
			"HTTP/1.1 200 OK\r\n\r\n{}",	/* no framing: to the end of the stream */
			"HTTP/1.1 200 OK\r\n\r\n2\r\nok\r\n0\r\n\r\n",	/* none, though the body looks chunked */
			"HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\n{\"data\"",	/* cut */
			"HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\nok",	/* twice */
			"HTTP/1.1 200 OK\r\nContent-Length: 2\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n\r\n",
			"HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n2\r\nok\r\n0\r\n\r\n",
			"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n",
			"HTTP/1.1 200 OK\r\nContent-Length: 1000000000\r\n\r\nok",	/* ten digits */
			"HTTP/1.1 200 OK\r\nContent-Length: 257\r\n\r\nok",	/* more than the room */
			"HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\nok",
			"HTTP/1.1 200 OK\r\nContent-Length: 0x2\r\n\r\nok",
			"HTTP/1.1 200 OK\r\nContent-Length : 2\r\n\r\nok",	/* space before the colon */
			"HTTP/1.1 200 OK\r\nX: 1\r\n folded\r\nContent-Length: 2\r\n\r\nok",
			"HTTP/1.1 200 OK\nContent-Length: 2\n\nok",	/* bare LF */
			"HTTP/1.1 200 OK\r\nContent-Length: 2\r\r\n\r\nok",	/* bare CR */
			"HTTP/1.1 200 OK\r\nNo colon here\r\n\r\n",
			"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok",
			"HTTP/2 200\r\nContent-Length: 2\r\n\r\nok",
			"HTTP/1.1 20 OK\r\nContent-Length: 2\r\n\r\nok",
			"HTTP/1.1 2000 OK\r\nContent-Length: 2\r\n\r\nok",
			"http/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok",
			"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\nX-Trailer: 1\r\n\r\n",	/* trailers */
			"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nokX\r\n0\r\n\r\n",	/* no CRLF after the data */
			"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n10000000\r\nok\r\n0\r\n\r\n",	/* eight digits */
			"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n 2\r\nok\r\n0\r\n\r\n",
			"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n\r\nok\r\n0\r\n\r\n",
			"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n",	/* no last chunk */
			"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n101\r\n",	/* more than the room */
			"",	/* closed with nothing: sent, no answer */
		};
		u32 i;
		for (i = 0; i < sizeof(lost) / sizeof(lost[0]); i++) {
			int res = exchange(lost[i], 0, &a);
			if (res != SO_HTTP_LOST)
				printf("  lost[%u]: %d\n", (unsigned)i, res);
			CHECK_INT(res, SO_HTTP_LOST);
			CHECK_INT(a.length, 0);
		}
	}
	/* Chunks that add up past the room, each under it */
	{
		static char text2[1200];
		u32 k, at = (u32)so_snprintf(text2, sizeof(text2), "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
		for (k = 0; k < 3; k++) {
			at += (u32)so_snprintf(text2 + at, sizeof(text2) - at, "64\r\n");
			memset(text2 + at, 'x', 100);
			at += 100;
			at += (u32)so_snprintf(text2 + at, sizeof(text2) - at, "\r\n");
		}
		so_snprintf(text2 + at, sizeof(text2) - at, "0\r\n\r\n");
		CHECK_INT(exchange(text2, 0, &a), SO_HTTP_LOST);
	}

	/* A head over 8 KB, of lines each within reason */
	{
		static char big[9000];
		u32 at = (u32)so_snprintf(big, sizeof(big), "HTTP/1.1 200 OK\r\n");
		while (at < 8300)
			at += (u32)so_snprintf(big + at, sizeof(big) - at, "X-Filler: 0123456789012345678901234567890123456789\r\n");
		so_snprintf(big + at, sizeof(big) - at, "Content-Length: 2\r\n\r\nok");
		CHECK_INT(exchange(big, 0, &a), SO_HTTP_LOST);
		/* and one line that never ends */
		memset(big, 'a', sizeof(big) - 1);
		big[sizeof(big) - 1] = '\0';
		memcpy(big, "HTTP/1.1 200 OK\r\nX: ", 20);
		CHECK_INT(exchange(big, 0, &a), SO_HTTP_LOST);
	}

	/* Not 2xx: the status, nothing followed, Location never read or logged. */
	{
		u32 before = so_http_redirects;
		CHECK_INT(exchange("HTTP/1.1 307 Temporary Redirect\r\nLocation: https://evil.example/trap?k=1\r\n"
			"Content-Length: 0\r\n\r\n", 0, &a), SO_HTTP_REFUSED);
		CHECK_INT(a.status, 307);
		CHECK_INT(so_http_redirects, before + 1);
		CHECK_INT(st.opens, 1);
		CHECK(!strstr(test_last_log(), "evil") && !strstr(test_last_log(), "trap") && strstr(test_last_log(), "307"));
		CHECK_INT(exchange("HTTP/1.1 301 Moved\r\nLocation: /x\r\n\r\n", 0, &a), SO_HTTP_REFUSED);
		CHECK_INT(so_http_redirects, before + 2);
		CHECK_INT(exchange("HTTP/1.1 500 Internal Server Error\r\nContent-Length: 3\r\n\r\nbad", 0, &a), SO_HTTP_REFUSED);
		CHECK_INT(a.status, 500);
		CHECK_INT(so_http_redirects, before + 2);
		CHECK_INT(exchange("HTTP/1.1 404 Not Found\r\n\r\n", 0, &a), SO_HTTP_REFUSED);
		CHECK_INT(a.status, 404);
	}
	(void)text;
	(void)ok_head;
}

/* ---- time and cancellation -------------------------------------------------------- */

static void test_http_time(void)
{
	SoHttpRequest r = post("{}");
	SoHttpAnswer a;
	u32 start;
	static const char good[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	u32 i;

	/* A slow drip: a byte every 100 ms, the whole within 5 s; then a byte every 300 ms, past 5 s. */
	script_reset();
	for (i = 0; i < sizeof(good) - 1; i++)
		add_n(good + i, 1, 100);
	start = so_time_ms();
	CHECK_INT(so_http_request(&r, &a, NULL), 0);
	CHECK(so_time_ms() - start <= 5000);
	script_reset();
	for (i = 0; i < sizeof(good) - 1; i++)
		add_n(good + i, 1, 300);
	start = so_time_ms();
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_LOST);
	CHECK(so_time_ms() - start <= 5000);
	CHECK(so_time_ms() - start >= 4999);

	/* Nothing ever comes: the time, then lost (it was sent). */
	script_reset();
	add(good, 60000);
	start = so_time_ms();
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_LOST);
	CHECK_INT(so_time_ms() - start, 5000);

	/* The connect and handshake take all the time: unsent if the stream says so... */
	script_reset();
	st.open_fail_left = 1;
	st.open_ms = 5000;
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_UNSENT);
	CHECK_INT(st.closes, 1);
	/* ...and the limit given to the stream is what was left after the lookup. */
	r.addr = 0;
	script_reset();
	add(good, 0);
	CHECK_INT(so_http_request(&r, &a, NULL), 0);
	CHECK_INT(st.last_limit, 5000);
	r.addr = 0x7F000001;

	/* Called off while the answer comes: lost, and the stream closed. */
	{
		volatile int cancel = 0;
		script_reset();
		for (i = 0; i < sizeof(good) - 1; i++)
			add_n(good + i, 1, 10);
		st.cancel_after_reads = 5;
		CHECK_INT(so_http_request(&r, &a, &cancel), SO_HTTP_LOST);
		CHECK_INT(st.closes, 1);
		CHECK(st.reads <= 7);
	}

	/* The write fails part way: lost (some may have left). */
	script_reset();
	st.write_fail_after = 10;
	add(good, 0);
	CHECK_INT(so_http_request(&r, &a, NULL), SO_HTTP_LOST);

	/* Retries: only while nothing left, with the gaps 100, 200, 300 ms. */
	script_reset();
	st.open_fail_left = 3;
	add(good, 0);
	start = so_time_ms();
	CHECK_INT(so_http_send(&r, &a, NULL, 5), 0);
	CHECK_INT(st.opens, 4);
	CHECK_INT(so_time_ms() - start, 600);
	script_reset();
	st.open_fail_left = 9;
	CHECK_INT(so_http_send(&r, &a, NULL, 5), SO_HTTP_UNSENT);
	CHECK_INT(st.opens, 5);
	script_reset();
	add("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\no", 0);	/* lost: never again */
	CHECK_INT(so_http_send(&r, &a, NULL, 5), SO_HTTP_LOST);
	CHECK_INT(st.opens, 1);
	script_reset();
	add("HTTP/1.1 500 Oops\r\n\r\n", 0);
	CHECK_INT(so_http_send(&r, &a, NULL, 5), SO_HTTP_REFUSED);
	CHECK_INT(st.opens, 1);
	{
		volatile int cancel = 1;
		script_reset();
		CHECK_INT(so_http_send(&r, &a, &cancel, 5), SO_HTTP_UNSENT);
		CHECK_INT(st.opens, 0);
	}
}

/* ---- GraphQL and URLs ----------------------------------------------------------- */

static int gql(const char *text, SoJson *out)
{
	return so_http_graphql((const u8 *)text, (u32)strlen(text), "reportOnlineGame", out);
}

static void test_http_graphql(void)
{
	SoJson v;
	int b;
	CHECK_INT(gql("{\"data\":{\"reportOnlineGame\":{\"success\":true,\"uploadUrl\":null}}}", &v), 0);
	CHECK_INT(so_json_type(&v), SO_JSON_OBJECT);
	CHECK_INT(gql("{\"errors\":[{\"message\":\"no\"}],\"data\":{\"reportOnlineGame\":{\"success\":true}}}", &v),
		SO_HTTP_GRAPHQL_ERRORS);
	CHECK_INT(gql("{\"data\":{\"reportOnlineGame\":{}},\"errors\":[1]}", &v), SO_HTTP_GRAPHQL_ERRORS);
	CHECK_INT(gql("{\"errors\":[],\"data\":{\"reportOnlineGame\":true}}", &v), 0);
	CHECK(so_json_bool(&v, &b) == 0 && b);
	CHECK_INT(gql("{\"errors\":null,\"data\":{\"reportOnlineGame\":false}}", &v), 0);
	CHECK_INT(gql("{\"errors\":{\"x\":1},\"data\":{\"reportOnlineGame\":null}}", &v), 0);
	CHECK_INT(so_json_type(&v), SO_JSON_NULL);
	CHECK_INT(gql("{\"errors\":[{\"message\":\"x\"}]}", &v), SO_HTTP_GRAPHQL_ERRORS);
	CHECK_INT(gql("{\"data\":{}}", &v), SO_HTTP_BAD_ANSWER);
	CHECK_INT(gql("{\"data\":null}", &v), SO_HTTP_BAD_ANSWER);
	CHECK_INT(gql("{}", &v), SO_HTTP_BAD_ANSWER);
	CHECK_INT(gql("[]", &v), SO_HTTP_BAD_ANSWER);
	CHECK_INT(gql("{\"data\":{\"reportOnlineGame\":true}", &v), SO_HTTP_BAD_ANSWER);
	CHECK_INT(gql("", &v), SO_HTTP_BAD_ANSWER);
	/* read with SoJson's dolphin rules: a key written twice counts at its last, a \u0000 is refused */
	CHECK_INT(gql("{\"data\":{\"reportOnlineGame\":false,\"reportOnlineGame\":true}}", &v), 0);
	CHECK(so_json_bool(&v, &b) == 0 && b);
	CHECK_INT(gql("{\"errors\":[1],\"errors\":[],\"data\":{\"reportOnlineGame\":true}}", &v), 0);
	CHECK_INT(gql("{\"errors\":[],\"errors\":[1],\"data\":{\"reportOnlineGame\":true}}", &v), SO_HTTP_GRAPHQL_ERRORS);
	CHECK_INT(gql("{\"data\":{\"reportOnlineGame\":true},\"data\":{}}", &v), SO_HTTP_BAD_ANSWER);
	CHECK_INT(gql("{\"data\":{\"reportOnlineGame\":{\"uploadUrl\":\"https://a.test/x\\u0000y\"}}}", &v), 0);
	{
		char url[32];
		so_json_get_string(&v, "uploadUrl", url, sizeof(url), "refused");
		CHECK_STR(url, "refused");
	}
}

static void test_http_urls(void)
{
	char host[64], target[1200];
	u16 port;
	static const char *bad[] = {
		"http://storage.slippwii.test/x", "https://", "https:///x", "https://Storage.slippwii.test/x",
		"https://user@storage.slippwii.test/x", "https://storage.slippwii.test", "https://storage.slippwii.test?x",
		"https://storage.slippwii.test:/x", "https://storage.slippwii.test:0/x", "https://storage.slippwii.test:65536/x",
		"https://storage.slippwii.test:99999999999/x", "https://storage.slippwii.test/a b", "https://storage.slippwii.test/a#b",
		"https://storage.slippwii.test/a\r\nX: y", "https://storage.slippwii.test:443x/x", "ftp://a/b", "",
	};
	u32 i;
	CHECK_INT(so_http_split_url("https://storage.slippwii.test:8444/ranked-replays/a.gz?X-Goog-Signature=0a%2Fb&x=1",
		host, sizeof(host), &port, target, sizeof(target)), 0);
	CHECK_STR(host, "storage.slippwii.test");
	CHECK_INT(port, 8444);
	CHECK_STR(target, "/ranked-replays/a.gz?X-Goog-Signature=0a%2Fb&x=1");
	CHECK_INT(so_http_split_url("https://storage.googleapis.com/b/o?a=1", host, sizeof(host), &port, target, sizeof(target)), 0);
	CHECK_INT(port, 443);
	CHECK_STR(target, "/b/o?a=1");
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		int res = so_http_split_url(bad[i], host, sizeof(host), &port, target, sizeof(target));
		if (res != SO_HTTP_INVALID)
			printf("  bad url %u taken\n", (unsigned)i);
		CHECK_INT(res, SO_HTTP_INVALID);
	}
	CHECK_INT(so_http_split_url("https://a.test/0123456789", host, sizeof(host), &port, target, 11), SO_HTTP_INVALID);
	CHECK_INT(so_http_split_url("https://a.test/0123456789", host, sizeof(host), &port, target, 12), 0);
	CHECK_INT(so_http_split_url("https://abcdef.test/x", host, 11, &port, target, sizeof(target)), SO_HTTP_INVALID);
}

/* ---- the WebSocket upgrade names itself too -------------------------------------- */

static void test_ws_user_agent(void)
{
	char *key, *end;
	script_reset();
	add("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n\r\n", 0);
	CHECK_INT(so_ws_open("matchmaking.slippwii.test", 8443, 0, "/v1/queue", 1000), 0);
	st.sent[st.sent_len] = '\0';
	key = strstr(st.sent, "Sec-WebSocket-Key: ");
	CHECK(key != NULL);
	if (key) {
		*key = '\0';
		end = strstr(key + 1, "\r\n\r\n");
		CHECK(end != NULL && end - (key + 19) == 24 && end[4] == '\0');
	}
	/* The request as before, with one header more after Host. */
	CHECK_STR(st.sent, "GET /v1/queue HTTP/1.1\r\nHost: matchmaking.slippwii.test:8443\r\n" UA
		"Connection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n");
	so_ws_close();
	script_reset();
	add("HTTP/1.1 101 Switching Protocols\r\n\r\n", 0);
	CHECK_INT(so_ws_open("matchmaking.slippi.gg", 443, 1, "/v1/queue", 1000), 0);
	st.sent[st.sent_len] = '\0';
	CHECK(!strncmp(st.sent, "GET /v1/queue HTTP/1.1\r\nHost: matchmaking.slippi.gg\r\n" UA "Connection: Upgrade\r\n",
		strlen("GET /v1/queue HTTP/1.1\r\nHost: matchmaking.slippi.gg\r\n" UA "Connection: Upgrade\r\n")));
	so_ws_close();
}

void test_http(void)
{
	static u8 arena[96 * 1024];
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	RUN(test_http_requests);
	RUN(test_http_upload);
	RUN(test_http_answers);
	RUN(test_http_time);
	RUN(test_http_graphql);
	RUN(test_http_urls);
	RUN(test_ws_user_agent);
}
