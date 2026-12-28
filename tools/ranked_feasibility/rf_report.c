/* tools/ranked_feasibility/rf_report.c
 * FEASIBILITY PROTOTYPE ONLY (docs/RANKED_FEASIBILITY.md, task 04): not built into the kernel, not
 * wired into the online path. Built against the kernel's headers only to measure what it costs.
 *
 * The game's report (the BD command, 369 bytes with the opcode, offsets from RANKED_PLAN "What the
 * server receives" 3) as reportOnlineGame's JSON, the status report, and the personal result
 * query, with the kernel's JSON writer (so_json.h) plus one function it lacks, so_jw_raw (below). Damage is an f32
 * the server reads as an f64: written here as its exact decimal value, by integers only (the
 * kernel has no floating point printf).
 */
#include "global.h"
#include "string.h"
#include "so_json.h"
#include "so_util.h"

/* A number already written as text, as a member's value (integrated, this is so_json.c's so_jw_raw:
 * jw_value_prefix then jw_put) */
static void so_jw_raw(SoJsonWriter *w, const char *text, int n)
{
	w->after_key = 0;
	if (w->len + n >= w->size) {
		w->overflow = 1;
		return;
	}
	memcpy(w->buf + w->len, text, n);
	w->len += n;
	w->buf[w->len] = '\0';
}

#define BD_SIZE 369
#define BD_PLAYERS 21
#define BD_BLOCK 57

/* The exact decimal value of an IEEE-754 single (bits), or -1 for an infinity or NaN, or when it
 * is 2^32 or more (no damage is). At most 1 + 10 + 1 + 149 characters. */
int rf_f32_decimal(u32 bits, char *out, int size)
{
	u32 exp = (bits >> 23) & 0xFF, mant = bits & 0x7FFFFF, whole, frac[5], i;
	int e, k, n = 0;
	if (exp == 0xFF || size < 164)
		return -1;
	if (bits & 0x80000000u)
		out[n++] = '-';
	if (exp)
		mant |= 0x800000;
	e = (exp ? (int)exp : 1) - 150;	/* value = mant * 2^e */
	if (e > 8)
		return -1;
	for (i = 0; i < 5; i++)
		frac[i] = 0;
	if (e >= 0) {
		whole = mant << e;
		k = 0;
	} else {
		k = -e;	/* the fraction's bits: up to 149 */
		whole = k >= 32 ? 0 : mant >> k;
		for (i = 0; i < 24; i++)	/* the fraction: mant's bits under 2^k */
			if ((u32)i < (u32)k && (mant >> i & 1))
				frac[i / 32] |= 1u << (i % 32);
	}
	n += so_snprintf(out + n, size - n, "%u", (unsigned)whole);
	if (k) {
		int any = 0;
		for (i = 0; i < 5; i++)
			any |= frac[i] != 0;
		if (any)
			out[n++] = '.';
		while (any) {
			u64 carry = 0;
			u32 digit;
			for (i = 0; i < 5; i++) {	/* frac *= 10 */
				u64 v = (u64)frac[i] * 10 + carry;
				frac[i] = (u32)v;
				carry = v >> 32;
			}
			for (i = 0, digit = 0; i < 4; i++)	/* the bits that rose over 2^k: the next digit */
				digit |= (frac[(k + i) / 32] >> ((k + i) % 32) & 1) << i;
			frac[k / 32] &= (k % 32) ? (1u << (k % 32)) - 1 : 0;
			for (i = (u32)k / 32 + 1; i < 5; i++)
				frac[i] = 0;
			out[n++] = (char)('0' + digit);
			any = 0;
			for (i = 0; i < 5; i++)
				any |= frac[i] != 0;
		}
	}
	out[n] = '\0';
	return n;
}

typedef struct {
	const char *uid, *play_key, *iso_hash, *match_id;
	const char *player_uids[4];
	int mode;
} RfReportIds;

static void key_long(SoJsonWriter *w, const char *key, long v)
{
	so_jw_key(w, key);
	so_jw_long(w, v);
}

/* reportOnlineGame's request body from a BD; the length, or < 0 (a bad damage, or no room) */
int rf_report_game(const u8 *bd, const RfReportIds *ids, char *out, int size)
{
	SoJsonWriter w;
	char num[164];
	int i;
	if (bd[0] != 0xBD)
		return -1;
	so_jw_init(&w, out, size);
	so_jw_object_begin(&w);
	so_jw_key(&w, "query");
	so_jw_string(&w, "mutation($report:OnlineGameReportInput!){reportOnlineGame(report:$report){success uploadUrl}}");
	so_jw_key(&w, "variables");
	so_jw_object_begin(&w);
	so_jw_key(&w, "report");
	so_jw_object_begin(&w);
	so_jw_key(&w, "fbUid");
	so_jw_string(&w, ids->uid);
	so_jw_key(&w, "playKey");
	so_jw_string(&w, ids->play_key);
	key_long(&w, "mode", ids->mode);
	so_jw_key(&w, "isoHash");
	so_jw_string(&w, ids->iso_hash);
	so_jw_key(&w, "matchId");
	so_jw_string(&w, ids->match_id);
	key_long(&w, "gameDurationFrames", (long)so_get_u32(bd + 2));
	key_long(&w, "gameIndex", (long)so_get_u32(bd + 6));
	key_long(&w, "tiebreakIndex", (long)so_get_u32(bd + 10));
	key_long(&w, "winnerIdx", (s8)bd[14]);
	key_long(&w, "gameEndMethod", bd[15]);
	key_long(&w, "lrasInitiator", (s8)bd[16]);
	key_long(&w, "stageId", so_get_u16(bd + BD_BLOCK + 0x0E));
	so_jw_key(&w, "players");
	so_jw_array_begin(&w);
	for (i = 0; i < 4; i++) {
		const u8 *p = bd + BD_PLAYERS + 9 * i, *b = bd + BD_BLOCK + 0x24 * i;
		int n = rf_f32_decimal(so_get_u32(p + 2), num, sizeof(num));
		if (n < 0)
			return -1;
		so_jw_object_begin(&w);
		so_jw_key(&w, "fbUid");
		so_jw_string(&w, ids->player_uids[i] ? ids->player_uids[i] : "");
		key_long(&w, "slotType", p[0]);
		so_jw_key(&w, "damageDone");
		so_jw_raw(&w, num, n);
		key_long(&w, "stocksRemaining", p[1]);
		key_long(&w, "characterId", b[0x60]);
		key_long(&w, "colorId", b[0x63]);
		key_long(&w, "startingStocks", b[0x62]);
		key_long(&w, "startingPercent", so_get_u16(b + 0x70));
		so_jw_object_end(&w);
	}
	so_jw_array_end(&w);
	so_jw_object_end(&w);
	so_jw_object_end(&w);
	so_jw_object_end(&w);
	return so_jw_finish(&w);
}

/* reportOnlineMatchStatus's request body */
int rf_report_status(const RfReportIds *ids, const char *status, char *out, int size)
{
	SoJsonWriter w;
	so_jw_init(&w, out, size);
	so_jw_object_begin(&w);
	so_jw_key(&w, "query");
	so_jw_string(&w, "mutation($report:OnlineMatchStatusReportInput!){reportOnlineMatchStatus(report:$report)}");
	so_jw_key(&w, "variables");
	so_jw_object_begin(&w);
	so_jw_key(&w, "report");
	so_jw_object_begin(&w);
	so_jw_key(&w, "matchId");
	so_jw_string(&w, ids->match_id);
	so_jw_key(&w, "fbUid");
	so_jw_string(&w, ids->uid);
	so_jw_key(&w, "playKey");
	so_jw_string(&w, ids->play_key);
	so_jw_key(&w, "status");
	so_jw_string(&w, status);
	so_jw_object_end(&w);
	so_jw_object_end(&w);
	so_jw_object_end(&w);
	return so_jw_finish(&w);
}

/* the answer to reportOnlineGame: 1 success (the upload URL in url, or ""), 0 not, < 0 unreadable */
int rf_report_answer(const char *text, u32 len, char *url, int url_size)
{
	SoJson doc, data, r, v;
	int ok;
	if (so_json_parse(&doc, text, len) < 0 || so_json_get(&doc, "errors", &v) == 0)
		return -1;
	if (so_json_get(&doc, "data", &data) < 0 || so_json_get(&data, "reportOnlineGame", &r) < 0)
		return -1;
	ok = so_json_get_bool(&r, "success", 0);
	so_json_get_string(&r, "uploadUrl", url, url_size, "");
	return ok;
}
