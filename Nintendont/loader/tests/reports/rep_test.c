/* loader/tests/reports/rep_test.c
 * Problem reports (loader/source/reports/rep_core.c, luckystats/ls_http.c) as a PC program;
 * tools/test_reports.py drives it.
 *
 *	rep_test list FILE AFTER PROBLEMS MAX	rep_list: "NUMBER FILE" a line
 *	rep_test newest FILE			rep_newest
 *	rep_test state FILE			the state read, and written again
 *	rep_test code HEX64			a card's code
 *	rep_test date FILE			rep_http_date
 *	rep_test body OUT CODE VERSION ASKED ROOM NUMBER:PATH...	a report's body into OUT; "added N"
 *	rep_test send FILE NOW			that body to the inbox itself: LS_*, the status
 */
#include "rep_core.h"
#include "../luckystats/ls_core.h"
#include "../update/upd_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define close closesocket
#else
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

static uint32_t now;

int ls_plat_connect(const char *host, uint16_t port)
{
	struct addrinfo hints, *a;
	char p[8];
	int s;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	snprintf(p, sizeof(p), "%u", (unsigned)port);
	fprintf(stderr, "connect %s %s\n", host, p);
	if (getaddrinfo(host, p, &hints, &a) != 0)
		return -1;
	s = (int)socket(AF_INET, SOCK_STREAM, 0);
	if (connect(s, a->ai_addr, (int)a->ai_addrlen) != 0) {
		close(s);
		s = -4;
	}
	freeaddrinfo(a);
	return s;
}
int ls_plat_send(int s, const uint8_t *buf, int len) { return (int)send(s, (const char *)buf, len, 0); }
int ls_plat_recv(int s, uint8_t *buf, int len) { return (int)recv(s, (char *)buf, len, 0); }
void upd_plat_close(int s) { close(s); }
void upd_plat_entropy(uint8_t out[32]) { memset(out, 7, 32); }
void *upd_plat_alloc(uint32_t size) { return malloc(size ? size : 1); }
void upd_plat_free(void *p) { free(p); }
uint32_t ls_plat_time(void) { return now; }
int ls_plat_cancelled(void) { return 0; }
void ls_plat_progress(const char *what, uint32_t done, uint32_t total) { (void)what; (void)done; (void)total; }
int ls_plat_read(void *f, uint8_t *buf, int len) { return (int)fread(buf, 1, (size_t)len, f); }

static char *load(const char *path, uint32_t *len)
{
	FILE *f = fopen(path, "rb");
	char *text;
	long n;
	if (!f)
		exit(2);
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	text = malloc((size_t)n + 1);
	n = (long)fread(text, 1, (size_t)n, f);
	text[n] = 0;
	fclose(f);
	if (len)
		*len = (uint32_t)n;
	return text;
}

static int read_at(void *f, uint32_t at, char *buf, uint32_t n)
{
	return fseek(f, (long)at, SEEK_SET) == 0 && fread(buf, 1, n, f) == n ? 0 : -1;
}

int main(int argc, char **argv)
{
	const char *what = argc > 2 ? argv[1] : "";
	RepEntry list[16];
	int i, n;
#ifdef _WIN32
	WSADATA w;
	WSAStartup(MAKEWORD(2, 2), &w);
#endif
	if (strcmp(what, "list") == 0 && argc == 6) {
		n = rep_list(load(argv[2], NULL), (uint32_t)atoi(argv[3]), atoi(argv[4]), list, atoi(argv[5]));
		for (i = 0; i < n; i++)
			printf("%u %s\n", (unsigned)list[i].number, list[i].file);
	} else if (strcmp(what, "newest") == 0) {
		if (rep_newest(load(argv[2], NULL), list) == 0)
			printf("%u %s\n", (unsigned)list[0].number, list[0].file);
		else
			printf("none\n");
	} else if (strcmp(what, "state") == 0) {
		char text[48];
		RepState s;
		if (rep_state_read(load(argv[2], NULL), &s) != 0) {
			printf("none\n");
			return 0;
		}
		rep_state_write(&s, text, sizeof(text));
		printf("%s", text);
	} else if (strcmp(what, "code") == 0) {
		uint8_t random[32];
		char code[REP_CODE_LEN + 1];
		unsigned v;
		for (i = 0; i < 32; i++) {
			sscanf(argv[2] + 2 * i, "%2x", &v);
			random[i] = (uint8_t)v;
		}
		rep_code_make(random, code);
		printf("%s\n", code);
	} else if (strcmp(what, "date") == 0) {
		printf("%u\n", (unsigned)rep_http_date(load(argv[2], NULL)));
	} else if (strcmp(what, "body") == 0 && argc > 7) {
		RepBody b;
		FILE *f;
		b.buf = malloc(REP_BODY_MAX);	/* (its size, and no more: the sanitizer watches) */
		rep_begin(&b, argv[3], argv[4], atoi(argv[5]));
		for (n = 0, i = 7; i < argc; i++) {
			char *path = strchr(argv[i], ':') + 1, *name = strrchr(path, '/');
			long size;
			list[0].number = (uint32_t)atoi(argv[i]);
			snprintf(list[0].file, sizeof(list[0].file), "%s", name ? name + 1 : path);
			f = fopen(path, "rb");
			fseek(f, 0, SEEK_END);
			size = ftell(f);
			n += rep_add(&b, &list[0], (uint32_t)size, (uint32_t)atoi(argv[6]), read_at, f);
			fclose(f);
		}
		f = fopen(argv[2], "wb");
		fwrite(b.buf, 1, b.len, f);
		fclose(f);
		printf("added %d\n", n);
	} else if (strcmp(what, "send") == 0 && argc == 4) {
		RepBody b;
		int status = 0;
		b.buf = load(argv[2], &b.len);
		now = (uint32_t)strtoul(argv[3], NULL, 10);
		n = rep_send(&b, &status);
		printf("%d %d\n", n, status);
	} else {
		return 2;
	}
	return 0;
}
