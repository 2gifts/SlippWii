/* slippi_online/so_http.c
 * One HTTPS request at a time on so_tls's stream (see so_http.h).
 */
#define SO_FILE_ID "http"
#include "so_http.h"
#include "so_alloc.h"
#include "so_platform.h"
#include "so_ranked_day.h"
#include "so_socket.h"
#include "so_tls.h"
#include "so_util.h"
#include "string.h"
#include "so_config.h"	/* SO_USER_AGENT */

#define ROOM 4096	/* the request's head (a signed URL's ~1 KB query fits), the body's pieces, the answer's bytes */
#define HEAD_MAX 8192	/* the answer's status line and headers together */
#define LINE 64	/* what is kept of a line (the rest of a long one is read past) */

typedef struct {
	u8 buf[ROOM];
	u32 have, at;	/* bytes of the answer in buf, and how many were taken */
	u32 start, time_ms;
} Http;

u32 so_http_redirects;

static u32 left(const Http *h)
{
	u32 spent = so_time_ms() - h->start;
	return spent >= h->time_ms ? 0 : h->time_ms - spent;
}

/* More of the answer when all in buf is taken: 0, or < 0 (closed, failed, late, cancelled). */
static int fill(Http *h)
{
	u32 l;
	int n;
	if (h->at < h->have)
		return 0;
	l = left(h);
	n = l ? so_tls_read(h->buf, ROOM, l) : 0;
	if (n <= 0)
		return -1;
	h->at = 0;
	h->have = (u32)n;
	return 0;
}

static int next(Http *h)
{
	return fill(h) < 0 ? -1 : h->buf[h->at++];
}

static int take(Http *h, u8 *out, u32 n)
{
	while (n) {
		u32 k;
		if (fill(h) < 0)
			return -1;
		k = h->have - h->at < n ? h->have - h->at : n;
		memcpy(out, h->buf + h->at, k);
		h->at += k;
		out += k;
		n -= k;
	}
	return 0;
}

/* One line, its CRLF taken off, kept to LINE - 1 bytes: its whole length, or
 * -1 (a bare CR or LF, a NUL, more than `*budget` bytes, the stream's end). */
static int line(Http *h, char *out, u32 *budget)
{
	u32 n = 0;
	int c;
	for (;;) {
		if (!*budget)
			return -1;
		--*budget;
		c = next(h);
		if (c == '\r') {
			if (!*budget || next(h) != '\n')
				return -1;
			--*budget;
			break;
		}
		if (c <= 0 || c == '\n')
			return -1;
		if (n < LINE - 1)
			out[n] = (char)c;
		n++;
	}
	out[n < LINE - 1 ? n : LINE - 1] = '\0';
	return (int)n;
}

/* The value of header `name` (lower case) in `text`, its spaces taken off; NULL when another. */
static char *header(char *text, const char *name)
{
	char *end;
	while (*name) {
		char c = *text++;
		if (c >= 'A' && c <= 'Z')
			c += 32;
		if (c != *name++)
			return NULL;
	}
	if (*text++ != ':')
		return NULL;
	while (*text == ' ' || *text == '\t')
		text++;
	for (end = text + strlen(text); end > text && (end[-1] == ' ' || end[-1] == '\t'); end--)
		;
	*end = '\0';
	return text;
}

static int lower_is(const char *text, const char *word)
{
	while (*word) {
		char c = *text++;
		if (c >= 'A' && c <= 'Z')
			c += 32;
		if (c != *word++)
			return 0;
	}
	return !*text;
}

/* The status line and headers: 0 with the status in `a` and the body's framing
 * (*length >= 0 by Content-Length, -1 chunked, -2 none given); -1 not an answer
 * this client reads. */
static int read_head(Http *h, SoHttpAnswer *a, s32 *length)
{
	char text[LINE], *v, *colon;
	u32 budget = HEAD_MAX;
	int n = line(h, text, &budget), chunked = 0;
	*length = -2;
	if (n < 12 || n >= LINE || strncmp(text, "HTTP/1.", 7) || (text[7] != '0' && text[7] != '1') || text[8] != ' '
		|| (n > 12 && text[12] != ' '))
		return -1;
	for (n = 9; n < 12; n++) {
		if (text[n] < '0' || text[n] > '9')
			return -1;
		a->status = a->status * 10 + text[n] - '0';
	}
	if (a->status < 200)
		return -1;	/* (1xx: nothing here asks for one) */
	for (;;) {
		n = line(h, text, &budget);
		if (n < 0 || text[0] == ' ' || text[0] == '\t')
			return -1;	/* (a folded line) */
		if (!n)
			break;
		colon = strchr(text, ':');
		if (!colon || colon == text || colon[-1] == ' ' || colon[-1] == '\t')
			return -1;
		if ((v = header(text, "content-length")) != NULL) {
			u32 len = 0;
			if (n >= LINE || *length != -2 || !*v || strlen(v) > 9)
				return -1;
			for (; *v; v++) {
				if (*v < '0' || *v > '9')
					return -1;
				len = len * 10 + (u32)(*v - '0');
			}
			*length = (s32)len;
		} else if ((v = header(text, "transfer-encoding")) != NULL) {
			if (n >= LINE || chunked || !lower_is(v, "chunked"))
				return -1;
			chunked = 1;
		} else if ((v = header(text, "date")) != NULL) {
			so_ranked_day_heard(v, so_time_ms());
		}
	}
	if (chunked) {
		if (*length != -2)
			return -1;	/* (both: which one the server meant is a guess) */
		*length = -1;
	}
	return 0;
}

/* The body of a 2xx answer into r->answer: 0, or -1. */
static int read_body(Http *h, const SoHttpRequest *r, SoHttpAnswer *a, s32 length)
{
	char text[LINE];
	if (a->status == 204)
		return 0;
	if (length >= 0) {
		if ((u32)length > r->answer_size || take(h, r->answer, (u32)length) < 0)
			return -1;
		a->length = (u32)length;
		return 0;
	}
	if (length != -1)
		return -1;	/* (a body to the stream's end: a cut one looks whole) */
	for (;;) {
		u32 budget = LINE, n = 0, digits;
		const char *p;
		if (line(h, text, &budget) < 0)
			return -1;
		for (p = text, digits = 0; *p && *p != ';'; p++, digits++) {
			int d = *p >= '0' && *p <= '9' ? *p - '0' : (*p | 32) >= 'a' && (*p | 32) <= 'f' ? (*p | 32) - 'a' + 10 : -1;
			if (d < 0 || digits >= 7)
				return -1;
			n = n * 16 + (u32)d;
		}
		if (!digits)
			return -1;
		if (!n)
			break;
		if (n > r->answer_size - a->length || take(h, r->answer + a->length, n) < 0 || next(h) != '\r' || next(h) != '\n')
			return -1;
		a->length += n;
	}
	{
		u32 budget = 2;
		return line(h, text, &budget) == 0 ? 0 : -1;	/* (no trailers) */
	}
}

static int host_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
}

/* A target sent as it is: '/', then printable bytes, no space and no fragment. */
static int target_ok(const char *t)
{
	if (*t != '/')
		return 0;
	for (; *t; t++)
		if (*t <= ' ' || *t >= 0x7F || *t == '#')
			return 0;
	return 1;
}

static int host_ok(const char *host)
{
	u32 n = 0;
	for (; host_char(host[n]); n++)
		;
	return n && n < 64 && !host[n];
}

static const char *const methods[] = { "GET", "POST", "PUT" };
static const char *const types[] = {
	"",
	"Content-Type: application/json\r\n",
	"Content-Type: application/octet-stream\r\nContent-Encoding: gzip\r\nX-Goog-Content-Length-Range: 0,10000000\r\n",
};

/* The request's head in buf: its length, or -1. */
static int build_head(Http *h, const SoHttpRequest *r)
{
	char at[8];
	int n, k;
	at[0] = '\0';
	if (r->port != 443)
		so_snprintf(at, sizeof(at), ":%u", (unsigned)r->port);
	n = so_snprintf((char *)h->buf, ROOM, "%s %s HTTP/1.1\r\nHost: %s%s\r\nUser-Agent: " SO_USER_AGENT "\r\n%s",
		methods[r->method], r->target, r->host, at, types[r->method]);
	k = so_snprintf((char *)h->buf + n, ROOM - n, r->method == SO_HTTP_GET ? "Connection: close\r\n\r\n" :
		"Content-Length: %u\r\nConnection: close\r\n\r\n", (unsigned)r->body_len);
	n += k;
	return n >= ROOM - 1 ? -1 : n;
}

/* The body after the head: 0, or -1. (A send that does not block never looks
 * at `cancel`: a piece at a time does, here.) */
static int send_body(Http *h, const SoHttpRequest *r, volatile int *cancel)
{
	u32 sent = 0;
	if (r->method == SO_HTTP_POST_JSON)
		return so_tls_write(r->body, r->body_len) == (int)r->body_len ? 0 : -1;
	if (r->method == SO_HTTP_GET)
		return 0;
	for (;;) {
		int got = r->more(r->ctx, h->buf, ROOM);
		if (got < 0 || (u32)got > ROOM || (u32)got > r->body_len - sent || !left(h) || (cancel && *cancel))
			return -1;
		if (!got)
			return sent == r->body_len ? 0 : -1;	/* (never a short body) */
		if (so_tls_write(h->buf, (u32)got) != got)
			return -1;
		sent += (u32)got;
	}
}

int so_http_request(const SoHttpRequest *r, SoHttpAnswer *a, volatile int *cancel)
{
	Http *h;
	u32 addr = r->addr;
	s32 length;
	int n, n2, res = SO_HTTP_UNSENT;

	memset(a, 0, sizeof(*a));
	if (r->method > SO_HTTP_PUT_GZIP || !r->port || !host_ok(r->host) || !target_ok(r->target)
		|| (r->method == SO_HTTP_POST_JSON && !r->body) || (r->method == SO_HTTP_PUT_GZIP && (!r->more
		|| r->body_len > SO_HTTP_PUT_MAX)) || (r->answer_size && !r->answer))
		return SO_HTTP_INVALID;
	h = (Http *)so_malloc(sizeof(Http));
	if (!h)
		return SO_HTTP_UNSENT;
	h->have = h->at = 0;
	h->start = so_time_ms();
	h->time_ms = r->time_ms;
	n = build_head(h, r);
	if (n < 0) {
		res = SO_HTTP_INVALID;
		goto done;
	}
	/* (IOS's lookup blocks and can't be called off or cut short: its time is
	 * counted, and checked after it) */
	if ((!addr && so_resolve(r->host, &addr) < 0) || !left(h) || (cancel && *cancel))
		goto done;
	so_tls_limit(left(h));
	so_tls_resume();	/* (a session kept from the last request to this origin: no key exchange) */
	if (r->method == SO_HTTP_PUT_GZIP)
		so_tls_chacha();	/* (so_http.h: the replay's PUT, CPU-bound in the cipher) */
	n2 = so_tls_open(r->host, addr, r->port, 1, r->test_root, left(h), cancel);
	if (n2 == SO_TLS_FAILED && r->method == SO_HTTP_PUT_GZIP && (so_tls_error() & ~31) != 32 && left(h) &&
	    !(cancel && *cancel)) {
		so_log("http: ChaCha20 refused (TLS error %d): every suite", so_tls_error());
		so_tls_limit(left(h));	/* (so_tls_close cleared it) */
		so_tls_resume();
		n2 = so_tls_open(r->host, addr, r->port, 1, r->test_root, left(h), cancel);
	}
	if (n2 < 0)
		goto done;
	{
		SoTlsStats t;
		so_tls_stats(&t);
		a->suite = t.suite;
		a->resumed = t.resumed;
	}
	res = SO_HTTP_LOST;	/* (from the first byte on) */
	if (so_tls_write(h->buf, (u32)n) != n || send_body(h, r, cancel) < 0)
		goto done;
	h->have = h->at = 0;
	if (read_head(h, a, &length) < 0) {
		a->status = 0;
		goto done;
	}
	if (a->status < 200 || a->status > 299) {
		if (a->status >= 300 && a->status <= 399) {
			so_http_redirects++;
			so_log("http: HTTP %d, a redirect, not followed (%u so far)", a->status, (unsigned)so_http_redirects);
		}
		res = SO_HTTP_REFUSED;
		goto done;
	}
	if (read_body(h, r, a, length) == 0)
		res = 0;
	else
		a->length = 0;
done:
	so_tls_close();
	memset(h, 0, sizeof(Http));	/* (a signed URL's query, the body's pieces, the answer) */
	so_free(h);
	return res;
}

int so_http_send(const SoHttpRequest *r, SoHttpAnswer *a, volatile int *cancel, int attempts)
{
	int res, i;
	u32 waited;
	for (i = 1;; i++) {
		res = so_http_request(r, a, cancel);
		if (res != SO_HTTP_UNSENT || i >= attempts)
			return res;
		for (waited = 0; waited < 100u * (u32)i; waited += 10) {
			if (cancel && *cancel)
				return res;
			so_sleep_us(10000);
		}
	}
}

int so_http_graphql(const u8 *body, u32 len, const char *field, SoJson *out)
{
	SoJson doc, v;
	if (so_json_parse(&doc, (const char *)body, len) < 0 || so_json_type(&doc) != SO_JSON_OBJECT)
		return SO_HTTP_BAD_ANSWER;
	doc.dolphin = 1;
	if (so_json_get(&doc, "errors", &v) == 0 && so_json_type(&v) == SO_JSON_ARRAY && so_json_count(&v) > 0)
		return SO_HTTP_GRAPHQL_ERRORS;
	if (so_json_get(&doc, "data", &v) < 0 || so_json_get(&v, field, out) < 0)
		return SO_HTTP_BAD_ANSWER;
	return 0;
}

int so_http_split_url(const char *url, char *host, u32 host_size, u16 *port, char *target, u32 target_size)
{
	const char *p, *name;
	u32 n;
	if (strncmp(url, "https://", 8))
		return SO_HTTP_INVALID;
	for (name = p = url + 8; host_char(*p); p++)
		;
	n = (u32)(p - name);
	*port = 443;
	if (*p == ':') {
		long v = 0;
		for (p++; *p >= '0' && *p <= '9' && v < 65536; p++)
			v = v * 10 + (*p - '0');
		if (v < 1 || v > 65535 || p[-1] == ':')
			return SO_HTTP_INVALID;
		*port = (u16)v;
	}
	if (!n || n >= host_size || n >= 64 || !target_ok(p) || strlen(p) >= target_size)
		return SO_HTTP_INVALID;
	memcpy(host, name, n);
	host[n] = '\0';
	strlcpy(target, p, target_size);
	return 0;
}
