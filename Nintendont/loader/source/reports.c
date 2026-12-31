/* SlippWii: problem reports, sent to the developer from the Wii (reports.h, docs/REPORTS.md).
 *
 * The kernel writes a report on the game's drive when something goes wrong (/slippwii/logs/,
 * kernel/slippi_online/so_logfile.c), with addresses and codes masked and no names or play key. This asks
 * whether to send it, or sends it, the next time SlippWii starts: in the loader only, never with a game.
 * What is chosen and put together is reports/rep_core.c's (tests: tools/test_reports.py); the connection
 * is Lucky Stats' (luckystats/ls_http.c), checked the same way.
 *
 *	/slippwii/reports.txt	this card's code, and the number of the newest report dealt with
 */
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "font.h"
#include "FPad.h"
#include "menu.h"
#include "ff_utf8.h"
#include "diskio.h"
#include "Config.h"
#include "../../common/include/Metadata.h"
#include "luckystats.h"
#include "reports.h"
#include "reports/rep_core.h"
#include "luckystats/ls_core.h"
#include "update/upd_core.h"

extern u32 Shutdown;	/* menu.c */

#define STATE_FILE "reports.txt"
#define LINK_MS 15000		/* no connection, or a slow one: the next start tries again */
#define AUTO_BOOT_S 20
#define AUTO_FILES 3
#define ASKED_FILES 6
#define INDEX_MOST 0x4000	/* (of the kernel's reports.txt: its end) */
#define INDEX_SENT 4096

static RepState state;
static int state_known;

/* ---- the card ---- */

static void path_of(char *out, size_t size, const char *rel)
{
	snprintf(out, size, "%s:/slippwii/%s", GetRootDevice(), rel);
}

/* The end of a text file, at most `most` bytes: a string (upd_plat_free it), or NULL. */
static char *load_end(const char *rel, u32 most)
{
	char path[96], *text;
	UINT got = 0;
	u32 size;
	FIL f;
	path_of(path, sizeof(path), rel);
	if (f_open_char(&f, path, FA_READ | FA_OPEN_EXISTING) != FR_OK)
		return NULL;
	size = (u32)f_size(&f);
	text = upd_plat_alloc((size < most ? size : most) + 1);
	if (text && ((size > most && f_lseek(&f, size - most) != FR_OK) || f_read(&f, text, size < most ? size : most, &got) != FR_OK)) {
		upd_plat_free(text);
		text = NULL;
	}
	f_close(&f);
	if (text)
		text[got] = 0;
	return text;
}

static void state_save(void)
{
	char path[96], text[48];
	int n = rep_state_write(&state, text, sizeof(text));
	UINT wrote;
	FIL f;
	path_of(path, sizeof(path), "");
	path[strlen(path) - 1] = 0;
	f_mkdir_char(path);	/* (there already, most times) */
	path_of(path, sizeof(path), STATE_FILE);
	if (f_open_char(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
		return;
	f_write(&f, text, (UINT)n, &wrote);
	f_close(&f);
	FlushDevices();
}

/* The kernel's count of reports on this drive. */
static u32 newest_number(void)
{
	char *text = load_end("logs/number.txt", 15);
	u32 n = text ? (u32)strtoul(text, NULL, 10) : 0;
	upd_plat_free(text);
	return n;
}

static void state_load(void)
{
	char *text;
	u32 newest;
	if (state_known)
		return;
	state_known = 1;
	newest = newest_number();
	text = load_end(STATE_FILE, 100);
	if (!text || rep_state_read(text, &state) != 0) {
		/* The first start with this: what is on the card is from before it, and is not asked about */
		uint8_t random[32];
		upd_plat_entropy(random);
		rep_code_make(random, state.code);
		state.seen = newest;
		state_save();
	} else if (state.seen > newest) {	/* (the logs folder was deleted: the kernel counts from 1 again) */
		state.seen = 0;
		state_save();
	}
	upd_plat_free(text);
}

const char *Reports_Code(void)
{
	state_load();
	return state.code;
}

static int waiting(RepEntry *out, int problems, int max)
{
	char *text = load_end("logs/reports.txt", INDEX_MOST);
	int n = text ? rep_list(text, problems ? state.seen : 0, problems, out, max) : 0;
	upd_plat_free(text);
	return n;
}

static int read_at(void *f, uint32_t at, char *buf, uint32_t n)
{
	UINT got = 0;
	return f_lseek(f, at) == FR_OK && f_read(f, buf, n, &got) == FR_OK && got == n ? 0 : -1;
}

static int add(RepBody *b, const RepEntry *e, u32 room)
{
	char path[96], rel[48];
	int res;
	FIL f;
	snprintf(rel, sizeof(rel), "logs/%s", e->file);
	path_of(path, sizeof(path), rel);
	if (f_open_char(&f, path, FA_READ | FA_OPEN_EXISTING) != FR_OK)
		return 0;
	res = rep_add(b, e, (u32)f_size(&f), room, read_at, &f);
	f_close(&f);
	return res;
}

/* ---- the screen ---- */

static void say(int line, u32 color, const char *text)
{
	PrintFormat(DEFAULT_SIZE, color, MENU_POS_X, MENU_POS_Y + 20 * (5 + line), "%s", text);
}

static void frame(void)
{
	VIDEO_WaitVSync();
	FPAD_Update();
	if (Shutdown)
		LoaderShutdown();
}

/* A word for `seconds`, or until a button. 1: B. */
static int tell(u32 color, const char *text, const char *text2, int seconds)
{
	int i, back = 0;
	PrintBuildInfo();
	PrintButtonActions(NULL, "OK", NULL, NULL);
	PrintFormat(DEFAULT_SIZE, DARK_BLUE, MENU_POS_X, MENU_POS_Y + 20 * 3 + 10, "Problem Report");
	say(0, color, text);
	if (text2)
		say(1, BLACK, text2);
	GRRLIB_Render();
	ClearScreen();
	for (i = 0; i < seconds * 60; i++) {
		frame();
		if (i < 10)
			continue;
		if (FPAD_Cancel(0)) {
			back = 1;
			break;
		}
		if (FPAD_OK(0))
			break;
	}
	ClearScreen();
	return back;
}

enum { ALWAYS, ONCE, NO, NOTHING, BACK };	/* (NOTHING: no answer in time) */

/* `seconds`: how long it waits for an answer; 0: for ever. */
static int ask(int seconds)
{
	static const char *const answers[] = { "Yes, and always send reports", "Yes, just this once", "No" };
	int sel = ALWAYS, frames, i, redraw = 1, held = 0;
	char left[64];
	for (frames = 0; !seconds || frames < seconds * 60; frames++) {
		if (redraw || (seconds && frames % 60 == 0)) {
			PrintBuildInfo();
			PrintButtonActions(NULL, "Choose", "Not now", NULL);
			PrintFormat(DEFAULT_SIZE, DARK_BLUE, MENU_POS_X, MENU_POS_Y + 20 * 3 + 10, "Problem Report");
			say(0, BLACK, "SlippWii saved a report of a problem in your last session.");
			say(1, BLACK, "Send it to the developer to help get it fixed?");
			say(3, BLACK, "It has technical details about the console and match.");
			say(4, BLACK, "It never has your play key or your name.");
			for (i = 0; i < 3; i++)
				PrintFormat(DEFAULT_SIZE, BLACK, MENU_POS_X, MENU_POS_Y + 20 * (11 + i), "%s %s", i == sel ? ARROW_RIGHT : " ", answers[i]);
			say(10, BLACK, "You can change this any time in Settings.");
			if (seconds) {
				snprintf(left, sizeof(left), "Melee starts in %d s if you do not answer.", seconds - frames / 60);
				say(12, GRAY, left);
			}
			GRRLIB_Render();
			ClearScreen();
			redraw = 0;
		}
		frame();
		if (FPAD_Cancel(0))
			return BACK;
		if (frames < 60)
			continue;	/* (a press meant for the Homebrew Channel, or for Melee, answers nothing) */
		if (FPAD_OK(0))
			return sel;
		/* One answer a press. FPAD_Down(0) alone repeats every 2 frames while it is held, so a tap went
		 * from the first answer past "just this once" to "No" (1.10.0-beta.3's hand test, 2026-12-29). */
		i = FPAD_Down(1) ? 1 : FPAD_Up(1) ? -1 : 0;
		if (i && !held && sel + i >= ALWAYS && sel + i <= NO) {
			sel += i;
			redraw = 1;
		}
		held = i != 0;
	}
	return NOTHING;
}

/* ---- sending ---- */

/* The files of `list` in one report. 1 when B skipped it. */
static int send(const RepEntry *list, int count, int asked)
{
	RepEntry index = { 0, "reports.txt" };
	int i, files = 0, status = 0, res = LS_NET, skipped;
	char text[64];
	RepBody b;

	b.buf = upd_plat_alloc(REP_BODY_MAX);
	if (!b.buf)
		return 0;
	rep_begin(&b, state.code, SLIPPWII_VERSION, asked);
	/* (each may take its share of what the ones before it left) */
	for (i = 0; i < count; i++)
		files += add(&b, &list[i], (REP_BODY_MAX - INDEX_SENT - b.len) / (u32)(count - i));
	if (files) {
		add(&b, &index, INDEX_SENT);
		LuckyStats_Lend("Problem Report", asked ? "" : "Skip: it is sent the next time SlippWii starts.", LINK_MS);
		res = ls_plat_network();
		if (res == LS_OK) {
			ls_plat_progress(asked ? "Sending the logs" : "Sending the report", 0, 0);
			res = rep_send(&b, &status);
		}
		skipped = LuckyStats_Return();
	} else {
		skipped = 0;
	}
	upd_plat_free(b.buf);
	gprintf("report: %d files, %d, status %d\r\n", files, res, status);
	if (skipped)
		return 1;
	/* Dealt with: sent, turned down for good (too many today, or this version's are not wanted: asking at each
	 * start would not change it), or no longer there. Not when nobody answered, or the server had trouble. */
	if (!files || (res == LS_OK && status < 500)) {
		state.seen = newest_number();
		state_save();
	}
	if (!files)
		return asked ? tell(BLACK, "There are no logs on the card yet.", "Play until the problem happens, then try again.", 6) : 0;
	if (res == LS_OK && status == 200) {
		snprintf(text, sizeof(text), "Your report code: %s", state.code);
		return tell(BLACK, "Sent. Thank you!", text, asked ? 20 : 3);
	}
	if (res == LS_OK && status == 429)
		return tell(BLACK, "Enough reports were sent for today. Thank you!", NULL, 4);
	if (res == LS_OK)
		return tell(MAROON, "The report could not be taken now.", NULL, 4);
	return tell(MAROON, res == LS_CERT || res == LS_CLOCK ? "The connection was not trusted. Nothing was sent." :
		"No connection. Nothing was sent.", asked ? NULL : "SlippWii tries again the next time it starts.", 4);
}

/* ---- the entries ---- */

int Reports_Run(int auto_boot)
{
	u32 how = (ncfg->Config & NIN_CFG_SW_REPORTS_MASK) >> NIN_CFG_BIT_SW_REPORTS;
	RepEntry list[AUTO_FILES];
	int count;

	state_load();
	if (how == NIN_REPORTS_OFF || newest_number() <= state.seen || (count = waiting(list, 1, AUTO_FILES)) == 0)
		return 0;
	if (how != NIN_REPORTS_ALWAYS) {
		switch (ask(auto_boot ? AUTO_BOOT_S : 0)) {
		case ALWAYS:
			ncfg->Config = (ncfg->Config & ~NIN_CFG_SW_REPORTS_MASK) | (NIN_REPORTS_ALWAYS << NIN_CFG_BIT_SW_REPORTS);
			SaveNinCFG();
			break;
		case ONCE:
			break;
		case NO:
			state.seen = newest_number();
			state_save();
			return 0;
		case BACK:
			return 1;	/* (and the next start asks again) */
		default:
			return 0;
		}
	}
	return send(list, count, 0);
}

void Reports_SendNow(void)
{
	RepEntry list[ASKED_FILES + 1];
	char *text;
	int count, i;
	state_load();
	count = waiting(list + 1, 0, ASKED_FILES);
	text = load_end("logs/newest.txt", 200);
	/* (the Diagnostic Log's file is in reports.txt only when it has a problem in it) */
	if (text && rep_newest(text, &list[0]) == 0) {
		for (i = 1; i <= count && strcmp(list[i].file, list[0].file) != 0; i++)
			;
		if (i <= count)
			memmove(&list[i], &list[i + 1], (size_t)(count - i) * sizeof(list[0]));
		else
			count++;
	} else {
		memmove(list, list + 1, (size_t)count * sizeof(list[0]));
	}
	upd_plat_free(text);
	send(list, count, 1);
}

void Reports_Test(void)
{
	state_load();
	ask(8);
	Reports_SendNow();
}
