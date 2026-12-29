/* PC "fake Melee": drives the EXI device (so_exi) with the commands Slippi's
 * online codeset sends, at the console's 59.94 Hz, against the local test
 * tools: it logs in (0xB9), locks in and searches Slippi Direct (0xB5, 0xB4),
 * waits on the CSS (0xB3 every frame) until both players are ready, then
 * plays a game through 0xB0 and checks every opponent pad, then leaves
 * (0xBA). The opponent code is selftest_code in DIR's config.ini.
 *
 * With rollback=1 in config.ini (online_selftest.py pc --game --rollback LAG)
 * it plays as Slippi's online code does with the console savestate engine:
 * the engine's handshake (0xD9), then prediction, at most 7 frames ahead of
 * the opponent's inputs, and a rollback whenever a real input differs from
 * the prediction. It checks the kernel's side of that: the inputs it gives
 * for each frame, and that no rollback ever needs a frame older than the 7
 * Slippi keeps savestates for.
 *
 *   so_pc_game DIR FRAMES [TIMEOUT_S] [--any-pads]
 *
 * The fake Dolphin peer sends the self-test's pad pattern (so_test_pad), and
 * this sends it too, so both sides can check what they receive. --any-pads
 * skips that check (against so_pc_opponent, which plays scripted inputs).
 * SO_PC_VI_US in the environment sets the frame time (a real Wii runs Melee
 * at about 16667 us, a hair faster than 59.94 Hz).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "so_client.h"
#include "so_diag.h"
#include "so_exi.h"
#include "so_files.h"
#include "so_platform.h"
#include "so_selftest.h"
#include "so_text.h"
#include "so_util.h"
#include "pc.h"

char __slippi_online_stack_addr, __slippi_online_stack_size;
char __slippi_online_rx_stack_addr, __slippi_online_rx_stack_size;
char __slippi_online_done_stack_addr, __slippi_online_done_stack_size;
char __slippi_online_test_stack_addr, __slippi_online_test_stack_size;
char __slippi_online_diag_stack_addr, __slippi_online_diag_stack_size;

#define MSRB_SIZE 962
#define RXB_SIZE 297
#define BLOCK 0x256	/* the game info block in the MSRB */
#define FOX 0x02

static u8 msrb[MSRB_SIZE], rxb[RXB_SIZE];
static int failures;
static u64 next_vi_us;
static u32 vi_us = SO_FRAME_US;
static const char *data_dir;
static int check_pads = 1;
/* SO_PC_LOAD_MS=N: its load takes this much longer than the opponent's */
static u32 load_ms;

/* SO_PC_SLOW_EVERY=N: every Nth frame's work takes 1.3 refreshes, and a
 * refresh missed is lost, as on a console (Melee runs a frame a refresh) */
static u32 slow_every;

#define CHECK(cond, ...)                                  \
	do {                                              \
		if (!(cond)) {                            \
			printf("game: FAIL: " __VA_ARGS__); \
			printf("\n");                     \
			failures++;                       \
		}                                         \
	} while (0)

/* Waits for the next vertical interrupt (the game polls once per frame). */
static void wait_vi(void)
{
	u64 now = so_time_us();
	if (!next_vi_us || now > next_vi_us + 100000)
		next_vi_us = now;
	while (slow_every && next_vi_us < now) {
		next_vi_us += vi_us;	/* a missed refresh is gone, and the engine counts it (T_LOST) */
		so_set_ppc_word(0x1159F500 + 164, so_ppc_word(0x1159F500 + 164) + 1);
	}
	if (next_vi_us > now)
		so_sleep_us((u32)(next_vi_us - now));
	next_vi_us += vi_us;
}

/* One write and its read, acknowledged as EXI.c does it. */
static void command(const u8 *req, u32 len, u8 *out, u32 out_len)
{
	so_exi_write(req, len);
	so_exi_after_ack();
	if (out) {
		so_exi_read(out, out_len);
		so_exi_after_ack();
	}
}

static void simple(u8 cmd, u8 *out, u32 out_len)
{
	command(&cmd, 1, out, out_len);
}

static void match_state(void)
{
	simple(0xB3, msrb, MSRB_SIZE);
}

/* A game string as ASCII (full-width punctuation shown as '?'). */
static void game_text(const u8 *s, int n, char *out)
{
	int i = 0, o = 0;
	while (i < 2 * n + 1 && s[i]) {
		if (s[i] >= 0x80) {
			out[o++] = '?';
			i += 2;
		} else {
			out[o++] = (char)s[i++];
		}
	}
	out[o] = '\0';
}

static const char *state_name(u8 s)
{
	static const char *const names[] = { "idle", "initializing", "matchmaking", "opponent connecting",
		"connected", "error" };
	return s < 6 ? names[s] : "?";
}

/* 0xEF: [setting, opponents, each one's ping in ms (u16, 0xFFFF: none yet)] */
static void ping_display(u8 request, u8 *out)
{
	u8 req[2];
	req[0] = 0xEF;
	req[1] = request;
	command(req, 2, out, 8);
}

static int online_status(void)
{
	u8 osb[42], want[31], step[2], got, ping[8];
	int delay = so_client_config()->delay;
	simple(0xB9, osb, sizeof(osb));
	so_game_string(so_client_user()->display_name, 15, want);
	CHECK(osb[0] == 1, "0xB9: not logged in (%u)", osb[0]);
	CHECK(memcmp(osb + 1, want, 31) == 0, "0xB9: display name");
	/* The Online Play menu's Exit (Slippi's log-out command, 0xB7) and Update
	 * (0xB8) send the game back to the Homebrew Channel: the word the PPC
	 * reads at each retrace. Log-in (0xB6) does not. */
	so_set_ppc_word(SO_TEST_EXIT_WORD, 0);
	simple(0xB6, NULL, 0);
	CHECK(so_ppc_word(SO_TEST_EXIT_WORD) == 0, "0xB6: the exit word is %08x", (unsigned)so_ppc_word(SO_TEST_EXIT_WORD));
	simple(0xB7, NULL, 0);
	CHECK(so_ppc_word(SO_TEST_EXIT_WORD) == SO_TEST_EXIT, "0xB7: the exit word is %08x", (unsigned)so_ppc_word(SO_TEST_EXIT_WORD));
	so_set_ppc_word(SO_TEST_EXIT_WORD, 0);
	simple(0xB8, NULL, 0);
	CHECK(so_ppc_word(SO_TEST_EXIT_WORD) == SO_TEST_EXIT, "0xB8: the exit word is %08x", (unsigned)so_ppc_word(SO_TEST_EXIT_WORD));
	so_set_ppc_word(SO_TEST_EXIT_WORD, 0);
	/* The CSS's delay buttons (tools/css_delay/, 0xDC): read, +, - */
	step[0] = 0xDC;
	step[1] = 0;
	command(step, 2, &got, 1);
	CHECK(got == delay, "0xDC 0: delay %u, not %d", got, delay);
	step[1] = 1;
	command(step, 2, &got, 1);
	CHECK(got == (delay < 9 ? delay + 1 : 9), "0xDC +1: delay %u", got);
	step[1] = 0xFF;	/* -1 */
	command(step, 2, &got, 1);
	CHECK(so_client_config()->delay == delay && got == delay, "0xDC -1: the delay did not come back (%u)", got);
	/* The CSS's rumble switch (0xDB): read, off, on */
	step[0] = 0xDB;
	step[1] = 0xFF;
	command(step, 2, &got, 1);
	CHECK(got == 1, "0xDB read: rumble %u, want on by default", got);
	step[1] = 0;
	command(step, 2, &got, 1);
	CHECK(got == 0 && so_client_config()->rumble == 0, "0xDB 0: rumble still %u", got);
	step[1] = 1;
	command(step, 2, &got, 1);
	CHECK(got == 1 && so_client_config()->rumble == 1, "0xDB 1: rumble %u", got);
	/* The CSS's ping display switch (0xEF): read, off, on; no opponent yet */
	ping_display(0xFF, ping);
	CHECK(ping[0] == 1, "0xEF read: ping display %u, want on by default", ping[0]);
	CHECK(ping[1] == 0, "0xEF read: %u opponents before a search", ping[1]);
	ping_display(0, ping);
	CHECK(ping[0] == 0 && so_client_config()->ping_display == 0, "0xEF 0: ping display still %u", ping[0]);
	ping_display(1, ping);
	CHECK(ping[0] == 1 && so_client_config()->ping_display == 1, "0xEF 1: ping display %u", ping[0]);
	/* The CSS's line for a Ranked search waiting on the last set's uploads (0xE6): none before a search */
	step[0] = 0xE6;
	step[1] = 0;
	got = 0xAA;
	command(step, 2, &got, 1);
	CHECK(got == 0, "0xE6 before a search: %u", got);
	return osb[0] == 1 ? 0 : -1;
}

/* The menus' side commands, as a CSS session issues them. */
static void side_commands(void)
{
	u8 req[0x41], out[400];
	u32 len;
	int n;

	simple(0xBC, out, 4);	/* new seed: any value */
	simple(0xD5, out, 2);
	CHECK(out[0] == 1, "0xD5: delay answer %u", out[0]);
	simple(0xE3, out, 16);
	CHECK(out[0] ? out[1] <= 2 : out[1] == 1, "0xE3: rank hidden and not 'fetched'");

	/* Premade text: the logout dialog's "Are You Sure?". */
	req[0] = 0xE1;
	req[1] = SO_TEXT_LOGOUT;
	req[2] = 0;
	command(req, 3, out, 4);
	len = so_get_u32(out);
	CHECK(len == 35, "0xE1: logout text is %u bytes, not 35", (unsigned)len);
	req[0] = 0xE2;
	command(req, 3, out, len);
	n = so_premade_text(SO_TEXT_LOGOUT, 0, "", req, sizeof(req));
	CHECK(n == (int)len && memcmp(out, req, n) == 0, "0xE2: logout text");

	/* A file the device does not replace: length 0. */
	memset(req, 0, sizeof(req));
	req[0] = 0xD1;
	strcpy((char *)req + 1, "MnSlChr.usd");
	command(req, 0x41, out, 4);
	CHECK(so_get_u32(out) == 0, "0xD1: unexpected replacement file");
}

/* Reads DIR/rel whole; returns its length, or 0. */
static u32 load(const char *rel, u8 **data)
{
	char path[400];
	FILE *f;
	long n;
	snprintf(path, sizeof(path), "%s/%s", data_dir, rel);
	*data = NULL;
	if (!(f = fopen(path, "rb")))
		return 0;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	*data = malloc(n + 32);
	n = (long)fread(*data, 1, n, f);
	fclose(f);
	return (u32)n;
}

/* The codeset as served for `load`: the file's bytes, except that each C2
 * hook's last word is now a branch back to the instruction after the hook
 * (decoded here independently of so_gct_link). */
static void check_codeset(const u8 *got, const u8 *file, u32 len, u32 load)
{
	u32 off = 8, hooks = 0, i;
	u8 *expect = malloc(len);
	memcpy(expect, file, len);
	while (off + 8 <= len) {
		u32 word = so_get_u32(file + off), n = so_get_u32(file + off + 4), type = (word >> 24) & 0xFE;
		if ((word & 0xF0FFFFFF) == 0xF0000000 && n == 0)
			break;
		if (type == 0xC2) {
			u32 site = load + off + n * 8 + 4, insn = so_get_u32(got + off + n * 8 + 4);
			s32 disp = (s32)((insn & 0x03FFFFFC) << 6) >> 6;
			CHECK((insn & 0xFC000003) == 0x48000000 && site + (u32)disp == (0x80000000u | (word & 0x01FFFFFF)) + 4,
				"0xD4: hook at %08x does not branch back (%08x)", (unsigned)(0x80000000u | (word & 0x01FFFFFF)),
				(unsigned)insn);
			memcpy(expect + off + n * 8 + 4, got + off + n * 8 + 4, 4);
			hooks++;
			off += 8 + n * 8;
		} else {
			off += type == 0xC0 ? 8 + n * 8 : type == 0x06 ? 8 + ((n + 7) & ~7u) : type == 0x08 ? 16 : 8;
		}
	}
	for (i = 0; i < len && got[i] == expect[i]; i++)
		;
	CHECK(i == len, "0xD4: codeset byte %u differs", (unsigned)i);
	printf("game: codeset: %u hooks branch back correctly for a load at %08x\n", (unsigned)hooks, (unsigned)load);
	free(expect);
}

/* Slippi's bootloader (0xD3/0xD4) and a menu file load (0xD1/0xD2), when the
 * builder's files are in DIR. */
static void boot_and_files(void)
{
	u8 *gct, *file, *buf, req[0x41];
	u32 gct_len = load("netplay.gct", &gct), file_len = load("files/MnMaAll.usd", &file), len, padded;
	if (!gct_len || !file_len) {
		printf("game: no netplay.gct / files in %s; codeset and file loads not tested\n", data_dir);
		free(gct);
		free(file);
		return;
	}
	/* (the kernel serves netplay.gct with GameSetup's fixes appended: so_files.h) */
	{
		u8 *with = malloc(gct_len + SO_GCT_SETUP_FIX_SIZE);
		memcpy(with, gct, gct_len);
		gct_len = so_gct_append(with, gct_len, gct_len + SO_GCT_SETUP_FIX_SIZE, so_gct_setup_fix,
			SO_GCT_SETUP_FIX_SIZE);
		free(gct);
		gct = with;
	}
	/* The bootloader: the length, then the codeset into a 32-byte-rounded buffer. */
	req[0] = 0xD3;
	command(req, 1, (u8 *)&len, 4);
	len = so_get_u32((u8 *)&len);
	CHECK(len == gct_len, "0xD3: codeset length %u, want %u", (unsigned)len, (unsigned)gct_len);
	padded = (len + 31) & ~31u;
	buf = malloc(padded);
	req[0] = 0xD4;
	so_put_u32(req + 1, 0x80400000);
	command(req, 5, buf, padded);
	check_codeset(buf, gct, gct_len, 0x80400000);
	free(buf);

	/* A menu file: its length, then the file into the game's buffer. */
	memset(req, 0, sizeof(req));
	req[0] = 0xD1;
	strcpy((char *)req + 1, "MnMaAll.usd");
	command(req, 13, (u8 *)&len, 4);
	len = so_get_u32((u8 *)&len);
	CHECK(len == file_len, "0xD1: MnMaAll.usd is %u bytes, want %u", (unsigned)len, (unsigned)file_len);
	buf = malloc(file_len);
	req[0] = 0xD2;
	command(req, 13, buf, file_len);
	CHECK(memcmp(buf, file, file_len) == 0, "0xD2: MnMaAll.usd bytes differ");
	printf("game: codeset %u bytes and MnMaAll.usd %u bytes served intact\n", (unsigned)gct_len,
		(unsigned)file_len);
	free(buf);
	free(gct);
	free(file);
}

/* One 0xBE (the name entry's suggestions): the typed characters (Shift-JIS),
 * the shown suggestion's index, the scroll direction. Returns the answer's
 * "found" byte; *index the answer's index. */
static int suggest(const u8 *typed, int len, u32 *index, u8 dir, u8 *code_out)
{
	u8 req[32] = { 0xBE }, ans[30];
	int i;
	for (i = 0; i < len; i++) {
		req[1 + 3 * i] = typed[2 * i];
		req[2 + 3 * i] = typed[2 * i + 1];
	}
	req[0x19] = (u8)len;
	so_put_u32(req + 0x1A, *index);
	req[0x1E] = dir;
	req[0x1F] = 2;	/* Direct */
	command(req, sizeof(req), ans, sizeof(ans));
	*index = so_get_u32(ans + 0x1A);
	for (i = 0; i < 8; i++) {
		code_out[2 * i] = ans[1 + 3 * i];
		code_out[2 * i + 1] = ans[2 + 3 * i];
	}
	return ans[0];
}

/* The connect-code entry, as Slippi Dolphin answers it: the newest code shown
 * at once, and kept when a scroll finds nothing (pressing the scroll button
 * at either end once cleared it, and a sweep's autoplay then typed
 * "AAAAAAAA"). The history holds selftest_code alone here. */
static void name_entry(const char *code)
{
	u8 want[18], got[16], z[2] = { 0x82, 0x79 };	/* "Z" */
	int n = so_encode_connect_code(code, want, sizeof(want));
	u32 index = 0;
	CHECK(suggest(NULL, 0, &index, 3, got) == 1 && index == 0 && memcmp(got, want, n) == 0,
		"0xBE on opening: no suggestion of %s", code);
	CHECK(suggest(NULL, 0, &index, 2, got) == 1 && index == 0 && memcmp(got, want, n) == 0,
		"0xBE scrolling newer from the newest: the suggestion is gone");
	CHECK(suggest(NULL, 0, &index, 1, got) == 1 && index == 0 && memcmp(got, want, n) == 0,
		"0xBE scrolling older from the oldest: the suggestion is gone");
	if (want[0] != z[0] || want[1] != z[1])
		CHECK(suggest(z, 1, &index, 3, got) == 0 && got[0] == z[0] && got[1] == z[1],
			"0xBE with a typed letter no code starts with: not the typed text back");
}

/* CSS lock-in and search (FN_LOCK_IN_AND_SEARCH: 0xB5 then 0xB4). */
static int lock_in_and_search(const char *code)
{
	u8 pstb[10] = { 0xB5, 0, FOX, 0, 1, 0, 0, 3 /* SB_RAND */, 2 /* Direct */, 0 };
	u8 fmtb[20] = { 0xB4, 2 };
	int n = so_encode_connect_code(code, fmtb + 2, 18);
	if (n <= 0) {
		printf("game: selftest_code '%s' is not a connect code\n", code);
		return -1;
	}
	command(pstb, sizeof(pstb), NULL, 0);
	command(fmtb, sizeof(fmtb), NULL, 0);
	match_state();
	CHECK(msrb[0] >= 1, "0xB3 right after 0xB4: state %u, want >= 1", msrb[0]);
	return 0;
}

/* The CSS: 0xB3 every frame until both players are ready. */
static int wait_ready(u32 timeout_ms)
{
	u32 start = so_time_ms();
	u8 last = 0xFF, waits = 0, now, upw[2] = { 0xE6, 0 };
	int chatted = 0;
	for (;;) {
		wait_vi();
		command(upw, 2, &now, 1);	/* (the online CSS's line: tools/css_delay/) */
		if (now != waits) {
			printf("game: CSS: the upload wait %s\n", now ? "shown" : "cleared");
			waits = now;
		}
		match_state();
		if (msrb[0] != last) {
			printf("game: CSS state %s\n", state_name(msrb[0]));
			last = msrb[0];
		}
		if (msrb[0] == 5) {
			char error[256];
			game_text(msrb + 0x165, 120, error);
			printf("game: matchmaking error: %s\n", error);
			return -1;
		}
		if (msrb[0] == 4 && !chatted) {
			/* Quick chat: "ggs" shows once, as ours. */
			u8 cmtb[2] = { 0xBB, 0x88 };
			command(cmtb, 2, NULL, 0);
			match_state();
			CHECK(msrb[0x0A] == 0x88, "0xB3 after 0xBB: sent chat id 0x%02x", msrb[0x0A]);
			CHECK(msrb[0x0C] == msrb[0x03], "0xB3 after 0xBB: chat player %u, local %u", msrb[0x0C], msrb[0x03]);
			match_state();
			CHECK(msrb[0x0A] == 0, "0xB3: the sent chat id did not clear");
			chatted = 1;
		}
		if (msrb[0] == 4 && msrb[1] && msrb[2])
			return 0;
		if (so_time_ms() - start > timeout_ms) {
			printf("game: not ready after %u s (state %s, ready %u/%u)\n", (unsigned)(timeout_ms / 1000),
				state_name(msrb[0]), msrb[1], msrb[2]);
			return -1;
		}
	}
}

static void check_match(void)
{
	const u8 *b = msrb + BLOCK;
	char name[64], opp[64];
	u8 local = msrb[3], remote = msrb[4];
	u16 stage = so_get_u16(b + 0x0E);
	game_text(msrb + 0x0F, 15, name);
	game_text(msrb + 0x0AA, 15, opp);
	printf("game: ready: we are port %u (%s), opponent port %u (%s); stage 0x%02x, rng 0x%08x, delay %u\n",
		local + 1, name, remote + 1, opp, stage, (unsigned)so_get_u32(msrb + 5), msrb[9]);
	CHECK(local != remote && local < 2 && remote < 2, "ports %u/%u", local, remote);
	CHECK(b[0x60 + local * 0x24] == FOX, "our character in the block is 0x%02x", b[0x60 + local * 0x24]);
	CHECK(b[0x61 + 2 * 0x24] == 3 && b[0x61 + 3 * 0x24] == 3, "P3/P4 present in a 1v1");
	CHECK(stage != 0, "no stage");
	CHECK((b[0x02] & 0x08) == 0, "pause not allowed in Direct");
	CHECK(b[0x00] == 0x32 && b[0x03] == 0x4C && so_get_u32(b + 0x10) == 480, "mode/timer bytes");
	CHECK(msrb[9] >= 1 && msrb[9] <= 9, "delay %u", msrb[9]);
	CHECK(opp[0] != '\0', "no opponent name");
	CHECK(msrb[0x38E] != 0, "no match id");
}

typedef struct {
	u32 frames, skips, longest_skip_run, mismatches;
	u64 start_us, end_us;
} GameResult;

/* The game: one 0xB0 per frame; SKIP means the frame did not advance. */
static int play(int frames, GameResult *g)
{
	const u8 delay = msrb[9];
	u8 local_np, remote_np, txb[26], want[8];
	static const u8 zero[8];
	s32 frame = 1;
	u32 run = 0;

	so_client_lock();
	local_np = so_np_local_player_idx();
	remote_np = so_np_remote_player_idx(0);
	so_client_unlock();
	memset(g, 0, sizeof(*g));
	g->start_us = so_time_us();
	while (frame <= frames) {
		wait_vi();
		memset(txb, 0, sizeof(txb));
		txb[0] = 0xB0;
		so_put_u32(txb + 1, (u32)frame);
		so_put_u32(txb + 5, (u32)(frame - 1));
		so_put_u32(txb + 9, so_test_checksum(frame - 1));
		txb[13] = delay;
		/* The input for this frame, which the opponent uses at frame + delay. */
		so_test_pad(local_np, frame + delay, txb + 14);
		command(txb, sizeof(txb), rxb, RXB_SIZE);

		if (rxb[0] == 3) {
			printf("game: disconnected at frame %d\n", (int)frame);
			return -1;
		}
		CHECK(rxb[1] == 1, "0xB0: remote count %u", rxb[1]);
		if (rxb[0] == 2) {
			g->skips++;
			if (++run > g->longest_skip_run)
				g->longest_skip_run = run;
			continue;
		}
		run = 0;
		CHECK(rxb[0] == 1, "0xB0: result %u", rxb[0]);
		CHECK((s32)so_get_u32(rxb + 0x1A) == frame, "0xB0 frame %d: opponent frame %d", (int)frame,
			(int)so_get_u32(rxb + 0x1A));
		so_test_pad(remote_np, frame, want);
		if (check_pads && memcmp(rxb + 0x2A, want, 8) != 0 && !(frame <= 15 && memcmp(rxb + 0x2A, zero, 8) == 0)) {
			if (g->mismatches++ < 5)
				printf("game: frame %d: opponent pad is wrong\n", (int)frame);
		}
		/* The pad before it, one slot on. */
		if (check_pads && frame > 15) {
			so_test_pad(remote_np, frame - 1, want);
			CHECK(memcmp(rxb + 0x2A + 12, want, 8) == 0, "frame %d: previous pad", (int)frame);
		}
		g->frames++;
		frame++;
	}
	g->end_us = so_time_us();
	return 0;
}

/* ---- rollback (rollback=1) ------------------------------------------------ */

#define RB_MAX 7	/* ROLLBACK_MAX_FRAMES: Slippi's savestates */
#define RB_FRAMES 20000

typedef struct {
	u32 frames, skips, advances, predicted, rollbacks, deepest, wrong, too_deep;
	u64 start_us, end_us;
} RbResult;

/* The savestate engine's handshake (tools/rollback, EXI 0xD9 [version,
 * state]): starting, then ready. Sent before frame 1's poll, the order a slow
 * stage load can make on a Wii. */
static void engine_ready(void)
{
	u8 req[3] = { 0xD9, 1, 0 }, answer = 0;
	command(req, 3, &answer, 1);
	CHECK(answer == 1, "0xD9 0: the kernel does not want rollback (%u)", answer);
	req[2] = 1;
	command(req, 3, &answer, 1);
}

/* The game with prediction. used[f] is the opponent's input frame f ran
 * with, known[f] the real one once the kernel gives it (0xB0: the newest
 * frame it has, and up to 7 pads from there back, newest first). */
static int play_rollback(int frames, RbResult *g)
{
	static u8 used[RB_FRAMES][8], known[RB_FRAMES][8], have[RB_FRAMES];
	const u8 delay = msrb[9];
	u8 local_np, remote_np, txb[26], last[8];
	s32 frame = 1, confirmed = 0, f, k;
	int advance = 0, rolled_back = 0;

	if (frames >= RB_FRAMES)
		frames = RB_FRAMES - 1;
	so_client_lock();
	local_np = so_np_local_player_idx();
	remote_np = so_np_remote_player_idx(0);
	so_client_unlock();
	memset(g, 0, sizeof(*g));
	memset(have, 0, sizeof(have));
	memset(last, 0, sizeof(last));
	if (load_ms) {
		/* the opponent reaches its first frames: its pads, then ours ahead of the game */
		s32 head = 0;
		while (head < 1) {
			so_sleep_us(1000);
			so_client_lock();
			head = so_np_remote_head_frame(0);
			so_client_unlock();
		}
		so_sleep_us(load_ms * 1000);
	}
	engine_ready();
	g->start_us = so_time_us();
	while (frame <= frames) {
		s32 head, earliest = 0;
		if (!advance)
			wait_vi();	/* (advance: this frame runs in the last one's refresh) */
		advance = 0;
		if (rolled_back && frame > 120) {
			/* The engine, its retrace falling in the rollback: this frame's pad
			 * goes ahead of its 0xB0 (rollback.c, rb_early_pad). */
			memset(txb, 0, sizeof(txb));
			txb[0] = 0xE0;
			so_put_u32(txb + 1, (u32)frame);
			txb[13] = delay;
			so_test_pad(local_np, frame + delay, txb + 14);
			command(txb, sizeof(txb), NULL, 0);
		}
		rolled_back = 0;
		so_set_ppc_word(0x1159F500, (u32)frame - 1);	/* the engine's T_GAME_FRAMES */
		memset(txb, 0, sizeof(txb));
		txb[0] = 0xB0;
		so_put_u32(txb + 1, (u32)frame);
		so_put_u32(txb + 5, (u32)(confirmed < frame - 1 ? confirmed : frame - 1));	/* finalized */
		so_put_u32(txb + 9, so_test_checksum(confirmed < frame - 1 ? confirmed : frame - 1));
		txb[13] = delay;
		if (frame + delay >= 78)	/* (below it, TriggerSendInput clears them) */
			so_test_pad(local_np, frame + delay, txb + 14);
		command(txb, sizeof(txb), rxb, RXB_SIZE);
		if (rxb[0] == 3) {
			printf("game: disconnected at frame %d\n", (int)frame);
			return -1;
		}
		/* the opponent's inputs, newest first */
		head = (s32)so_get_u32(rxb + 0x1A);
		CHECK(head <= frame, "0xB0 frame %d: the opponent's frame %d is ahead", (int)frame, (int)head);
		for (k = 0; k < RB_MAX; k++) {
			f = head - k;
			if (f < 1 || f >= RB_FRAMES || f <= confirmed || have[f])
				continue;
			memcpy(known[f], rxb + 0x2A + k * 12, 8);
			have[f] = 1;
			if (f < frame && memcmp(known[f], used[f], 8) != 0 && (!earliest || f < earliest))
				earliest = f;
		}
		while (confirmed + 1 < RB_FRAMES && have[confirmed + 1])
			confirmed++;
		if (earliest) {
			/* a misprediction: load frame `earliest` and run to here again */
			u32 depth = (u32)(frame - earliest);
			rolled_back = 1;
			g->rollbacks++;
			if (depth > g->deepest)
				g->deepest = depth;
			if (depth > RB_MAX && g->too_deep++ < 5)
				printf("game: frame %d: a rollback to %d, beyond the %d savestates\n", (int)frame,
					(int)earliest, RB_MAX);
			for (f = earliest; f < frame; f++)
				memcpy(used[f], have[f] ? known[f] : (f > 1 ? used[f - 1] : last), 8);
		}
		if (rxb[0] == 2) {
			g->skips++;
			continue;
		}
		CHECK(rxb[0] == 1 || rxb[0] == 4, "0xB0: result %u", rxb[0]);
		CHECK(frame - confirmed <= RB_MAX + 1, "frame %d runs %d frames past the opponent's inputs",
			(int)frame, (int)(frame - confirmed));
		if (have[frame]) {
			memcpy(used[frame], known[frame], 8);
		} else {
			/* predict: the newest real input */
			memcpy(used[frame], head >= 1 && head < RB_FRAMES && have[head] ? known[head] : last, 8);
			g->predicted++;
		}
		if (have[frame] || (head >= 1 && head < RB_FRAMES && have[head]))
			memcpy(last, used[frame], 8);
		if (rxb[0] == 4) {
			g->advances++;
			advance = 1;
		}
		if (slow_every && frame % slow_every == 0)
			so_sleep_us(vi_us * 13 / 10);
		g->frames++;
		frame++;
	}
	g->end_us = so_time_us();
	/* every frame the game confirmed ran with the opponent's real input */
	for (f = 16; f <= confirmed && f < RB_FRAMES; f++) {
		u8 want[8];
		so_test_pad(remote_np, f, want);
		if (check_pads && (memcmp(known[f], want, 8) != 0 || memcmp(used[f], want, 8) != 0) && g->wrong++ < 5)
			printf("game: frame %d: the opponent's input is wrong\n", (int)f);
	}
	printf("game: rollback: %u frames confirmed of %u\n", (unsigned)confirmed, (unsigned)g->frames);
	return 0;
}

/* ---- Ranked (--ranked SPEC: a test build's, so_pc_ranked.exe) -------------------------------------
 * A set as Melee's Ranked scenes drive the device, less GameSetup's strikes (0xC0/0xC1: the kernel's
 * own tests have them): 0xB5/0xB4 in mode 0, the CSS's 0xB3 until both are ready, then each play:
 * 0xC4 game_setup_N (not on a tiebreak), 0xC4 game_start_N (likewise), the replay's Game Start into
 * the ring (as EXI.c writes it), the game's 0xB0s, its frames and Game End, its 0xBD; at the set's end
 * 0xC2, 0xBA, then 0xE4 and 0xE3 for the rank. SPEC: each play's winner by port, 1 or 2, or T a tie
 * (e.g. 1,1 / 2,1,1 / T,1,2,1). Each play's raw events are kept as DIR/ranked-G-T.raw for the driver
 * (tools/test_ranked_sets.py) to hold the uploads to. SO_PC_RANKED_EXIT=G: the kernel's exit in the
 * middle of play G (1-based); SO_PC_RANKED_PANIC=G: Melee's panic there (rk_panic); SO_PC_RANKED_LINGER_S:
 * how long the outbox and the uploads may take; SO_PC_RANKED_FRAMES: each game's frames (180; the match
 * quality rule judges from frame 270 on). A set that ends early (its opponent gone, or the match ended
 * for its quality) ends abnormal, and the next set of SPEC, if any, is searched for. */
static int rk_frames = 180;
#define RK_GS_MATCH_ID 0x2BE
#define RK_GS_GAME 0x2F1
#define RK_GS_TIEBREAK 0x2F5
static u8 rk_raw[0x2F9 + 13 + 2 * 60 * 0x35 + 7];

static void rk_status(u8 cmd, u8 value)
{
	u8 req[2];
	req[0] = cmd;
	req[1] = value;
	command(req, 2, NULL, 0);
}

static u32 rk_replay(u32 game, u32 tiebreak, u16 stage, int winner)
{
	static const u8 table[] = { 0x35, 10, 0x36, 0x02, 0xF8, 0x38, 0x00, 0x34, 0x39, 0x00, 0x06 };
	u32 n = 0, f, at;
	int port;
	memset(rk_raw, 0, sizeof(rk_raw));
	memcpy(rk_raw, table, sizeof(table));
	n = sizeof(table);
	at = n;
	rk_raw[at] = 0x36;
	so_put_u16(rk_raw + at + 0x13, stage);
	memcpy(rk_raw + at + RK_GS_MATCH_ID, msrb + 0x38E, 51);
	so_put_u32(rk_raw + at + RK_GS_GAME, game);
	so_put_u32(rk_raw + at + RK_GS_TIEBREAK, tiebreak);
	n += 0x2F9;
	so_pc_replay_write(rk_raw, n);	/* (the Game Start: the set's play begins) */
	at = n;
	for (f = 0; f < 60; f++) {
		for (port = 0; port < 2; port++) {
			u8 *e = rk_raw + n;
			e[0] = 0x38;
			so_put_u32(e + 1, (u32)(f - 123));
			e[5] = (u8)port;
			e[0x22] = (u8)(f == 59 && winner >= 0 && port != winner ? 0 : 1);	/* (stocks) */
			n += 0x35;
		}
	}
	rk_raw[n] = 0x39;
	rk_raw[n + 1] = winner < 0 ? 1 : 2;
	n += 7;
	so_pc_replay_write(rk_raw + at, n - at);
	return n;
}

static void rk_report(u32 game, u32 tiebreak, int winner)
{
	u8 bd[369];
	int i;
	memset(bd, 0, sizeof(bd));
	bd[0] = 0xBD;
	bd[1] = 0;	/* Ranked */
	so_put_u32(bd + 2, (u32)rk_frames);
	so_put_u32(bd + 6, game);
	so_put_u32(bd + 10, tiebreak);
	bd[14] = (u8)(s8)winner;
	bd[15] = winner < 0 ? 1 : 2;	/* (a tie by time, else stocks) */
	bd[16] = (u8)(s8)-1;
	for (i = 0; i < 4; i++) {
		u8 *p = bd + 21 + 9 * i;
		p[0] = i < 2 ? 0 : 3;
		p[1] = i < 2 ? (winner < 0 || winner == i ? 1 : 0) : 0;
	}
	memcpy(bd + 57, msrb + BLOCK, 369 - 57);
	command(bd, sizeof(bd), NULL, 0);
}

static void rk_save(u32 game, u32 tiebreak, u32 len)
{
	char path[400];
	FILE *f;
	snprintf(path, sizeof(path), "%s/ranked-%u-%u.raw", data_dir, (unsigned)game, (unsigned)tiebreak);
	f = fopen(path, "wb");
	if (f) {
		fwrite(rk_raw, 1, len, f);
		fclose(f);
	}
}

/* SO_PC_RANKED_AFTER=N: after a game's 0xBD, N more polls on (frames on from its last), as Melee's GAME! goes
 * on polling the device after the report. -1 if the device answers disconnected in them. */
static int rk_after(void)
{
	const u8 delay = msrb[9];
	u8 txb[26], local_np;
	s32 frame, n = getenv("SO_PC_RANKED_AFTER") ? atoi(getenv("SO_PC_RANKED_AFTER")) : 0;
	so_client_lock();
	local_np = so_np_local_player_idx();
	so_client_unlock();
	for (frame = rk_frames + 1; frame <= rk_frames + n; frame++) {
		wait_vi();
		memset(txb, 0, sizeof(txb));
		txb[0] = 0xB0;
		so_put_u32(txb + 1, (u32)frame);
		so_put_u32(txb + 5, (u32)(frame - 1));
		so_put_u32(txb + 9, so_test_checksum(frame - 1));
		txb[13] = delay;
		so_test_pad(local_np, frame + delay, txb + 14);
		command(txb, sizeof(txb), rxb, RXB_SIZE);
		if (rxb[0] == 3) {
			printf("game: disconnected after its report, at frame %d\n", (int)frame);
			return -1;
		}
	}
	return 0;
}

/* A byte of the game's MEM1 (the PowerPC's address), in the words the kernel reads */
static void mem1_put8(u32 at, u8 value)
{
	u32 w = (at & 0x01FFFFFCu), s = 24 - 8 * (at & 3);
	so_set_ppc_word(w, (so_ppc_word(w) & ~(0xFFu << s)) | (u32)value << s);
}

static void mem1_put32(u32 at, u32 value)
{
	u32 i;
	for (i = 0; i < 4; i++)
		mem1_put8(at + i, (u8)(value >> (24 - 8 * i)));
}

/* SO_PC_RANKED_PANIC=G: Melee's HSD_Panic (0xDA, tools/ppc/text_report.s) in the middle of play G, as in run
 * 20261215-165617-L3 (mpcoll.c:1193): in a rollback, frame 87 run again after the load of 86, up to 88. The
 * game's memory as Slippi's codes keep it (the ODB at 80F00000; its fields at Slippi's offsets, unaligned) and
 * the engine's events end with that load and the capture after it. */
static void rk_panic(void)
{
	u8 req[128];
	mem1_put32(0x80479D60u, 1210);	/* Melee's frame counter */
	mem1_put32(0x804D6CBCu, 0x80F00000u);	/* the ODB's address (r13 + OFST_R13_ODB_ADDR) */
	mem1_put32(0x80F00000u + 3, 87);	/* ODB_FRAME */
	mem1_put32(0x80F00000u + 2778, 85);	/* ODB_FINALIZED_FRAME */
	mem1_put32(0x80F00000u + 909, 86);	/* ODB_SAVESTATE_FRAME */
	mem1_put8(0x80F00000u + 223, 1);	/* ODB_ROLLBACK_IS_ACTIVE */
	mem1_put32(0x80F00000u + 225, 88);	/* ODB_ROLLBACK_END_FRAME */
	so_set_ppc_word(0x1159F100, 3);	/* the engine's events (T_EVENTS): C88, L86, C87 */
	so_set_ppc_word(0x1159F104, 0u << 30 | 88);
	so_set_ppc_word(0x1159F108, 1u << 30 | 86);
	so_set_ppc_word(0x1159F10C, 0u << 30 | 87);
	so_set_ppc_word(0x1159F500, 88);	/* T_GAME_FRAMES */
	memset(req, 0, sizeof(req));
	req[0] = 0xDA;
	req[1] = 1;	/* HSD_Panic */
	so_put_u32(req + 0x04, 1193);
	so_put_u32(req + 0x08, 0x80388260u);
	memcpy(req + 0x10, "mpcoll.c", 8);
	command(req, sizeof(req), NULL, 0);
}

static int rk_play(int frames)
{
	GameResult g;
	RbResult r;
	return so_client_config()->rollback ? play_rollback(frames, &r) : play(frames, &g);
}

static int play_no;

static int ranked_set(const char *spec, u32 timeout_ms, int last)
{
	u8 pstb[10] = { 0xB5, 0, FOX, 0, 1, 0, 0, 3 /* SB_RAND */, 0 /* Ranked */, 0 };
	u8 fmtb[20] = { 0xB4, 0 /* Ranked */ };
	u32 game = 1, tiebreak = 0, wins[2] = { 0, 0 }, len, linger_s = 30, waited;
	int exit_at = getenv("SO_PC_RANKED_EXIT") ? atoi(getenv("SO_PC_RANKED_EXIT")) : 0;
	int hang_at = getenv("SO_PC_RANKED_HANG") ? atoi(getenv("SO_PC_RANKED_HANG")) : 0;
	int panic_at = getenv("SO_PC_RANKED_PANIC") ? atoi(getenv("SO_PC_RANKED_PANIC")) : 0;
	const char *p = spec;
	if (getenv("SO_PC_RANKED_LINGER_S"))
		linger_s = (u32)atoi(getenv("SO_PC_RANKED_LINGER_S"));
	if (getenv("SO_PC_RANKED_FRAMES"))
		rk_frames = atoi(getenv("SO_PC_RANKED_FRAMES"));
	command(pstb, sizeof(pstb), NULL, 0);
	command(fmtb, sizeof(fmtb), NULL, 0);
	if (getenv("SO_PC_RANKED_CANCEL")) {
		/* the search called off at once (0xBA), then searched again */
		so_sleep_us(50000);
		simple(0xBA, NULL, 0);
		for (waited = 0; waited < 30; waited++) {
			match_state();
			if (msrb[0] == 0)
				break;
			so_sleep_us(100000);
		}
		CHECK(msrb[0] == 0, "0xBA in a Ranked search: state %s", state_name(msrb[0]));
		printf("game: Ranked: the search called off\n");
		so_sleep_us(3000000);
		command(pstb, sizeof(pstb), NULL, 0);
		command(fmtb, sizeof(fmtb), NULL, 0);
	}
	if (wait_ready(timeout_ms) < 0) {
		simple(0xBA, NULL, 0);
		return -1;
	}
	CHECK(strstr((const char *)msrb + 0x38E, "mode.ranked") != NULL, "a Ranked match's ID");
	printf("game: Ranked: a set against port %u\n", msrb[4] + 1);
	while (*p && *p != '|') {
		int winner = *p == 'T' ? -1 : *p - '1';
		u16 stage;
		play_no++;
		match_state();
		match_state();
		stage = so_get_u16(msrb + BLOCK + 0x0E);
		if (!tiebreak)
			rk_status(0xC4, (u8)(9 + game));	/* game_setup_N, from GameSetup's load */
		if (!tiebreak)
			rk_status(0xC4, (u8)(19 + game));	/* game_start_N, at StartMelee */
		len = rk_replay(game, tiebreak, stage, winner);
		rk_save(game, tiebreak, len);
		if (exit_at == play_no) {
			u64 t0;
			rk_play(rk_frames / 2);
			printf("game: Ranked: the kernel's exit in play %d\n", play_no);
			t0 = so_time_us();
			so_client_stop();
			printf("game: Ranked: exited in %u ms\n", (unsigned)((so_time_us() - t0) / 1000));
			so_client_close();
			return 0;
		}
		if (panic_at == play_no) {
			/* (Melee stops there, the console on: the outbox drains) */
			rk_play(rk_frames / 2);
			rk_panic();
			printf("game: Ranked: Melee panicked in play %d\n", play_no);
			so_sleep_us(linger_s * 1000000u);
			return 1;
		}
		if (hang_at == play_no) {
			/* the game's main thread stops (a hang): no command at all, the console on */
			rk_play(rk_frames / 2);
			printf("game: Ranked: hanging in play %d\n", play_no);
			so_sleep_us(8000000);
			printf("game: Ranked: the hang is over\n");
		}
		if (hang_at == play_no || rk_play(rk_frames) < 0) {
			/* (as Melee's Ranked scenes leave a set whose opponent is gone: its end, abnormal, then the
			 * connection cleaned up; the console stays on while the outbox drains) */
			printf("game: Ranked: play %d did not finish\n", play_no);
			rk_status(0xC2, 1);
			simple(0xBA, NULL, 0);
			if (!last) {
				so_sleep_us(2000000);	/* (back at the CSS) */
				return 1;
			}
			so_sleep_us(linger_s * 1000000u);
			return 1;
		}
		rk_report(game, tiebreak, winner);
		printf("game: Ranked: game %u tiebreak %u reported (winner %d)\n", (unsigned)game, (unsigned)tiebreak, winner);
		rk_after();
		if (winner < 0) {
			tiebreak++;
		} else {
			wins[winner]++;
			game++;
			tiebreak = 0;
		}
		p++;
		if (*p == ',')
			p++;
		so_sleep_us(500000);	/* (the results screen: the last pads acked) */
		if (wins[0] == 2 || wins[1] == 2)
			break;
	}
	rk_status(0xC2, 0);	/* the set's end, normal */
	simple(0xBA, NULL, 0);
	simple(0xE4, NULL, 0);	/* the rank's lookup */
	for (waited = 0; waited < linger_s * 10; waited++) {
		u8 e3[16];
		so_sleep_us(100000);
		simple(0xE3, e3, sizeof(e3));	/* (visibility, status: 0 fetching, 1 fetched, 2 error; ...) */
		if (e3[1] != 0) {
			printf("game: Ranked: E3 status %u, %u rating updates\n", e3[1], (unsigned)so_get_u32(e3 + 7));
			break;
		}
	}
	if (getenv("SO_PC_RANKED_THEN_UNRANKED")) {
		/* another mode's search at once (the last set's uploads perhaps still to make), then called off:
		 * Ranked's replay pool goes back to the disc cache (so_rkj_leave) */
		u8 un_pstb[10] = { 0xB5, 0, FOX, 0, 1, 0, 0, 3 /* SB_RAND */, 1 /* Unranked */, 0 };
		u8 un_fmtb[20] = { 0xB4, 1 /* Unranked */ };
		command(un_pstb, sizeof(un_pstb), NULL, 0);
		command(un_fmtb, sizeof(un_fmtb), NULL, 0);
		so_sleep_us(1500000);
		simple(0xBA, NULL, 0);
		printf("game: Ranked: an Unranked search after the set, called off\n");
	}
	/* the uploads, while the console is quiet (no polls); a next set's search waits for them */
	if (last)
		so_sleep_us(linger_s * 1000000u);
	printf("game: Ranked: %u-%u\n", (unsigned)wins[0], (unsigned)wins[1]);
	return 0;
}

int main(int argc, char **argv)
{
	GameResult g;
	SoExiStats stats;
	int frames, res;
	const char *ranked_spec = NULL;
	u32 timeout_ms;
	double secs;

	if (argc < 3) {
		fprintf(stderr, "usage: so_pc_game DIR FRAMES [TIMEOUT_S]\n");
		return 2;
	}
	setvbuf(stdout, NULL, _IONBF, 0);
	if (argc > 4 && !strcmp(argv[argc - 2], "--ranked")) {
		ranked_spec = argv[argc - 1];
		argc -= 2;
	}
	if (!strcmp(argv[argc - 1], "--any-pads")) {
		check_pads = 0;
		argc--;
	}
	frames = atoi(argv[2]);
	timeout_ms = (u32)(argc > 3 ? atoi(argv[3]) : 120) * 1000;
	so_pc_set_data_dir(argv[1]);
	data_dir = argv[1];
	if (getenv("SO_PC_VI_US"))
		vi_us = (u32)atoi(getenv("SO_PC_VI_US"));
	if (getenv("SO_PC_SLOW_EVERY"))
		slow_every = (u32)atoi(getenv("SO_PC_SLOW_EVERY"));
	if (getenv("SO_PC_LOAD_MS"))
		load_ms = (u32)atoi(getenv("SO_PC_LOAD_MS"));
	res = so_client_init();
	if (res < 0) {
		printf("so_client_init failed: %d\n", res);
		return 1;
	}
	if (so_client_config()->selftest) {
		printf("selftest=1 is set in %s/config.ini; the game test needs it off\n", argv[1]);
		return 1;
	}

	/* Start-up: the bootloader fetches the codeset; the menus load files. */
	boot_and_files();

	/* The main menu, then the online submenu. */
	simple(0xBA, NULL, 0);	/* every main-menu load */
	if (online_status() < 0)
		return 1;
	side_commands();
	match_state();
	CHECK(msrb[0] == 0, "0xB3 before searching: state %u", msrb[0]);
	if (ranked_spec) {
		/* sets one after the other in this boot, separated by '|' */
		const char *at = ranked_spec;
		res = 0;
		while (res >= 0 && at) {
			const char *bar = strchr(at, '|');
			res = ranked_set(at, timeout_ms, bar == NULL);	/* (1: ended early; the next set searched for) */
			at = bar ? bar + 1 : NULL;
		}
		printf("game: %s\n", failures || res ? "FAIL" : "PASS");
		return failures || res ? 1 : 0;
	}
	{
		/* SlippWii refuses Ranked (the menu hides it; this is the backstop) */
		u8 ranked[20] = { 0xB4, 0 /* Ranked */ };
		command(ranked, sizeof(ranked), NULL, 0);
		match_state();
		CHECK(msrb[0] == 5, "0xB4 Ranked: state %s, want error", state_name(msrb[0]));
		simple(0xBA, NULL, 0);
		match_state();
		CHECK(msrb[0] == 0, "0xBA after the Ranked refusal: state %s", state_name(msrb[0]));
	}

	name_entry(so_client_config()->selftest_code);
	if (lock_in_and_search(so_client_config()->selftest_code) < 0 || wait_ready(timeout_ms) < 0) {
		simple(0xBA, NULL, 0);
		return 1;
	}
	check_match();
	/* The scene change into the game asks twice in one frame. */
	match_state();
	match_state();

	if (so_client_config()->rollback) {
		RbResult r;
		res = play_rollback(frames, &r);
		so_exi_stats(&stats);
		secs = (double)((r.end_us ? r.end_us : so_time_us()) - r.start_us) / 1e6;
		printf("game: %u frames in %.2f s (%.2f fps), %u predicted, %u rollbacks (deepest %u), %u skipped polls, "
			"%u advances, %u wrong inputs\n", (unsigned)r.frames, secs, secs > 0 ? r.frames / secs : 0.0,
			(unsigned)r.predicted, (unsigned)r.rollbacks, (unsigned)r.deepest, (unsigned)r.skips,
			(unsigned)r.advances, (unsigned)r.wrong);
		CHECK(res == 0, "the game did not finish");
		CHECK(r.wrong == 0, "%u wrong inputs", (unsigned)r.wrong);
		CHECK(r.too_deep == 0, "%u rollbacks beyond Slippi's savestates", (unsigned)r.too_deep);
		CHECK(r.predicted > 0, "rollback=1, yet the game never predicted");
		printf("game: %u pads sent ahead of their frames, %u wrong\n", (unsigned)stats.early_pads,
			(unsigned)stats.early_wrong);
		CHECK(stats.early_pads > 0, "no pad went ahead though the game rolled back");
		CHECK(stats.early_wrong == 0, "%u pads sent ahead were wrong", (unsigned)stats.early_wrong);
		if (slow_every) {
			/* the refreshes its slow frames missed made up: in step with the
			 * clock, but for the polls it waited at the opponent's word and
			 * the first 2 s (no catching up yet, as in Dolphin) */
			u32 due = (u32)(secs * 1e6 / vi_us) - 120 / slow_every;
			printf("game: slow frames: %u frames run and %u waited of %u refreshes\n", (unsigned)r.frames,
				(unsigned)r.skips, (unsigned)due);
			CHECK(r.frames + r.skips + 6 >= due, "fell %d frames behind the clock",
				(int)(due - r.frames - r.skips));
		}
	} else {
		res = play(frames, &g);
		so_exi_stats(&stats);
	secs = (double)((g.end_us ? g.end_us : so_time_us()) - g.start_us) / 1e6;
	printf("game: %u frames in %.2f s (%.2f fps), %u skipped polls (longest run %u), %u wrong pads\n",
		(unsigned)g.frames, secs, secs > 0 ? g.frames / secs : 0.0, (unsigned)g.skips,
		(unsigned)g.longest_skip_run, (unsigned)g.mismatches);
	printf("game: exi: %u commands, %u reads, %u B0 polls, %u savestate requests, %u unknown\n",
		(unsigned)stats.commands, (unsigned)stats.reads, (unsigned)stats.b0_polls,
		(unsigned)stats.savestate_requests, (unsigned)stats.unknown);
		CHECK(res == 0, "the game did not finish");
		CHECK(g.mismatches == 0, "%u wrong pads", (unsigned)g.mismatches);
	}
	CHECK(stats.savestate_requests == 0 && stats.unknown == 0, "unexpected commands");

	/* Results screen, then back to the CSS: the opponent stays. */
	so_sleep_us(2000000);	/* let the last pads be acked */
	match_state();
	CHECK(msrb[0] == 4, "after the game: state %s", state_name(msrb[0]));
	CHECK(so_get_u16(msrb + BLOCK + 0x0E) != 0, "the last stage was not kept");
	{
		/* What the game's display reads: one opponent, the last pad's round
		 * trip (the fake peer is on this PC). */
		u8 ping[8];
		u16 ms;
		ping_display(0xFF, ping);
		ms = so_get_u16(ping + 2);
		printf("game: ping display: on %u, %u opponent(s), %u ms\n", ping[0], ping[1], ms);
		CHECK(ping[0] == 1 && ping[1] == 1, "0xEF in a match: on %u, %u opponents", ping[0], ping[1]);
		CHECK(ms != 0xFFFF && ms < 500, "0xEF in a match: ping %u ms", ms);
		CHECK(so_get_u16(ping + 4) == 0xFFFF && so_get_u16(ping + 6) == 0xFFFF, "0xEF: pings past the opponents");
	}
	{
		/* Delay changes while connected: the CSS's buttons step it, and the next
		 * game's match state carries it (Slippi reads it at each game's start). */
		const u8 before = msrb[9];
		const s8 way = before < 9 ? 1 : -1;
		u8 step[2], got;
		step[0] = 0xDC;
		step[1] = (u8)way;
		command(step, 2, &got, 1);
		CHECK(got == before + way, "0xDC connected: delay %u from %u", got, before);
		match_state();
		CHECK(msrb[0] == 4, "0xDC connected: the connection went (%s)", state_name(msrb[0]));
		CHECK(msrb[9] == got, "0xB3 connected: delay %u, the buttons set %u", msrb[9], got);
		step[1] = (u8)-way;
		command(step, 2, &got, 1);
		match_state();
		CHECK(msrb[0] == 4 && msrb[9] == before, "0xDC connected: the delay did not come back (%u)", msrb[9]);
		printf("game: delay changed while connected: %u -> %u -> %u\n", before, before + way, msrb[9]);
	}
	simple(0xBA, NULL, 0);
	match_state();
	CHECK(msrb[0] == 0, "0xB3 right after 0xBA: state %s", state_name(msrb[0]));
	so_sleep_us(500000);

	printf("game: %s\n", failures ? "FAIL" : "PASS");
	return failures ? 1 : 0;
}
