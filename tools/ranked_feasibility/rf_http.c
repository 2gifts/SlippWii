/* tools/ranked_feasibility/rf_http.c
 * FEASIBILITY PROTOTYPE ONLY (docs/RANKED_FEASIBILITY.md, task 04): not built into the kernel, not
 * wired into the online path. Built against the kernel's headers only to measure what it costs.
 *
 * One HTTP/1.1 exchange over the matchmaking worker's single stream (so_tls.h: TLS or a test's
 * plain TCP), after the queue's WebSocket is closed: a POST of a JSON body (GraphQL) or a PUT of a
 * body the caller streams (the gzip replay, from the card). The answer: its status, and a body of
 * at most `size` bytes by Content-Length or chunks. No redirect is followed (3xx is a failure), and
 * every read is bounded by one deadline for the whole exchange.
 */
#include "global.h"
#include "string.h"
#include "so_platform.h"
#include "so_tls.h"
#include "so_util.h"

#define HEAD_MAX 1536	/* the answer's status line and headers */
#define REQ_MAX 1024	/* the request's head (a signed upload URL's path and query fit) */

typedef struct {
	u8 head[HEAD_MAX];
	u32 have, used;	/* bytes in head, and how many of them were the headers */
	u32 deadline_ms, started_ms;
	int status;
	int chunked;
	s32 content_length;
} RfHttp;

typedef int (*RfHttpBody)(void *ctx, u8 *buf, u32 size);	/* > 0 bytes, 0 the end, < 0 failed */

static u32 left_ms(RfHttp *h)
{
	u32 spent = so_time_ms() - h->started_ms;
	return spent >= h->deadline_ms ? 0 : h->deadline_ms - spent;
}

static int send_all(const char *text, int n)
{
	return so_tls_write((const u8 *)text, (u32)n) == n ? 0 : -1;
}

/* the request: its head, then the body (a buffer, or the caller's pieces) */
int rf_http_send(RfHttp *h, const char *method, const char *host, const char *path_query, const char *type,
	const char *extra, const u8 *body, u32 body_len, RfHttpBody more, void *ctx, u32 deadline_ms)
{
	char req[REQ_MAX];
	int n;
	memset(h, 0, sizeof(*h));
	h->started_ms = so_time_ms();
	h->deadline_ms = deadline_ms;
	n = so_snprintf(req, sizeof(req), "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: SlippWii\r\nContent-Type: %s\r\n"
		"Content-Length: %u\r\n%sConnection: close\r\n\r\n", method, path_query, host, type, (unsigned)body_len,
		extra ? extra : "");
	if (n <= 0 || n >= (int)sizeof(req) || send_all(req, n) < 0)
		return -1;
	memset(req, 0, sizeof(req));	/* (a signed URL's query) */
	if (body)
		return so_tls_write(body, body_len) == (int)body_len ? 0 : -1;
	if (more) {
		u32 sent = 0;
		for (;;) {
			int got = more(ctx, h->head, sizeof(h->head));
			if (got < 0 || !left_ms(h))
				return -1;
			if (!got)
				break;
			if (so_tls_write(h->head, (u32)got) != got)
				return -1;
			sent += (u32)got;
		}
		if (sent != body_len)
			return -1;	/* (never a short body) */
	}
	return 0;
}

static int read_some(RfHttp *h, u8 *buf, u32 size)
{
	u32 left = left_ms(h);
	if (!left)
		return -1;
	return so_tls_read(buf, size, left > 250 ? 250 : left);
}

static int header_is(const char *line, const char *name)
{
	while (*name) {
		char a = *line++, b = *name++;
		if (a >= 'A' && a <= 'Z')
			a += 32;
		if (a != b)
			return 0;
	}
	return *line == ':';
}

/* the answer's status and headers; 0 or < 0 */
static int read_head(RfHttp *h)
{
	char *line, *end;
	h->content_length = -1;
	for (;;) {
		u32 i;
		int got;
		for (i = 3; i < h->have; i++)
			if (h->head[i - 3] == '\r' && h->head[i - 2] == '\n' && h->head[i - 1] == '\r' && h->head[i] == '\n')
				break;
		if (i < h->have) {
			h->used = i + 1;
			break;
		}
		if (h->have == sizeof(h->head))
			return -1;	/* (headers too long) */
		got = read_some(h, h->head + h->have, sizeof(h->head) - h->have);
		if (got < 0)
			return -1;
		h->have += (u32)got;
	}
	line = (char *)h->head;
	if (h->used < 12 || memcmp(line, "HTTP/1.", 7) || line[8] != ' ')
		return -1;
	h->status = (int)so_parse_long(line + 9, NULL);
	for (;;) {	/* each line, ended in place; the status line first, a blank line last */
		for (end = line; end < (char *)h->head + h->used && *end != '\n'; end++)
			;
		if (end == (char *)h->head + h->used || (end == line + 1 && *line == '\r'))
			break;
		*end = '\0';
		if (header_is(line, "content-length"))
			h->content_length = (s32)so_parse_long(strchr(line, ':') + 1, NULL);
		else if (header_is(line, "transfer-encoding"))
			h->chunked = strstr(line, "chunked") != NULL;
		line = end + 1;
	}
	return h->status >= 200 && h->status < 300 ? 0 : -1;
}

/* takes n bytes of the answer's body, first from what came with the headers */
static int take(RfHttp *h, u8 *out, u32 n)
{
	while (n) {
		u32 k;
		if (h->used == h->have) {
			int got = read_some(h, h->head, sizeof(h->head));
			if (got <= 0)
				return -1;
			h->used = 0;
			h->have = (u32)got;
		}
		k = h->have - h->used < n ? h->have - h->used : n;
		if (out) {
			memcpy(out, h->head + h->used, k);
			out += k;
		}
		h->used += k;
		n -= k;
	}
	return 0;
}

static int take_line(RfHttp *h, char *out, u32 size)
{
	u32 i = 0;
	for (;;) {
		u8 c;
		if (take(h, &c, 1) < 0 || i + 1 >= size)
			return -1;
		if (c == '\n')
			break;
		if (c != '\r')
			out[i++] = (char)c;
	}
	out[i] = '\0';
	return 0;
}

/* The answer: its body's length (at most size), or < 0 (not 2xx, too long, late, cut). */
int rf_http_answer(RfHttp *h, u8 *body, u32 size)
{
	u32 got = 0;
	if (read_head(h) < 0)
		return -1;
	if (!h->chunked) {
		if (h->content_length < 0 || (u32)h->content_length > size)
			return -1;
		return take(h, body, (u32)h->content_length) < 0 ? -1 : h->content_length;
	}
	for (;;) {
		char line[16];
		const char *p;
		u32 n = 0;
		if (take_line(h, line, sizeof(line)) < 0)
			return -1;
		for (p = line; *p && *p != ';'; p++) {
			int v = *p >= '0' && *p <= '9' ? *p - '0' : (*p | 32) >= 'a' && (*p | 32) <= 'f' ? (*p | 32) - 'a' + 10 : -1;
			if (v < 0 || n > 0x0FFFFFFF)
				return -1;
			n = n * 16 + (u32)v;
		}
		if (!n)
			break;
		if (got + n > size || take(h, body + got, n) < 0 || take_line(h, line, sizeof(line)) < 0)
			return -1;
		got += n;
	}
	return (int)got;
}

u32 rf_http_state_size(void)
{
	return sizeof(RfHttp);
}
