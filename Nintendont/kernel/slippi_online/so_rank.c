/* slippi_online/so_rank.c
 * The rank the stock CSS shows, and the lookup of a set's result (so_rank.h).
 */
#include "so_rank.h"
#include "so_http.h"
#include "so_json.h"
#include "so_util.h"
#include "string.h"

/* R rank.rs: each tier's lowest rating, Bronze 2 (2) to Master 3 (18), as the
 * f32 literals' bits (tests/test_rank.c checks each against the literal). */
static const u32 floor_of[17] = {
	0x443f5b85, 0x44646e14, 0x4483dbd7, 0x44949c29, 0x44a47800, 0x44b36f5c,	/* 765.43 913.72 1054.87 1188.88 1315.75 1435.48 */
	0x44c1823d, 0x44ceb0a4, 0x44dafa8f, 0x44e66000, 0x44f0e0f6, 0x44fa7d71,	/* 1548.07 1653.52 1751.83 1843.0 1927.03 2003.92 */
	0x45019ab8, 0x4505847b, 0x4508fc00, 0x450e3000, 0x4512e000,	/* 2073.67 2136.28 2191.75 2275.0 2350.0 */
};

u8 so_rank_tier(u32 rating, int ranked, int placed)
{
	u8 t = 1;
	if (!ranked)
		return 0;
	/* Every floor is positive: a rating with its sign bit set (negatives, -0)
	 * or a NaN (bits above +inf's) is below them all, as `>=` says; a positive
	 * float's bits order as its value. */
	if (rating <= 0x7f800000)
		while (t < 18 && rating >= floor_of[t - 1])
			t++;
	return t >= 16 && placed ? 19 : t;	/* Grandmaster: at Master 1's floor, placed */
}

u8 so_rank_of(const SoRank *r)
{
	return so_rank_tier(r->rating, r->update_count >= 5, r->global_placement > 0 || r->regional_placement > 0);
}

void so_rank_b3(s8 out[2], const SoMatchResult *m, u8 visibility)
{
	int i;
	for (i = 0; i < 2; i++) {
		u8 bit = i == m->local_player_index ? SO_RANK_SHOW_LOCAL : SO_RANK_SHOW_OPPONENT;
		out[i] = !(visibility & bit) ? -1 : i < m->player_count ? (s8)so_rank_of(&m->players[i].rank) : 0;
	}
}

void so_rank_reset(SoRankState *s, u32 account, SoRankSend send, void *ctx)
{
	u32 tag = s->tag, out = s->out;
	memset(s, 0, sizeof(*s));
	s->status = SO_RANK_ERROR;
	s->account = account;
	s->send = send;
	s->ctx = ctx;
	s->tag = tag;
	s->out = out;
	s->first = tag + 1;	/* nothing sent before counts */
}

int so_rank_load(SoRankState *s, u32 account, u32 rating, u32 update_count, u16 global, u16 regional)
{
	if (account != s->account || s->live)
		return SO_RANK_STALE;
	s->status = SO_RANK_FETCHED;
	s->rank = (s8)so_rank_tier(rating, update_count >= 5, global || regional);
	s->rank_change = 0;
	s->rating = rating;
	s->update_count = update_count;
	s->change = 0;
	return 0;
}

int so_rank_fetch(SoRankState *s, u32 account, u32 set_gen, const char *match_id, u32 now)
{
	u32 n = strlen(match_id);
	if (account != s->account || (s32)(set_gen - s->set_gen) < 0 || !n || n >= SO_MATCH_ID_MAX)
		return SO_RANK_STALE;
	if (s->live && set_gen == s->set_gen)
		return 0;	/* one at a time (R mod.rs fetch_match_result) */
	memcpy(s->match_id, match_id, n + 1);
	s->set_gen = set_gen;
	s->first = s->tag + 1;	/* an older lookup's answer is ignored */
	s->live = 1;
	s->tries = 0;
	s->due = now;
	s->status = SO_RANK_FETCHING;
	so_rank_tick(s, now);
	return 0;
}

void so_rank_tick(SoRankState *s, u32 now)
{
	u32 tag;
	if (!s->live || s->out || (s32)(now - s->due) < 0)
		return;
	tag = ++s->tag ? s->tag : ++s->tag;	/* (0 is "none") */
	s->out = tag;
	if (s->send(s->ctx, s->match_id, tag) < 0)
		s->out = 0;	/* not sent: offered again, no attempt spent */
}

/* An unsigned field (R Option<u16>/Option<u32>, through serde_json's Value):
 * absent or null is 0; a number with a sign, a fraction or an exponent, or
 * over `max`, or another type, fails the answer. */
static int field_u32(const SoJson *o, const char *key, u32 max, u32 *out)
{
	SoJson v;
	const char *p;
	u32 x = 0;
	if (so_json_get(o, key, &v) == 0 && so_json_type(&v) != SO_JSON_NULL) {
		if (so_json_type(&v) != SO_JSON_NUMBER)
			return -1;
		for (p = v.start; p < v.end; p++) {
			if (*p < '0' || *p > '9' || x > (max - (u32)(*p - '0')) / 10)
				return -1;
			x = x * 10 + (u32)(*p - '0');
		}
	}
	*out = x;
	return 0;
}

/* An f32 field (R Option<f32>): absent or null is none (0, *has 0). */
static int field_f32(const SoJson *o, const char *key, u32 *out, int *has)
{
	SoJson v;
	*out = 0;
	*has = so_json_get(o, key, &v) == 0 && so_json_type(&v) != SO_JSON_NULL;
	if (!*has)
		return 0;
	if (so_json_type(&v) != SO_JSON_NUMBER)
		return -1;
	*out = so_json_f32(&v);
	return 0;
}

int so_rank_profile(SoRankState *s, u32 account, const u8 *body, u32 len)
{
	SoJson doc, r, v;
	u32 rating, global, regional, count;
	int has;
	if (so_json_parse(&doc, (const char *)body, len))
		return SO_HTTP_BAD_ANSWER;
	doc.dolphin = 1;
	if (so_json_type(&doc) != SO_JSON_OBJECT || so_json_get(&doc, "rank", &r) < 0 || so_json_type(&r) != SO_JSON_OBJECT
		|| field_f32(&r, "ratingOrdinal", &rating, &has) || !has
		|| so_json_get(&r, "ratingUpdateCount", &v) < 0 || so_json_type(&v) != SO_JSON_NUMBER
		|| field_u32(&r, "ratingUpdateCount", 0xffffffff, &count)
		|| field_u32(&r, "dailyGlobalPlacement", 0xffff, &global)
		|| field_u32(&r, "dailyRegionalPlacement", 0xffff, &regional))
		return SO_HTTP_BAD_ANSWER;
	return so_rank_load(s, account, rating, count, (u16)global, (u16)regional);
}

int so_rank_answer(SoRankState *s, u32 tag, int result, const u8 *body, u32 len, u32 now)
{
	SoJson data, p;
	u32 ordinal, global, regional, count, change;
	int has, prev;	/* (prev: first the ordinal's presence, unused) */
	float a, b;
	if (!tag || tag != s->out)
		return SO_RANK_STALE;
	s->out = 0;
	if (!s->live || (s32)(tag - s->first) < 0)
		return SO_RANK_STALE;	/* a lookup called off or replaced */
	s->tries++;
	/* R network.rs fetch_match_result: data.getRankedMatchPersonalResult must
	 * be an object holding a `participant` object; its fields may be null. */
	if (result || so_http_graphql(body, len, "getRankedMatchPersonalResult", &data)
		|| so_json_type(&data) != SO_JSON_OBJECT
		|| so_json_get(&data, "participant", &p) < 0 || so_json_type(&p) != SO_JSON_OBJECT
		|| field_f32(&p, "ordinal", &ordinal, &prev)
		|| field_u32(&p, "dailyGlobalPlacement", 0xffff, &global)
		|| field_u32(&p, "dailyRegionalPlacement", 0xffff, &regional)
		|| field_u32(&p, "ratingUpdateCount", 0xffffffff, &count)
		|| field_f32(&p, "ratingChange", &change, &has)) {
		/* run_match_result's Err: 1 s, then again; the third ends in error,
		 * the values shown kept. */
		if (s->tries >= 3) {
			s->status = SO_RANK_ERROR;
			s->live = 0;
		}
		s->due = now + 1000;
		return 0;
	}
	if (!has && s->tries < 3) {
		s->due = now + 3000;	/* not processed yet: 3 s, then again */
		return 0;
	}
	/* update_rank: the pre-match values; the change added in f32 (always, as
	 * R adds its 0.0 too) and one more update when there is a change. Never
	 * a change of our own. */
	prev = so_rank_tier(ordinal, count >= 5, global || regional);
	memcpy(&a, &ordinal, 4);
	memcpy(&b, &change, 4);
	a += b;
	memcpy(&s->rating, &a, 4);
	s->update_count = count + (u32)has;
	s->change = change;
	s->rank = (s8)so_rank_tier(s->rating, s->update_count >= 5, global || regional);
	s->rank_change = (s8)(s->rank - prev);
	s->status = SO_RANK_FETCHED;
	s->live = 0;
	return 0;
}

void so_rank_e3(const SoRankState *s, u8 visibility, u8 *out, u32 size)
{
	memset(out, 0, size);
	out[0] = visibility;
	out[1] = s->status;
	out[2] = (u8)s->rank;
	so_put_u32(out + 3, s->rating);
	so_put_u32(out + 7, s->update_count);
	so_put_u32(out + 11, s->change);
	out[15] = (u8)s->rank_change;
}
