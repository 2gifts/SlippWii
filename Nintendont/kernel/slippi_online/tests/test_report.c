/* Melee's 0xBD decoded and the GraphQL bodies built from it (so_report.c),
 * against report_vectors.h: fields read by an independent decoder (Python's
 * struct), bodies built by Python's json, damage texts from Python's shortest
 * repr laid out as ryu does (tests/report_oracle.py). Dummy identities only. */
#include "test.h"
#include "so_report.h"
#include "so_ranked.h"
#include <stdlib.h>
#include <string.h>

#include "report_vectors.h"

#define NGAMES (int)(sizeof(rv_games) / sizeof(rv_games[0]))
#define NFLOATS (int)(sizeof(rv_floats) / sizeof(rv_floats[0]))

static char buf[SO_REPORT_GAME_JSON_MAX];

static int all_zero(const char *p, int n)
{
	int i;
	for (i = 0; i < n; i++)
		if (p[i])
			return 0;
	return 1;
}

static void ident_for(SoReportIdent *id)
{
	memset(id, 0, sizeof(*id));
	id->uid = RV_UID;
	id->play_key = RV_KEY;
	id->match_id = RV_MATCH;
	id->player_uids[0] = RV_UID;
	id->player_uids[1] = RV_UID1;
	id->player_uids[2] = "";
	id->player_uids[3] = NULL;	/* NULL and "" are both an empty slot */
	id->iso_md5 = rv_iso;
}

static void test_report_decode(void)
{
	int i, j;
	SoReportGame g;
	CHECK_INT(SO_REPORT_BD_LEN, SO_RANKED_BD_LEN);
	for (i = 0; i < NGAMES; i++) {
		const RvGame *v = &rv_games[i];
		CHECK_INT(so_report_decode(&g, v->bd, SO_REPORT_BD_LEN), 0);
		CHECK_INT(g.mode, v->f[0]);
		CHECK_INT(g.duration_frames, v->f[1]);
		CHECK_INT(g.game_index, v->f[2]);
		CHECK_INT(g.tiebreak_index, v->f[3]);
		CHECK_INT(g.winner_idx, v->f[4]);	/* signed: -1, -2, -3, -7 as written */
		CHECK_INT(g.game_end_method, v->f[5]);	/* unsigned: 254 stays 254 */
		CHECK_INT(g.lras_initiator, v->f[6]);
		CHECK_INT(g.synced_seconds, v->f[7]);
		CHECK_INT(g.stage_id, v->f[8]);
		for (j = 0; j < SO_REPORT_PLAYERS; j++) {
			const SoReportPlayer *p = &g.players[j];
			const long long *e = v->p[j];
			CHECK_INT(p->slot_type, e[0]);
			CHECK_INT(p->stocks_remaining, e[1]);
			CHECK_INT(p->damage_bits, e[2]);
			CHECK_INT(p->synced_stocks, e[3]);
			CHECK_INT(p->synced_percent, e[4]);
			CHECK_INT(p->character_id, e[5]);
			CHECK_INT(p->starting_stocks, e[6]);
			CHECK_INT(p->color_id, e[7]);
			CHECK_INT(p->starting_percent, e[8]);
		}
	}
	/* a missing or malformed report decodes to nothing */
	memset(&g, 0x5A, sizeof(g));
	CHECK_INT(so_report_decode(&g, NULL, SO_REPORT_BD_LEN), -1);
	CHECK_INT(so_report_decode(NULL, rv_games[0].bd, SO_REPORT_BD_LEN), -1);
	CHECK_INT(so_report_decode(&g, rv_games[0].bd, SO_REPORT_BD_LEN - 1), -1);
	CHECK_INT(so_report_decode(&g, rv_games[0].bd, SO_REPORT_BD_LEN + 1), -1);
	CHECK_INT(so_report_decode(&g, rv_games[0].bd, 0), -1);
	CHECK_INT(g.mode, 0x5A);	/* untouched */
	{
		u8 bd[SO_REPORT_BD_LEN];
		memcpy(bd, rv_games[0].bd, sizeof(bd));
		bd[0] = 0xBE;
		CHECK_INT(so_report_decode(&g, bd, sizeof(bd)), -1);
	}
}

static void test_report_game_json(void)
{
	int i;
	SoReportGame g;
	SoReportIdent id;
	ident_for(&id);
	for (i = 0; i < NGAMES; i++) {
		int n;
		CHECK_INT(so_report_decode(&g, rv_games[i].bd, SO_REPORT_BD_LEN), 0);
		n = so_report_game_json(buf, sizeof(buf), &g, &id);
		CHECK_INT(n, (long)strlen(rv_games[i].json));
		if (n < 0 || strcmp(buf, rv_games[i].json) != 0) {
			printf("  %s:\n   got  %s\n   want %s\n", rv_games[i].name, buf, rv_games[i].json);
			test_failures++;
		}
		/* exactly the room it needs, and one byte less */
		CHECK_INT(so_report_game_json(buf, n + 1, &g, &id), n);
		memset(buf, 'x', sizeof(buf));
		CHECK_INT(so_report_game_json(buf, n, &g, &id), -1);
		CHECK(all_zero(buf, n));	/* no part of the key left behind */
		CHECK(n <= SO_REPORT_GAME_JSON_MAX - 1);
	}
	CHECK(strstr(rv_games[0].json, "\"players\":[{") != NULL);

	CHECK_INT(so_report_decode(&g, rv_games[0].bd, SO_REPORT_BD_LEN), 0);
	/* modes: 0..3 as numbers; Party (4) has no value in Dolphin's reporter */
	g.mode = 3;
	CHECK(so_report_game_json(buf, sizeof(buf), &g, &id) > 0 && strstr(buf, "\"mode\":3,"));
	g.mode = 4;
	memset(buf, 'x', 64);
	CHECK_INT(so_report_game_json(buf, sizeof(buf), &g, &id), -1);
	CHECK(all_zero(buf, sizeof(buf)));
	g.mode = 0;

	/* identities: refused when missing, empty, too long or not printable ASCII */
	{
		char longs[SO_REPORT_STR_MAX + 2];
		SoReportIdent bad;
		memset(longs, 'a', sizeof(longs));
		longs[SO_REPORT_STR_MAX + 1] = '\0';
		bad = id; bad.uid = NULL; CHECK_INT(so_report_game_json(buf, sizeof(buf), &g, &bad), -1);
		bad = id; bad.play_key = ""; CHECK_INT(so_report_game_json(buf, sizeof(buf), &g, &bad), -1);
		bad = id; bad.match_id = longs; CHECK_INT(so_report_game_json(buf, sizeof(buf), &g, &bad), -1);
		bad = id; bad.play_key = "key\nwith-newline"; CHECK_INT(so_report_game_json(buf, sizeof(buf), &g, &bad), -1);
		bad = id; bad.player_uids[1] = "caf\xc3\xa9"; CHECK_INT(so_report_game_json(buf, sizeof(buf), &g, &bad), -1);
		/* no digest (an extracted game, an unreadable file: Dolphin's failed check): an empty isoHash */
		bad = id; bad.iso_md5 = NULL;
		CHECK(so_report_game_json(buf, sizeof(buf), &g, &bad) > 0 && strstr(buf, "\"isoHash\":\"\","));
		CHECK_INT(so_report_game_json(buf, sizeof(buf), NULL, &id), -1);
		CHECK_INT(so_report_game_json(buf, sizeof(buf), &g, NULL), -1);
		CHECK_INT(so_report_game_json(NULL, 0, &g, &id), -1);
		/* quote and backslash are escaped as serde_json does */
		bad = id; bad.match_id = "a\"b\\c";
		CHECK(so_report_game_json(buf, sizeof(buf), &g, &bad) > 0 && strstr(buf, "\"matchId\":\"a\\\"b\\\\c\","));

		/* the worst case fits the documented bound */
		longs[SO_REPORT_STR_MAX] = '\0';
		memset(longs, '"', SO_REPORT_STR_MAX);	/* every byte escaped: twice as long */
		bad.uid = bad.play_key = bad.match_id = longs;
		for (i = 0; i < SO_REPORT_PLAYERS; i++)
			bad.player_uids[i] = longs;
		g.duration_frames = g.game_index = g.tiebreak_index = 0xFFFFFFFFu;
		g.winner_idx = g.lras_initiator = -128;
		g.game_end_method = 255;
		g.stage_id = 0xFFFF;
		for (i = 0; i < SO_REPORT_PLAYERS; i++) {
			SoReportPlayer *p = &g.players[i];
			p->damage_bits = 0xB727CA61;	/* "-0.000010001095688494388": 24, the longest text in a 10^6 sweep */
			p->slot_type = p->stocks_remaining = p->character_id = p->color_id = p->starting_stocks = 255;
			p->starting_percent = 0xFFFF;
		}
		i = so_report_game_json(buf, sizeof(buf), &g, &bad);
		CHECK(i > 0 && i < SO_REPORT_GAME_JSON_MAX);
		i = so_report_status_json(buf, sizeof(buf), longs, longs, longs, "abnormal_completion");
		CHECK(i > 0 && i < SO_REPORT_STATUS_JSON_MAX);
		i = so_report_rank_json(buf, sizeof(buf), longs, longs, longs);
		CHECK(i > 0 && i < SO_REPORT_RANK_JSON_MAX);
	}
}

static void test_report_status_json(void)
{
	static const struct { u8 idx; const char *name; } map[] = {
		{1, "connecting"},
		{10, "game_setup_1"}, {11, "game_setup_2"}, {12, "game_setup_3"}, {13, "game_setup_4"},
		{14, "game_setup_5"}, {15, "game_setup_6"}, {16, "game_setup_7"},
		{20, "game_start_1"}, {21, "game_start_2"}, {22, "game_start_3"}, {23, "game_start_4"},
		{24, "game_start_5"}, {25, "game_start_6"}, {26, "game_start_7"},
		{30, "normal_completion"}, {31, "abnormal_completion"}, {40, "abandoned"},
	};
	int i, k, n;
	/* EXI_DeviceSlippi.h statusIdxMap, and nothing else */
	for (i = 0; i < 256; i++) {
		const char *want = NULL;
		for (k = 0; k < (int)(sizeof(map) / sizeof(map[0])); k++)
			if (map[k].idx == i)
				want = map[k].name;
		if (want)
			CHECK_STR(so_report_status_name((u8)i), want);
		else
			CHECK(so_report_status_name((u8)i) == NULL);
	}
	/* every status so_ranked queues has a body */
	for (k = 0; k < SO_RANKED_EV_KINDS; k++) {
		const char *s = so_ranked_event_name((u8)k);
		if (s)
			CHECK(so_report_status_json(buf, sizeof(buf), RV_MATCH, RV_UID, RV_KEY, s) > 0);
	}
	n = so_report_status_json(buf, sizeof(buf), RV_MATCH, RV_UID, RV_KEY, "game_start_2");
	CHECK_INT(n, (long)strlen(rv_status_json));
	CHECK_STR(buf, rv_status_json);
	memset(buf, 'x', sizeof(buf));
	CHECK_INT(so_report_status_json(buf, n, RV_MATCH, RV_UID, RV_KEY, "game_start_2"), -1);
	CHECK(all_zero(buf, n));
	CHECK_INT(so_report_status_json(buf, sizeof(buf), RV_MATCH, RV_UID, RV_KEY, "game_won"), -1);
	CHECK_INT(so_report_status_json(buf, sizeof(buf), RV_MATCH, RV_UID, RV_KEY, NULL), -1);
	CHECK_INT(so_report_status_json(buf, sizeof(buf), "", RV_UID, RV_KEY, "abandoned"), -1);
	CHECK_INT(so_report_status_json(buf, sizeof(buf), RV_MATCH, RV_UID, NULL, "abandoned"), -1);

	n = so_report_rank_json(buf, sizeof(buf), RV_MATCH, RV_UID, RV_KEY);
	CHECK_INT(n, (long)strlen(rv_rank_json));
	CHECK_STR(buf, rv_rank_json);
	CHECK_INT(so_report_rank_json(buf, n, RV_MATCH, RV_UID, RV_KEY), -1);
	CHECK(all_zero(buf, n));
	CHECK_INT(so_report_rank_json(buf, sizeof(buf), RV_MATCH, "", RV_KEY), -1);
}

static void test_report_floats(void)
{
	int i, bad = 0;
	char t[SO_REPORT_F64_TEXT_MAX];
	for (i = 0; i < NFLOATS; i++) {
		int n = so_report_f64_text(t, rv_floats[i].bits);
		test_checks++;
		if (n != (int)strlen(t) || strcmp(t, rv_floats[i].text) != 0 || n >= SO_REPORT_F64_TEXT_MAX) {
			if (bad++ < 10)
				printf("  f32 %08x: got %s, expected %s\n", (unsigned)rv_floats[i].bits, t, rv_floats[i].text);
			test_failures++;
		}
	}
	/* on the host, the text is the widened f64 again, exactly */
	for (i = 0; i < NFLOATS; i++) {
		u32 b = rv_floats[i].bits;
		float f;
		double back;
		if (((b >> 23) & 0xFF) == 0xFF)
			continue;
		memcpy(&f, &b, 4);
		so_report_f64_text(t, b);
		back = strtod(t, NULL);
		CHECK(back == (double)f);
	}
	CHECK_INT(so_report_f64_text(t, 0x7FC00000), 4);
	CHECK_STR(t, "null");
	so_report_f64_text(t, 0xFF800000); CHECK_STR(t, "null");
	so_report_f64_text(t, 0x80000000); CHECK_STR(t, "-0.0");
	so_report_f64_text(t, 0x41400000); CHECK_STR(t, "12.0");
	so_report_f64_text(t, 0x3DCCCCCD); CHECK_STR(t, "0.10000000149011612");	/* f32 0.1, as f64 */
	so_report_f64_text(t, 0x00000001); CHECK_STR(t, "1.401298464324817e-45");	/* the f64 digits, not the f32's "1e-45" */
}

void test_report(void)
{
	RUN(test_report_decode);
	RUN(test_report_game_json);
	RUN(test_report_status_json);
	RUN(test_report_floats);
}
