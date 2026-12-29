/* loader/source/reports/rep_core.h
 * Problem reports (reports.c): the work that is the same on a Wii and on a PC (where its tests run,
 * tools/test_reports.py). What the kernel leaves on the card: slippi_online/so_logfile.c. What the
 * inbox takes: tools/report_inbox/functions/api/report.js, docs/REPORTS.md.
 */
#ifndef REP_CORE_H
#define REP_CORE_H

#include <stdint.h>

#define REP_HOST "slippwii-reports.pages.dev"
#define REP_BODY_MAX (240 * 1024)	/* (the inbox takes 256 KB) */
#define REP_CODE_LEN 5

typedef struct {
	char code[REP_CODE_LEN + 1];	/* this card's, made once: how a player says which reports are theirs */
	uint32_t seen;			/* the newest report sent, or turned down, or older than this feature */
} RepState;

typedef struct {
	uint32_t number;	/* the kernel's count (number.txt); 0: not known */
	char file[24];
} RepEntry;

/* The state's file. 0, or -1: none, or not one of ours. */
int rep_state_read(const char *text, RepState *s);
int rep_state_write(const RepState *s, char *out, uint32_t size);
void rep_code_make(const uint8_t random[32], char code[REP_CODE_LEN + 1]);

/* reports.txt (lines "NUMBER FILE KIND: TEXT"; `text` may start in the middle of one): the reports after
 * number `after`, newest first, each file once. `problems`: only those worth asking about (a crash, a
 * hang, a freeze, a desync). Returns how many. */
int rep_list(const char *text, uint32_t after, int problems, RepEntry *out, int max);
/* newest.txt's file: 0, or -1. */
int rep_newest(const char *text, RepEntry *out);

/* The body. rep_begin, then rep_add for each file: its start and its end when it is over `room`, plain
 * ASCII whatever it holds. `read`: n bytes from `at`, 0 when it did. rep_add returns 1, or 0 when the file
 * is left out (unreadable, not a report, or another report by now: the names go round). */
typedef int (*RepRead)(void *ctx, uint32_t at, char *buf, uint32_t n);
typedef struct {
	char *buf;	/* REP_BODY_MAX bytes */
	uint32_t len;
} RepBody;
void rep_begin(RepBody *b, const char *code, const char *version, int asked);
int rep_add(RepBody *b, const RepEntry *e, uint32_t size, uint32_t room, RepRead read, void *ctx);

/* "Date: Tue, 29 Dec 2026 05:00:00 GMT" in an HTTP answer's head: seconds since 1970, or 0. */
uint32_t rep_http_date(const char *head);

/* To the inbox: LS_* (luckystats/ls_core.h). LS_OK: it answered, with `*status`. */
int rep_send(const RepBody *b, int *status);

#endif
