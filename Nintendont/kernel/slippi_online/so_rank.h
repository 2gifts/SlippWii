/* slippi_online/so_rank.h
 * A Ranked player's rank as the stock CSS shows it (docs/RANKED_PLAN.md, §4
 * "Rank presentation", task 15): the tier, the 0xE3 answer and the lookup of a
 * set's result that 0xE4 starts. Pure: no I/O, no logging, no clock of its own;
 * the caller (so_ranked_job.c) gives the time and a function that sends one request.
 *
 * Sources, slippi-rust-extensions 934f373 user/src/rank_fetcher/ (R):
 *   rank.rs      SlippiRank::decide, the tier table
 *   network.rs   run_match_result, update_rank: the lookup and its arithmetic
 *   mod.rs       RankFetcher: one lookup at a time; status Error at start
 * and Ishiiruka 07b2d287 EXI_DeviceSlippi.cpp handleGetRank (the 16 bytes),
 * prepareOnlineMatchState (B3's two rank bytes), SlippiMatchmaking.cpp
 * GetPlayerRank; slippi-ssbm-c a8623c8 ExiSlippi.h ExiSlippi_GetRank_Response
 * (packed) and Scenes/CSS/RankInfo/RankInfo.c (its reader).
 */
#ifndef SO_RANK_H
#define SO_RANK_H

#include "global.h"
#include "so_mm.h"

/* E3's fetch status (ExiSlippi.h RankInfo_FetchStatus). */
enum { SO_RANK_FETCHING, SO_RANK_FETCHED, SO_RANK_ERROR };

/* E3's visibility bits (RankInfo.h RankVisibility). The stock UI with both
 * shown is the only setting SlippWii has. */
#define SO_RANK_SHOW_LOCAL 1
#define SO_RANK_SHOW_OPPONENT 2
#define SO_RANK_SHOW_BOTH 3

#define SO_RANK_E3_LEN 16	/* sizeof(ExiSlippi_GetRank_Response), packed */
#define SO_RANK_ATTEMPT_MS 5000	/* one attempt's limit: slippi-gg-api default_timeout() */

/* The tier, 0 (unranked) to 19 (Grandmaster), of a rating given as f32 bits,
 * compared exactly as R's `f32 >= literal`. `ranked`: at least 5 rating
 * updates; `placed`: a global or regional placement above 0. */
u8 so_rank_tier(u32 rating, int ranked, int placed);
/* The tier of a matchmaker's rank record, read as GetPlayerRank reads it
 * (its ints signed). */
u8 so_rank_of(const SoRank *r);
/* B3's two rank bytes (offsets 0x0D/0x0E) for a Ranked match, by port: a
 * player's tier, or -1 when `visibility` hides that side. Written before the
 * players are ready too. (Other modes send 0, 0: the caller's.) */
void so_rank_b3(s8 out[2], const SoMatchResult *m, u8 visibility);

/* Starts sending one request for `match_id` and returns 0, or < 0 when it
 * can't now (offered again on the next so_rank_tick, no attempt spent). Its
 * end comes back through so_rank_answer with the same `tag`. The request is
 * so_report_rank_json's body, with the account's identity, sent with
 * so_http_request and SO_RANK_ATTEMPT_MS. Every send accepted (0) must be
 * answered exactly once, a call-off included (as an error), or nothing is
 * sent again. Calls into this state, E3's reads too, are the caller's to
 * serialise. */
typedef int (*SoRankSend)(void *ctx, const char *match_id, u32 tag);

typedef struct {
	/* What E3 says (R RankInfo, less the placements it doesn't send). */
	u8 status;
	s8 rank;
	s8 rank_change;
	u32 rating;	/* f32 bits */
	u32 update_count;
	u32 change;	/* f32 bits */
	/* The lookup. */
	u32 account;	/* the account the above belongs to */
	u32 set_gen;	/* the set it is for (so_ranked's generation) */
	u32 tag;	/* the last request's */
	u32 first;	/* this lookup's first request's tag */
	u32 out;	/* the request awaiting its answer (0: none) */
	u32 due;	/* when the next attempt may go (ms) */
	u8 live;	/* a lookup is running, its gaps included */
	u8 tries;	/* attempts answered (R's retry_index) */
	char match_id[SO_MATCH_ID_MAX];
	SoRankSend send;
	void *ctx;
} SoRankState;

#define SO_RANK_STALE (-1)

/* Everything forgotten, bound to `account` (a sign-in's generation): zeros
 * and status error, as R at start and at logout. A request still out stays
 * out until answered, and its answer is ignored. `s` starts zeroed (static)
 * before its first reset. */
void so_rank_reset(SoRankState *s, u32 account, SoRankSend send, void *ctx);
/* A rank read for this account outside a lookup (the users profile, R
 * overwrite_from_server): fetched, no change. SO_RANK_STALE for another
 * account or while a lookup runs. */
int so_rank_load(SoRankState *s, u32 account, u32 rating, u32 update_count, u16 global, u16 regional);
/* The same from the profile's answer (R UserInfoAPIResponse: rank {ratingOrdinal, ratingUpdateCount,
 * dailyGlobalPlacement, dailyRegionalPlacement}, the last two may be null or absent): 0, SO_RANK_STALE, or
 * SO_HTTP_BAD_ANSWER with nothing changed. */
int so_rank_profile(SoRankState *s, u32 account, const u8 *body, u32 len);
/* E4: looks up the result of set `set_gen` (match ID `match_id`). One lookup
 * at a time: while one runs for this set, ignored (R); a newer set's
 * replaces it. SO_RANK_STALE for another account, an older set or an ID
 * empty or too long. */
int so_rank_fetch(SoRankState *s, u32 account, u32 set_gen, const char *match_id, u32 now);
/* Sends the next attempt when it is due and nothing is out. */
void so_rank_tick(SoRankState *s, u32 now);
/* A request's end: `result` so_http_request's (0: a 2xx `body`), read with
 * so_http_graphql. SO_RANK_STALE when it is not the live lookup's. */
int so_rank_answer(SoRankState *s, u32 tag, int result, const u8 *body, u32 len, u32 now);
/* The E3 answer: SO_RANK_E3_LEN bytes, big-endian, the rest of `size` zero.
 * `size` is at least SO_RANK_E3_LEN. */
void so_rank_e3(const SoRankState *s, u8 visibility, u8 *out, u32 size);

#endif
