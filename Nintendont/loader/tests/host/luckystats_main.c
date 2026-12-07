/* tools/test_loader_accounts.py: the real loader/source/luckystats.c with the real accounts.c, on a PC,
 * to pin which key sends whose games: the signed-in account's own key, else the card's, and at an
 * account change the old account's key first, then what is left never sent. The stand-ins are
 * loader_stubs.c's (built with SW_NO_MAIN and SW_REAL_LUCKYSTATS). Only the Lucky Stats engine is
 * faked here (ls_core.c: ls_config, ls_run, ls_drop), so nothing connects: test_luckystats.py tests the
 * engine itself against a fake site.
 *
 *   luckystats_host start   SlippWii starting: LuckyStats_Run, then the question at Melee's start
 *   luckystats_host menu    SlippWii starting, then the account screen
 *
 * $SW_LS_SEND=0: LuckyStats_Run keeps the clock only, as a harness boot does. $SW_LS_RUN: what each
 * ls_run answers, in turn, comma separated: "ok2" (2 games sent), "cancel" (Skip), "net", "later".
 * $SW_LS_DROPPED: how many games ls_drop writes down as never to be sent.
 *
 * Printed: "LSRUN key=…TAIL account=FILE devs=D home=H" for each ls_run (the key's last 4 digits only),
 * "LSDROP account=FILE devs=D" for each ls_drop, the screens, and "SIGNED FILE" at the end. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "loader_stubs.h"
#include "network.h"
#include "ogc/lwp_watchdog.h"
#include "accounts.h"
#include "storage.h"
#include "luckystats.h"
#include "../../source/luckystats/ls_core.h"

extern FATFS *devices[2];
static FATFS present;

static const char *signed_in(void)
{
	const char *file = Accounts_SignedInFile();
	return file ? file : "-";
}

/* ---- the engine, faked ---- */

/* As ls_core.c's: a line "key=l7u_" and 64 lower-case hex digits. */
int ls_config(const char *t, uint32_t len, LsConfig *c)
{
	const char *at = t;
	memset(c, 0, sizeof(*c));
	while (at && at < t + len) {
		if (t + len - at >= 4 + LS_KEY_LEN && memcmp(at, "key=l7u_", 8) == 0 &&
		    strspn(at + 8, "0123456789abcdef") >= LS_KEY_LEN - 4)
			memcpy(c->key, at + 4, LS_KEY_LEN);
		at = memchr(at, '\n', t + len - at);
		at = at ? at + 1 : NULL;
	}
	return c->key[0] ? LS_OK : LS_BAD_KEY_FILE;
}

int ls_run(const LsConfig *c, int devs, int state_dev, int *sent, uint32_t *later)
{
	static const char *next;
	char word[16];
	size_t n;
	if (!next)
		next = getenv("SW_LS_RUN") ? getenv("SW_LS_RUN") : "";
	printf("LSRUN key=...%s account=%s devs=%d home=%d\n", c->key + LS_KEY_LEN - 4, signed_in(), devs, state_dev);
	n = strcspn(next, ",");
	snprintf(word, sizeof(word), "%.*s", (int)n, next);
	next += n + (next[n] == ',');
	*sent = 0;
	*later = 0;
	if (!strncmp(word, "ok", 2)) {
		*sent = atoi(word + 2);
		return LS_OK;
	}
	if (!strcmp(word, "cancel"))
		return LS_CANCEL;
	if (!strcmp(word, "net"))
		return LS_NET;
	if (!strcmp(word, "later")) {
		*later = 600;
		return LS_LATER;
	}
	return LS_OK;	/* (none left: nothing was waiting) */
}

int ls_drop(int devs, int *dropped)
{
	printf("LSDROP account=%s devs=%d\n", signed_in(), devs);
	*dropped = getenv("SW_LS_DROPPED") ? atoi(getenv("SW_LS_DROPPED")) : 0;
	return LS_OK;
}

/* ---- the rest luckystats.c names: never used, since the uploads are faked ---- */

void *upd_plat_alloc(uint32_t size) { return malloc(size); }
void upd_plat_free(void *p) { free(p); }
int SlippWii_NetworkStart(int (*cancelled)(void)) { (void)cancelled; return 0; }
int inet_aton(const char *cp, struct in_addr *addr) { (void)cp; (void)addr; return 0; }
s32 net_socket(u32 domain, u32 type, u32 protocol) { (void)domain; (void)type; (void)protocol; return -1; }
s32 net_connect(s32 s, struct sockaddr *name, socklen_t namelen) { (void)s; (void)name; (void)namelen; return -1; }
s32 net_close(s32 s) { (void)s; return 0; }
struct hostent *net_gethostbyname(const char *addrString) { (void)addrString; return NULL; }
s32 net_poll(struct pollsd *sds, s32 nsds, s32 timeout) { (void)sds; (void)nsds; (void)timeout; return -1; }
s32 net_fcntl(s32 s, u32 cmd, u32 flags) { (void)s; (void)cmd; (void)flags; return -1; }
s32 net_setsockopt(s32 s, u32 level, u32 optname, const void *optval, socklen_t optlen) { (void)s; (void)level; (void)optname; (void)optval; (void)optlen; return -1; }
s32 net_send(s32 s, const void *data, s32 size, u32 flags) { (void)s; (void)data; (void)size; (void)flags; return -1; }
s32 net_recv(s32 s, void *mem, s32 len, u32 flags) { (void)s; (void)mem; (void)len; (void)flags; return -1; }
s32 net_get_status(void) { return 0; }
void net_deinit(void) {}
DRESULT disk_flush(int dev) { (void)dev; return RES_OK; }
s64 gettime(void)
{
	static s64 now;
	return now += 2000;
}

int main(int argc, char **argv)
{
	const char *what = argc > 1 ? argv[1] : "start";
	if (getenv("SW_SD"))
		devices[DEV_SD] = &present;
	if (getenv("SW_USB"))
		devices[DEV_USB] = &present;
	Accounts_Load();
	Storage_Update();
	LuckyStats_Run(1796000000u, getenv("SW_LS_SEND") ? atoi(getenv("SW_LS_SEND")) : 1);
	if (!strcmp(what, "menu"))
		Accounts_Menu();
	else if (!strcmp(what, "start"))
		printf("PICKED %d\n", Accounts_PickAtStart());
	printf("SIGNED %s\n", signed_in());
	return 0;
}
