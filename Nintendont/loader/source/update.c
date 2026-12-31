/* SlippWii: "Check for Updates" (update.h).
 *
 * Asks GitHub what the latest release of the chosen stream is ("Update Stream", update/upd_streams.h)
 * and, if it is newer than this one, puts it on the card: the same zip a person would extract there
 * from a PC. The work is in update/upd_core.c, upd_http.c and upd_streams.c (which
 * tools/test_update.py tests on a PC); this file is the Wii's part: the network
 * (libogc's, through IOS: the wired LAN adapter as Wii Settings has it), the card (FatFs) and the
 * screen.
 *
 * Nothing leaves the console but the requests for the list of releases and the two files, to GitHub,
 * and only when the person asks: with Check for Updates, or by turning on Auto Update (Settings), which looks at a
 * start as often as it says. The account, the settings and the logs are never touched
 * (upd_name_allowed).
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
#include <time.h>
#include <unistd.h>

#include "global.h"
#include "font.h"
#include "FPad.h"
#include "menu.h"
#include "ff_utf8.h"
#include "diskio.h"
#include "restart.h"
#include "update.h"
#include "update/upd_core.h"
#include "update/upd_key.h"
#include "update/upd_streams.h"
/* Empty in every real build. A test build (tools/update_wii_test.py) has a key made for the run
 * here, and with it the launch argument that names the test's server and folder. */
#include "update_test.inc"

#define LIST_URL "https://api.github.com/repos/2gifts/SlippWii/releases?per_page=30"	/* (UPD_RELEASES) */
#define MANIFEST_URL "https://github.com/2gifts/SlippWii/releases/latest/download/update.txt"
#define AGENT "SlippWii/" SLIPPWII_VERSION
/* (tests can say which version this is, to be offered a release that is not newer than the build) */
#ifdef UPD_TEST_VERSION
#define THIS_VERSION UPD_TEST_VERSION
#else
#define THIS_VERSION SLIPPWII_VERSION
#endif

#define APP "apps/SlippWii/boot.dol"
#define NET_START_MS 20000
#define CONNECT_MS 10000
#define IDLE_MS 20000	/* a connection that says nothing for this long is given up */
#define LAST_CHECK "slippwii/update_check.txt"	/* Auto Update: when a look last reached GitHub */
#define STREAMS "slippwii/update_streams.txt"	/* the update streams, and the chosen one */
#define LAST_AUTO "slippwii/update_auto.txt"	/* Auto Update: what it last installed (installed_before) */

extern FATFS *devices[2];
extern char launch_dir[];	/* main.c: where this app was started from ("sd:/apps/SlippWii/") */
extern u32 Shutdown;		/* menu.c */

const char *SlippWiiUpdateTest;	/* (update.h) */

/* ---- the platform (upd_core.h) ---- */

static u32 ms_since(s64 t)
{
	return (u32)ticks_to_millisecs(diff_ticks(t, gettime()));
}

int upd_plat_connect(const char *host, uint16_t port)
{
	struct sockaddr_in sa;
	struct in_addr address;
	s64 t = gettime();
	s32 s, res;

	if (!inet_aton(host, &address)) {	/* (tests name their server by its numbers) */
		struct hostent *hp = net_gethostbyname(host);
		if (!hp || hp->h_addrtype != PF_INET || !hp->h_addr_list || !hp->h_addr_list[0])
			return -1;	/* no such name: no DNS, or no internet */
		memcpy(&address, hp->h_addr_list[0], sizeof(address));
	}
	s = net_socket(PF_INET, SOCK_STREAM, 0);
	if (s < 0)
		return -2;
	res = net_fcntl(s, F_GETFL, 0);
	if (res < 0 || net_fcntl(s, F_SETFL, res | 4) < 0) {	/* (4: non-blocking, as IOS has it) */
		net_close(s);
		return -3;
	}
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = PF_INET;
	sa.sin_len = sizeof(sa);
	sa.sin_port = htons(port);
	sa.sin_addr = address;
	for (;;) {
		res = net_connect(s, (struct sockaddr *)&sa, sizeof(sa));
		if (res >= 0 || res == -EISCONN)
			return s;
		if ((res != -EINPROGRESS && res != -EALREADY) || ms_since(t) > CONNECT_MS) {
			net_close(s);
			return -4;
		}
		usleep(20 * 1000);
	}
}

int upd_plat_recv(int s, uint8_t *buf, int len)
{
	s64 t = gettime();
	for (;;) {
		s32 n = net_recv(s, buf, len, 0);
		if (n != -EAGAIN)
			return n;
		if (ms_since(t) > IDLE_MS)
			return -ETIMEDOUT;
		usleep(1000);
	}
}

int upd_plat_send(int s, const uint8_t *buf, int len)
{
	s64 t = gettime();
	for (;;) {
		s32 n = net_send(s, buf, len, 0);
		if (n != -EAGAIN && n != 0)
			return n;
		if (ms_since(t) > IDLE_MS)
			return -ETIMEDOUT;
		usleep(1000);
	}
}

void upd_plat_close(int s)
{
	net_close(s);
}

/* (the SD and USB drivers take a buffer as it is only when it is aligned to 32 bytes) */
void *upd_plat_alloc(uint32_t size)
{
	return memalign(32, (size + 32) & ~31u);
}

void upd_plat_free(void *p)
{
	free(p);
}

/* A Wii has no source of random numbers to ask. What varies from one run to the next: the clocks,
 * where the beam is, what the heap and this stack held. It keeps two downloads' keys apart; nothing
 * that is installed is trusted because of it. */
void upd_plat_entropy(uint8_t out[32])
{
	static u32 calls;
	struct {
		s64 ticks, more;
		time_t now;
		u32 line, field, calls, ip;
		void *heap, *stack;
		u32 junk[8];
	} seed;
	seed.ticks = gettime();
	seed.now = time(NULL);
	seed.line = VIDEO_GetCurrentLine();
	seed.field = VIDEO_GetNextField();
	seed.calls = ++calls;
	seed.ip = net_gethostip();
	seed.heap = malloc(16);
	free(seed.heap);
	seed.stack = &seed;
	seed.more = gettime();
	upd_sha256((const uint8_t *)&seed, sizeof(seed), out);
}

/* ---- the card ---- */

static const char *app_dev, *data_dev;	/* "sd" or "usb": where the app is, where /slippwii is */
static char root[64];			/* tests: a folder to install into, in place of the card's root */

static void card_path(const char *rel, char *out, size_t size)
{
	snprintf(out, size, "%s:%s/%s", strncmp(rel, "apps/", 5) == 0 ? app_dev : data_dev, root, rel);
}

static void wide(const char *s, WCHAR *out, size_t count)
{
	size_t i;
	for (i = 0; i + 1 < count && s[i]; i++)
		out[i] = (unsigned char)s[i];
	out[i] = 0;
}

/* What these return when they fail is shown with the file's name: -(100 * the step) - FatFs's own
 * result (ff.h, FRESULT), steps 1 open, 2 write or read, 3 close; -1 for memory not aligned, -2 for
 * a short write, -3 when the cache's pages did not reach the drive. */
#define CARD_PIECE 0x10000

static int card_write(void *ctx, const char *rel, const uint8_t *data, uint32_t len)
{
	char path[200], *slash;
	FRESULT res;
	uint32_t at;
	FIL f;

	if ((u32)data & 31)
		return -1;	/* (upd_plat_alloc's memory is aligned) */
	card_path(rel, path, sizeof(path));
	for (slash = strchr(strchr(path, ':') + 2, '/'); slash; slash = strchr(slash + 1, '/')) {
		*slash = 0;
		f_mkdir_char(path);	/* (there already, most times) */
		*slash = '/';
	}
	res = f_open_char(&f, path, FA_WRITE | FA_CREATE_ALWAYS);
	if (res != FR_OK)
		return -100 - (int)res;
	for (at = 0; at < len; at += CARD_PIECE) {
		UINT n = len - at < CARD_PIECE ? len - at : CARD_PIECE, wrote = 0;
		res = f_write(&f, data + at, n, &wrote);
		if (res != FR_OK || wrote != n) {
			f_close(&f);
			return res != FR_OK ? -200 - (int)res : -2;
		}
	}
	res = f_close(&f);
	return res == FR_OK ? 0 : -300 - (int)res;
}

static int card_crc(void *ctx, const char *rel, uint32_t *crc, uint32_t *len)
{
	static u8 piece[CARD_PIECE] ATTRIBUTE_ALIGN(32);
	char path[200];
	FRESULT res;
	uint32_t sum = 0, size = 0;
	UINT got;
	FIL f;

	card_path(rel, path, sizeof(path));
	/* What the drive itself has: the loader's disk cache (diskio.c) writes its pages out and forgets
	 * them first, or the last of a file would be read back from memory. */
	if (disk_forget(path[0] == 'u' ? DEV_USB : DEV_SD) != RES_OK)
		return -3;
	res = f_open_char(&f, path, FA_READ | FA_OPEN_EXISTING);
	if (res != FR_OK)
		return -100 - (int)res;
	do {
		got = 0;
		res = f_read(&f, piece, sizeof(piece), &got);
		if (res != FR_OK) {
			f_close(&f);
			return -200 - (int)res;
		}
		sum = upd_crc32_more(sum, piece, got);
		size += got;
	} while (got == sizeof(piece));
	f_close(&f);
	*crc = sum;
	*len = size;
	return 0;
}

static int card_rename(void *ctx, const char *from, const char *to)
{
	char a[200], b[200];
	WCHAR wa[200], wb[200];
	card_path(from, a, sizeof(a));
	card_path(to, b, sizeof(b));
	wide(a, wa, 200);
	wide(b, wb, 200);
	return f_rename(wa, wb) == FR_OK ? 0 : -1;
}

static int card_remove(void *ctx, const char *rel)
{
	char path[200];
	WCHAR w[200];
	card_path(rel, path, sizeof(path));
	wide(path, w, 200);
	f_unlink(w);
	return 0;
}

static const UpdFs card = { card_write, card_crc, card_rename, card_remove, NULL };

static void pick_devices(void)
{
	data_dev = devices[DEV_SD] ? "sd" : "usb";
	app_dev = data_dev;
	if (strncmp(launch_dir, "usb:", 4) == 0 && devices[DEV_USB])
		app_dev = "usb";
	else if (strncmp(launch_dir, "sd:", 3) == 0 && devices[DEV_SD])
		app_dev = "sd";
}

/* ---- the screen ---- */

#define MAX_LINES 16

static struct {
	char text[64];
	u32 color;
} lines[MAX_LINES];
static int line_count;
static int unattended;	/* tests: nobody is there to press a button */
static int quiet;	/* Auto Update, at a start: nothing to say unless there is a new version, and no button needed */

static void screen_clear(void)
{
	line_count = 0;
}

static void say(u32 color, const char *fmt, ...)
{
	va_list ap;
	if (line_count == MAX_LINES)
		return;
	va_start(ap, fmt);
	vsnprintf(lines[line_count].text, sizeof(lines[line_count].text), fmt, ap);
	va_end(ap);
	lines[line_count].color = color;
	line_count++;
}

static void screen_draw(const char *btn_a, const char *btn_b)
{
	int i;
	PrintBuildInfo();
	PrintButtonActions(NULL, btn_a, btn_b, NULL);
	PrintFormat(DEFAULT_SIZE, DARK_BLUE, MENU_POS_X, MENU_POS_Y + 20 * 3 + 10, "Check for Updates");
	for (i = 0; i < line_count; i++)
		PrintFormat(DEFAULT_SIZE, lines[i].color, MENU_POS_X, MENU_POS_Y + 20 * (5 + i), "%s", lines[i].text);
	GRRLIB_Render();
	ClearScreen();
}

/* Shows the screen until A (1) or B (0) is pressed. (tests: 4 s of it, then A.) */
static int screen_ask(const char *btn_a, const char *btn_b)
{
	int frames = 0;
	while (1) {
		VIDEO_WaitVSync();
		FPAD_Update();
		if (Shutdown)
			LoaderShutdown();
		if (frames++ % 30 == 0)
			screen_draw(btn_a, btn_b);
		if (unattended && frames > 240)
			return 1;
		if (unattended)
			continue;
		if (frames > 20 && FPAD_OK(0))
			return 1;
		if (frames > 20 && btn_b && FPAD_Cancel(0))
			return 0;
	}
}

/* A line that changes while something runs (the last line said). */
static void progress_line(void *arg, uint32_t done, uint32_t total)
{
	static s64 drawn;
	const char *what = (const char *)arg;
	if (done != total && ms_since(drawn) < 200)
		return;
	drawn = gettime();
	if (total)
		snprintf(lines[line_count - 1].text, sizeof(lines[0].text), "%s %u%%", what, (unsigned)(done * 100ull / total));
	else
		snprintf(lines[line_count - 1].text, sizeof(lines[0].text), "%s %u KB", what, (unsigned)(done / 1024));
	screen_draw(NULL, NULL);
	if (Shutdown)
		LoaderShutdown();
}

/* (upd_core.h) A try that failed in a way another may not: said above the progress line, which goes on
 * under it; a moment's wait, then the next try (a download goes on where it broke off). */
void upd_plat_retry(int next, int of)
{
	s64 t;
	if (line_count > 0) {
		if (line_count >= 2 && strncmp(lines[line_count - 2].text, "The connection dropped", 22) == 0) {
			snprintf(lines[line_count - 2].text, sizeof(lines[0].text), "The connection dropped: trying again (%d of %d).",
				next, of);
		} else if (line_count < MAX_LINES) {
			lines[line_count] = lines[line_count - 1];
			snprintf(lines[line_count - 1].text, sizeof(lines[0].text), "The connection dropped: trying again (%d of %d).",
				next, of);
			lines[line_count - 1].color = MAROON;
			line_count++;
		}
	}
	screen_draw(NULL, NULL);
	t = gettime();
	while (ms_since(t) < 2000) {
		usleep(50 * 1000);
		if (Shutdown)
			LoaderShutdown();
	}
}

/* An error, on as many as two lines of the screen, broken at a space. */
static void say_error(const char *err)
{
	int n = (int)strlen(err), cut = n;
	if (n > 60) {
		for (cut = 60; cut > 30 && err[cut] != ' '; cut--)
			;
		if (err[cut] != ' ')
			cut = 60;
	}
	say(BLACK, "%.*s", cut, err);
	if (cut < n)
		say(BLACK, "%.60s", err + cut + (err[cut] == ' '));
}

static void step(const char *fmt, ...)
{
	va_list ap;
	char text[64];
	va_start(ap, fmt);
	vsnprintf(text, sizeof(text), fmt, ap);
	va_end(ap);
	say(BLACK, "%s", text);
	screen_draw(NULL, NULL);
}

/* The screen for 3 s (A or B sooner), and on: nobody has to press anything. 0 when B was pressed,
 * else 1. */
static int note(const char *btn_b)
{
	int frames;
	for (frames = 0; frames < 180; frames++) {
		VIDEO_WaitVSync();
		FPAD_Update();
		if (Shutdown)
			LoaderShutdown();
		if (frames % 30 == 0)
			screen_draw(NULL, btn_b);
		if (frames > 20 && FPAD_Cancel(0))
			return 0;
		if (frames > 20 && FPAD_OK(0))
			break;
	}
	return 1;
}

/* Auto Update: B while the network starts skips the look. */
static int skip_pressed(void)
{
	FPAD_Update();
	return FPAD_Cancel(0);
}

/* ---- the network ---- */

static int net_up;

int SlippWii_NetworkStart(int (*cancelled)(void))
{
	s64 t = gettime();
	s32 res;
	if (net_up)
		return 0;
	net_init_async(NULL, NULL);
	while ((res = net_get_status()) == -EBUSY) {
		if (cancelled && cancelled())
			return -ECANCELED;
		if (ms_since(t) >= NET_START_MS)
			return -ETIMEDOUT;	/* (not -EBUSY: a caller tells this from a cancel) */
		usleep(50 * 1000);
	}
	if (res < 0 || net_gethostip() == 0)
		return res < 0 ? res : -1;
	net_up = 1;
	return 0;
}

/* A start skipped with B is not stopped there: net_deinit can only stop libogc's start between two
 * of its IOS requests, and one (the sockets' start, the wait for an address) can take seconds, with
 * the screen still saying B skips. It carries on by itself instead, and SlippWii_NetworkStart picks
 * it up again if it is wanted. The game is not started over it: main.c waits for it here first.
 * It is waited for, not stopped: one stopped part way leaves IOS's network half started, and the
 * kernel's own start (kernel/net.c NCDInit: once, no retry) then got no socket for online
 * ("Failed to create mm client"). Stopped only after NET_START_MS, as SlippWii_NetworkStart does.
 * `show`: the wait on screen. */
void SlippWii_NetworkSettle(int show)
{
	s64 t = gettime();
	if (net_up || net_get_status() != -EBUSY)
		return;
	if (show)
		ShowMessageScreen("Finishing the network start...");
	while (net_get_status() == -EBUSY && ms_since(t) < NET_START_MS)
		usleep(50 * 1000);
	if (net_get_status() == -EBUSY)
		net_deinit();
}

/* ---- Auto Update's notes on the card ---- */

/* A short text file, under data_dev. 1: read; 0: there is none; -1: it could not be read. `text` is ""
 * for the last two. */
static int read_text(const char *rel, char *text, size_t size)
{
	char path[64];
	UINT got = 0;
	FRESULT res;
	FIL f;
	text[0] = 0;
	snprintf(path, sizeof(path), "%s:/%s", data_dev, rel);
	res = f_open_char(&f, path, FA_READ | FA_OPEN_EXISTING);
	if (res != FR_OK)
		return res == FR_NO_FILE || res == FR_NO_PATH ? 0 : -1;
	res = f_read(&f, text, size - 1, &got);
	f_close(&f);
	text[res == FR_OK ? got : 0] = 0;
	return res == FR_OK ? 1 : -1;
}

/* Returns whether it is on the card. */
static int write_text(const char *rel, const char *text)
{
	char path[64];
	UINT wrote = 0;
	int ok;
	FIL f;
	snprintf(path, sizeof(path), "%s:/slippwii", data_dev);
	f_mkdir_char(path);	/* (there already, most times) */
	snprintf(path, sizeof(path), "%s:/%s", data_dev, rel);
	if (f_open_char(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
		return 0;
	ok = f_write(&f, text, strlen(text), &wrote) == FR_OK && wrote == strlen(text);
	ok &= f_close(&f) == FR_OK;	/* (what is still in memory is written here) */
	FlushDevices();
	return ok;
}

/* "VERSION CRC": a release, and the app on the card. */
static void app_line(const char *version, char *out, size_t size)
{
	uint32_t crc = 0, len = 0;
	if (card_crc(NULL, APP, &crc, &len) < 0)
		crc = 0;
	snprintf(out, size, "%s %08x\n", version, (unsigned)crc);
}

/* Whether the app on the card is the one Auto Update put there as `version`. If that version is on
 * offer all the same, the release says a wrong version of itself, and installing it without asking
 * would go round for ever: install, restart, install. */
static int installed_before(const char *version)
{
	char was[48], is[48];
	read_text(LAST_AUTO, was, sizeof(was));
	if (!was[0])
		return 0;
	app_line(version, is, sizeof(is));
	return strcmp(was, is) == 0;
}

/* ---- the update streams (upd_streams.h) ---- */

static UpdStreams streams;
static char stream_saved[UPD_STREAM_NAME];	/* the chosen one as the card has it; "" before it was read */
static int stream_unread;	/* the card's file could not be read: only a new choice may replace it */

static int streams_write(void)
{
	char text[UPD_STREAMS_TEXT];
	upd_streams_write(&streams, text, sizeof(text));
	return write_text(STREAMS, text);
}

static void streams_load(void)
{
	char text[UPD_STREAMS_TEXT];
	int tries, res = -1;
	if (stream_saved[0])
		return;
	pick_devices();
	for (tries = 0; tries < 3 && res < 0; tries++)
		res = read_text(STREAMS, text, sizeof(text));
	stream_unread = res < 0;
	if (!upd_streams_read(text, THIS_VERSION, &streams) && !stream_unread)
		streams_write();
	strcpy(stream_saved, streams.selected);
}

/* The choice onto the card, if it is another one than there. Auto Update looks at the next start then,
 * whenever it last did. 1: written; 0: the same one; -1: it could not be written, and is the choice
 * only until SlippWii is closed. */
static int streams_commit(void)
{
	streams_load();
	if (strcmp(streams.selected, stream_saved) == 0)
		return 0;
	if (!streams_write())
		return -1;
	strcpy(stream_saved, streams.selected);
	stream_unread = 0;
	card_remove(NULL, LAST_CHECK);
	FlushDevices();
	return 1;
}

/* A stream's name for the screen: "beta" is "Beta". */
static const char *stream_title(const char *name)
{
	static char title[UPD_STREAM_NAME];
	snprintf(title, sizeof(title), "%s", name);
	if (title[0] >= 'a' && title[0] <= 'z')
		title[0] -= 'a' - 'A';
	return title;
}

const char *SlippWii_StreamName(void)
{
	streams_load();
	return stream_title(streams.selected);
}

void SlippWii_StreamNext(void)
{
	streams_load();
	upd_streams_next(&streams);
}

void SlippWii_StreamLeave(void)
{
	int saved = streams_commit();
	if (!saved)
		return;
	unattended = 0;
	screen_clear();
	say(BLACK, "You changed the update stream to %s.", stream_title(streams.selected));
	if (saved < 0) {
		say(MAROON, "It could not be saved: is the card full or locked?");
		say(BLACK, "SlippWii may forget it when it restarts.");
	}
	say(BLACK, "");
	say(BLACK, "Check for updates now?");
	if (screen_ask("Check now", "Not now"))
		SlippWii_Update();
	ClearScreen();
}

/* ---- the update ---- */

static uint8_t *kept_zip;	/* tests: the zip that was installed */
static uint32_t kept_len;

typedef struct {
	int result;		/* UPD_OK: installed and read back; 1: nothing to do; else the step's error */
	char step[12];		/* what failed: "network", "check", "download", "install", "verify" */
	char latest[24];
	int files, verified;
	u32 net_ms, check_ms, download_ms, install_ms;
	char err[100];
} Outcome;

/* A stream that was not there before. Said on the error screen too: the names are on the card by then,
 * and the next look would not find it new. */
static void say_fresh(const UpdLook *look)
{
	if (look->fresh[0]) {
		say(BLACK, "");
		say(BLACK, "There is a new update stream, %s: see", stream_title(look->fresh));
		say(BLACK, "Update Stream in Nintendont Settings.");
	}
}

/* What a look found beside the version it offers. */
static void say_streams(const UpdLook *look)
{
	if (look->missed[0]) {
		say(BLACK, "");
		say(BLACK, "%s is out too, but needs a computer:", look->missed);
		say(BLACK, "github.com/2gifts/SlippWii/releases");
	}
	say_fresh(look);
}

/* The whole of it, for the streams in `s`. `src` is GitHub and the release's key outside tests.
 * Returns when the person is done with it; after an installed update the new version is started instead (the
 * app in memory is the old one), unless `stay`. */
static void run(const UpdSource *src, UpdStreams *s, int stay, Outcome *o)
{
	static UpdLook look;
	const UpdManifest *m = &look.m;
	uint8_t *zip = NULL;
	char app[200];
	s64 t;
	int res, i, ask, restart;

	memset(o, 0, sizeof(*o));
	pick_devices();
	screen_clear();
	step(quiet ? "Auto Update: connecting to the network... (B: skip)" : "Connecting to the network...");
	t = gettime();
	res = SlippWii_NetworkStart(quiet ? skip_pressed : NULL);
	o->net_ms = ms_since(t);
	if (res < 0) {
		o->result = res;
		strcpy(o->step, "network");
		if (res != -ECANCELED && net_get_status() == -EBUSY)
			net_deinit();	/* (timed out while it connected: not left running) */
		if (quiet) {
			if (res == -ECANCELED)
				return;	/* (B: skipped) */
			screen_clear();
			say(MAROON, "Auto Update: no network connection (%d).", res);
			say(BLACK, "Skipped this time. SlippWii needs the wired LAN adapter.");
			note(NULL);
			return;
		}
		screen_clear();
		say(MAROON, "No network connection (%d).", res);
		say(BLACK, "");
		say(BLACK, "SlippWii needs the wired LAN adapter, set up in");
		say(BLACK, "Wii Settings > Internet. Check its cable and try again.");
		screen_ask("Back", NULL);
		return;
	}

	step("Asking GitHub for the latest version...");
	t = gettime();
	res = upd_look(src, s, THIS_VERSION, !quiet, AGENT, &look, o->err, sizeof(o->err));
	o->check_ms = ms_since(t);
	if (look.streams_changed && s == &streams && !stream_unread)
		streams_write();
	if (res != UPD_OK) {
		o->result = res;
		strcpy(o->step, "check");
		screen_clear();
		if (quiet) {
			say(MAROON, "Auto Update: could not check for updates:");
			say_error(o->err);
			say(BLACK, "Skipped this time.");
			note(NULL);
			return;
		}
		if (res == 404 && strcmp(s->selected, UPD_STREAM_STABLE) == 0) {
			say(BLACK, "The latest release on GitHub has no update");
			say(BLACK, "information. To update, get its zip with a computer:");
		} else {
			say(MAROON, "Could not check for updates:");
			say_error(o->err);
			say(BLACK, "");
			say(BLACK, "Try again later, or get the zip with a computer:");
		}
		say(BLACK, "github.com/2gifts/SlippWii/releases");
		say_fresh(&look);
		screen_ask("Back", NULL);
		return;
	}
	strcpy(o->latest, m->version);
	if (look.offer == UPD_OFFER_NONE) {
		o->result = 1;
		if (quiet)
			return;
		screen_clear();
		if (look.missed[0]) {
			say(BLACK, "You have SlippWii %s.", THIS_VERSION);
		} else {
			say(BLACK, "SlippWii %s is the latest version.", THIS_VERSION);
			if (strcmp(m->version, THIS_VERSION) != 0)
				say(BLACK, "(The latest release is %s.)", m->version);
		}
		say_streams(&look);
		screen_ask("Back", NULL);
		return;
	}

	screen_clear();
	if (look.offer == UPD_OFFER_OLDER) {
		say(BLACK, "You have SlippWii %s, and are now on %s.", THIS_VERSION, stream_title(s->selected));
		say(MAROON, "The latest there is %s, an OLDER version.", m->version);
	} else {
		say(BLACK, "SlippWii %s is available. You have %s.", m->version, THIS_VERSION);
	}
	say(BLACK, "");
	for (i = 0; i < UPD_NOTES; i++)
		if (m->notes[i][0])
			say(BLACK, "%.62s", m->notes[i]);
	say(BLACK, "");
	ask = !quiet || installed_before(m->version);
	if (look.offer == UPD_OFFER_OLDER) {
		say(BLACK, "Install the older version? (%u KB)", (unsigned)(m->zip_size / 1024));
		say(BLACK, "Your account and your settings are kept, but settings");
		say(BLACK, "made in the newer version may not work in it.");
	} else {
		say(BLACK, ask ? "Update now? (%u KB)" : "Installing it in 3 seconds (%u KB). B: not now", (unsigned)(m->zip_size / 1024));
		say(BLACK, "Your account and your settings are kept. SlippWii");
		say(BLACK, "restarts by itself when it is done.");
	}
	if (!quiet)
		say_streams(&look);
	if (!(ask ? screen_ask(look.offer == UPD_OFFER_OLDER ? "Install" : "Update", "Not now") : note("Not now"))) {
		o->result = 1;
		return;
	}

	screen_clear();
	say(BLACK, "Installing SlippWii %s.", m->version);
	say(MAROON, "Do not turn the console off or take the card out.");
	say(BLACK, "");
	say(BLACK, "Downloading...");
	screen_draw(NULL, NULL);
	t = gettime();
	res = upd_download(m, src->flags, AGENT, &zip, progress_line, "Downloading...", o->err, sizeof(o->err));
	o->download_ms = ms_since(t);
	if (res != UPD_OK) {
		o->result = res;
		strcpy(o->step, "download");
		screen_clear();
		say(MAROON, "The download failed:");
		say_error(o->err);
		say(BLACK, "");
		say(BLACK, "Nothing on the card was changed. Try again later.");
		if (quiet)
			note(NULL);
		else
			screen_ask("Back", NULL);
		return;
	}

	say(BLACK, "Writing the files...");
	screen_draw(NULL, NULL);
	t = gettime();
	res = upd_install(zip, m->zip_size, &card, progress_line, "Writing the files...", &o->files, o->err, sizeof(o->err));
	if (res == UPD_OK) {
		FlushDevices();
		o->verified = upd_verify(zip, m->zip_size, &card);
		if (o->verified != o->files) {
			res = UPD_E_SWAP;
			snprintf(o->err, sizeof(o->err), "%d of %d files read back right", o->verified, o->files);
		}
	}
	o->install_ms = ms_since(t);
	FlushDevices();
	if (res != UPD_OK) {
		o->result = res;
		strcpy(o->step, o->verified != o->files && o->files ? "verify" : "install");
		screen_clear();
		say(MAROON, "The update could not be installed:");
		say_error(o->err);
		say(BLACK, "");
		if (res == UPD_E_SWAP) {
			say(BLACK, "Some files on the card are new and some are old.");
			say(BLACK, "Run Check for Updates again. If SlippWii does not");
			say(BLACK, "start, extract the release's zip onto the card with");
			say(BLACK, "a computer: github.com/2gifts/SlippWii/releases");
		} else {
			say(BLACK, "Nothing on the card was changed. If the card is");
			say(BLACK, "full or locked, fix that and try again.");
		}
		upd_plat_free(zip);
		if (quiet && res != UPD_E_SWAP)
			note(NULL);
		else
			screen_ask("Back", NULL);	/* (some files new, some old: to be read, at a start too) */
		return;
	}
	if (stay) {	/* (tests: the zip says which files to take off the card again) */
		kept_zip = zip;
		kept_len = m->zip_size;
	} else {
		upd_plat_free(zip);
	}
	o->result = UPD_OK;
	if (quiet) {
		char line[48];
		app_line(m->version, line, sizeof(line));
		write_text(LAST_AUTO, line);
	}
	screen_clear();
	say(BLACK, "SlippWii %s is installed (%d files).", m->version, o->files);
	say(BLACK, "");
	/* The new app, read now: when it can't be, the way on is the Homebrew Channel, and the person is
	 * told so. */
	card_path(APP, app, sizeof(app));
	restart = !stay && Restart_Load(app);
	if (restart) {
		say(BLACK, "Restarting. The first start takes a little longer,");
		say(BLACK, "as after every update.");
		note(NULL);
		Restart_Start();
	}
	say(BLACK, "A: back to the Homebrew Channel. Start SlippWii");
	say(BLACK, "   again there, and it is the new version.");
	say(BLACK, "");
	say(BLACK, "The first start takes a little longer, as after");
	say(BLACK, "every update.");
	screen_ask("Done", NULL);
	if (stay)
		return;
	screen_clear();
	say(BLACK, "Going back...");
	screen_draw(NULL, NULL);
	ExitToLoader(0);
}

/* Auto Update's record (LAST_CHECK): the clock at this start, and when a look last reached GitHub. */
static u32 start_time;
static s64 start_ticks;

static u32 last_check(void)
{
	char text[16];
	read_text(LAST_CHECK, text, sizeof(text));
	return (u32)strtoul(text, NULL, 10);
}

/* The time of a look, for Auto Update's Daily, Weekly and Monthly. `tried`: a look that failed
 * counts too (Auto Update: with no network, Daily means one 20 s wait a day, not one a start). */
static void checked(const Outcome *o, int tried)
{
	char text[16];
	if (!start_time || (!o->latest[0] && !tried))
		return;	/* (no clock, or GitHub was not reached: the next start looks again) */
	snprintf(text, sizeof(text), "%lu\n", (unsigned long)(start_time + (u32)ticks_to_secs(diff_ticks(start_ticks, gettime()))));
	write_text(LAST_CHECK, text);
}

static const UpdSource github = { LIST_URL, MANIFEST_URL, UPD_ZIP_PREFIX, upd_release_key, 0 };

void SlippWii_Update(void)
{
	Outcome o;
	streams_commit();
	root[0] = 0;
	unattended = 0;
	quiet = 0;
	run(&github, &streams, 0, &o);
	checked(&o, 0);
	ClearScreen();
}

int SlippWii_AutoUpdate(u32 now)
{
	int every = (ncfg->Config & NIN_CFG_SW_AUTO_UPDATE_MASK) >> NIN_CFG_BIT_SW_AUTO_UPDATE;
	Outcome o;
	start_time = now;
	start_ticks = gettime();
	if (every == NIN_AUTO_UPDATE_OFF)
		return 0;
	streams_load();
	pick_devices();
	if (!upd_check_due(every, now, last_check()))
		return 0;
	root[0] = 0;
	unattended = 0;
	quiet = 1;
	run(&github, &streams, 0, &o);
	quiet = 0;
	checked(&o, o.result != -ECANCELED);	/* (skipped with B: the next start looks again) */
	ClearScreen();
	return o.result == -ECANCELED;
}

#ifdef UPD_TEST_KEY
/* Tests (tools/update_wii_test.py): the launch argument "slippwii-update-test=URL;FOLDER" runs the
 * update by itself, from the test's server and with the test's key, into FOLDER on the card in
 * place of its root; tells the server how it went (a request for /report/...); takes FOLDER's
 * files off the card again; and goes back to the Homebrew Channel. */
static const unsigned char test_key[65] = { UPD_TEST_KEY };

static void test_cleanup(void)
{
	static const char *const folders[] = { "apps/SlippWii", "apps", "slippwii/files", "slippwii/patches", "slippwii", "" };
	char path[200];
	WCHAR w[200];
	unsigned i, d;
	for (d = 0; d < 2; d++) {
		const char *dev = d ? "usb" : "sd";
		if (!devices[d ? DEV_USB : DEV_SD] || !root[0])
			continue;
		for (i = 0; i < sizeof(folders) / sizeof(folders[0]); i++) {
			snprintf(path, sizeof(path), "%s:%s%s%s", dev, root, folders[i][0] ? "/" : "", folders[i]);
			wide(path, w, 200);
			f_unlink(w);	/* (a folder goes only when it is empty) */
		}
	}
	FlushDevices();
}

int SlippWii_UpdateTest(void)
{
	static char url[400], report[400], text[160];
	static uint8_t answer[64];
	char *part, *next, *folder = NULL, *tell = NULL, *stream = NULL;
	UpdSource src = { NULL, url, NULL, test_key, UPD_TEST_URLS };
	UpdStreams test_streams;	/* (never the card's: they are the player's) */
	uint32_t got;
	Outcome o;
	int left = 0, keep = 0;
	unsigned i;

	if (!SlippWiiUpdateTest)
		return 0;
	/* "URL;FOLDER[;keep][;report=BASE][;stream=NAME;list=URL;download=BASE/]". stream=: the chosen one, with
	 * the list of releases and what their files are under (default: stable, from URL alone).
	 * keep: the files stay on the card, for the next run to replace. report=: the server to tell (default: the manifest's, when that is a test's own, plain
	 * http; never GitHub). */
	snprintf(url, sizeof(url), "%s", SlippWiiUpdateTest);
	for (part = strchr(url, ';'); part; part = next) {
		*part++ = 0;
		next = strchr(part, ';');
		if (!folder)
			folder = part;
		else if (strncmp(part, "keep", 4) == 0)
			keep = 1;
		else if (strncmp(part, "report=", 7) == 0)
			tell = part + 7;
		else if (strncmp(part, "stream=", 7) == 0)
			stream = part + 7;
		else if (strncmp(part, "list=", 5) == 0)
			src.list = part + 5;
		else if (strncmp(part, "download=", 9) == 0)
			src.download = part + 9;
	}
	if (!folder || folder[0] != '/' || strlen(folder) < 4 || strlen(folder) >= sizeof(root) || strstr(folder, "..") || strchr(folder + 1, '/'))
		return 0;	/* (one folder of the card's root, by name) */
	strcpy(root, folder);	/* (never the card's root: the installed SlippWii is not a test's to replace) */
	unattended = 1;
	upd_streams_read("", THIS_VERSION, &test_streams);
	snprintf(test_streams.selected, sizeof(test_streams.selected), "%s", stream && src.list && src.download ? stream : UPD_STREAM_STABLE);
	run(&src, &test_streams, 1, &o);

	/* the files off the card again, when they went on; and what is left of them */
	if (kept_zip && keep) {
		left = upd_verify(kept_zip, kept_len, &card);
		upd_plat_free(kept_zip);
		kept_zip = NULL;
	} else if (kept_zip) {
		upd_remove(kept_zip, kept_len, &card);
		left = upd_verify(kept_zip, kept_len, &card);
		upd_plat_free(kept_zip);
		kept_zip = NULL;
	} else if (o.files) {
		left = -1;	/* (files went on and the install did not end well: they stay, under the test's folder) */
	}
	if (!keep)
		test_cleanup();

	for (i = 0; o.err[i]; i++)
		if (!((o.err[i] >= '0' && o.err[i] <= '9') || (o.err[i] >= 'a' && o.err[i] <= 'z') || (o.err[i] >= 'A' && o.err[i] <= 'Z')))
			o.err[i] = '_';
	if (!tell && strncmp(url, "http://", 7) == 0) {
		part = strchr(url + 7, '/');
		if (part)
			*part = 0;
		tell = url;
	}
	snprintf(report, sizeof(report), "%s/report/result=%d;step=%s;have=%s;latest=%s;files=%d;verified=%d;left=%d;"
		"net_ms=%u;check_ms=%u;download_ms=%u;install_ms=%u;app=%s;data=%s;err=%s", tell ? tell : "", o.result, o.step,
		THIS_VERSION, o.latest, o.files, o.verified, left, (unsigned)o.net_ms, (unsigned)o.check_ms,
		(unsigned)o.download_ms, (unsigned)o.install_ms, app_dev, data_dev, o.err);
	if (net_up && tell && strncmp(tell, "http://", 7) == 0)
		upd_http_get(report, answer, sizeof(answer), &got, UPD_TEST_URLS, AGENT, NULL, NULL, text, sizeof(text));
	screen_clear();
	say(BLACK, "test: result %d %s, %d files, %d read back, %d left", o.result, o.step, o.files, o.verified, left);
	say(BLACK, "%u ms network, %u check, %u download, %u install", (unsigned)o.net_ms, (unsigned)o.check_ms,
		(unsigned)o.download_ms, (unsigned)o.install_ms);
	screen_ask(NULL, NULL);
	return 1;
}
#else
int SlippWii_UpdateTest(void)
{
	return 0;
}
#endif
