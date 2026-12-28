/* slippi_online/so_report.c
 * Melee's 0xBD decoded and the GraphQL bodies for Slippi's game, status and
 * rank requests (so_report.h). Pure, integer-only: the kernel is built with
 * -msoft-float, so there is no float type here, and no 64-bit arithmetic.
 * The only division is a u32 by 10 (at -Os, devkitARM calls libgcc's
 * __aeabi_uidivmod for it; the kernel links be/libgcc.a).
 */
#include "so_report.h"
#include "string.h"

/* ---- 0xBD ----------------------------------------------------------------- */

/* Offsets from the opcode: ReportGameQuery is #pragma pack(1), so
 * 1 + 1 + 4*3 + 1*3 + 4 = 21 bytes of header, 4 players of
 * 1+1+4+1+2 = 9 bytes, then the 312-byte game info block at 57. */
#define BD_OPCODE 0xBD
#define BD_MODE 1
#define BD_DURATION 2
#define BD_GAME 6
#define BD_TIEBREAK 10
#define BD_WINNER 14
#define BD_METHOD 15
#define BD_LRAS 16
#define BD_SYNCED_TIMER 17
#define BD_PLAYERS 21
#define BD_PLAYER_SIZE 9
#define BD_BLOCK 57
#define BD_BLOCK_LEN 312
/* in the block (handleReportGame) */
#define BLOCK_STAGE 0x0E	/* u16 */
#define BLOCK_PLAYER 0x60
#define BLOCK_STRIDE 0x24
#define BLOCK_CHAR 0x00		/* + BLOCK_PLAYER */
#define BLOCK_STOCKS 0x02
#define BLOCK_COLOR 0x03
#define BLOCK_PERCENT 0x10	/* 0x70: u16 */

static u32 get_u32(const u8 *p)
{
	return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static u16 get_u16(const u8 *p)
{
	return (u16)((p[0] << 8) | p[1]);
}

int so_report_decode(SoReportGame *g, const u8 *bd, u32 len)
{
	const u8 *block;
	int i;
	if (!g || !bd || len != SO_REPORT_BD_LEN || bd[0] != BD_OPCODE)
		return -1;
	memset(g, 0, sizeof(*g));
	g->mode = bd[BD_MODE];
	g->duration_frames = get_u32(bd + BD_DURATION);
	g->game_index = get_u32(bd + BD_GAME);
	g->tiebreak_index = get_u32(bd + BD_TIEBREAK);
	g->winner_idx = (s8)bd[BD_WINNER];
	g->game_end_method = bd[BD_METHOD];
	g->lras_initiator = (s8)bd[BD_LRAS];
	g->synced_seconds = get_u32(bd + BD_SYNCED_TIMER);
	block = bd + BD_BLOCK;
	g->stage_id = get_u16(block + BLOCK_STAGE);
	for (i = 0; i < SO_REPORT_PLAYERS; i++) {
		const u8 *p = bd + BD_PLAYERS + BD_PLAYER_SIZE * i;
		const u8 *b = block + BLOCK_PLAYER + BLOCK_STRIDE * i;
		SoReportPlayer *o = &g->players[i];
		o->slot_type = p[0];
		o->stocks_remaining = p[1];
		o->damage_bits = get_u32(p + 2);
		o->synced_stocks = p[6];
		o->synced_percent = get_u16(p + 7);
		o->character_id = b[BLOCK_CHAR];
		o->starting_stocks = b[BLOCK_STOCKS];
		o->color_id = b[BLOCK_COLOR];
		o->starting_percent = get_u16(b + BLOCK_PERCENT);
	}
	return 0;
}

/* ---- f32 -> serde_json's f64 text ----------------------------------------- */

/* A non-negative integer in 16-bit limbs, least significant first. The
 * biggest value is the upper bound of the smallest subnormal scaled to an
 * integer: (2^55 + 2) * 5^203 < 2^527, 33 limbs. */
#define BN_LIMBS 36
typedef struct {
	u16 d[BN_LIMBS];
	int n;		/* limbs in use; d[n-1] != 0, or n == 0 for zero */
} Bn;

static void bn_set(Bn *b, u32 v)
{
	memset(b, 0, sizeof(*b));
	while (v) {
		b->d[b->n++] = (u16)v;
		v >>= 16;
	}
}

static void bn_trim(Bn *b)
{
	while (b->n > 0 && b->d[b->n - 1] == 0)
		b->n--;
}

static void bn_mul_small(Bn *b, u32 m)	/* m < 2^16 */
{
	u32 carry = 0;
	int i;
	for (i = 0; i < b->n; i++) {
		u32 t = (u32)b->d[i] * m + carry;
		b->d[i] = (u16)t;
		carry = t >> 16;
	}
	if (carry && b->n < BN_LIMBS)
		b->d[b->n++] = (u16)carry;
}

static void bn_shl(Bn *b, int bits)
{
	int words = bits >> 4, s = bits & 15, i;
	if (b->n == 0)
		return;
	if (s) {
		u32 carry = 0;
		for (i = 0; i < b->n; i++) {
			u32 t = ((u32)b->d[i] << s) | carry;
			b->d[i] = (u16)t;
			carry = t >> 16;
		}
		if (carry && b->n < BN_LIMBS)
			b->d[b->n++] = (u16)carry;
	}
	if (words) {
		for (i = b->n - 1; i >= 0; i--)
			if (i + words < BN_LIMBS)
				b->d[i + words] = b->d[i];
		for (i = 0; i < words; i++)
			b->d[i] = 0;
		b->n += words;
		if (b->n > BN_LIMBS)
			b->n = BN_LIMBS;
	}
}

static void bn_add_small(Bn *b, u32 v)	/* v < 2^16 */
{
	int i;
	for (i = 0; v; i++) {
		u32 t;
		if (i >= b->n) {
			if (b->n >= BN_LIMBS)
				return;
			b->d[b->n++] = 0;
		}
		t = (u32)b->d[i] + v;
		b->d[i] = (u16)t;
		v = t >> 16;
	}
}

static void bn_sub_small(Bn *b, u32 v)	/* v < 2^16, b >= v */
{
	int i;
	for (i = 0; v && i < b->n; i++) {
		u32 t = b->d[i];
		if (t >= v) {
			b->d[i] = (u16)(t - v);
			v = 0;
		} else {
			b->d[i] = (u16)(t + 0x10000 - v);
			v = 1;
		}
	}
	bn_trim(b);
}

/* b /= 10; returns b % 10. */
static u32 bn_divmod10(Bn *b)
{
	u32 rem = 0;
	int i;
	for (i = b->n - 1; i >= 0; i--) {
		u32 cur = (rem << 16) | b->d[i];
		u32 q = cur / 10;
		rem = cur - q * 10;
		b->d[i] = (u16)q;
	}
	bn_trim(b);
	return rem;
}

static u32 bn_mod10(const Bn *b)
{
	Bn t = *b;
	return bn_divmod10(&t);
}

static int bn_cmp(const Bn *a, const Bn *b)
{
	int i;
	if (a->n != b->n)
		return a->n < b->n ? -1 : 1;
	for (i = a->n - 1; i >= 0; i--)
		if (a->d[i] != b->d[i])
			return a->d[i] < b->d[i] ? -1 : 1;
	return 0;
}

/* X * 2^e2 as an integer at the scale 10^e10: X << e2 (e10 = 0) for e2 >= 0,
 * else X * 5^-e2 (e10 = e2), since 2^-k = 5^k / 10^k. */
static void bn_scale(Bn *b, int e2)
{
	int k;
	if (e2 >= 0) {
		bn_shl(b, e2);
		return;
	}
	for (k = -e2; k >= 6; k -= 6)
		bn_mul_small(b, 15625);	/* 5^6 */
	for (; k > 0; k--)
		bn_mul_small(b, 5);
}

/* Ryu's d2d (ryu 1.0.20 src/d2s.rs) on exact integers. Ryu starts from a
 * truncated scale and tracks, in vm/vr_is_trailing_zeros, whether the digits
 * it cut were zero; here every value starts exact, so those flags start true
 * and the same loop, removing digits while vp/10 > vm/10, ends at the same
 * place with the same rounding: the shortest digits in the interval, rounded
 * from v half-up, an exact half to even. */
static int shortest_digits(u32 f32_bits, char *digits, int *exp10)
{
	u32 e8 = (f32_bits >> 23) & 0xFF, m = f32_bits & 0x7FFFFF, mf;
	int ef, bits, shift, e2, removed = 0, n, i;
	u32 mm_shift, last = 0;
	int vm_tz = 1, vr_tz = 1;
	Bn vr, vp, vm;
	char tmp[24];

	/* the f32 as mf * 2^ef */
	if (e8 == 0) {
		mf = m;
		ef = -149;
	} else {
		mf = m | 0x800000;
		ef = (int)e8 - 150;
	}
	/* widened to f64 it is m2 * 2^(e2 + 2) with m2's bit 52 set: every
	 * nonzero f32 is a normal f64 */
	for (bits = 0; (mf >> bits) != 0; bits++)
		;
	shift = 53 - bits;		/* m2 = mf << shift */
	e2 = ef - shift - 2;		/* ryu's e2: two more bits for the bounds */
	/* the lower gap halves at a power of two (f64 mantissa field zero) */
	mm_shift = (mf != (1u << (bits - 1))) ? 1 : 0;
	/* mv = 4 * m2, mp = mv + 2, mm = mv - 1 - mm_shift; m2 is even (its
	 * low 29 bits are zero), so ryu accepts both bounds */
	bn_set(&vr, mf);
	bn_shl(&vr, shift + 2);
	vp = vr;
	bn_add_small(&vp, 2);
	vm = vr;
	bn_sub_small(&vm, 1 + mm_shift);
	bn_scale(&vr, e2);
	bn_scale(&vp, e2);
	bn_scale(&vm, e2);

	for (;;) {
		Bn p10 = vp, m10 = vm;
		u32 vm_mod;
		bn_divmod10(&p10);
		vm_mod = bn_divmod10(&m10);
		if (bn_cmp(&p10, &m10) <= 0)
			break;
		vm_tz &= vm_mod == 0;
		vr_tz &= last == 0;
		last = bn_divmod10(&vr);
		vp = p10;
		vm = m10;
		removed++;
	}
	if (vm_tz) {
		while (bn_mod10(&vm) == 0 && vm.n > 0) {
			vr_tz &= last == 0;
			last = bn_divmod10(&vr);
			bn_divmod10(&vp);
			bn_divmod10(&vm);
			removed++;
		}
	}
	if (vr_tz && last == 5 && (bn_mod10(&vr) & 1) == 0)
		last = 4;	/* round an exact .5 to even */
	/* accept_bounds is true: take vr + 1 only when vr is below an
	 * excluded vm, or to round up */
	if ((bn_cmp(&vr, &vm) == 0 && !vm_tz) || last >= 5)
		bn_add_small(&vr, 1);

	/* the digits, most significant first */
	n = 0;
	do {
		tmp[n++] = (char)('0' + bn_divmod10(&vr));
	} while (vr.n > 0 && n < (int)sizeof(tmp));
	for (i = 0; i < n; i++)
		digits[i] = tmp[n - 1 - i];
	*exp10 = (e2 >= 0 ? 0 : e2) + removed;
	return n;
}

static int put_exponent(char *p, int k)
{
	int n = 0;
	char t[4];
	int i = 0;
	if (k < 0) {
		p[n++] = '-';
		k = -k;
	}
	do {
		t[i++] = (char)('0' + k % 10);
		k /= 10;
	} while (k);
	while (i)
		p[n++] = t[--i];
	return n;
}

int so_report_f64_text(char *out, u32 f32_bits)
{
	char digits[24];
	int len, k, kk, n = 0, i;
	if (((f32_bits >> 23) & 0xFF) == 0xFF) {
		memcpy(out, "null", 5);	/* NaN, +-Inf: Number::from_f64 is None */
		return 4;
	}
	if (f32_bits >> 31)
		out[n++] = '-';
	if ((f32_bits & 0x7FFFFFFF) == 0) {
		memcpy(out + n, "0.0", 4);
		return n + 3;
	}
	len = shortest_digits(f32_bits, digits, &k);
	kk = len + k;	/* 10^(kk-1) <= v < 10^kk */
	/* ryu 1.0.20 src/pretty/mod.rs format64 */
	if (k >= 0 && kk <= 16) {		/* 1234e7 -> 12340000000.0 */
		for (i = 0; i < len; i++)
			out[n++] = digits[i];
		for (i = len; i < kk; i++)
			out[n++] = '0';
		out[n++] = '.';
		out[n++] = '0';
	} else if (kk > 0 && kk <= 16) {	/* 1234e-2 -> 12.34 */
		for (i = 0; i < len; i++) {
			if (i == kk)
				out[n++] = '.';
			out[n++] = digits[i];
		}
	} else if (kk > -5 && kk <= 0) {	/* 1234e-6 -> 0.001234 */
		out[n++] = '0';
		out[n++] = '.';
		for (i = kk; i < 0; i++)
			out[n++] = '0';
		for (i = 0; i < len; i++)
			out[n++] = digits[i];
	} else {				/* 1e30, 1234e30 -> 1.234e33 */
		out[n++] = digits[0];
		if (len > 1) {
			out[n++] = '.';
			for (i = 1; i < len; i++)
				out[n++] = digits[i];
		}
		out[n++] = 'e';
		n += put_exponent(out + n, kk - 1);
	}
	out[n] = '\0';
	return n;
}

/* ---- JSON bodies --------------------------------------------------------- */

/* The operations' text, byte for byte the Rust raw strings (LF endings:
 * slippi-rust-extensions' .gitattributes has "* text=auto eol=lf"). */
static const char game_query[] =
	"\n"
	"        mutation ($report: OnlineGameReportInput!) {\n"
	"            reportOnlineGame (report: $report) {\n"
	"                success\n"
	"                uploadUrl\n"
	"            }\n"
	"        }\n"
	"    ";
static const char status_query[] =
	"\n"
	"        mutation ($report: OnlineMatchStatusReportInput!) {\n"
	"            reportOnlineMatchStatus (report: $report)\n"
	"        }\n"
	"    ";
static const char rank_query[] =
	"\n"
	"        query ($request: OnlineMatchRequestInput!) {\n"
	"            getRankedMatchPersonalResult(request: $request) {\n"
	"                participant {\n"
	"                    ordinal\n"
	"                    dailyGlobalPlacement\n"
	"                    dailyRegionalPlacement\n"
	"                    ratingUpdateCount\n"
	"                    ratingChange\n"
	"                }\n"
	"            }\n"
	"        }\n"
	"    ";

typedef struct {
	char *buf;
	int size, len, bad;
} Out;

static void put(Out *o, const char *s, int n)
{
	if (o->bad || n > o->size - 1 - o->len) {
		o->bad = 1;
		return;
	}
	memcpy(o->buf + o->len, s, n);
	o->len += n;
	o->buf[o->len] = '\0';
}

static void puts_(Out *o, const char *s)
{
	put(o, s, (int)strlen(s));
}

/* A JSON string as serde_json writes one: '"' and '\\' escaped, control
 * characters as \b \t \n \f \r or \u00xx (lowercase), the rest as is. */
static void put_string(Out *o, const char *s)
{
	static const char hex[] = "0123456789abcdef";
	put(o, "\"", 1);
	for (; *s; s++) {
		u8 c = (u8)*s;
		char e[6];
		if (c == '"' || c == '\\') {
			e[0] = '\\';
			e[1] = (char)c;
			put(o, e, 2);
		} else if (c < 0x20) {
			e[0] = '\\';
			switch (c) {
			case '\b': e[1] = 'b'; put(o, e, 2); break;
			case '\t': e[1] = 't'; put(o, e, 2); break;
			case '\n': e[1] = 'n'; put(o, e, 2); break;
			case '\f': e[1] = 'f'; put(o, e, 2); break;
			case '\r': e[1] = 'r'; put(o, e, 2); break;
			default:
				e[1] = 'u'; e[2] = '0'; e[3] = '0';
				e[4] = hex[c >> 4]; e[5] = hex[c & 15];
				put(o, e, 6);
			}
		} else {
			put(o, (const char *)&c, 1);
		}
	}
	put(o, "\"", 1);
}

static void put_u32(Out *o, u32 v)
{
	char t[10];
	int i = 0;
	char r[10];
	int n = 0;
	do {
		u32 q = v / 10;
		t[i++] = (char)('0' + (v - q * 10));
		v = q;
	} while (v);
	while (i)
		r[n++] = t[--i];
	put(o, r, n);
}

static void put_s32(Out *o, s32 v)
{
	if (v < 0) {
		put(o, "-", 1);
		put_u32(o, (u32)0 - (u32)v);
	} else {
		put_u32(o, (u32)v);
	}
}

static void put_key(Out *o, const char *key)
{
	put_string(o, key);
	put(o, ":", 1);
}

/* An identity string: printable ASCII, 1..SO_REPORT_STR_MAX bytes (0 allowed
 * when `may_be_empty`). Stricter than Dolphin, which takes any string. */
static int ident_ok(const char *s, int may_be_empty)
{
	int n = 0;
	if (!s)
		return may_be_empty;
	for (; s[n]; n++) {
		if ((u8)s[n] < 0x20 || (u8)s[n] > 0x7E || n >= SO_REPORT_STR_MAX)
			return 0;
	}
	return n > 0 || may_be_empty;
}

static void begin(Out *o, char *out, int size, const char *query, const char *var)
{
	o->buf = out;
	o->size = size;
	o->len = 0;
	o->bad = !out || size <= 0;
	if (!o->bad)
		out[0] = '\0';
	puts_(o, "{\"query\":");
	put_string(o, query);
	puts_(o, ",\"variables\":{");
	put_key(o, var);
	puts_(o, "{");
}

static int finish(Out *o)
{
	puts_(o, "}}}");
	if (o->bad) {
		if (o->buf && o->size > 0)
			memset(o->buf, 0, o->size);
		return -1;
	}
	return o->len;
}

static int fail(char *out, int size)
{
	if (out && size > 0)
		memset(out, 0, size);
	return -1;
}

int so_report_game_json(char *out, int size, const SoReportGame *g, const SoReportIdent *id)
{
	static const char hex[] = "0123456789abcdef";
	char iso[33], dmg[SO_REPORT_F64_TEXT_MAX];
	Out o;
	int i;
	if (!g || !id || g->mode > SO_REPORT_MODE_MAX
	    || !ident_ok(id->uid, 0) || !ident_ok(id->play_key, 0) || !ident_ok(id->match_id, 0))
		return fail(out, size);
	for (i = 0; i < SO_REPORT_PLAYERS; i++)
		if (!ident_ok(id->player_uids[i], 1))
			return fail(out, size);
	for (i = 0; id->iso_md5 && i < 16; i++) {
		iso[2 * i] = hex[id->iso_md5[i] >> 4];
		iso[2 * i + 1] = hex[id->iso_md5[i] & 15];
	}
	iso[id->iso_md5 ? 32 : 0] = '\0';	/* (none: Dolphin's failed check, an empty isoHash) */

	/* GameReportRequestPayload's fields, sorted by key */
	begin(&o, out, size, game_query, "report");
	put_key(&o, "fbUid"); put_string(&o, id->uid);
	puts_(&o, ","); put_key(&o, "gameDurationFrames"); put_u32(&o, g->duration_frames);
	puts_(&o, ","); put_key(&o, "gameEndMethod"); put_u32(&o, g->game_end_method);
	puts_(&o, ","); put_key(&o, "gameIndex"); put_u32(&o, g->game_index);
	puts_(&o, ","); put_key(&o, "isoHash"); put_string(&o, iso);
	puts_(&o, ","); put_key(&o, "lrasInitiator"); put_s32(&o, g->lras_initiator);
	puts_(&o, ","); put_key(&o, "matchId"); put_string(&o, id->match_id);
	puts_(&o, ","); put_key(&o, "mode"); put_u32(&o, g->mode);
	puts_(&o, ","); put_key(&o, "playKey"); put_string(&o, id->play_key);
	puts_(&o, ","); put_key(&o, "players"); puts_(&o, "[");
	for (i = 0; i < SO_REPORT_PLAYERS; i++) {
		const SoReportPlayer *p = &g->players[i];
		const char *uid = id->player_uids[i] ? id->player_uids[i] : "";
		if (i)
			puts_(&o, ",");
		/* PlayerReport's fields, sorted by key */
		puts_(&o, "{");
		put_key(&o, "characterId"); put_u32(&o, p->character_id);
		puts_(&o, ","); put_key(&o, "colorId"); put_u32(&o, p->color_id);
		so_report_f64_text(dmg, p->damage_bits);
		puts_(&o, ","); put_key(&o, "damageDone"); puts_(&o, dmg);
		puts_(&o, ","); put_key(&o, "fbUid"); put_string(&o, uid);
		puts_(&o, ","); put_key(&o, "slotType"); put_u32(&o, p->slot_type);
		puts_(&o, ","); put_key(&o, "startingPercent"); put_u32(&o, p->starting_percent);
		puts_(&o, ","); put_key(&o, "startingStocks"); put_u32(&o, p->starting_stocks);
		puts_(&o, ","); put_key(&o, "stocksRemaining"); put_u32(&o, p->stocks_remaining);
		puts_(&o, "}");
	}
	puts_(&o, "]");
	puts_(&o, ","); put_key(&o, "stageId"); put_u32(&o, g->stage_id);
	puts_(&o, ","); put_key(&o, "tiebreakIndex"); put_u32(&o, g->tiebreak_index);
	puts_(&o, ","); put_key(&o, "winnerIdx"); put_s32(&o, g->winner_idx);
	return finish(&o);
}

static const char *const status_names[] = {
	"connecting",
	"game_setup_1", "game_setup_2", "game_setup_3", "game_setup_4",
	"game_setup_5", "game_setup_6", "game_setup_7",
	"game_start_1", "game_start_2", "game_start_3", "game_start_4",
	"game_start_5", "game_start_6", "game_start_7",
	"normal_completion", "abnormal_completion", "abandoned",
	"poor_performance",	/* handleMatchQuality, not 0xC4 */
};

const char *so_report_status_name(u8 idx)
{
	if (idx == 1)
		return status_names[0];
	if (idx >= 10 && idx <= 16)
		return status_names[1 + idx - 10];
	if (idx >= 20 && idx <= 26)
		return status_names[8 + idx - 20];
	if (idx == 30 || idx == 31)
		return status_names[15 + idx - 30];
	if (idx == 40)
		return status_names[17];
	return NULL;
}

static int status_known(const char *s)
{
	u32 i;
	if (!s)
		return 0;
	for (i = 0; i < sizeof(status_names) / sizeof(status_names[0]); i++)
		if (strcmp(s, status_names[i]) == 0)
			return 1;
	return 0;
}

int so_report_status_json(char *out, int size, const char *match_id, const char *uid,
	const char *play_key, const char *status)
{
	Out o;
	if (!ident_ok(match_id, 0) || !ident_ok(uid, 0) || !ident_ok(play_key, 0) || !status_known(status))
		return fail(out, size);
	begin(&o, out, size, status_query, "report");
	put_key(&o, "fbUid"); put_string(&o, uid);
	puts_(&o, ","); put_key(&o, "matchId"); put_string(&o, match_id);
	puts_(&o, ","); put_key(&o, "playKey"); put_string(&o, play_key);
	puts_(&o, ","); put_key(&o, "status"); put_string(&o, status);
	return finish(&o);
}

int so_report_rank_json(char *out, int size, const char *match_id, const char *uid,
	const char *play_key)
{
	Out o;
	if (!ident_ok(match_id, 0) || !ident_ok(uid, 0) || !ident_ok(play_key, 0))
		return fail(out, size);
	begin(&o, out, size, rank_query, "request");
	put_key(&o, "fbUid"); put_string(&o, uid);
	puts_(&o, ","); put_key(&o, "matchId"); put_string(&o, match_id);
	puts_(&o, ","); put_key(&o, "playKey"); put_string(&o, play_key);
	return finish(&o);
}
