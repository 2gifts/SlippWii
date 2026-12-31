/* loader/source/reports/rep_core.c: see rep_core.h. */
#include "rep_core.h"
#include "../luckystats/ls_core.h"
#include "../update/upd_core.h"
#include "bearssl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLOTS 8		/* (so_logfile.c: a kind's files are numbered 1 to 8, round and round) */

static const char alphabet[] = "23456789ABCDEFGHJKMNPQRSTVWXYZ";	/* (none that reads as another) */

/* ---- the state ---- */

int rep_state_read(const char *text, RepState *s)
{
	int i;
	memset(s, 0, sizeof(*s));
	if (strncmp(text, "code=", 5) != 0)
		return -1;
	for (i = 0; i < REP_CODE_LEN; i++) {
		if (!text[5 + i] || !strchr(alphabet, text[5 + i]))
			return -1;
		s->code[i] = text[5 + i];
	}
	text = strstr(text, "\nseen=");
	if (!text)
		return -1;
	s->seen = (uint32_t)strtoul(text + 6, NULL, 10);
	return 0;
}

int rep_state_write(const RepState *s, char *out, uint32_t size)
{
	return snprintf(out, size, "code=%s\nseen=%lu\n", s->code, (unsigned long)s->seen);
}

void rep_code_make(const uint8_t random[32], char code[REP_CODE_LEN + 1])
{
	int i;
	for (i = 0; i < REP_CODE_LEN; i++)
		code[i] = alphabet[(random[2 * i] << 8 | random[2 * i + 1]) % (sizeof(alphabet) - 1)];
	code[i] = 0;
}

/* ---- which files ---- */

static int starts(const char *s, const char *with) { return strncmp(s, with, strlen(with)) == 0; }

/* "KIND-N.txt" at `s`, ended by a space or a line's end: its length, or 0. The kinds the inbox takes. */
static int file_name(const char *s)
{
	static const char *const kinds[] = { "crash", "hang", "freeze", "desync", "lost", "dropped", "never-started", "connect", "disc", "log" };
	unsigned i;
	for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
		size_t n = strlen(kinds[i]);
		if (strncmp(s, kinds[i], n) == 0 && s[n] == '-' && s[n + 1] >= '1' && s[n + 1] < '1' + SLOTS && starts(s + n + 2, ".txt") &&
		    (s[n + 6] == ' ' || s[n + 6] == 0 || s[n + 6] == '\r' || s[n + 6] == '\n'))
			return (int)n + 6;
	}
	return 0;
}

/* What the start asks about: crashes, stops, desyncs and lost connections. Not an opponent who quit, a search
 * that failed or a slow read of the card. */
static int is_problem(const char *verdict)
{
	static const char *const kinds[] = { "crash:", "hang:", "freeze:", "desync:", "lost: the connection ended", "dropped:", "never-started:" };
	unsigned i;
	for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++)
		if (starts(verdict, kinds[i]))
			return 1;
	return 0;
}

int rep_list(const char *text, uint32_t after, int problems, RepEntry *out, int max)
{
	int count = 0, i, n;
	const char *line = text, *next;
	for (; line; line = next) {
		RepEntry e;
		char *end;
		next = strchr(line, '\n');
		if (next)
			next++;
		else
			break;	/* (a line cut short) */
		e.number = (uint32_t)strtoul(line, &end, 10);
		if (end == line || *end != ' ' || e.number <= after || !(n = file_name(end + 1)) || end[1 + n] != ' ')
			continue;
		memcpy(e.file, end + 1, (size_t)n);
		e.file[n] = 0;
		end += n + 2;
		if (problems && !is_problem(end))
			continue;
		/* newest first (the file's order is oldest first); this name's older report is gone */
		for (i = 0; i < count && strcmp(out[i].file, e.file) != 0; i++)
			;
		if (i == count && count < max)
			count++;
		else if (i == count)
			i--;	/* (full: the oldest goes) */
		memmove(out + 1, out, (size_t)i * sizeof(*out));
		out[0] = e;
	}
	return count;
}

int rep_newest(const char *text, RepEntry *out)
{
	const char *at = strstr(text, " is ");
	int n = at ? file_name(at + 4) : 0;
	if (!n)
		return -1;
	memcpy(out->file, at + 4, (size_t)n);
	out->file[n] = 0;
	at = strstr(at, "(number ");
	out->number = at ? (uint32_t)strtoul(at + 8, NULL, 10) : 0;
	return 0;
}

/* ---- the body ---- */

void rep_begin(RepBody *b, const char *code, const char *version, int asked)
{
	b->len = (uint32_t)snprintf(b->buf, REP_BODY_MAX, "SLIPPWII-REPORT 1 %s %s %s\n", code, version, asked ? "asked" : "auto");
}

int rep_add(RepBody *b, const RepEntry *e, uint32_t size, uint32_t room, RepRead read, void *ctx)
{
	const uint32_t start = b->len, head_line = 48, note_most = 64;
	uint32_t left = REP_BODY_MAX - start, head, tail = 0, n, i;
	char *at, *to, note[64];
	int is_index = strcmp(e->file, "reports.txt") == 0;

	if (room > left)
		room = left;
	if (!size || room < head_line + note_most + 1024)
		return 0;
	room -= head_line + note_most;
	note[0] = 0;
	head = size;
	if (size > room) {
		/* what it was and how it began; most of the room is for how it ended */
		head = is_index ? 0 : room / 5;
		tail = room - head;
		snprintf(note, sizeof(note), "\n(... %lu bytes left out ...)\n", (unsigned long)(size - head - tail));
	}
	at = to = b->buf + start + head_line;
	if (head && read(ctx, 0, to, head) != 0)
		return 0;
	to += head;
	n = (uint32_t)strlen(note);
	memcpy(to, note, n);
	to += n;
	if (tail && read(ctx, size - tail, to, tail) != 0)
		return 0;
	to += tail;
	if (!is_index) {
		char number[32];
		if (head < 9 || memcmp(at, "SlippWii ", 9) != 0)
			return 0;
		snprintf(number, sizeof(number), "number %lu on this card", (unsigned long)e->number);
		for (i = 0; i < head && i < 100 && at[i] != '\n'; i++)
			if (e->number && head - i > strlen(number) && memcmp(at + i, number, strlen(number)) == 0)
				break;
		if (e->number && (i == head || i == 100 || at[i] == '\n'))
			return 0;
	}
	n = (uint32_t)(to - at);
	for (i = 0; i < n; i++)
		if ((at[i] < 32 && at[i] != '\n' && at[i] != '\r' && at[i] != '\t') || at[i] > 126)
			at[i] = '?';	/* (a char is unsigned on a Wii, signed on a PC: both end up here) */
	i = (uint32_t)snprintf(b->buf + start, head_line, "=== %s %lu\n", e->file, (unsigned long)n);
	memmove(b->buf + start + i, at, n);
	b->len = start + i + n;
	return 1;
}

/* ---- sending ---- */

uint32_t rep_http_date(const char *head)
{
	static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	char month[4];
	const char *m;
	int day, year, h, min, s, mon, y;
	for (; head; head = strchr(head, '\n')) {
		if (*head == '\n')
			head++;
		if ((head[0] | 32) == 'd' && (head[1] | 32) == 'a' && (head[2] | 32) == 't' && (head[3] | 32) == 'e' && head[4] == ':')
			break;
	}
	if (!head || !(head = strchr(head, ',')) || sscanf(head + 1, "%2d %3s %4d %2d:%2d:%2d", &day, month, &year, &h, &min, &s) != 6 ||
	    strlen(month) != 3 || !(m = strstr(months, month)) || (m - months) % 3 || year < 2026 || year > 2099 || day < 1 || day > 31)
		return 0;
	mon = (int)(m - months) / 3 + 1;
	y = mon <= 2 ? year - 1 : year;		/* (years from March: the leap day is the last) */
	return (uint32_t)(365 * (y - 1970) + (y - 1968) / 4 + (153 * (mon + (mon > 2 ? -3 : 9)) + 2) / 5 + day - 1 + 59) * 86400u +
		(uint32_t)(h * 3600 + min * 60 + s);
}

/* The time by the inbox's server. Many a Wii's clock is years off, and by it a good certificate has
 * run out, or isn't valid yet. Asked for in the open: who answers in its place could at most have an old
 * certificate of the server's taken for a good one, and a report has nothing secret in it. */
static uint32_t network_time(void)
{
	static const char ask[] = "HEAD / HTTP/1.1\r\nHost: " REP_HOST "\r\nUser-Agent: SlippWii\r\nConnection: close\r\n\r\n";
	char head[1024];
	int have = 0, n, s = ls_plat_connect(REP_HOST, 80);
	uint32_t now = 0;
	if (s < 0)
		return 0;
	if (ls_plat_send(s, (const uint8_t *)ask, sizeof(ask) - 1) == (int)sizeof(ask) - 1)
		while (!now && have < (int)sizeof(head) - 1 && (n = ls_plat_recv(s, (uint8_t *)head + have, (int)sizeof(head) - 1 - have)) > 0) {
			have += n;
			head[have] = 0;
			if (strstr(head, "\r\n\r\n"))
				now = rep_http_date(head);
		}
	upd_plat_close(s);
	return now;
}

int rep_send(const RepBody *b, int *status)
{
	uint8_t secret[LS_KEY_LEN];	/* (for the connection's random numbers: who has the reports needs none) */
	char none[4];			/* (LS_TO_REPORTS: the answer is its status, nothing is read into the body) */
	br_sha256_context h;
	LsRequest r;
	LsAnswer a;
	int res;

	memset(secret, 0, sizeof(secret));
	br_sha256_init(&h);
	br_sha256_update(&h, b->buf, b->len);
	br_sha256_out(&h, secret);
	memset(&r, 0, sizeof(r));
	memset(&a, 0, sizeof(a));
	a.body = none;
	r.host = REP_HOST;
	r.port = 443;
	r.storage = LS_TO_REPORTS;
	r.method = "POST";
	r.path = "/api/report";
	r.content_type = "text/plain";
	r.body = (const uint8_t *)b->buf;
	r.body_len = b->len;
	r.secret = secret;
	res = ls_request(&r, &a);
	if (res == LS_CLOCK && (r.now = network_time()) != 0)
		res = ls_request(&r, &a);
	*status = a.status;
	return res;
}
