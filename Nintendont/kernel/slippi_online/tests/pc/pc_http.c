/* PC test build of so_http.c on the real so_tls.c (BearSSL) and Winsock, run on the matchmaking
 * worker as the Wii runs it (so_worker_post), for tools/test_ranked_http.py against local fakes
 * only (tools/sweep/ranked_fake.py and its own hostile servers). Nothing is looked up: every host
 * is given its address.
 *
 *   so_pc_http KEY=VALUE...
 *     method=get|post|put  host=NAME  addr=A.B.C.D  port=N  target=/PATH  url=https://...  (url: host,
 *     port and target from it, so_http_split_url)  root=HEX (the test root's 65-byte key)
 *     body=FILE (POST)  put=FILE (PUT, in 1000-byte pieces)  time=MS  room=BYTES  out=FILE (the answer)
 *     field=NAME (so_http_graphql on the answer)  attempts=N (so_http_send)  cancel=MS (so_worker_cancel)
 *     ws=1 (the WebSocket upgrade instead: so_tls_open, so_ws_open)  rng=N (N requests while another
 *     thread draws so_tls_random as so_exi.c does)  repeat=N (N requests in one process: TLS session
 *     resumption, so_tls_resume; prints how many offered a kept session and how many resumed it; and the
 *     last request's cipher suite, as so_http_request gave it: a PUT's ChaCha20-Poly1305 or its fallback)
 *
 * Prints one line: result, status, length, the time taken, the GraphQL result. Never a body, a
 * key, a URL or an account.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>
#include <windows.h>
#include "so_alloc.h"
#include "so_http.h"
#include "so_platform.h"
#include "so_tls.h"
#include "so_util.h"
#include "so_ws.h"

/* Thread stacks come from kernel.ld on the Wii; the PC ignores them. */
char __slippi_online_stack_addr, __slippi_online_stack_size;
char __slippi_online_rx_stack_addr, __slippi_online_rx_stack_size;
char __slippi_online_done_stack_addr, __slippi_online_done_stack_size;
char __slippi_online_test_stack_addr, __slippi_online_test_stack_size;
char __slippi_online_diag_stack_addr, __slippi_online_diag_stack_size;

static const char *arg(int argc, char **argv, const char *key)
{
	size_t n = strlen(key);
	int i;
	for (i = 1; i < argc; i++)
		if (!strncmp(argv[i], key, n) && argv[i][n] == '=')
			return argv[i] + n + 1;
	return NULL;
}

static u8 *slurp(const char *path, u32 *len)
{
	FILE *f = fopen(path, "rb");
	u8 *data;
	long n;
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	data = (u8 *)malloc((size_t)n + 1);
	if (fread(data, 1, (size_t)n, f) != (size_t)n)
		n = 0;
	fclose(f);
	*len = (u32)n;
	return data;
}

typedef struct {
	const u8 *data;
	u32 len, at;
} Put;

static int put_piece(void *ctx, u8 *buf, u32 size)
{
	Put *p = (Put *)ctx;
	u32 n = p->len - p->at;
	if (n > size)
		n = size;
	if (n > 1000)
		n = 1000;
	memcpy(buf, p->data + p->at, n);
	p->at += n;
	return (int)n;
}

static SoHttpRequest req;
static SoHttpAnswer ans;
static Put put;	/* put=FILE: its body, from its start for each request (repeat=N) */
static volatile int result = 1, done, attempts = 1, requests = 1, ws_mode;
static u32 offered, resumed;	/* repeat=N: of the N requests, those that offered a kept session and resumed it */
static u32 suite;	/* the last request's TLS suite (SoHttpAnswer) */
static u8 root[65];
static char host[64], target[2048];
static u16 port;

static void job(void *ctx, volatile int *cancel)
{
	int i;
	(void)ctx;
	for (i = 0; i < requests; i++) {
		if (ws_mode) {
			result = so_tls_open(req.host, req.addr, req.port, 1, req.test_root, req.time_ms, cancel);
			if (!result)
				result = so_ws_open(req.host, req.port, req.port == 443, "/v1/queue", req.time_ms);
			so_ws_close();
			so_tls_close();
		} else {
			SoTlsStats ts;
			put.at = 0;
			result = so_http_send(&req, &ans, cancel, attempts);
			so_tls_stats(&ts);
			offered += ts.offered;
			resumed += ts.resumed;
			suite = ans.suite;
		}
		if (result)
			break;
	}
	done = 1;
}

/* so_exi.c's use of so_tls_random, beside the worker: draws until told to stop. */
static volatile int drawing = 1;
static u32 draws, repeats;
static DWORD WINAPI draw(LPVOID unused)
{
	static u8 seen[4096][8];
	(void)unused;
	while (drawing) {
		u8 bits[8];
		u32 i;
		so_tls_random(bits, sizeof(bits));
		for (i = 0; i < draws && i < 4096; i++)
			if (!memcmp(seen[i], bits, sizeof(bits)))
				repeats++;
		if (draws < 4096)
			memcpy(seen[draws], bits, sizeof(bits));
		draws++;
		Sleep(0);
	}
	return 0;
}

static int hexval(char c)
{
	return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
}

int main(int argc, char **argv)
{
	static u8 arena[512 * 1024];
	const char *method = arg(argc, argv, "method"), *v;
	u32 start, room, body_len = 0, put_len = 0, i, cancel_ms;
	u8 *body = NULL, *answer;
	int graphql = 0;
	HANDLE drawer = NULL;

	WSADATA wsa;
	setvbuf(stdout, NULL, _IONBF, 0);
	WSAStartup(MAKEWORD(2, 2), &wsa);
	so_platform_init();
	so_alloc_init(arena, sizeof(arena));
	memset(&req, 0, sizeof(req));
	if ((v = arg(argc, argv, "url")) != NULL) {
		if (so_http_split_url(v, host, sizeof(host), &port, target, sizeof(target)) < 0) {
			printf("result %d\n", SO_HTTP_INVALID);
			return 0;
		}
	} else {
		strlcpy(host, arg(argc, argv, "host") ? arg(argc, argv, "host") : "", sizeof(host));
		strlcpy(target, arg(argc, argv, "target") ? arg(argc, argv, "target") : "/", sizeof(target));
		port = (u16)atoi(arg(argc, argv, "port") ? arg(argc, argv, "port") : "443");
	}
	req.host = host;
	req.target = target;
	req.port = port;
	so_parse_ipv4(arg(argc, argv, "addr") ? arg(argc, argv, "addr") : "127.0.0.1", &req.addr);
	if ((v = arg(argc, argv, "root")) != NULL && strlen(v) == 130) {
		for (i = 0; i < 65; i++)
			root[i] = (u8)(hexval(v[2 * i]) << 4 | hexval(v[2 * i + 1]));
		req.test_root = root;
	}
	req.method = !method || !strcmp(method, "get") ? SO_HTTP_GET : !strcmp(method, "post") ? SO_HTTP_POST_JSON :
		SO_HTTP_PUT_GZIP;
	if ((v = arg(argc, argv, "body")) != NULL)
		body = slurp(v, &body_len);
	req.body = body;
	req.body_len = body_len;
	if ((v = arg(argc, argv, "put")) != NULL) {
		put.data = slurp(v, &put_len);
		put.len = put_len;
		req.more = put_piece;
		req.ctx = &put;
		req.body_len = put_len;
	}
	req.time_ms = (u32)atoi(arg(argc, argv, "time") ? arg(argc, argv, "time") : "5000");
	room = (u32)atoi(arg(argc, argv, "room") ? arg(argc, argv, "room") : "16384");
	answer = room ? (u8 *)malloc(room) : NULL;
	req.answer = answer;
	req.answer_size = room;
	attempts = atoi(arg(argc, argv, "attempts") ? arg(argc, argv, "attempts") : "1");
	requests = atoi(arg(argc, argv, "rng") ? arg(argc, argv, "rng") : arg(argc, argv, "repeat") ? arg(argc, argv, "repeat") : "1");
	ws_mode = arg(argc, argv, "ws") != NULL;
	cancel_ms = (u32)atoi(arg(argc, argv, "cancel") ? arg(argc, argv, "cancel") : "0");
	if (arg(argc, argv, "rng"))
		drawer = CreateThread(NULL, 0, draw, NULL, 0, NULL);

	start = so_time_ms();
	if (so_worker_post(job, NULL) < 0) {
		printf("no worker\n");
		return 1;
	}
	if (so_worker_post(job, NULL) != -1)
		printf("FAIL a second job was taken while one runs\n");
	while (!done) {
		if (cancel_ms && so_time_ms() - start >= cancel_ms) {
			so_worker_cancel();
			cancel_ms = 0;
		}
		Sleep(5);
	}
	while (so_worker_busy())
		Sleep(1);
	if (drawer) {
		drawing = 0;
		WaitForSingleObject(drawer, INFINITE);
	}
	if ((v = arg(argc, argv, "field")) != NULL && result == 0) {
		SoJson value;
		graphql = so_http_graphql(answer, ans.length, v, &value);
		if (!graphql)
			graphql = so_json_type(&value) == SO_JSON_BOOL ? (*value.start == 't' ? 1 : 2) : 3;
	}
	if ((v = arg(argc, argv, "out")) != NULL && result == 0) {
		FILE *f = fopen(v, "wb");
		if (f) {
			fwrite(answer, 1, ans.length, f);
			fclose(f);
		}
	}
	printf("result %d status %d length %u ms %u graphql %d tls %d redirects %u draws %u repeats %u offered %u resumed %u suite %u\n",
		result, ans.status, (unsigned)ans.length, (unsigned)(so_time_ms() - start), graphql, so_tls_error(),
		(unsigned)so_http_redirects, (unsigned)draws, (unsigned)repeats, (unsigned)offered, (unsigned)resumed, (unsigned)suite);
	return 0;
}
