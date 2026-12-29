/* SlippWii: finished games to the player's Lucky Stats account (luckystats.h).
 *
 * The work is in luckystats/ls_core.c and ls_http.c (which tools/test_luckystats.py tests on a PC); this
 * file is the Wii's part: the drives (FatFs), the clock and the screen. The sockets are the updater's
 * (update.c). It runs in the loader, before the game list, never with a game: the network and the
 * drives are the loader's own then, and the kernel closed every file it wrote when the last game ended.
 *
 *	/slippwii/luckystats.txt	the player's key ("key=l7u_..."), on the card SlippWii is on
 *	/slippwii/accounts/NAME.luckystats.txt	the key of the account NAME.json (accounts.c), used instead
 *					of luckystats.txt while that account is signed in
 *	/slippwii/luckystats_sent.txt	what was sent, on each drive (ls_core.c)
 */
#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "global.h"
#include "font.h"
#include "FPad.h"
#include "menu.h"
#include "ff_utf8.h"
#include "diskio.h"
#include "update.h"
#include "accounts.h"
#include "luckystats.h"
#include "luckystats/ls_core.h"
#include "update/upd_core.h"

#define KEY_FILE "luckystats.txt"
#define SENT_FILE "luckystats_sent.txt"

extern FATFS *devices[2];
extern u32 Shutdown;	/* menu.c */

static const char *const dev_name[2] = { "sd", "usb" };

/* The connection's bytes (ls_core.h): wait for IOS to say the socket is ready, then a blocking send or
 * receive, which says how much went. Not upd_plat_send's non-blocking send, sent again after -EAGAIN: a
 * Wii can answer that to a big send it took part of, and the bytes sent twice broke the uploads at 0%.
 *
 * All the waiting is in the poll: in slices, so Skip works, and given up after LINK_WAIT_MS with nothing
 * (as upd_plat_send did). A blocking send waits for room for all of its bytes, with no limit: one that
 * outgrew the room the poll found could hang on a dropped connection until TCP gave up, minutes later.
 * So a send is capped at the socket's send low-water mark (LINK_SEND by default, raised to LINK_SEND_MAX
 * only when IOS accepts SO_SNDBUF=32768 before connect()).
 *
 * IOS refuses SO_SNDBUF after connect() (-22), which previously starved SO_SNDLOWAT=8192 down to 56 kB/s.
 * Setting SO_SNDBUF (32768), IOS TCP_NODELAY (0x2001), and SO_SNDLOWAT (8192) before net_connect() is
 * accepted by IOS58 (0) and measured ~206 kB/s to AWS S3 over WAN on a real Wii (2026-12-09). */
#define LINK_SEND 2048
#define LINK_SEND_MAX 8192
#define LINK_SNDBUF 32768
#define LINK_CONNECT_MS 10000
#define LINK_WAIT_MS 20000
#define LINK_SLICE_MS 100
#define PAD_POLL_MS 50
#define IOS_TCP_NODELAY 0x2001	/* IOS /dev/net/ip/top TCP_NODELAY (kernel/net.h; libogc's 0x01 differs) */

static int link_send = LINK_SEND;

int ls_plat_connect(const char *host, uint16_t port)
{
	struct sockaddr_in sa;
	struct in_addr address;
	s64 t = gettime();
	s32 s, res, flags;
	int buf = LINK_SNDBUF, lowat = LINK_SEND_MAX, one = 1, sb;

	if (!inet_aton(host, &address)) {
		struct hostent *hp = net_gethostbyname(host);
		if (!hp || hp->h_addrtype != PF_INET || !hp->h_addr_list || !hp->h_addr_list[0])
			return -1;
		memcpy(&address, hp->h_addr_list[0], sizeof(address));
	}
	s = net_socket(PF_INET, SOCK_STREAM, 0);
	if (s < 0)
		return -2;
	/* Tune send buffer and disable Nagle before connect() (IOS rejects SO_SNDBUF after connect()).
	 * Only raise SO_SNDLOWAT when SO_SNDBUF succeeded so we never starve a small default buffer. */
	link_send = LINK_SEND;
	sb = net_setsockopt(s, SOL_SOCKET, SO_SNDBUF, &buf, sizeof(buf));
	net_setsockopt(s, IPPROTO_TCP, IOS_TCP_NODELAY, &one, sizeof(one));
	if (sb == 0 && net_setsockopt(s, SOL_SOCKET, SO_SNDLOWAT, &lowat, sizeof(lowat)) == 0)
		link_send = LINK_SEND_MAX;

	flags = net_fcntl(s, F_GETFL, 0);
	if (flags < 0 || net_fcntl(s, F_SETFL, flags | 4) < 0) {	/* (4: non-blocking for connect) */
		net_close(s);
		return -3;
	}
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = PF_INET;
	sa.sin_len = sizeof(sa);
	sa.sin_port = htons(port);
	sa.sin_addr = address;
	for (;;) {
		if (ls_plat_cancelled()) {
			net_close(s);
			return -ECANCELED;
		}
		res = net_connect(s, (struct sockaddr *)&sa, sizeof(sa));
		if (res >= 0 || res == -EISCONN)
			break;
		if ((res != -EINPROGRESS && res != -EALREADY) ||
		    ticks_to_millisecs(diff_ticks(t, gettime())) > LINK_CONNECT_MS) {
			net_close(s);
			return -4;
		}
		usleep(20 * 1000);
	}
	/* Clear O_NONBLOCK once after connect() instead of calling net_fcntl on every send/recv chunk. */
	net_fcntl(s, F_SETFL, flags & ~4);
	return s;
}

static int link_ready(s32 s, u32 events)
{
	struct pollsd p;
	s32 n;
	u32 waited;
	for (waited = 0;; waited += LINK_SLICE_MS) {
		if (ls_plat_cancelled())
			return -ECANCELED;
		if (waited >= LINK_WAIT_MS)
			return -ETIMEDOUT;
		p.socket = s;
		p.events = events;
		p.revents = 0;
		n = net_poll(&p, 1, LINK_SLICE_MS);
		if (n < 0)
			return n;
		if (n > 0) {
			if (!(p.revents & events))
				return -ECONNRESET;	/* (an error or hang-up only) */
			break;
		}
	}
	return 0;
}

int ls_plat_send(int sock, const uint8_t *buf, int len)
{
	int res = link_ready(sock, POLLOUT);
	if (res != 0)
		return res;
	return net_send(sock, buf, len > link_send ? link_send : len, 0);
}

int ls_plat_recv(int sock, uint8_t *buf, int len)
{
	int res = link_ready(sock, POLLIN);
	if (res != 0)
		return res;
	return net_recv(sock, buf, len, 0);
}
static u32 start_time;
static s64 start_ticks;

/* ---- the screen ---- */

static char line1[64];
static int cancelled;
/* (whose screen it is, and when the wait for the network ends: LuckyStats_Lend) */
#define TITLE "Lucky Stats"
#define SKIP_NOTE "Skip: they are sent the next time SlippWii starts."
static const char *title = TITLE, *skip_note = SKIP_NOTE;
static s64 lent;
static u32 lent_ms;
static s64 pad_polled;

static void draw(const char *text, u32 color, const char *text2, const char *btn_a, const char *btn_b)
{
	PrintBuildInfo();
	PrintButtonActions(NULL, btn_a, btn_b, NULL);
	PrintFormat(DEFAULT_SIZE, DARK_BLUE, MENU_POS_X, MENU_POS_Y + 20 * 3 + 10, "%s", title);
	PrintFormat(DEFAULT_SIZE, color, MENU_POS_X, MENU_POS_Y + 20 * 5, "%s", text);
	if (text2)
		PrintFormat(DEFAULT_SIZE, BLACK, MENU_POS_X, MENU_POS_Y + 20 * 6, "%s", text2);
	GRRLIB_Render();
	ClearScreen();
}

int ls_plat_cancelled(void)
{
	s64 now;
	if (Shutdown)
		LoaderShutdown();
	if (cancelled)
		return 1;
	now = gettime();
	if (lent_ms && ticks_to_millisecs(diff_ticks(lent, now)) >= lent_ms)
		return 1;	/* (time is up: not a Skip) */
	if (!pad_polled || ticks_to_millisecs(diff_ticks(pad_polled, now)) >= PAD_POLL_MS) {
		pad_polled = now;
		FPAD_Update();
		if (FPAD_Cancel(0))
			cancelled = 1;
	}
	return cancelled;
}

int ls_plat_wait(uint32_t ms)
{
	s64 t = gettime();
	while (ticks_to_millisecs(diff_ticks(t, gettime())) < ms) {
		if (ls_plat_cancelled())
			return LS_CANCEL;
		usleep(20 * 1000);
	}
	return LS_OK;
}

void ls_plat_progress(const char *what, uint32_t done, uint32_t total)
{
	static s64 drawn;
	char text[80];
	if (what)
		snprintf(line1, sizeof(line1), "%s", what);
	else if (done != total && ticks_to_millisecs(diff_ticks(drawn, gettime())) < 200)
		return;
	drawn = gettime();
	if (total && done)
		snprintf(text, sizeof(text), "%s  %u%%", line1, (unsigned)(done * 100ull / total));
	else
		snprintf(text, sizeof(text), "%s", line1);
	draw(text, BLACK, skip_note, NULL, "Skip");
}

/* Said for a few seconds, or until a button. */
static void tell(u32 color, const char *text, const char *text2)
{
	s64 t = gettime();
	draw(text, color, text2, "OK", NULL);
	while (ticks_to_millisecs(diff_ticks(t, gettime())) < 6000) {
		VIDEO_WaitVSync();
		FPAD_Update();
		if (Shutdown)
			LoaderShutdown();
		if (FPAD_OK(0) || FPAD_Cancel(0))
			break;
	}
}

/* ---- the clock and the network ---- */

uint32_t ls_plat_time(void)
{
	return start_time + (u32)ticks_to_secs(diff_ticks(start_ticks, gettime()));
}

int ls_plat_network(void)
{
	ls_plat_progress("Connecting to the network", 0, 0);
	if (SlippWii_NetworkStart(ls_plat_cancelled) >= 0)
		return LS_OK;
	return cancelled ? LS_CANCEL : LS_NET;
}

/* ---- the drives ---- */

static void path_of(char *out, size_t size, int dev, const char *rel)
{
	snprintf(out, size, "%s:/slippwii/%s", dev_name[dev], rel);
}

static FIL game;

void *ls_plat_open(int dev, const char *name, uint32_t *size)
{
	char path[96];
	snprintf(path, sizeof(path), "%s:/Slippi/%s", dev_name[dev], name);
	if (f_open_char(&game, path, FA_READ | FA_OPEN_EXISTING) != FR_OK)
		return NULL;
	*size = f_size(&game) > 0xFFFFFFFFu ? 0xFFFFFFFFu : (u32)f_size(&game);
	return &game;
}

int ls_plat_read(void *f, uint8_t *buf, int len)
{
	UINT got = 0;
	return f_read(f, buf, (UINT)len, &got) == FR_OK ? (int)got : -1;
}

void ls_plat_close(void *f)
{
	f_close(f);
}

int ls_plat_list(int dev, LsFound found, void *arg)
{
	static FILINFO info;
	char path[16], name[LS_NAME_MAX];
	FRESULT res;
	DIR dir;
	int i;

	snprintf(path, sizeof(path), "%s:/Slippi", dev_name[dev]);
	res = f_opendir_char(&dir, path);
	if (res == FR_NO_PATH || res == FR_NO_FILE)
		return 0;
	if (res != FR_OK)
		return -1;
	while ((res = f_readdir(&dir, &info)) == FR_OK && info.fname[0]) {
		if ((info.fattrib & AM_DIR) || info.fsize > LS_FILE_MAX)
			continue;
		for (i = 0; i < LS_NAME_MAX - 1 && info.fname[i]; i++)
			name[i] = info.fname[i] < 0x80 ? (char)info.fname[i] : '?';
		name[i] = 0;
		if (!info.fname[i])
			found(arg, name, (u32)info.fsize);
	}
	f_closedir(&dir);
	return res == FR_OK ? 0 : -1;
}

static int load(int dev, const char *rel, char **text, uint32_t *len)
{
	char path[96];
	UINT got = 0;
	FRESULT res;
	FIL f;

	path_of(path, sizeof(path), dev, rel);
	res = f_open_char(&f, path, FA_READ | FA_OPEN_EXISTING);
	if (res == FR_NO_FILE || res == FR_NO_PATH)
		return 1;
	if (res != FR_OK)
		return -1;
	*len = (u32)f_size(&f);
	*text = upd_plat_alloc(*len + 1);
	if (*text)
		res = f_read(&f, *text, *len, &got);
	f_close(&f);
	if (!*text || res != FR_OK || got != *len) {
		upd_plat_free(*text);
		return -1;
	}
	(*text)[*len] = 0;
	return 0;
}

int ls_plat_state_load(int dev, char **text, uint32_t *len)
{
	return load(dev, SENT_FILE, text, len);
}

static int write_text(const char *path, const char *text, uint32_t len, BYTE mode)
{
	UINT wrote = 0;
	FRESULT res;
	FIL f;
	if (f_open_char(&f, path, mode) != FR_OK)
		return -1;
	res = mode & FA_CREATE_ALWAYS ? FR_OK : f_lseek(&f, f_size(&f));
	if (res == FR_OK)
		res = f_write(&f, text, len, &wrote);
	/* (f_close writes the file's entry, and the disk cache out to the drive: diskio.c, CTRL_SYNC) */
	if (f_close(&f) != FR_OK || res != FR_OK || wrote != len)
		return -1;
	return 0;
}

int ls_plat_state_append(int dev, const char *text, uint32_t len)
{
	char path[96];
	path_of(path, sizeof(path), dev, SENT_FILE);
	return write_text(path, text, len, FA_WRITE | FA_OPEN_EXISTING);
}

int ls_plat_state_create(int dev, const char *text, uint32_t len)
{
	char path[96], name[96];
	WCHAR from[96], to[96];
	unsigned i;
	snprintf(path, sizeof(path), "%s:/slippwii", dev_name[dev]);
	f_mkdir_char(path);	/* (there already, most times) */
	path_of(name, sizeof(name), dev, SENT_FILE);
	path_of(path, sizeof(path), dev, SENT_FILE ".new");
	if (write_text(path, text, len, FA_WRITE | FA_CREATE_ALWAYS) < 0)
		return -1;
	for (i = 0; i < 96; i++) {
		from[i] = (unsigned char)path[i];
		to[i] = (unsigned char)name[i];
	}
	if (f_rename(from, to) != FR_OK)
		return -1;
	return disk_flush(dev == 0 ? DEV_SD : DEV_USB) == RES_OK ? 0 : -1;
}

/* ---- the entry ---- */

void LuckyStats_Lend(const char *to, const char *note, u32 most_ms)
{
	title = to;
	skip_note = note;
	lent = gettime();
	lent_ms = most_ms;
	cancelled = 0;
	pad_polled = 0;
}

int LuckyStats_Return(void)
{
	int skipped = cancelled;
	title = TITLE;
	skip_note = SKIP_NOTE;
	lent_ms = 0;
	cancelled = 0;
	return skipped;
}

/* The key's file of whoever is signed in: theirs beside their account, or else the card's. 0, 1: none.
 * `key_file`: which one it was, under slippwii/ (said when it has no key). */
static char key_file[96];
static int load_key(int home, char **text, uint32_t *len)
{
	const char *file = Accounts_SignedInFile();
	size_t n;
	if (file && (n = strlen(file)) > 5) {
		snprintf(key_file, sizeof(key_file), "accounts/%.*s.luckystats.txt", (int)(n - 5), file);	/* (less ".json") */
		int res = load(home, key_file, text, len);
		if (res != 1)
			return res;
	}
	snprintf(key_file, sizeof(key_file), "%s", KEY_FILE);
	return load(home, KEY_FILE, text, len);
}

/* Sends what is waiting with the key of whoever is signed in. 1 when there is a key. */
static int run(int changing)
{
	int home = devices[DEV_SD] ? 0 : 1, res, sent = 0;
	uint32_t later = 0, n;
	LsConfig config;
	uint32_t len = 0;
	char *text = NULL, said[64], date[64], file_said[128];
	time_t t = (time_t)ls_plat_time();
	struct tm tm;

	if (!start_time || load_key(home, &text, &len) != 0)
		return 0;	/* no key: off (and no clock: LuckyStats_Run has not been) */
	cancelled = 0;
	pad_polled = 0;
	res = ls_config(text, len, &config);
	memset(text, 0, len);
	upd_plat_free(text);
	if (res == LS_OK)
		res = ls_run(&config, (devices[DEV_SD] ? 1 : 0) | (devices[DEV_USB] ? 2 : 0), home, &sent, &later);
	memset(&config, 0, sizeof(config));
	if (!cancelled && net_get_status() == -EBUSY)
		net_deinit();	/* (timed out while it connected: not left running. Skipped: on in the background, update.h) */

	snprintf(said, sizeof(said), "%d new game%s sent to Lucky Stats.", sent, sent == 1 ? "" : "s");
	switch (res) {
	case LS_OK:
		if (sent)
			tell(BLACK, said, NULL);
		break;
	case LS_BAD_KEY_FILE:
		snprintf(file_said, sizeof(file_said), "slippwii/%s has no upload key.", key_file);
		tell(MAROON, file_said, "It needs a line: key=l7u_... (from luckystats.gg/account)");
		break;
	case LS_CARD:
		tell(MAROON, "A drive could not be read or written. Nothing was lost.", NULL);
		break;
	case LS_NET:
		tell(MAROON, "No connection to Lucky Stats.", "Your games are kept and sent another time.");
		break;
	case LS_CLOCK:
		localtime_r(&t, &tm);
		snprintf(date, sizeof(date), "This Wii's date is %04d-%02d-%02d (Wii Settings > Calendar).", tm.tm_year + 1900,
			tm.tm_mon + 1, tm.tm_mday);
		tell(MAROON, "The connection was not trusted: is the date right?", date);
		break;
	case LS_CERT:
		tell(MAROON, "The connection was not trusted. Nothing was sent.", "If it stays like this, SlippWii needs an update.");
		break;
	case LS_KEY:
		tell(MAROON, "Lucky Stats did not accept the upload key.", "Make a new one at luckystats.gg/account.");
		break;
	case LS_PREMIUM:
		tell(MAROON, "This Lucky Stats account cannot upload games.", "Uploads need Premium.");
		break;
	case LS_QUOTA:
		tell(MAROON, "Your Lucky Stats storage is full.", NULL);
		break;
	case LS_BUSY:
	case LS_SERVER:
		tell(MAROON, "Lucky Stats could not take the games now.", "They are kept and sent another time.");
		break;
	case LS_LATER:
		if (changing)
			break;	/* (what is waiting is left out: said by LuckyStats_AccountChange) */
		/* (said each start until then: a start that says nothing looks like a try that failed again) */
		n = later < 2 * 3600 ? (later + 59) / 60 : (later + 1799) / 3600;
		snprintf(said, sizeof(said), "The last try failed. Trying again in %lu %s%s.", (unsigned long)n,
			later < 2 * 3600 ? "minute" : "hour", n == 1 ? "" : "s");
		tell(BLACK, said, "Your games are kept until then.");
		break;
	default:
		break;		/* (skipped) */
	}
	ClearScreen();
	return 1;
}

int LuckyStats_Run(u32 now, int send)
{
	start_time = now;
	start_ticks = gettime();
	cancelled = 0;
	if (send)
		run(0);
	return cancelled;
}

void LuckyStats_AccountChange(void)
{
	int keyed = run(1), dropped = 0;
	char said[64];
	if (!start_time)
		return;
	ls_drop((devices[DEV_SD] ? 1 : 0) | (devices[DEV_USB] ? 2 : 0), &dropped);
	if (keyed && dropped) {
		snprintf(said, sizeof(said), "%d game%s not sent to Lucky Stats yet will not be sent.", dropped,
			dropped == 1 ? "" : "s");
		tell(BLACK, said, "They were played before this account change.");
		ClearScreen();
	}
}
