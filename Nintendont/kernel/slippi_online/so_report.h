/* slippi_online/so_report.h
 * What Slippi's server is told about a Ranked set, as bytes: Melee's 0xBD
 * game report decoded, and the three GraphQL request bodies Slippi Dolphin
 * 3.7.0 posts with it. Pure: no I/O, no allocation, no floating point, no
 * logging. so_ranked_job.c's worker sends these (docs/RANKED_PLAN.md, tasks 09
 * and 16).
 *
 * Sources (pins in RANKED_PLAN.md, "What the sources establish"):
 *   0xBD layout       Ishiiruka 3.7.0 SlippiExiTypes.h ReportGameQuery (packed,
 *                     big-endian) and EXI_DeviceSlippi.cpp handleReportGame
 *   request bodies    slippi-rust-extensions 934f373: game-reporter/src/
 *                     queue.rs (reportOnlineGame, reportOnlineMatchStatus),
 *                     types.rs (field names), user/src/rank_fetcher/network.rs
 *                     (getRankedMatchPersonalResult), slippi-gg-api/src/
 *                     graphql.rs (the {"query","variables"} body)
 *   number text       serde_json 1.0.140 and ryu 1.0.20 (Cargo.lock)
 *
 * The bodies are the bytes Dolphin's serde_json writes: compact, the
 * variables' keys sorted (serde_json there has no preserve_order, so a json!
 * object is a BTreeMap), "query" before "variables". Dolphin keeps those two
 * in a std HashMap, so its own order of the two varies run to run; this one
 * is one of the two it produces.
 *
 * The report says what the game said. Winner (-1 tie, -2 desync, -3
 * disconnect), end method and LRAS initiator pass through as Melee wrote
 * them, unknown values included; nothing here decides a winner.
 *
 * Secrets: the bodies carry the play key. This module never logs; a caller
 * must not log a body, and should wipe its buffer after the send. A body
 * that fails is wiped here.
 */
#ifndef SO_REPORT_H
#define SO_REPORT_H

#include "global.h"

#define SO_REPORT_BD_LEN 369	/* 0xBD with its opcode: sizeof(ReportGameQuery) */
#define SO_REPORT_PLAYERS 4	/* REPORT_PLAYER_COUNT */
#define SO_REPORT_STR_MAX 127	/* longest identity string taken (uid, play key, match ID) */

/* Longest bodies, for identity strings of SO_REPORT_STR_MAX (tests check
 * the worst case fits: every byte a quote, so escaped twice as long). */
#define SO_REPORT_GAME_JSON_MAX 3072	/* worst measured 2914 */
#define SO_REPORT_STATUS_JSON_MAX 1024	/* 1000 */
#define SO_REPORT_RANK_JSON_MAX 1280	/* 1224 */

/* Online modes the reporter's FFI enum has (Ranked 0, Unranked 1, Direct 2,
 * Teams 3). Party (4) has no value there: Dolphin's cast is undefined, so
 * a body for it is refused. */
#define SO_REPORT_MODE_MAX 3

typedef struct {
	u8 slot_type;		/* +0 */
	u8 stocks_remaining;	/* +1 */
	u32 damage_bits;	/* +2, the f32 exactly as Melee wrote it */
	u8 synced_stocks;	/* +6, for 0x86 (desync recovery), not reported */
	u16 synced_percent;	/* +7, likewise */
	/* from the game info block, 0x24 a player */
	u8 character_id;	/* block +0x60 */
	u8 starting_stocks;	/* block +0x62 */
	u8 color_id;		/* block +0x63 */
	u16 starting_percent;	/* block +0x70, u16 */
} SoReportPlayer;

typedef struct {
	u8 mode;		/* 1 */
	u32 duration_frames;	/* 2 */
	u32 game_index;		/* 6 */
	u32 tiebreak_index;	/* 10 */
	s8 winner_idx;		/* 14 */
	u8 game_end_method;	/* 15, unsigned */
	s8 lras_initiator;	/* 16 */
	u32 synced_seconds;	/* 17, for 0x86 */
	u16 stage_id;		/* game block (57) + 0x0E */
	SoReportPlayer players[SO_REPORT_PLAYERS];	/* 21, 9 bytes each */
} SoReportGame;

/* Decodes all SO_REPORT_BD_LEN bytes of a 0xBD, opcode included. 0, or -1
 * (nothing filled) for a NULL, a wrong length or another opcode. */
int so_report_decode(SoReportGame *g, const u8 *bd, u32 len);

/* Who a report is from and about. Strings are printable ASCII, at most
 * SO_REPORT_STR_MAX bytes; uid, play_key and match_id must not be empty. */
typedef struct {
	const char *uid;		/* the account this set was played on */
	const char *play_key;
	const char *match_id;		/* the matchmaker's full ID */
	const char *player_uids[SO_REPORT_PLAYERS];	/* in port order; NULL or "" for an empty slot */
	const u8 *iso_md5;		/* 16 bytes, the image's MD5 (sent as lowercase hex); NULL: none, an
					 * empty isoHash (Dolphin's failed check: so_disc.h) */
} SoReportIdent;

/* The request bodies. Each returns its length (the text is NUL-terminated),
 * or -1 for an invalid argument or a buffer too small; on -1 `out` is
 * zeroed, so no part of a key is left in it. */
int so_report_game_json(char *out, int size, const SoReportGame *g, const SoReportIdent *id);
/* `status`: one of so_report_status_name's strings or "poor_performance". */
int so_report_status_json(char *out, int size, const char *match_id, const char *uid,
	const char *play_key, const char *status);
int so_report_rank_json(char *out, int size, const char *match_id, const char *uid,
	const char *play_key);

/* 0xC4's status index as the string Dolphin sends (EXI_DeviceSlippi.h
 * statusIdxMap), NULL for an index it doesn't know (Dolphin ignores those). */
const char *so_report_status_name(u8 status_idx);

/* damageDone's text: the f32 widened to f64 (exact) and written as
 * serde_json writes an f64: ryu's shortest round-trip digits in ryu's
 * notation ("12.0", "0.10000000149011612", "1.401298464324817e-45", "-0.0"); "null" for NaN
 * or an infinity, as serde_json's Value has no such number. Integer-only,
 * bounded (at most ~210 digit steps on 36 16-bit limbs). `out` needs
 * SO_REPORT_F64_TEXT_MAX bytes; returns the length. */
#define SO_REPORT_F64_TEXT_MAX 32
int so_report_f64_text(char *out, u32 f32_bits);

#endif
