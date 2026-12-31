/* Host tests for so_rank.c (task 15, docs/RANKED_PLAN.md §4): the tier table
 * against a line-for-line copy of slippi-rust-extensions' rank.rs in host
 * floats, E3's bytes, B3's pair and the result lookup of network.rs on a
 * hand-set clock with a scripted send. Dummy identities only. */
#include <stdio.h>
#include <stdlib.h>
#include "so_rank.h"
#include "so_ranked_day.h"
#include "so_http.h"
#include "string.h"
#include "test.h"

/* R user/src/rank_fetcher/rank.rs SlippiRank::decide, transcribed. */
static int ref_decide(float r, unsigned g, unsigned rg, unsigned n)
{
	if (n < 5) return 0;
	if (r >= 2191.75f && (g > 0 || rg > 0)) return 19;
	if (r >= 2350.0f) return 18;
	if (r >= 2275.0f) return 17;
	if (r >= 2191.75f) return 16;
	if (r >= 2136.28f) return 15;
	if (r >= 2073.67f) return 14;
	if (r >= 2003.92f) return 13;
	if (r >= 1927.03f) return 12;
	if (r >= 1843.0f) return 11;
	if (r >= 1751.83f) return 10;
	if (r >= 1653.52f) return 9;
	if (r >= 1548.07f) return 8;
	if (r >= 1435.48f) return 7;
	if (r >= 1315.75f) return 6;
	if (r >= 1188.88f) return 5;
	if (r >= 1054.87f) return 4;
	if (r >= 913.72f) return 3;
	if (r >= 765.43f) return 2;
	return 1;
}

static const float floors[17] = {
	765.43f, 913.72f, 1054.87f, 1188.88f, 1315.75f, 1435.48f, 1548.07f, 1653.52f, 1751.83f,
	1843.0f, 1927.03f, 2003.92f, 2073.67f, 2136.28f, 2191.75f, 2275.0f, 2350.0f,
};

static u32 bits(float f) { u32 b; memcpy(&b, &f, 4); return b; }
static float flt(u32 b) { float f; memcpy(&f, &b, 4); return f; }

static void test_rank_tiers(void)
{
	int i, d, placed;
	u32 x = 12345;
	for (i = 0; i < 17; i++) {
		u32 b = bits(floors[i]);
		CHECK_INT(so_rank_tier(b, 1, 0), i + 2);	/* at the floor: this tier */
		CHECK_INT(so_rank_tier(b - 1, 1, 0), i + 1);	/* one ulp under: the one below */
		CHECK_INT(so_rank_tier(b + 1, 1, 0), i + 2);
		for (d = -1; d <= 1; d++)
			for (placed = 0; placed < 2; placed++)
				CHECK_INT(so_rank_tier(b + d, 1, placed), ref_decide(flt(b + d), placed, 0, 5));
	}
	/* Grandmaster: at Master 1's floor with either placement, not an ulp under */
	CHECK_INT(so_rank_tier(bits(2191.75f), 1, 1), 19);
	CHECK_INT(so_rank_tier(bits(2191.75f) - 1, 1, 1), 15);
	CHECK_INT(so_rank_tier(bits(3000.0f), 1, 1), 19);
	CHECK_INT(so_rank_tier(bits(3000.0f), 1, 0), 18);
	CHECK_INT(so_rank_tier(bits(3000.0f), 0, 1), 0);	/* under five updates: unranked */
	/* negatives, zeros, the infinities and NaNs as `>=` takes them */
	CHECK_INT(so_rank_tier(bits(-100.0f), 1, 1), 1);
	CHECK_INT(so_rank_tier(0x80000000, 1, 0), 1);
	CHECK_INT(so_rank_tier(0, 1, 0), 1);
	CHECK_INT(so_rank_tier(0x7f800000, 1, 0), 18);
	CHECK_INT(so_rank_tier(0x7f800000, 1, 1), 19);
	CHECK_INT(so_rank_tier(0xff800000, 1, 1), 1);
	CHECK_INT(so_rank_tier(0x7fc00000, 1, 1), 1);
	CHECK_INT(so_rank_tier(0x7f800001, 1, 0), 1);
	CHECK_INT(so_rank_tier(0xffc00000, 1, 0), 1);
	/* every kind of bits, and ratings near the table, against the copy */
	for (i = 0; i < 400000; i++) {
		u32 b;
		x = x * 1103515245u + 12345u;
		b = i & 1 ? x ^ (x << 13) : bits(600.0f + (float)(x % 1900000) / 1000.0f);
		placed = (x >> 7) & 1;
		if (so_rank_tier(b, 1, placed) != ref_decide(flt(b), placed, 0, 5)) {
			CHECK_INT(so_rank_tier(b, 1, placed), ref_decide(flt(b), placed, 0, 5));
			break;
		}
	}
	CHECK(i == 400000);
}

static void test_rank_records(void)
{
	SoRank r;
	SoMatchResult m;
	s8 b3[2];
	memset(&r, 0, sizeof(r));
	r.rating = bits(2200.0f);
	r.update_count = 4;
	CHECK_INT(so_rank_of(&r), 0);	/* four sets: placements not done */
	r.update_count = 5;
	CHECK_INT(so_rank_of(&r), 16);	/* the fifth: ranked */
	r.regional_placement = 3;
	CHECK_INT(so_rank_of(&r), 19);
	r.regional_placement = -3;	/* GetPlayerRank's ints: a negative is no placement */
	CHECK_INT(so_rank_of(&r), 16);
	r.update_count = -7;
	CHECK_INT(so_rank_of(&r), 0);

	/* B3, by port, before ready too: hidden sides are -1 */
	memset(&m, 0, sizeof(m));
	m.player_count = 2;
	m.local_player_index = 1;
	m.players[0].rank.rating = bits(1000.0f);
	m.players[0].rank.update_count = 9;
	m.players[1].rank.rating = bits(1900.0f);
	m.players[1].rank.update_count = 3;
	so_rank_b3(b3, &m, SO_RANK_SHOW_BOTH);
	CHECK_INT(b3[0], 3);
	CHECK_INT(b3[1], 0);
	so_rank_b3(b3, &m, SO_RANK_SHOW_LOCAL);
	CHECK_INT(b3[0], -1);	/* port 1 is the opponent here */
	CHECK_INT(b3[1], 0);
	so_rank_b3(b3, &m, SO_RANK_SHOW_OPPONENT);
	CHECK_INT(b3[0], 3);
	CHECK_INT(b3[1], -1);
	so_rank_b3(b3, &m, 0);
	CHECK_INT(b3[0], -1);
	CHECK_INT(b3[1], -1);
	m.player_count = 1;	/* no record for a port: unranked (GetPlayerRank) */
	so_rank_b3(b3, &m, SO_RANK_SHOW_BOTH);
	CHECK_INT(b3[1], 0);
}

/* ---- the lookup ------------------------------------------------------------ */

static struct {
	int sends, refuse;
	u32 tag;
	u32 at;
	char match[SO_MATCH_ID_MAX];
} net;
static u32 clock_ms;

static int fake_send(void *ctx, const char *match_id, u32 tag)
{
	CHECK(ctx == &net);
	if (net.refuse) {
		net.refuse--;
		return -1;
	}
	net.sends++;
	net.tag = tag;
	net.at = clock_ms;
	strcpy(net.match, match_id);
	return 0;
}

static SoRankState st;
static char body[512];

#define MATCH "mode.ranked-2026-12-13T00:00:00.00-dummy"

static const char *answer_body(const char *participant)
{
	snprintf(body, sizeof(body), "{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":%s}}}", participant);
	return body;
}

static int reply(const char *participant)
{
	const char *b = answer_body(participant);
	return so_rank_answer(&st, net.tag, 0, (const u8 *)b, (u32)strlen(b), clock_ms);
}

static int reply_raw(const char *b)
{
	return so_rank_answer(&st, net.tag, 0, (const u8 *)b, (u32)strlen(b), clock_ms);
}

static int fail(void)
{
	return so_rank_answer(&st, net.tag, SO_HTTP_LOST, NULL, 0, clock_ms);
}

static void start(u32 account)
{
	memset(&net, 0, sizeof(net));
	clock_ms = 1000;
	memset(&st, 0, sizeof(st));	/* nothing out from the last case */
	so_rank_reset(&st, account, fake_send, &net);
}

/* Runs the clock to `t`, ticking each ms. */
static void run_to(u32 t)
{
	while (clock_ms < t) {
		clock_ms++;
		so_rank_tick(&st, clock_ms);
	}
}

#define PRE "\"ordinal\":1800.5,\"dailyGlobalPlacement\":null,\"dailyRegionalPlacement\":null,\"ratingUpdateCount\":20"

static int profile(const char *text)
{
	return so_rank_profile(&st, 7, (const u8 *)text, (u32)strlen(text));
}

/* The users profile's rank (R UserInfoAPIResponse) */
static void test_rank_profile(void)
{
	static const char *bad[] = {
		"", "[]", "{}", "{\"rank\":null}", "{\"rank\":{}}", "{\"rank\":{\"ratingOrdinal\":1500.5}}",
		"{\"rank\":{\"ratingUpdateCount\":9}}", "{\"rank\":{\"ratingOrdinal\":null,\"ratingUpdateCount\":9}}",
		"{\"rank\":{\"ratingOrdinal\":1500.5,\"ratingUpdateCount\":null}}",
		"{\"rank\":{\"ratingOrdinal\":1500.5,\"ratingUpdateCount\":-1}}",
		"{\"rank\":{\"ratingOrdinal\":1500.5,\"ratingUpdateCount\":9,\"dailyGlobalPlacement\":70000}}",
		"{\"rank\":{\"ratingOrdinal\":1500.5,\"ratingUpdateCount\":9}",
	};
	u32 i;
	memset(&st, 0, sizeof(st));
	start(7);
	st.status = SO_RANK_FETCHING;
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		CHECK_INT(profile(bad[i]), SO_HTTP_BAD_ANSWER);
	CHECK_INT(st.status, SO_RANK_FETCHING);
	CHECK_INT(st.rating, 0);
	CHECK_INT(profile("{\"uid\":\"u\",\"displayName\":\"a\",\"connectCode\":\"A#1\",\"latestVersion\":\"3.7.0\",\"chatMessages\":[\"rank\",\"b\"],"
		"\"rank\":{\"ratingOrdinal\":1500.5,\"dailyGlobalPlacement\":null,\"dailyRegionalPlacement\":null,"
		"\"ratingUpdateCount\":30}}"), 0);
	CHECK_INT(st.status, SO_RANK_FETCHED);
	CHECK_INT(st.rating, bits(1500.5f));
	CHECK_INT(st.update_count, 30);
	CHECK_INT(st.rank, 7);
	CHECK_INT(st.change, 0);
	CHECK_INT(st.rank_change, 0);
	/* under five updates unranked; placed at Master's floor: Grandmaster; the placements absent */
	CHECK_INT(profile("{\"rank\":{\"ratingOrdinal\":1500.5,\"ratingUpdateCount\":4}}"), 0);
	CHECK_INT(st.rank, 0);
	CHECK_INT(profile("{\"rank\":{\"ratingOrdinal\":2300,\"ratingUpdateCount\":50,\"dailyRegionalPlacement\":3}}"), 0);
	CHECK_INT(st.rank, 19);
	/* a set's lookup is newer */
	CHECK_INT(so_rank_fetch(&st, 7, 1, MATCH, clock_ms), 0);
	CHECK_INT(profile("{\"rank\":{\"ratingOrdinal\":1500.5,\"ratingUpdateCount\":9}}"), SO_RANK_STALE);
}

static void test_rank_lookup(void)
{
	u8 e3[24];
	float want;

	/* at start: error, zeros (R RankFetcherStatus::new, RankInfo::default) */
	memset(&st, 0, sizeof(st));
	start(7);
	CHECK_INT(st.status, SO_RANK_ERROR);
	CHECK_INT(so_rank_load(&st, 8, bits(1500.0f), 30, 0, 0), SO_RANK_STALE);
	CHECK_INT(so_rank_load(&st, 7, bits(1500.0f), 30, 0, 0), 0);
	CHECK_INT(st.status, SO_RANK_FETCHED);
	CHECK_INT(st.rank, 7);

	/* the change comes on the first: added in f32, one more update, rank delta */
	CHECK_INT(so_rank_fetch(&st, 7, 1, MATCH, clock_ms), 0);
	CHECK_INT(net.sends, 1);	/* at once */
	CHECK_STR(net.match, MATCH);
	CHECK_INT(st.status, SO_RANK_FETCHING);
	CHECK_INT(st.rating, bits(1500.0f));	/* the values shown until the answer */
	clock_ms += 300;
	CHECK_INT(reply("{" PRE ",\"ratingChange\":-60.3}"), 0);
	want = 1800.5f + -60.3f;
	CHECK_INT(st.status, SO_RANK_FETCHED);
	CHECK_INT(st.rating, bits(want));
	CHECK_INT(st.change, bits(-60.3f));
	CHECK_INT(st.update_count, 21);
	CHECK_INT(st.rank, 9);	/* Gold 3 */
	CHECK_INT(st.rank_change, -1);	/* from Platinum 1 */
	CHECK_INT(st.live, 0);

	/* E3: 16 bytes, big-endian, the rest zero */
	memset(e3, 0xAA, sizeof(e3));
	so_rank_e3(&st, SO_RANK_SHOW_BOTH, e3, 20);
	CHECK_INT(e3[0], 3);
	CHECK_INT(e3[1], SO_RANK_FETCHED);
	CHECK_INT(e3[2], 9);
	CHECK_INT(((u32)e3[3] << 24) | ((u32)e3[4] << 16) | ((u32)e3[5] << 8) | e3[6], bits(want));
	CHECK_INT(((u32)e3[7] << 24) | ((u32)e3[8] << 16) | ((u32)e3[9] << 8) | e3[10], 21);
	CHECK_INT(((u32)e3[11] << 24) | ((u32)e3[12] << 16) | ((u32)e3[13] << 8) | e3[14], bits(-60.3f));
	CHECK_INT(e3[15], 0xFF);	/* -1 */
	CHECK(e3[16] == 0 && e3[17] == 0 && e3[18] == 0 && e3[19] == 0);
	CHECK(e3[20] == 0xAA);	/* nothing past `size` */
	{	/* a wiped state is all zero but its header */
		SoRankState z;
		memset(&z, 0, sizeof(z));
		so_rank_reset(&z, 1, fake_send, &net);
		so_rank_e3(&z, 0, e3, SO_RANK_E3_LEN);
		CHECK_INT(e3[1], SO_RANK_ERROR);
		e3[1] = 0;
		for (int i = 0; i < SO_RANK_E3_LEN; i++)
			CHECK_INT(e3[i], 0);
	}

	/* rising across a floor, the fifth set placing the player */
	start(7);
	so_rank_fetch(&st, 7, 2, MATCH, clock_ms);
	CHECK_INT(reply("{\"ordinal\":1640,\"ratingUpdateCount\":4,\"ratingChange\":20}"), 0);
	CHECK_INT(st.update_count, 5);
	CHECK_INT(st.rank, 9);
	CHECK_INT(st.rank_change, 9);	/* from unranked */
	/* a change of 0 is still a processed set */
	so_rank_fetch(&st, 7, 3, MATCH, clock_ms);
	CHECK_INT(reply("{\"ordinal\":1640,\"ratingUpdateCount\":4,\"ratingChange\":0}"), 0);
	CHECK_INT(st.update_count, 5);
	CHECK_INT(st.rank, 8);	/* 1640: Gold 2 */
	CHECK_INT(st.rank_change, 8);
	/* Grandmaster lost by the placement fields being absent: they read 0 */
	so_rank_fetch(&st, 7, 4, MATCH, clock_ms);
	CHECK_INT(reply("{\"ordinal\":2200,\"ratingUpdateCount\":50,\"dailyGlobalPlacement\":12,\"ratingChange\":1.5}"), 0);
	CHECK_INT(st.rank, 19);
	CHECK_INT(st.rank_change, 0);

	/* null three times: 3 s gaps from each answer, then the pre-match values
	 * with no change and no update counted */
	start(7);
	so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
	clock_ms += 250;
	CHECK_INT(reply("{" PRE ",\"ratingChange\":null}"), 0);
	CHECK_INT(st.status, SO_RANK_FETCHING);
	run_to(clock_ms + 2999);
	CHECK_INT(net.sends, 1);
	run_to(clock_ms + 1);
	CHECK_INT(net.sends, 2);
	clock_ms += 500;
	CHECK_INT(reply("{" PRE "}"), 0);	/* absent is null */
	run_to(clock_ms + 3000);
	CHECK_INT(net.sends, 3);
	CHECK_INT(reply("{" PRE ",\"ratingChange\":null}"), 0);
	CHECK_INT(st.status, SO_RANK_FETCHED);
	CHECK_INT(st.rating, bits(1800.5f));
	CHECK_INT(st.change, 0);
	CHECK_INT(st.update_count, 20);
	CHECK_INT(st.rank, 10);
	CHECK_INT(st.rank_change, 0);
	run_to(clock_ms + 10000);
	CHECK_INT(net.sends, 3);	/* three attempts in all */

	/* errors: 1 s gaps, the third ends in error with the values kept */
	start(7);
	so_rank_load(&st, 7, bits(1500.0f), 30, 0, 0);
	so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
	CHECK_INT(fail(), 0);
	run_to(clock_ms + 999);
	CHECK_INT(net.sends, 1);
	run_to(clock_ms + 1);
	CHECK_INT(net.sends, 2);
	CHECK_INT(reply_raw("{\"errors\":[{\"message\":\"x\"}],\"data\":null}"), 0);
	run_to(clock_ms + 1000);
	CHECK_INT(net.sends, 3);
	CHECK_INT(st.status, SO_RANK_FETCHING);
	CHECK_INT(fail(), 0);
	CHECK_INT(st.status, SO_RANK_ERROR);
	CHECK_INT(st.rating, bits(1500.0f));
	CHECK_INT(st.rank, 7);
	run_to(clock_ms + 10000);
	CHECK_INT(net.sends, 3);

	/* one counter for both: error, error, null ends fetched with no change;
	 * null, null, error ends in error; error, null, change takes the change */
	start(7);
	so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
	fail();
	run_to(clock_ms + 1000);
	fail();
	run_to(clock_ms + 1000);
	CHECK_INT(net.sends, 3);
	reply("{" PRE "}");
	CHECK_INT(st.status, SO_RANK_FETCHED);
	CHECK_INT(st.update_count, 20);
	start(7);
	so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
	reply("{" PRE "}");
	run_to(clock_ms + 3000);
	reply("{" PRE "}");
	run_to(clock_ms + 3000);
	CHECK_INT(net.sends, 3);
	fail();
	CHECK_INT(st.status, SO_RANK_ERROR);
	start(7);
	so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
	fail();
	run_to(clock_ms + 1000);
	reply("{" PRE "}");
	run_to(clock_ms + 3000);
	reply("{" PRE ",\"ratingChange\":5}");
	CHECK_INT(st.status, SO_RANK_FETCHED);
	CHECK_INT(st.update_count, 21);
	CHECK_INT(net.sends, 3);

	/* what fails an answer (serde's types), and what doesn't */
	{
		static const char *bad[] = {
			"{\"data\":{\"getRankedMatchPersonalResult\":null}}",
			"{\"data\":{}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{}}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":null}}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":[]}}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":{\"dailyGlobalPlacement\":65536}}}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":{\"dailyRegionalPlacement\":-1}}}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":{\"ratingUpdateCount\":5.0}}}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":{\"ratingUpdateCount\":1e1}}}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":{\"ratingUpdateCount\":4294967296}}}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":{\"ratingUpdateCount\":-0}}}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":{\"ordinal\":\"1500\"}}}}",
			"{\"data\":{\"getRankedMatchPersonalResult\":{\"participant\":{\"ratingChange\":true}}}}",
			"[]",
			"not json",
		};
		int i;
		for (i = 0; i < (int)(sizeof(bad) / sizeof(bad[0])); i++) {
			start(7);
			so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
			CHECK_INT(reply_raw(bad[i]), 0);
			CHECK_INT(st.tries, 1);
			CHECK_INT(st.due, clock_ms + 1000);	/* the error gap */
		}
		start(7);
		so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
		CHECK_INT(reply("{\"ratingUpdateCount\":4294967295,\"dailyGlobalPlacement\":65535,\"x\":[1,{}],\"ratingChange\":2}"), 0);
		CHECK_INT(st.status, SO_RANK_FETCHED);
		CHECK_INT(st.update_count, 0);	/* u32 wraps, as R's release build */
		CHECK_INT(st.rating, bits(2.0f));
		start(7);
		so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
		/* a key twice counts at its last (serde_json's Value) */
		CHECK_INT(reply("{\"ordinal\":100,\"ordinal\":2000,\"ratingUpdateCount\":9,\"ratingChange\":1}"), 0);
		CHECK_INT(st.rating, bits(2001.0f));
		/* -0 plus R's 0.0 is +0 */
		start(7);
		so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
		reply("{\"ordinal\":-0.0}");
		run_to(clock_ms + 3000);
		reply("{\"ordinal\":-0.0}");
		run_to(clock_ms + 3000);
		reply("{\"ordinal\":-0.0}");
		CHECK_INT(st.rating, 0);
	}

	/* the gaps across the clock's wrap */
	start(7);
	clock_ms = 0xFFFFF000u;
	so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
	clock_ms = 0xFFFFFF00u;
	reply("{" PRE "}");
	so_rank_tick(&st, 0x00000AB7u);
	CHECK_INT(net.sends, 1);
	clock_ms = 0x00000AB8u;	/* 0xFFFFFF00 + 3000, wrapped */
	so_rank_tick(&st, clock_ms);
	CHECK_INT(net.sends, 2);

	/* one request out, one lookup at a time */
	start(7);
	so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
	CHECK_INT(so_rank_fetch(&st, 7, 1, MATCH, clock_ms), 0);	/* E4 again: ignored */
	run_to(clock_ms + 20000);
	CHECK_INT(net.sends, 1);	/* never a second while one is out */
	reply("{" PRE "}");
	CHECK_INT(so_rank_fetch(&st, 7, 1, MATCH, clock_ms), 0);	/* during the gap: ignored */
	CHECK_INT(st.tries, 1);
	CHECK_INT(so_rank_fetch(&st, 7, 0, MATCH, clock_ms), SO_RANK_STALE);	/* an older set */
	CHECK_INT(so_rank_load(&st, 7, bits(1.0f), 9, 0, 0), SO_RANK_STALE);	/* not over a lookup */
	{
		char longid[SO_MATCH_ID_MAX + 1];
		memset(longid, 'a', SO_MATCH_ID_MAX);
		longid[SO_MATCH_ID_MAX] = 0;
		CHECK_INT(so_rank_fetch(&st, 7, 9, longid, clock_ms), SO_RANK_STALE);	/* never cut */
		CHECK_INT(so_rank_fetch(&st, 7, 9, "", clock_ms), SO_RANK_STALE);	/* nothing to look up */
	}
	/* a refused send costs no attempt */
	start(7);
	net.refuse = 2;
	so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
	CHECK_INT(net.sends, 0);
	CHECK_INT(st.out, 0);
	so_rank_tick(&st, clock_ms);
	so_rank_tick(&st, clock_ms);
	CHECK_INT(net.sends, 1);
	CHECK_INT(st.tries, 0);

	/* a newer set's E4 replaces the lookup; the old answer, late, is ignored
	 * and only then does the new request go */
	start(7);
	so_rank_load(&st, 7, bits(1500.0f), 30, 0, 0);
	so_rank_fetch(&st, 7, 1, "mode.ranked-old", clock_ms);
	{
		u32 old = net.tag;
		CHECK_INT(so_rank_fetch(&st, 7, 2, MATCH, clock_ms), 0);
		CHECK_INT(net.sends, 1);
		CHECK_INT(st.status, SO_RANK_FETCHING);
		clock_ms += 4000;
		CHECK_INT(so_rank_answer(&st, old, 0, (const u8 *)answer_body("{" PRE ",\"ratingChange\":99}"),
			(u32)strlen(body), clock_ms), SO_RANK_STALE);
		CHECK_INT(st.rating, bits(1500.0f));	/* nothing of it taken */
		so_rank_tick(&st, clock_ms);
		CHECK_INT(net.sends, 2);
		CHECK_STR(net.match, MATCH);
		CHECK_INT(so_rank_answer(&st, old, 0, NULL, 0, clock_ms), SO_RANK_STALE);	/* twice */
		CHECK_INT(so_rank_answer(&st, 0, 0, NULL, 0, clock_ms), SO_RANK_STALE);
		CHECK_INT(reply("{" PRE ",\"ratingChange\":1}"), 0);
		CHECK_INT(st.update_count, 21);
	}

	/* an account switch: everything wiped, the old account's calls refused,
	 * its answer ignored */
	start(7);
	so_rank_load(&st, 7, bits(2000.0f), 30, 0, 0);
	so_rank_fetch(&st, 7, 1, MATCH, clock_ms);
	{
		u32 old = net.tag;
		so_rank_reset(&st, 8, fake_send, &net);
		CHECK_INT(st.status, SO_RANK_ERROR);
		CHECK_INT(st.rating, 0);
		CHECK_INT(st.rank, 0);
		CHECK_INT(st.live, 0);
		CHECK_INT(so_rank_fetch(&st, 7, 2, MATCH, clock_ms), SO_RANK_STALE);
		CHECK_INT(so_rank_load(&st, 7, bits(2000.0f), 30, 0, 0), SO_RANK_STALE);
		CHECK_INT(so_rank_fetch(&st, 8, 2, MATCH, clock_ms), 0);
		CHECK_INT(net.sends, 1);	/* the old one is still out */
		CHECK_INT(so_rank_answer(&st, old, 0, (const u8 *)answer_body("{" PRE ",\"ratingChange\":5}"),
			(u32)strlen(body), clock_ms), SO_RANK_STALE);
		CHECK_INT(st.status, SO_RANK_FETCHING);
		CHECK_INT(st.tries, 0);
		so_rank_tick(&st, clock_ms);
		CHECK_INT(net.sends, 2);
		CHECK(net.tag != old);
	}
}

static void test_ranked_day(void)
{
	u32 left;
	u8 a[4];
	/* a server's date, and what is not one */
	CHECK_INT(so_http_date("Mon, 15 Apr 2024 08:00:00 GMT"), 1713168000);
	CHECK_INT(so_http_date("Tue, 29 Dec 2026 18:06:35 GMT"), 1798567595);
	CHECK_INT(so_http_date("Thu, 29 Feb 2024 23:59:59 GMT"), 1709251199);
	CHECK_INT(so_http_date("Fri, 01 Mar 2024 00:00:00 GMT"), 1709251200);
	CHECK_INT(so_http_date("Wed, 01 Jan 2025 00:00:00 GMT"), 1735689600);
	CHECK_INT(so_http_date("Tue, 29 Dec 2026 18:06:35 EST"), 0);
	CHECK_INT(so_http_date("Tue, 29 Foo 2026 18:06:35 GMT"), 0);
	CHECK_INT(so_http_date("Tue, 29 Dec 2026 18:06"), 0);
	CHECK_INT(so_http_date(""), 0);
	/* (slippi-launcher's getFullAccessTimes says the same) */
	CHECK_INT(so_ranked_day(1713168000, &left), SO_RANKED_DAY_NOW);
	CHECK_INT(left, 86400);
	CHECK_INT(so_ranked_day(1713168000 + 86399, &left), SO_RANKED_DAY_NOW);
	CHECK_INT(left, 1);
	CHECK_INT(so_ranked_day(1713168000 + 86400, &left), SO_RANKED_DAY_NEXT);
	CHECK_INT(left, 3 * 86400);
	CHECK_INT(so_ranked_day(1798567595, &left), SO_RANKED_DAY_NOW);
	CHECK_INT(left, 50005);	/* to 12-30 08:00 */
	/* the CSS's answer: nothing before a server's time, then minutes counted whole, carried on by our clock
	 * across its wrap */
	so_ranked_day_answer(a, 5);
	CHECK_INT(a[0] | a[1] | a[2] | a[3], 0);
	so_ranked_day_heard("nonsense", 5);
	so_ranked_day_answer(a, 5);
	CHECK_INT(a[0], 0);
	so_ranked_day_heard("Tue, 29 Dec 2026 18:06:35 GMT", 0xFFFFFF00u);
	so_ranked_day_answer(a, 0xFFFFFF00u);
	CHECK_INT(a[0], SO_RANKED_DAY_NOW);
	CHECK_INT(a[1] * 10000 + a[2] * 100 + a[3], 1354);
	so_ranked_day_answer(a, 0xFFFFFF00u + 50005000u);
	CHECK_INT(a[0], SO_RANKED_DAY_NEXT);
	CHECK_INT(a[1] * 10000 + a[2] * 100 + a[3], 30000);
}

void test_rank(void)
{
	RUN(test_ranked_day);
	RUN(test_rank_tiers);
	RUN(test_rank_records);
	RUN(test_rank_profile);
	RUN(test_rank_lookup);
}
