/* The EXI device's Ranked side (so_exi_ranked.c): 0xBF/0xC1/0xB3's Ranked bytes (task 12), the
 * set's events from 0xBD, 0xC2, 0xC4 and the replay's Game Start, and desync recovery (13), the
 * quality verdict, the stall boundary and a local stop (14), and 0xE3/0xE4 (15). Bytes are written
 * out by hand from Slippi Dolphin's EXI_DeviceSlippi.cpp and SlippiExiTypes.h (packed, big-endian). */
#include "test.h"
#include "so_exi_ranked.h"
#include "so_report.h"
#include "so_util.h"
#include "so_alloc.h"
#include <string.h>

#define MATCH_ID "mode.ranked-2026-12-13-abc"

static const u16 stages[] = { 0x2, 0x3, 0x8, 0x1C, 0x1F, 0x20 };

static void check_bytes(const u8 *got, const u8 *want, u32 len, const char *what)
{
	u32 i;
	test_checks++;
	for (i = 0; i < len; i++)
		if (got[i] != want[i]) {
			printf("  %s: byte %u is %02x, expected %02x\n", what, (unsigned)i, got[i], want[i]);
			test_failures++;
			return;
		}
}

static SoXr xr;

static void open_set(void)
{
	SoRankedAssign a;
	memset(&a, 0, sizeof(a));
	a.match_id = MATCH_ID;
	a.account_gen = 7;
	a.local_port = 1;
	a.is_host = 1;
	so_xr_init(&xr);
	CHECK_INT(so_xr_assign(&xr, &a), SO_RANKED_OK);
}

/* A replay write as SendGameInfo.asm makes it: 0x35 (0x36 and 0x39 sized), then the Game Start. */
static u32 game_info(u8 *buf, const char *id, u32 game, u32 tiebreak)
{
	const u32 gs = 0x300;
	memset(buf, 0, 8 + 1 + gs);
	buf[0] = 0x35;
	buf[1] = 7;
	buf[2] = 0x36;
	so_put_u16(buf + 3, gs);
	buf[5] = 0x39;
	so_put_u16(buf + 6, 4);
	buf[8] = 0x36;
	memcpy(buf + 8 + 0x2BE, id, strlen(id) < 51 ? strlen(id) : 51);	/* (0xB3's 51 bytes) */
	so_put_u32(buf + 8 + 0x2F1, game);
	so_put_u32(buf + 8 + 0x2F5, tiebreak);
	return 8 + 1 + gs;
}

/* 0xBD: mode, frames, game, tiebreak, winner, method, LRAS, synced seconds, four players, block */
static void bd(u8 *b, u8 mode, u32 game, u32 tiebreak, u8 method, u32 seconds)
{
	int i;
	memset(b, 0, SO_REPORT_BD_LEN);
	b[0] = 0xBD;
	b[1] = mode;
	so_put_u32(b + 2, 3600);
	so_put_u32(b + 6, game);
	so_put_u32(b + 10, tiebreak);
	b[14] = method == 7 ? 0xFF : 0;
	b[15] = method;
	b[16] = 0xFF;
	so_put_u32(b + 17, seconds);
	for (i = 0; i < 2; i++) {
		u8 *p = b + 21 + i * 9;
		p[1] = (u8)(3 - i);	/* stocks */
		p[6] = (u8)(2 + i);	/* synced stocks */
		so_put_u16(p + 7, (u16)(40 + i * 17));	/* synced percent */
	}
	b[57 + 0x0E + 1] = 0x1F;
}

static int pending(SoRankedEvent *evs, int max)
{
	SoRanked copy = xr.set;
	int n = 0;
	SoRankedEvent ev;
	while (n < max && so_ranked_next(&copy, &ev)) {
		evs[n++] = ev;
		so_ranked_done(&copy, copy.gen, ev.slot, SO_RANKED_SENT);
	}
	return n;
}

/* ---- task 12 ---------------------------------------------------------------------------------- */

static void test_bf(void)
{
	/* stage FD; P1 Sheik (0x13) colour 1, P2 Zelda (0x12) colour 1; P3/P4 unset */
	static const u8 good[SO_XR_BF_LEN] = { 0xBF, 0x00, 0x20, 1, 0x13, 1, 1, 0x12, 1, 0, 0, 0, 0, 0, 0 };
	SoSelections sel[2];
	SoSelections *const ord[2] = { &sel[0], &sel[1] };
	u8 bad[SO_XR_BF_LEN];
	int i;

	open_set();
	memset(sel, 0, sizeof(sel));
	sel[0].character_id = 2;	/* B5's picks */
	sel[0].character_color = 0;
	sel[0].stage_id = 0x1F;
	sel[0].is_stage_selected = 1;
	sel[0].team_id = 0;
	sel[1].character_id = 9;
	sel[1].player_idx = 1;
	CHECK_INT(so_xr_overlay(&xr, ord, 2), 0);	/* no 0xBF yet: nothing changes */
	CHECK_INT(sel[0].character_id, 2);

	CHECK_INT(so_xr_bf(&xr, good, stages, 6), 0);
	CHECK_INT(so_xr_overlay(&xr, ord, 2), 0);
	CHECK_INT(sel[0].character_id, 0x13);
	CHECK_INT(sel[0].character_color, 1);
	CHECK_INT(sel[0].stage_id, 0x20);
	CHECK_INT(sel[0].is_stage_selected, 1);	/* not the overlay's: Dolphin leaves it */
	CHECK_INT(sel[1].character_id, 0x12);
	CHECK_INT(sel[1].stage_id, 0x20);
	CHECK_INT(sel[1].is_stage_selected, 0);
	CHECK_INT(sel[1].player_idx, 1);

	/* kept for the next game's 0xB3s (Dolphin clears it only at the next 0xBF or 0xBA) */
	memset(sel, 0, sizeof(sel));
	CHECK_INT(so_xr_overlay(&xr, ord, 2), 0);
	CHECK_INT(sel[1].character_id, 0x12);
	/* the next 0xBF replaces it */
	memcpy(bad, good, sizeof(bad));
	bad[2] = 0x03;
	bad[4] = 0x02;
	CHECK_INT(so_xr_bf(&xr, bad, stages, 6), 0);
	CHECK_INT(so_xr_overlay(&xr, ord, 2), 0);
	CHECK_INT(sel[0].character_id, 2);
	CHECK_INT(sel[0].stage_id, 3);
	/* 0xBA clears it */
	CHECK_INT(so_xr_cleanup(&xr), SO_RANKED_OK);
	memset(sel, 0, sizeof(sel));
	CHECK_INT(so_xr_overlay(&xr, ord, 2), 0);
	CHECK_INT(sel[0].character_id, 0);

	/* refused: then the lobby ends at the next ready 0xB3 */
	for (i = 0; i < 6; i++) {
		memcpy(bad, good, sizeof(bad));
		switch (i) {
		case 0: bad[4] = 26; break;		/* a character of none of the 26 */
		case 1: bad[5] = 6; break;		/* a colour no character has */
		case 2: bad[2] = 0x21; break;		/* a stage the match does not have */
		case 3: bad[6] = 0; break;		/* P2 not set */
		case 4: bad[9] = 1; break;		/* P3 set: not a singles set */
		case 5: bad[3] = 0; break;		/* P1 not set */
		}
		open_set();
		CHECK_INT(so_xr_bf(&xr, bad, stages, 6), -1);
		CHECK_INT(so_xr_overlay(&xr, ord, 2), 1);
		/* a good one after it is taken again */
		CHECK_INT(so_xr_bf(&xr, good, stages, 6), 0);
		CHECK_INT(so_xr_overlay(&xr, ord, 2), 0);
	}
}

static void test_c1(void)
{
	SoGamePrepStep s = { 2, 0x14, 3, { 0x1F, 0x20 } };
	static const u8 found[SO_XR_C1_LEN] = { 1, 0, 0x14, 3, 0x1F, 0x20 };
	static const u8 none[SO_XR_C1_LEN] = { 0 };
	u8 out[8];
	memset(out, 0xAA, sizeof(out));
	so_xr_c1(SO_NP_PREP_FOUND, &s, out);
	check_bytes(out, found, SO_XR_C1_LEN, "0xC1 found");
	CHECK_INT(out[6], 0xAA);	/* six bytes, no more */
	memset(out, 0xAA, sizeof(out));
	so_xr_c1(SO_NP_PREP_WAIT, &s, out);
	check_bytes(out, none, SO_XR_C1_LEN, "0xC1 not yet");
	memset(out, 0xAA, sizeof(out));
	so_xr_c1(SO_NP_PREP_FAULT, &s, out);
	check_bytes(out, none, SO_XR_C1_LEN, "0xC1 after a fault");
}

static void test_rank_records(void)
{
	SoMatchResult m;
	u8 out[SO_XR_RANKS_LEN + 1];
	static const u8 p1[16] = { 0x44, 0xE6, 0x60, 0x00, 0, 0, 0, 12, 0x00, 0x05, 0xFF, 0xFF, 0x44, 0x9C, 0x40, 0x00 };
	static const u8 zero[32] = { 0 };
	memset(&m, 0, sizeof(m));
	m.player_count = 2;
	m.players[0].rank.rating = 0x44E66000;	/* 1843.0 */
	m.players[0].rank.update_count = 12;
	m.players[0].rank.global_placement = 5;
	m.players[0].rank.regional_placement = 65535;
	m.players[0].rank.mmr = 0x449C4000;	/* 1250.0 */
	memset(out, 0xAA, sizeof(out));
	so_xr_rank_records(out, &m);
	check_bytes(out, p1, 16, "rank record P1");
	check_bytes(out + 16, zero, 16, "rank record P2 (unranked)");
	check_bytes(out + 32, zero, 32, "rank records P3/P4");
	CHECK_INT(out[SO_XR_RANKS_LEN], 0xAA);
	so_xr_rank_records(out, NULL);
	check_bytes(out, zero, 32, "rank records without a match");
}

/* ---- task 13 ---------------------------------------------------------------------------------- */

static SoSyncedState synced(u32 game, u32 tiebreak, u32 seconds, u16 p1, u16 p2)
{
	SoSyncedState s;
	memset(&s, 0, sizeof(s));
	strcpy(s.match_id, MATCH_ID);
	s.game_index = game;
	s.tiebreak_index = tiebreak;
	s.seconds_remaining = seconds;
	s.stocks_remaining[0] = 2;
	s.stocks_remaining[1] = 3;
	s.current_health[0] = p1;
	s.current_health[1] = p2;
	return s;
}

/* The set's capture (so_ranked_upload.h) over a ring that never moves: what the EXI side gives it is
 * the BDs, in order, each one's ticket */
static u64 ring_cursor(void *ctx)
{
	(void)ctx;
	return 0x9000;
}

static SoRup *cap;

static void open_capture(void)
{
	static u8 arena[256 * 1024], ring_mem[0x10000], pool[0x10000];
	static SoRing ring;
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	cap = so_rup_new();
	CHECK(cap != NULL);
	if (!cap)
		return;
	memset(&ring, 0, sizeof(ring));
	ring.base = ring_mem;
	ring.size = sizeof(ring_mem);
	ring.guard = 0x1000;
	ring.cursor = ring_cursor;
	so_rup_begin_set(cap, &ring, MATCH_ID, SO_REP_CAPTURE, pool, sizeof(pool));
	so_xr_upload(&xr, cap);
}

/* the BDs the capture holds: drained once, counted */
static u32 cap_bds(void)
{
	SoRupStats st;
	while (so_rup_drain_step(cap))
		;
	so_rup_stats(cap, &st);
	return st.bds + st.bds_dropped;
}

static void test_set(void)
{
	static u8 buf[0x400];
	u8 b[SO_REPORT_BD_LEN];
	SoSyncedState sync;
	SoRankedEvent ev[24];
	int n;

	open_set();
	CHECK_INT(so_xr_ticket(&xr, 1, 0), -1);	/* (no capture yet) */
	open_capture();
	if (!cap)
		return;
	/* game 1: setup, the Game Start (and its C4, in either order), the report */
	CHECK_INT(so_xr_status(&xr, 10), SO_RANKED_OK);
	CHECK_INT(so_xr_game_info(&xr, buf, game_info(buf, MATCH_ID, 1, 0)), SO_RANKED_OK);
	CHECK_INT(so_xr_status(&xr, 20), SO_RANKED_OK);	/* game_start_1 queued, the play already open */
	bd(b, 0, 1, 0, 2, 0);
	CHECK_INT(so_xr_report(&xr, b, sizeof(b), &sync), SO_RANKED_OK);
	CHECK_INT(so_xr_report(&xr, b, sizeof(b), &sync), SO_RANKED_DUP);	/* once */
	CHECK_INT(so_xr_ticket(&xr, 1, 0), 0);	/* (the capture's first BD) */
	CHECK_INT(cap_bds(), 1);	/* (the repeat noted nothing) */

	/* game 2 ends by method 7: 0x86's values come from the report's synced fields */
	CHECK_INT(so_xr_status(&xr, 11), SO_RANKED_OK);
	CHECK_INT(so_xr_status(&xr, 21), SO_RANKED_OK);
	bd(b, 0, 2, 0, 7, 301);
	memset(&sync, 0xAA, sizeof(sync));
	CHECK_INT(so_xr_report(&xr, b, sizeof(b), &sync), SO_XR_SEND_SYNCED);
	CHECK_STR(sync.match_id, MATCH_ID);
	CHECK_INT(sync.game_index, 2);
	CHECK_INT(sync.tiebreak_index, 0);
	CHECK_INT(sync.seconds_remaining, 301);
	CHECK_INT(sync.stocks_remaining[0], 2);
	CHECK_INT(sync.stocks_remaining[1], 3);
	CHECK_INT(sync.stocks_remaining[2], 0);
	CHECK_INT(sync.current_health[0], 40);
	CHECK_INT(sync.current_health[1], 57);
	CHECK_INT(xr.set.state, SO_RANKED_RECOVERING);
	/* the same report again: no second 0x86 */
	CHECK_INT(so_xr_report(&xr, b, sizeof(b), &sync), SO_RANKED_DUP);

	/* its replay: a tiebreak, no C4: the Game Start opens it */
	CHECK_INT(so_xr_game_info(&xr, buf, game_info(buf, "mode.ranked-other", 2, 1)), SO_RANKED_STALE);
	bd(b, 0, 2, 1, 2, 0);
	CHECK_INT(so_xr_report(&xr, b, sizeof(b), &sync), SO_RANKED_ORDER);	/* no play open */
	CHECK_INT(so_xr_game_info(&xr, buf, game_info(buf, MATCH_ID, 2, 1)), SO_RANKED_OK);
	CHECK_INT(so_xr_report(&xr, b, sizeof(b), &sync), SO_RANKED_OK);
	CHECK_INT(so_xr_ticket(&xr, 2, 0), 1);
	CHECK_INT(so_xr_ticket(&xr, 2, 1), 2);

	/* game 3 and the end */
	CHECK_INT(so_xr_status(&xr, 12), SO_RANKED_OK);
	CHECK_INT(so_xr_game_info(&xr, buf, game_info(buf, MATCH_ID, 3, 0)), SO_RANKED_OK);
	bd(b, 0, 3, 0, 2, 0);
	CHECK_INT(so_xr_report(&xr, b, sizeof(b), &sync), SO_RANKED_OK);
	CHECK_INT(so_xr_ticket(&xr, 3, 0), 3);
	CHECK_INT(cap_bds(), 4);	/* one a game played: no repeat, no refusal noted */
	so_xr_upload(&xr, NULL);
	so_rup_free(cap);
	CHECK_INT(so_xr_set_complete(&xr, 0), SO_RANKED_OK);
	CHECK_INT(so_xr_cleanup(&xr), SO_RANKED_OK);
	CHECK_INT(so_xr_set_complete(&xr, 1), SO_RANKED_CONFLICT);	/* one terminal status */
	CHECK_INT(so_xr_local_stop(&xr), 0);	/* after the set: no abandoned */

	n = pending(ev, 24);
	CHECK_INT(n, 11);
	if (n == 11) {
		CHECK_STR(so_ranked_event_name(ev[0].kind), "connecting");
		CHECK_STR(so_ranked_event_name(ev[1].kind), "game_setup_1");
		CHECK_STR(so_ranked_event_name(ev[2].kind), "game_start_1");
		CHECK_INT(ev[3].kind, SO_RANKED_EV_GAME_REPORT);
		CHECK_INT(ev[3].game, 1);
		CHECK_STR(so_ranked_event_name(ev[4].kind), "game_setup_2");
		CHECK_STR(so_ranked_event_name(ev[5].kind), "game_start_2");
		CHECK_INT(ev[6].kind, SO_RANKED_EV_GAME_REPORT);
		CHECK_INT(ev[7].kind, SO_RANKED_EV_GAME_REPORT);
		CHECK_INT(ev[7].tiebreak, 1);
		CHECK_STR(so_ranked_event_name(ev[8].kind), "game_setup_3");
		/* (game 3's C4 never came: its Game Start opened the play, and no game_start_3 is made up) */
		CHECK_INT(ev[9].kind, SO_RANKED_EV_GAME_REPORT);
		CHECK_INT(ev[9].game, 3);
		CHECK_STR(so_ranked_event_name(ev[10].kind), "normal_completion");
	}
}

static void test_events_refused(void)
{
	static u8 buf[0x400];
	u8 b[SO_REPORT_BD_LEN];
	SoSyncedState sync;
	u32 len;

	/* no set: nothing is taken */
	so_xr_init(&xr);
	CHECK_INT(so_xr_status(&xr, 20), SO_RANKED_STALE);
	bd(b, 0, 1, 0, 2, 0);
	CHECK_INT(so_xr_report(&xr, b, sizeof(b), &sync), SO_RANKED_STALE);
	CHECK_INT(so_xr_set_complete(&xr, 0), SO_RANKED_STALE);
	CHECK_INT(so_xr_quality(&xr), 0);
	CHECK_INT(so_xr_local_stop(&xr), 0);
	CHECK_INT(so_xr_live(NULL), 0);
	CHECK_INT(so_xr_game_info(NULL, buf, 10), SO_RANKED_INVALID);

	open_set();
	/* another mode's report, a short one, a short Game Start */
	bd(b, 1, 1, 0, 2, 0);
	CHECK_INT(so_xr_report(&xr, b, sizeof(b), &sync), SO_RANKED_INVALID);
	bd(b, 0, 1, 0, 2, 0);
	CHECK_INT(so_xr_report(&xr, b, sizeof(b) - 1, &sync), SO_RANKED_INVALID);
	len = game_info(buf, MATCH_ID, 1, 0);
	CHECK_INT(so_xr_game_info(&xr, buf, len - 1), SO_RANKED_INVALID);
	buf[8] = 0x37;
	CHECK_INT(so_xr_game_info(&xr, buf, len), SO_RANKED_INVALID);
	/* a match ID that only starts like the set's */
	CHECK_INT(so_xr_game_info(&xr, buf, game_info(buf, MATCH_ID "x", 1, 0)), SO_RANKED_STALE);
	/* a report for a play that never started */
	CHECK_INT(so_xr_report(&xr, b, sizeof(b), &sync), SO_RANKED_ORDER);
	CHECK_INT(so_xr_ticket(&xr, 1, 0), -1);
	CHECK_INT(so_xr_ticket(&xr, 0, 0), -1);	/* (out of range) */
	CHECK_INT(so_xr_ticket(&xr, 4, 0), -1);
}

/* Desync recovery's boundaries as 0xB3 sees them (so_np_synced_merge, then the block): the merged
 * fighters and timer are the first frame's. */
static void test_recovery(void)
{
	SoSyncedState local = synced(2, 0, 300, 40, 57);
	SoSyncedSlot remote;
	SoDesyncRecovery rec;
	u8 block[0x138];
	int i;

	memset(block, 0, sizeof(block));
	so_put_u32(block + 0x10, 480);
	so_xr_recovery_block(block, NULL);	/* not recovering: Dolphin's defaults */
	for (i = 0; i < 4; i++) {
		CHECK_INT(block[0x62 + i * 0x24], 4);
		CHECK_INT(so_get_u16(block + 0x70 + i * 0x24), 0);
	}
	CHECK_INT(so_get_u32(block + 0x10), 480);

	/* the opponent's not here yet: waiting, defaults */
	memset(&remote, 0, sizeof(remote));
	so_np_synced_merge(&local, &remote, 1, &rec);
	CHECK_INT(rec.is_waiting, 1);
	so_xr_recovery_block(block, &rec);
	CHECK_INT(block[0x62], 4);

	/* one second apart: the more time; 25% apart: the lower percent */
	remote.valid = 1;
	remote.s = synced(2, 0, 301, 15, 82);
	so_np_synced_merge(&local, &remote, 1, &rec);
	CHECK_INT(rec.is_error, 0);
	CHECK_INT(rec.is_waiting, 0);
	so_xr_recovery_block(block, &rec);
	CHECK_INT(block[0x62], 2);
	CHECK_INT(block[0x62 + 0x24], 3);
	CHECK_INT(block[0x62 + 2 * 0x24], 0);
	CHECK_INT(so_get_u16(block + 0x70), 15);
	CHECK_INT(so_get_u16(block + 0x70 + 0x24), 57);
	CHECK_INT(so_get_u32(block + 0x10), 301);

	/* two seconds, 26%, or a stock apart: an error (the lobby ends) */
	remote.s = synced(2, 0, 302, 40, 57);
	so_np_synced_merge(&local, &remote, 1, &rec);
	CHECK_INT(rec.is_error, 1);
	remote.s = synced(2, 0, 300, 14, 57);
	so_np_synced_merge(&local, &remote, 1, &rec);
	CHECK_INT(rec.is_error, 1);
	remote.s = synced(2, 0, 300, 40, 57);
	remote.s.stocks_remaining[1] = 2;
	so_np_synced_merge(&local, &remote, 1, &rec);
	CHECK_INT(rec.is_error, 1);
	so_put_u32(block + 0x10, 480);
	so_xr_recovery_block(block, &rec);	/* (an error never reaches a block: defaults if it did) */
	CHECK_INT(block[0x62], 4);
	CHECK_INT(so_get_u32(block + 0x10), 480);

	/* the next game's 0xB3, no recovery: defaults again */
	so_xr_recovery_block(block, NULL);
	CHECK_INT(block[0x62 + 0x24], 4);
	CHECK_INT(so_get_u16(block + 0x70), 0);
}

/* ---- task 14 ---------------------------------------------------------------------------------- */

static void test_quality(void)
{
	static u8 buf[0x400];
	SoRankedEvent ev[24];
	int n, i, polls = 0;

	open_set();
	CHECK_INT(so_xr_quality(&xr), 1);	/* before a game: disconnect, but nothing queued */
	n = pending(ev, 24);
	CHECK_INT(n, 1);
	/* a tiebreak's play (no C4) */
	CHECK_INT(so_xr_game_info(&xr, buf, game_info(buf, MATCH_ID, 1, 0)), SO_RANKED_OK);
	{
		u8 b[SO_REPORT_BD_LEN];
		SoSyncedState s;
		bd(b, 0, 1, 0, 1, 0);
		b[14] = 0xFF;	/* a tie */
		CHECK_INT(so_xr_report(&xr, b, sizeof(b), &s), SO_RANKED_OK);
	}
	CHECK_INT(so_xr_game_info(&xr, buf, game_info(buf, MATCH_ID, 1, 1)), SO_RANKED_OK);
	CHECK_INT(so_xr_quality(&xr), 1);
	CHECK_INT(so_xr_quality(&xr), 1);	/* a second verdict: still one event */
	n = pending(ev, 24);
	for (i = 0; i < n; i++)
		polls += ev[i].kind == SO_RANKED_EV_POOR_PERFORMANCE;
	CHECK_INT(polls, 1);
	CHECK_INT(ev[n - 1].kind, SO_RANKED_EV_POOR_PERFORMANCE);
	CHECK_INT(ev[n - 1].tiebreak, 1);
	/* the connection cleaned up: nothing to end */
	CHECK_INT(so_xr_cleanup(&xr), SO_RANKED_OK);
	CHECK_INT(so_xr_quality(&xr), 0);
}

static void test_stall(void)
{
	int i, out = 0;
	open_set();
	so_xr_game_start(&xr);
	for (i = 0; i < SO_XR_STALL_PASSES; i++)
		out |= so_xr_stall(&xr, 1);
	CHECK_INT(out, 0);	/* 420 passes: still waited for */
	CHECK_INT(so_xr_stall(&xr, 1), 1);	/* the 421st: dropped */
	CHECK_INT(so_xr_stall(&xr, 1), 0);	/* (counted again from there) */
	/* a pass with the inputs in hand starts the count again: a spike alone never drops */
	for (i = 0; i < 400; i++)
		so_xr_stall(&xr, 1);
	so_xr_stall(&xr, 0);
	for (i = 0, out = 0; i < SO_XR_STALL_PASSES; i++)
		out |= so_xr_stall(&xr, 1);
	CHECK_INT(out, 0);
	so_xr_game_start(&xr);
	CHECK_INT(so_xr_stall(&xr, 1), 0);
}

static void test_local_stop(void)
{
	SoRankedEvent ev[24];
	int n;
	/* in a live set: abandoned once */
	open_set();
	CHECK_INT(so_xr_local_stop(&xr), 1);
	CHECK_INT(so_xr_local_stop(&xr), 0);
	n = pending(ev, 24);
	CHECK_INT(n, 2);
	CHECK_STR(so_ranked_event_name(ev[1].kind), "abandoned");
	CHECK_INT(so_xr_set_complete(&xr, 0), SO_RANKED_CONFLICT);	/* no completion after it */
	/* after 0xBA (the set is over for the device, as Dolphin's matchmaker): nothing */
	open_set();
	CHECK_INT(so_xr_cleanup(&xr), SO_RANKED_OK);
	CHECK_INT(so_xr_local_stop(&xr), 0);
	/* after the set's completion: nothing */
	open_set();
	CHECK_INT(so_xr_set_complete(&xr, 1), SO_RANKED_OK);
	CHECK_INT(so_xr_local_stop(&xr), 0);
	n = pending(ev, 24);
	CHECK_INT(n, 2);
	CHECK_STR(so_ranked_event_name(ev[1].kind), "abnormal_completion");
}

/* ---- task 15 ---------------------------------------------------------------------------------- */

static u32 sent_tag;
static char sent_id[SO_MATCH_ID_MAX];
static int send_stub(void *ctx, const char *match_id, u32 tag)
{
	(void)ctx;
	strcpy(sent_id, match_id);
	sent_tag = tag;
	return 0;
}

static void test_rank_hooks(void)
{
	u8 out[16];
	u8 want[16] = { 3, 1, 0, 0x44, 0xE6, 0x60, 0x00, 0, 0, 0, 12, 0, 0, 0, 0, 0 };
	want[2] = so_rank_tier(0x44E66000, 1, 0);	/* (1843.0, 12 updates: tiers are test_rank.c's) */
	so_xr_init(&xr);
	memset(out, 0xAA, sizeof(out));
	CHECK_INT(so_xr_e3(&xr, out, sizeof(out)), 0);	/* not armed: so_exi answers as before */
	CHECK_INT(out[0], 0xAA);
	CHECK_INT(so_xr_e3(NULL, out, sizeof(out)), 0);
	CHECK_INT(so_xr_fetch_rank(&xr, 0), SO_RANK_STALE);	/* no set */

	open_set();
	so_rank_reset(&xr.rank, 7, send_stub, NULL);	/* task 16 arms it for the account */
	CHECK_INT(so_rank_load(&xr.rank, 7, 0x44E66000, 12, 0, 0), 0);
	CHECK_INT(so_xr_e3(&xr, out, sizeof(out)), 1);
	check_bytes(out, want, 16, "0xE3");
	sent_tag = 0;
	CHECK_INT(so_xr_fetch_rank(&xr, 1000), 0);
	CHECK(sent_tag != 0);
	CHECK_STR(sent_id, MATCH_ID);
	CHECK_INT(xr.rank.status, SO_RANK_FETCHING);
	CHECK_INT(so_xr_e3(&xr, out, sizeof(out)), 1);
	CHECK_INT(out[1], SO_RANK_FETCHING);
	/* another account's rank state: the lookup is refused */
	so_rank_reset(&xr.rank, 8, send_stub, NULL);
	CHECK_INT(so_xr_fetch_rank(&xr, 2000), SO_RANK_STALE);
}

/* An ID of 51 bytes or more (Dolphin's resize(51)): the Game Start's 51 bytes, all of them, open the
 * play; one cut to 50 with a NUL, or differing in the 51st, is another set's */
static void test_long_id(void)
{
	static const char longer[] = "mode.ranked-2026-12-13T21:05:03.123456789Z-0123456789abcdef";
	static u8 buf[0x400];
	char cut[51], other[sizeof(longer)];
	SoRankedAssign a;
	memset(&a, 0, sizeof(a));
	a.match_id = longer;
	a.account_gen = 7;
	a.local_port = 1;
	a.is_host = 1;
	so_xr_init(&xr);
	CHECK_INT(so_xr_assign(&xr, &a), SO_RANKED_OK);
	memcpy(cut, longer, 50);
	cut[50] = 0;
	memcpy(other, longer, sizeof(longer));
	other[50] = 'X';
	CHECK_INT(so_xr_game_info(&xr, buf, game_info(buf, cut, 1, 0)), SO_RANKED_STALE);
	CHECK_INT(so_xr_game_info(&xr, buf, game_info(buf, other, 1, 0)), SO_RANKED_STALE);
	CHECK_INT(so_xr_game_info(&xr, buf, game_info(buf, longer, 1, 0)), SO_RANKED_OK);
	CHECK_INT((int)strlen(xr.set.match_id), (int)sizeof(longer) - 1);	/* (the set keeps it whole) */
}

static SoGamePrepStep step(u8 idx, u8 chr, u8 color, u8 s0, u8 s1)
{
	SoGamePrepStep s;
	s.step_idx = idx;
	s.char_selection = chr;
	s.char_color_selection = color;
	s.stage_selections[0] = s0;
	s.stage_selections[1] = s1;
	return s;
}

/* An opponent's setup step against GameSetup.c's (a8623c8): its kind, its owner, legal values */
static void test_steps(void)
{
	SoGamePrepStep s;
	const int n = (int)(sizeof(stages) / sizeof(stages[0]));
	so_xr_init(&xr);
	s = step(1, 9, 0, 0, 0);
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 0);	/* no set */
	open_set();
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 0);	/* no game_setup yet */

	/* game 1, striking: 0 colour (p1), 1 colour (p2), 2 strike (p1), 3 two strikes (p2), 4 strike (p1) */
	CHECK_INT(so_xr_status(&xr, 10), SO_RANKED_OK);
	s = step(1, 9, 4, 0, 0);	/* Marth, his fifth colour */
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 1);
	s = step(1, 9, 5, 0, 0);	/* Marth has 5 */
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 0);
	s = step(1, 0, 5, 0, 0);	/* Falcon has 6 */
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 1);
	s = step(1, 26, 0, 0, 0);	/* no 27th character */
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 0);
	s = step(1, 2, 0, 0, 0);
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 0);	/* step 1 is player 2's, not player 1's */
	s = step(3, 0, 0, 0x1F, 0x2);
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 1);
	s = step(3, 0, 0, 0x1F, 0x4);	/* the second strike: no stage of the list */
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 0);
	s = step(2, 0, 0, 0x20, 0x99);	/* one strike: the second byte is not read */
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 1);
	s = step(4, 0, 0, 0x7, 0);
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 0);
	s = step(5, 0, 0, 0x20, 0);	/* striking has 5 steps */
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 0);

	/* game 2, counterpicking: 0 ban (winner), 1 stage (loser), 2 character (winner), 3 (loser) */
	(void)so_xr_status(&xr, 11);	/* (out of the outbox's order here, no report: the game's phase still moves) */
	s = step(1, 0, 0, 0x8, 0);
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 1);	/* the opponent lost game 1: steps 1 and 3 */
	s = step(3, 20, 3, 0, 0);
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 1);
	s = step(2, 20, 3, 0, 0);	/* and never the winner's */
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 0);
	s = step(3, 20, 4, 0, 0);	/* Falco has 4 colours */
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 0);
	s = step(4, 20, 0, 0, 0);
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 0);
	/* game 3: the sides start again (the other player may have won game 2) */
	(void)so_xr_status(&xr, 12);
	s = step(0, 0, 0, 0x1C, 0);
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 1);
	s = step(0, 0, 0, 0x1D, 0);	/* no stage of the list */
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 0);
	s = step(1, 0, 0, 0x1C, 0);
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 0);

	/* a stage this setup struck or banned (ours through 0xC0, the opponent's through 0xC1) is gone */
	open_set();
	CHECK_INT(so_xr_step_ok(&xr, &s, 0, stages, n), 0);	/* (a new set: no game_setup yet) */
	CHECK_INT(so_xr_status(&xr, 10), SO_RANKED_OK);
	s = step(2, 0, 0, 0x20, 0);
	so_xr_local_step(&xr, &s);	/* we are player 1: our first strike */
	s = step(3, 0, 0, 0x20, 0x1F);
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 0);
	s = step(3, 0, 0, 0x1F, 0x1F);	/* one stage twice */
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 0);
	s = step(3, 0, 0, 0x1F, 0x2);
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 1);
	CHECK_INT(xr.removed_n, 3);
	(void)so_xr_status(&xr, 11);	/* game 2: we won game 1 and ban first */
	CHECK_INT(xr.removed_n, 0);
	s = step(0, 0, 0, 0x8, 0);
	so_xr_local_step(&xr, &s);
	s = step(1, 0, 0, 0x8, 0);	/* the banned stage */
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 0);
	s = step(1, 0, 0, 0x20, 0);	/* game 1's strikes are game 1's */
	CHECK_INT(so_xr_step_ok(&xr, &s, 1, stages, n), 1);
	s = step(2, 9, 0, 0, 0);
	so_xr_local_step(&xr, &s);	/* (a character step removes nothing) */
	CHECK_INT(xr.removed_n, 1);
}

void test_exi_ranked(void)
{
	RUN(test_bf);
	RUN(test_c1);
	RUN(test_rank_records);
	RUN(test_set);
	RUN(test_events_refused);
	RUN(test_long_id);
	RUN(test_steps);
	RUN(test_recovery);
	RUN(test_quality);
	RUN(test_stall);
	RUN(test_local_stop);
	RUN(test_rank_hooks);
}
