/* The Ranked set lifecycle and outbox (so_ranked.c): whole sets replayed as
 * Melee and the matchmaker would drive them, each checked for exactly the
 * events it must queue, in order, and an outbox that drains in a bounded
 * number of steps. */
#include "test.h"
#include "so_ranked.h"
#include <string.h>

static SoRanked r;	/* ~5.8 KB: off the stack */

#define MATCH_ID "mode.ranked-2026-12-12T00:00:00.00000000000-test"

static u32 assign_ok(u32 account_gen)
{
	SoRankedAssign a;
	u32 gen = 0;
	memset(&a, 0, sizeof(a));
	a.match_id = MATCH_ID;
	a.account_gen = account_gen;
	a.local_port = 1;
	a.is_host = 1;
	CHECK_INT(so_ranked_assign(&r, &a, &gen), SO_RANKED_OK);
	CHECK(gen != 0);
	return gen;
}

/* A 0xBD as Melee writes it; `winner` is never read by the module. */
static void make_bd(u8 *bd, u32 game, u32 tiebreak, u8 method, s8 winner)
{
	memset(bd, 0, SO_RANKED_BD_LEN);
	bd[0] = 0xBD;
	bd[1] = 0;	/* Ranked */
	bd[6] = game >> 24; bd[7] = game >> 16; bd[8] = game >> 8; bd[9] = game;
	bd[10] = tiebreak >> 24; bd[11] = tiebreak >> 16; bd[12] = tiebreak >> 8; bd[13] = tiebreak;
	bd[14] = (u8)winner;
	bd[15] = method;
	bd[57 + 0x0E + 1] = 31;	/* a stage, so reports differ from zeros */
}

static int report(u32 gen, u32 game, u32 tiebreak, u8 method, s8 winner)
{
	u8 bd[SO_RANKED_BD_LEN];
	make_bd(bd, game, tiebreak, method, winner);
	return so_ranked_on_report(&r, gen, bd, sizeof(bd));
}

/* Drains the outbox, all delivered, into "a,b,..." (game reports as "report_G.T").
 * Returns the number of events; fails if it does not end within the slots. */
static int drain(char *out, int size)
{
	SoRankedEvent ev;
	int n = 0, len = 0;
	out[0] = 0;
	while (so_ranked_next(&r, &ev)) {
		char item[32];
		const char *name = so_ranked_event_name(ev.kind);
		if (n++ > SO_RANKED_SLOTS) {
			CHECK(!"outbox does not drain");
			break;
		}
		if (name)
			snprintf(item, sizeof(item), "%s", name);
		else
			snprintf(item, sizeof(item), "report_%u.%u", ev.game, ev.tiebreak);
		CHECK(ev.match_id == r.match_id);
		CHECK((ev.report != NULL) == (ev.kind == SO_RANKED_EV_GAME_REPORT));
		if (ev.report) {
			CHECK_INT(ev.report[0], 0xBD);
			CHECK_INT(ev.report[9], ev.game);
			CHECK_INT(ev.report[13], ev.tiebreak);
		}
		len += snprintf(out + len, size - len, "%s%s", n > 1 ? "," : "", item);
		CHECK_INT(so_ranked_done(&r, ev.gen, ev.slot, SO_RANKED_SENT), SO_RANKED_OK);
	}
	return n;
}

static void expect(const char *events, int count)
{
	char got[1024];
	CHECK_INT(drain(got, sizeof(got)), count);
	CHECK_STR(got, events);
}

/* setup and start of game N's first play, through 0xC4 as Melee sends them */
static void begin_game(u32 gen, u8 game)
{
	CHECK_INT(so_ranked_on_status(&r, gen, (u8)(9 + game)), SO_RANKED_OK);
	CHECK_INT(r.state, SO_RANKED_PREPARING);
	CHECK_INT(so_ranked_on_status(&r, gen, (u8)(19 + game)), SO_RANKED_OK);
	CHECK_INT(r.state, SO_RANKED_PLAYING);
}

static void test_ranked_names(void)
{
	CHECK_STR(so_ranked_event_name(SO_RANKED_EV_CONNECTING), "connecting");
	CHECK_STR(so_ranked_event_name(SO_RANKED_EV_GAME_SETUP_1), "game_setup_1");
	CHECK_STR(so_ranked_event_name(SO_RANKED_EV_GAME_SETUP_1 + 2), "game_setup_3");
	CHECK_STR(so_ranked_event_name(SO_RANKED_EV_GAME_START_1), "game_start_1");
	CHECK_STR(so_ranked_event_name(SO_RANKED_EV_GAME_START_1 + 2), "game_start_3");
	CHECK_STR(so_ranked_event_name(SO_RANKED_EV_POOR_PERFORMANCE), "poor_performance");
	CHECK_STR(so_ranked_event_name(SO_RANKED_EV_NORMAL_COMPLETION), "normal_completion");
	CHECK_STR(so_ranked_event_name(SO_RANKED_EV_ABNORMAL_COMPLETION), "abnormal_completion");
	CHECK_STR(so_ranked_event_name(SO_RANKED_EV_ABANDONED), "abandoned");
	CHECK(so_ranked_event_name(SO_RANKED_EV_GAME_REPORT) == NULL);
	CHECK(so_ranked_event_name(200) == NULL);
	CHECK_INT(SO_RANKED_SLOTS, 24);
}

static void test_ranked_2_0(void)
{
	u32 gen;
	so_ranked_init(&r);
	CHECK(so_ranked_can_search(&r));
	gen = assign_ok(1);
	CHECK(!so_ranked_can_search(&r));
	CHECK_STR(r.match_id, MATCH_ID);
	begin_game(gen, 1);
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_OK);
	CHECK_INT(r.state, SO_RANKED_RESOLVING);
	begin_game(gen, 2);
	CHECK_INT(report(gen, 2, 0, 2, 0), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 0), SO_RANKED_OK);
	CHECK_INT(r.state, SO_RANKED_CLOSED);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_OK);
	CHECK(!so_ranked_can_search(&r));	/* not until delivered */
	expect("connecting,game_setup_1,game_start_1,report_1.0,game_setup_2,game_start_2,report_2.0,"
	       "normal_completion", 8);
	CHECK(so_ranked_can_search(&r));
}

static void test_ranked_2_1(void)
{
	u32 gen;
	so_ranked_init(&r);
	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_OK);
	begin_game(gen, 2);
	CHECK_INT(report(gen, 2, 0, 1, 1), SO_RANKED_OK);	/* a timeout, the other port won */
	begin_game(gen, 3);
	CHECK_INT(report(gen, 3, 0, 2, 1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 0), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_OK);
	expect("connecting,game_setup_1,game_start_1,report_1.0,game_setup_2,game_start_2,report_2.0,"
	       "game_setup_3,game_start_3,report_3.0,normal_completion", 11);
	/* the set is over (a fourth game is invalid anyway: test_ranked_order_and_invalid) */
	CHECK_INT(so_ranked_on_status(&r, gen, 13), SO_RANKED_OVER);
}

/* The worst set: every game played five times (tiebreaks 0..4), a quality
 * verdict, and the tiebreak limit's cleanup. Every slot is used once. */
static void test_ranked_ties_through_cap(void)
{
	u32 gen, g, t;
	so_ranked_init(&r);
	gen = assign_ok(1);
	for (g = 1; g <= 3; g++) {
		begin_game(gen, (u8)g);
		for (t = 0; t < SO_RANKED_PLAYS_PER_GAME; t++) {
			if (t > 0) {
				/* a tiebreak's report alone is not taken: it must be seen starting */
				CHECK_INT(report(gen, g, t, 2, -1), SO_RANKED_ORDER);
				CHECK_INT(so_ranked_on_game_start(&r, gen, g, t), SO_RANKED_OK);
				CHECK_INT(r.state, SO_RANKED_PLAYING);
				/* no 0xC4 on a tiebreak: a repeat start of the game is a duplicate */
				CHECK_INT(so_ranked_on_status(&r, gen, (u8)(19 + g)), SO_RANKED_DUP);
			}
			if (g == 3 && t == 4)
				CHECK_INT(so_ranked_on_poor_performance(&r, gen), SO_RANKED_OK);
			/* ties (method 2, -1); the last play of games 1 and 2 decisive; a
			 * desync-recovery exit in the middle */
			CHECK_INT(report(gen, g, t, t == 2 ? 7 : 2, (t == 4 && g < 3) ? 0 : -1), SO_RANKED_OK);
			CHECK_INT(r.state, t == 2 ? SO_RANKED_RECOVERING : SO_RANKED_RESOLVING);
		}
		/* a sixth play cannot be reported or started */
		CHECK_INT(report(gen, g, 5, 2, -1), SO_RANKED_INVALID);
		CHECK_INT(so_ranked_on_game_start(&r, gen, g, 5), SO_RANKED_INVALID);
	}
	/* GameSetup's tiebreak limit: 0xBA first, then abnormal completion */
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_DUP);	/* GamePrepSceneDecide's repeat */
	CHECK_INT(report(gen, 4, 0, 2, 0), SO_RANKED_INVALID);
	expect("connecting,game_setup_1,game_start_1,"
	       "report_1.0,report_1.1,report_1.2,report_1.3,report_1.4,"
	       "game_setup_2,game_start_2,"
	       "report_2.0,report_2.1,report_2.2,report_2.3,report_2.4,"
	       "game_setup_3,game_start_3,"
	       "report_3.0,report_3.1,report_3.2,report_3.3,poor_performance,report_3.4,"
	       "abnormal_completion", SO_RANKED_SLOTS);
	CHECK(so_ranked_can_search(&r));
}

/* The player leaves SlippWii in the middle of game 2. */
static void test_ranked_early_quit(void)
{
	u32 gen;
	so_ranked_init(&r);
	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_OK);
	begin_game(gen, 2);
	CHECK_INT(so_ranked_on_exit(&r, gen), SO_RANKED_OK);
	CHECK_INT(r.state, SO_RANKED_CLOSED);
	CHECK_INT(so_ranked_on_exit(&r, gen), SO_RANKED_DUP);
	/* the game's own report of the interrupted game still goes; nothing contradicts the exit */
	CHECK_INT(report(gen, 2, 0, 7, -3), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_CONFLICT);
	CHECK_INT(so_ranked_on_status(&r, gen, 12), SO_RANKED_OVER);
	expect("connecting,game_setup_1,game_start_1,report_1.0,game_setup_2,game_start_2,abandoned,report_2.0", 8);
	CHECK(so_ranked_can_search(&r));

	/* leaving while still connecting is abandoned too (Dolphin's destructor) */
	gen = assign_ok(1);
	CHECK_INT(so_ranked_on_exit(&r, gen), SO_RANKED_OK);
	expect("connecting,abandoned", 2);
}

/* 0xBA before 0xC2: the ready wait timed out in GameSetup. */
static void test_ranked_cleanup_before_complete(void)
{
	u32 gen;
	so_ranked_init(&r);
	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK_INT(report(gen, 1, 0, 2, 1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_status(&r, gen, 11), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_DUP);
	CHECK_INT(r.state, SO_RANKED_CLOSED);
	/* after 0xBA, Dolphin sends no abandoned on exit */
	CHECK_INT(so_ranked_on_exit(&r, gen), SO_RANKED_OVER);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_status(&r, gen, 21), SO_RANKED_OVER);
	expect("connecting,game_setup_1,game_start_1,report_1.0,game_setup_2,abnormal_completion", 6);
}

/* Disconnect in setup: GameSetup's InputsThink reports, then GamePrepSceneDecide again. */
static void test_ranked_double_complete(void)
{
	u32 gen;
	so_ranked_init(&r);
	gen = assign_ok(1);
	CHECK_INT(so_ranked_on_status(&r, gen, 10), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_DUP);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 2), SO_RANKED_DUP);	/* any nonzero is abnormal */
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 0), SO_RANKED_CONFLICT);
	CHECK_INT(so_ranked_on_exit(&r, gen), SO_RANKED_OVER);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_OK);
	expect("connecting,game_setup_1,abnormal_completion", 3);

	/* a normal end repeated */
	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_OK);
	begin_game(gen, 2);
	CHECK_INT(report(gen, 2, 0, 2, 0), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 0), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 0), SO_RANKED_DUP);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_CONFLICT);
	expect("connecting,game_setup_1,game_start_1,report_1.0,game_setup_2,game_start_2,report_2.0,"
	       "normal_completion", 8);
}

/* A report and a rank lookup after the set closed. */
static void test_ranked_late_report_and_rank(void)
{
	u32 gen, gen2, rank_gen = 0;
	u8 bd[SO_RANKED_BD_LEN];
	so_ranked_init(&r);
	CHECK(so_ranked_rank_match(&r, &rank_gen) == NULL);
	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_game_start(&r, gen, 1, 1), SO_RANKED_OVER);
	CHECK_INT(so_ranked_on_poor_performance(&r, gen), SO_RANKED_OVER);
	CHECK_INT(report(gen, 1, 0, 7, -3), SO_RANKED_OK);	/* late, for the game that was on */
	CHECK_INT(report(gen, 1, 0, 7, -3), SO_RANKED_DUP);
	CHECK_INT(report(gen, 1, 0, 7, 0), SO_RANKED_CONFLICT);	/* never a second version */
	CHECK_INT(report(gen, 1, 1, 2, 0), SO_RANKED_ORDER);	/* a play that never started */
	CHECK_STR(so_ranked_rank_match(&r, &rank_gen), MATCH_ID);
	CHECK_INT(rank_gen, gen);
	expect("connecting,game_setup_1,game_start_1,abnormal_completion,report_1.0", 5);

	/* the next set retires it: the old set's late callbacks are stale */
	gen2 = assign_ok(1);
	CHECK(gen2 != gen);
	CHECK(!so_ranked_is_current(&r, gen));
	CHECK(so_ranked_is_current(&r, gen2));
	make_bd(bd, 1, 0, 2, 0);
	CHECK_INT(so_ranked_on_report(&r, gen, bd, sizeof(bd)), SO_RANKED_STALE);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 0), SO_RANKED_STALE);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_STALE);
	CHECK_STR(so_ranked_rank_match(&r, &rank_gen), MATCH_ID);
	CHECK_INT(rank_gen, gen2);
	expect("connecting", 1);
}

/* An account's set binds its events; another can't search until it is resolved. */
static void test_ranked_stale_account(void)
{
	SoRankedEvent ev;
	SoRankedAssign a;
	u32 gen, gen2;
	so_ranked_init(&r);
	gen = assign_ok(7);
	CHECK(so_ranked_next(&r, &ev));
	CHECK_INT(ev.account_gen, 7);
	CHECK_INT(ev.gen, gen);
	memset(&a, 0, sizeof(a));
	a.match_id = MATCH_ID;
	a.account_gen = 8;
	a.local_port = 2;
	CHECK_INT(so_ranked_assign(&r, &a, &gen2), SO_RANKED_BUSY);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_OK);	/* failed before play */
	CHECK_INT(so_ranked_assign(&r, &a, &gen2), SO_RANKED_BUSY);	/* connecting not delivered */
	/* a delivery result for another generation changes nothing */
	CHECK_INT(so_ranked_done(&r, gen + 1, ev.slot, SO_RANKED_SENT), SO_RANKED_STALE);
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_SENT), SO_RANKED_OK);
	CHECK_INT(so_ranked_assign(&r, &a, &gen2), SO_RANKED_OK);
	CHECK(so_ranked_next(&r, &ev));
	CHECK_INT(ev.account_gen, 8);
	CHECK_INT(ev.gen, gen2);
	CHECK_INT(r.local_port, 2);
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_SENT), SO_RANKED_STALE);
	CHECK_INT(so_ranked_on_status(&r, gen, 10), SO_RANKED_STALE);
	CHECK_INT(so_ranked_on_status(&r, 0, 10), SO_RANKED_STALE);
}

static void test_ranked_duplicates(void)
{
	SoRankedEvent ev;
	u32 gen;
	so_ranked_init(&r);
	gen = assign_ok(1);
	CHECK_INT(so_ranked_on_status(&r, gen, 1), SO_RANKED_DUP);	/* connecting is the assignment's */
	CHECK_INT(so_ranked_on_status(&r, gen, 10), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_status(&r, gen, 10), SO_RANKED_DUP);
	/* the game seen starting before its 0xC4: one start, one status */
	CHECK_INT(so_ranked_on_game_start(&r, gen, 1, 0), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_status(&r, gen, 20), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_status(&r, gen, 20), SO_RANKED_DUP);
	CHECK_INT(so_ranked_on_game_start(&r, gen, 1, 0), SO_RANKED_DUP);
	CHECK_INT(so_ranked_on_poor_performance(&r, gen), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_poor_performance(&r, gen), SO_RANKED_DUP);
	CHECK_INT(report(gen, 1, 0, 7, -3), SO_RANKED_OK);
	CHECK_INT(report(gen, 1, 0, 7, -3), SO_RANKED_DUP);
	CHECK_INT(so_ranked_on_status(&r, gen, 20), SO_RANKED_DUP);	/* a late repeat */
	CHECK_INT(so_ranked_on_game_start(&r, gen, 1, 0), SO_RANKED_DUP);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_OK);
	/* a worker repeating its result */
	CHECK(so_ranked_next(&r, &ev));
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_SENT), SO_RANKED_OK);
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_SENT), SO_RANKED_DUP);
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_FAILED), SO_RANKED_DUP);
	CHECK_INT(so_ranked_done(&r, gen, SO_RANKED_SLOTS, SO_RANKED_SENT), SO_RANKED_INVALID);
	expect("game_setup_1,game_start_1,poor_performance,report_1.0,abnormal_completion", 5);
}

/* The connection drops before the game's first frame: Melee still reports the
 * game at its scene's exit (ReportNoContestLRAS.asm). Nothing is made up when
 * that report never comes. */
static void test_ranked_disconnect_before_first_frame(void)
{
	u32 gen;
	so_ranked_init(&r);
	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK_INT(report(gen, 1, 0, 7, -3), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_OK);
	expect("connecting,game_setup_1,game_start_1,report_1.0,abnormal_completion", 5);

	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_OK);
	expect("connecting,game_setup_1,game_start_1,abnormal_completion", 4);
	CHECK(so_ranked_can_search(&r));

	/* the connection fails before any setup: connecting only, no invented end */
	gen = assign_ok(1);
	CHECK_INT(so_ranked_on_cleanup(&r, gen), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_exit(&r, gen), SO_RANKED_OVER);
	expect("connecting", 1);
	CHECK(so_ranked_can_search(&r));
}

static void test_ranked_order_and_invalid(void)
{
	SoRankedAssign a;
	u8 bd[SO_RANKED_BD_LEN];
	char long_id[SO_RANKED_MATCH_ID_MAX + 1];
	u32 gen;
	so_ranked_init(&r);
	CHECK_INT(so_ranked_on_status(&r, 0, 10), SO_RANKED_STALE);	/* no set */
	memset(&a, 0, sizeof(a));
	CHECK_INT(so_ranked_assign(&r, &a, &gen), SO_RANKED_INVALID);
	a.match_id = "";
	a.local_port = 1;
	CHECK_INT(so_ranked_assign(&r, &a, &gen), SO_RANKED_INVALID);
	memset(long_id, 'x', SO_RANKED_MATCH_ID_MAX);
	long_id[SO_RANKED_MATCH_ID_MAX] = 0;
	a.match_id = long_id;
	CHECK_INT(so_ranked_assign(&r, &a, &gen), SO_RANKED_INVALID);
	long_id[SO_RANKED_MATCH_ID_MAX - 1] = 0;	/* 95 characters fit */
	a.local_port = 3;
	CHECK_INT(so_ranked_assign(&r, &a, &gen), SO_RANKED_INVALID);
	a.local_port = 2;
	a.stage_count = SO_RANKED_MAX_STAGES + 1;
	CHECK_INT(so_ranked_assign(&r, &a, &gen), SO_RANKED_INVALID);
	CHECK_INT(r.state, SO_RANKED_IDLE);
	a.stage_count = 0;
	CHECK_INT(so_ranked_assign(&r, &a, &gen), SO_RANKED_OK);
	CHECK_INT((int)strlen(r.match_id), SO_RANKED_MATCH_ID_MAX - 1);

	CHECK_INT(so_ranked_on_status(&r, gen, 11), SO_RANKED_ORDER);	/* game 2 before game 1 */
	CHECK_INT(so_ranked_on_status(&r, gen, 21), SO_RANKED_ORDER);
	CHECK_INT(so_ranked_on_poor_performance(&r, gen), SO_RANKED_ORDER);	/* no game on */
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_ORDER);	/* no game started */
	CHECK_INT(so_ranked_on_status(&r, gen, 30), SO_RANKED_INVALID);	/* only via 0xC2 */
	CHECK_INT(so_ranked_on_status(&r, gen, 40), SO_RANKED_INVALID);
	CHECK_INT(so_ranked_on_status(&r, gen, 13), SO_RANKED_INVALID);
	CHECK_INT(so_ranked_on_status(&r, gen, 0), SO_RANKED_INVALID);
	CHECK_INT(so_ranked_on_game_start(&r, gen, 0, 0), SO_RANKED_INVALID);
	CHECK_INT(so_ranked_on_game_start(&r, gen, 1, 1), SO_RANKED_ORDER);
	begin_game(gen, 1);
	CHECK_INT(so_ranked_on_status(&r, gen, 11), SO_RANKED_ORDER);	/* game 1's report not in */
	CHECK_INT(so_ranked_on_game_start(&r, gen, 1, 1), SO_RANKED_ORDER);
	CHECK_INT(report(gen, 1, 1, 2, 0), SO_RANKED_ORDER);	/* not the game that is on */
	CHECK_INT(report(gen, 2, 0, 2, 0), SO_RANKED_ORDER);
	make_bd(bd, 1, 0, 2, 0);
	CHECK_INT(so_ranked_on_report(&r, gen, bd, SO_RANKED_BD_LEN - 1), SO_RANKED_INVALID);
	CHECK_INT(so_ranked_on_report(&r, gen, NULL, SO_RANKED_BD_LEN), SO_RANKED_INVALID);
	bd[1] = 1;	/* Unranked */
	CHECK_INT(so_ranked_on_report(&r, gen, bd, sizeof(bd)), SO_RANKED_INVALID);
	bd[1] = 0;
	bd[0] = 0xBC;
	CHECK_INT(so_ranked_on_report(&r, gen, bd, sizeof(bd)), SO_RANKED_INVALID);
	bd[0] = 0xBD;
	bd[6] = 1;	/* game 0x01000001 */
	CHECK_INT(so_ranked_on_report(&r, gen, bd, sizeof(bd)), SO_RANKED_INVALID);
	CHECK_INT(r.state, SO_RANKED_PLAYING);
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_OK);
	/* after a report, game 1's next play may be a tiebreak or game 2 may set up:
	 * which one is the game's call, never this module's */
	CHECK_INT(so_ranked_on_game_start(&r, gen, 1, 2), SO_RANKED_ORDER);
	CHECK_INT(so_ranked_on_game_start(&r, gen, 3, 0), SO_RANKED_ORDER);
	CHECK_INT(so_ranked_on_game_start(&r, gen, 2, 1), SO_RANKED_ORDER);
	CHECK_INT(so_ranked_on_game_start(&r, gen, 1, 0), SO_RANKED_DUP);
	/* once game 2 sets up, game 1 has no more tiebreaks */
	CHECK_INT(so_ranked_on_status(&r, gen, 11), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_game_start(&r, gen, 1, 1), SO_RANKED_ORDER);
	CHECK_INT(report(gen, 1, 1, 2, 0), SO_RANKED_ORDER);
	CHECK_INT(so_ranked_on_status(&r, gen, 21), SO_RANKED_OK);

	/* a verdict during a tiebreak */
	CHECK_INT(report(gen, 2, 0, 2, -1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_poor_performance(&r, gen), SO_RANKED_ORDER);	/* between plays */
	CHECK_INT(so_ranked_on_game_start(&r, gen, 2, 1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_poor_performance(&r, gen), SO_RANKED_OK);
	CHECK_INT(report(gen, 2, 1, 2, -3), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_OK);
	expect("connecting,game_setup_1,game_start_1,report_1.0,game_setup_2,game_start_2,report_2.0,"
	       "poor_performance,report_2.1,abnormal_completion", 10);
}

static void test_ranked_delivery_failure(void)
{
	SoRankedEvent ev;
	u32 gen;
	char got[256];
	so_ranked_init(&r);
	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK(so_ranked_next(&r, &ev));
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, 9), SO_RANKED_INVALID);
	/* the worker keeps a slot through its retries: the same head until it is done */
	CHECK(so_ranked_next(&r, &ev));
	CHECK_STR(so_ranked_event_name(ev.kind), "connecting");
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_FAILED), SO_RANKED_OK);
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_OK);
	CHECK_INT(drain(got, sizeof(got)), 4);
	CHECK_STR(got, "game_setup_1,game_start_1,report_1.0,abnormal_completion");
	CHECK(r.failed);
	CHECK(so_ranked_can_search(&r));	/* a lost status shuts nothing: Slippi Dolphin logs it and goes on */

	/* a game report that failed five times (game-reporter queue.rs: dropped, the next one goes on); the next set
	 * is searched and played as ever */
	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 0), SO_RANKED_OK);
	{
		int k;
		for (k = 0; k < 3; k++) {	/* (connecting, game_setup_1, game_start_1 delivered) */
			CHECK(so_ranked_next(&r, &ev));
			CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_SENT), SO_RANKED_OK);
		}
	}
	CHECK(so_ranked_next(&r, &ev));
	CHECK_INT(ev.kind, SO_RANKED_EV_GAME_REPORT);
	{
		int k;
		for (k = 1; k <= 5; k++)
			CHECK_INT(so_ranked_tried(&r, gen, ev.slot), k);
	}
	/* a game coming: the tried report waits (the completion behind it goes first), then it is next again */
	CHECK(so_ranked_next_held(&r, 1, &ev));
	CHECK_STR(so_ranked_event_name(ev.kind), "normal_completion");
	CHECK(so_ranked_next(&r, &ev));
	CHECK_INT(ev.kind, SO_RANKED_EV_GAME_REPORT);
	CHECK(!so_ranked_can_search(&r));	/* (its outbox not drained) */
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_FAILED), SO_RANKED_OK);
	CHECK_INT(so_ranked_tried(&r, gen, ev.slot), SO_RANKED_STALE);	/* (done: no more attempts) */
	CHECK_INT(drain(got, sizeof(got)), 1);
	CHECK(so_ranked_can_search(&r));
	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 0), SO_RANKED_OK);
	expect("connecting,game_setup_1,game_start_1,report_1.0,normal_completion", 5);
	CHECK(!r.failed && so_ranked_can_search(&r));

	/* access denied: nothing more is sent */
	so_ranked_init(&r);
	gen = assign_ok(1);
	begin_game(gen, 1);
	CHECK(so_ranked_next(&r, &ev));
	CHECK_INT(so_ranked_done(&r, gen, ev.slot, SO_RANKED_DENIED), SO_RANKED_OK);
	CHECK(!so_ranked_next(&r, &ev));
	/* the set goes on in Melee; none of what it says is offered, repeats still deduplicate */
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_OK);
	CHECK_INT(report(gen, 1, 0, 2, 0), SO_RANKED_DUP);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_OK);
	CHECK_INT(so_ranked_on_set_complete(&r, gen, 1), SO_RANKED_DUP);
	CHECK(!so_ranked_next(&r, &ev));
	CHECK(!so_ranked_can_search(&r));
}

void test_ranked(void)
{
	RUN(test_ranked_names);
	RUN(test_ranked_2_0);
	RUN(test_ranked_2_1);
	RUN(test_ranked_ties_through_cap);
	RUN(test_ranked_early_quit);
	RUN(test_ranked_cleanup_before_complete);
	RUN(test_ranked_double_complete);
	RUN(test_ranked_late_report_and_rank);
	RUN(test_ranked_stale_account);
	RUN(test_ranked_duplicates);
	RUN(test_ranked_disconnect_before_first_frame);
	RUN(test_ranked_order_and_invalid);
	RUN(test_ranked_delivery_failure);
}
