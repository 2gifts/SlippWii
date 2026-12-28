/* slippi_online/so_np_ranked.h
 * The two peer messages only Ranked uses, without ENet, for the unit tests:
 * their wire bytes, the checks a received one must pass, the game prep step
 * queue and the desync recovery state (so_netplay.c sends and receives them).
 *
 * Wire format, as Slippi Dolphin's SlippiNetplayClient writes them (SFML
 * packets: big-endian; a string is a u32 byte count then its bytes, no NUL),
 * both reliable on ENet channel 0:
 *   0x85 game prep step   u8 step, u8 char, u8 color, u8 stage[2]       6 bytes
 *        (SendGamePrepStep; no sender and no game number: the peer it came
 *        from says whose it is, ordered delivery says which setup)
 *   0x86 synced state     u8 sender port (0-3), u32 id length, the match
 *        ID, u32 game, u32 tiebreak, u32 seconds left, then four
 *        (u8 stocks, u16 percent)                                  30 + id bytes
 *        (SendSyncedGameState, sent when a Ranked game ends by method 7)
 *
 * Stricter than Dolphin, on purpose (docs/RANKED_PLAN.md, "Peer safety"): a
 * message of the wrong length, from a port that is not the peer's, for
 * another match or for a game a set cannot have is dropped; a step or a
 * state that contradicts one already taken is a fault the caller ends the
 * set on, never a silent overwrite; a stale poll cannot discard a step that
 * is still to be read; and timers and percents are compared without wrap.
 */
#ifndef SO_NP_RANKED_H
#define SO_NP_RANKED_H

#include "global.h"

#define SO_NP_MSG_GAME_PREP_STEP 0x85	/* NP_MSG_SLIPPI_COMPLETE_STEP */
#define SO_NP_MSG_SYNCED_STATE 0x86	/* NP_MSG_SLIPPI_SYNCED_STATE */

#define SO_NP_PREP_LEN 6		/* 0x85 with its id */
/* Step numbers a setup may use: 0..31. Dolphin keeps up to 32 steps
 * (SLIPPI_GAME_PREP_STEP_QUEUE_MAX); Slippi's GameSetup has 5 at most. */
#define SO_NP_PREP_STEPS 32
#define SO_NP_MATCH_ID_MAX 96		/* a match ID and its NUL (SoMatchResult.match_id) */
#define SO_NP_SYNCED_FIXED 30		/* 0x86's bytes besides the match ID */
#define SO_NP_SYNCED_MAX (SO_NP_SYNCED_FIXED + SO_NP_MATCH_ID_MAX - 1)
/* A Ranked set's games (so_ranked.h): 1..3, each played at most 5 times
 * (tiebreaks 0..4; GameSetup ends the set at 5). */
#define SO_NP_RANKED_GAMES 3
#define SO_NP_RANKED_TIEBREAKS 5
#define SO_NP_RECOVERY_SECONDS 1	/* timers further apart than this: no recovery */
#define SO_NP_RECOVERY_PERCENT 25	/* percents further apart than this: no recovery */

/* Results of the checks. >= 0 taken: */
#define SO_NP_MSG_OK 0
#define SO_NP_MSG_DUP 1		/* the same as one already taken: nothing new */
/* < 0 dropped, nothing changed (but CONFLICT and ORDER mark a fault): */
#define SO_NP_MSG_LENGTH (-1)	/* too short or too long, or not this message */
#define SO_NP_MSG_RANGE (-2)	/* a step, game or tiebreak no setup has */
#define SO_NP_MSG_SENDER (-3)	/* not from the peer it says, or from no opponent */
#define SO_NP_MSG_MATCH (-4)	/* another match's */
#define SO_NP_MSG_STALE (-5)	/* about a game already recovered from, or older than one held */
#define SO_NP_MSG_ORDER (-6)	/* a step older than one already taken */
#define SO_NP_MSG_CONFLICT (-7)	/* the same step or game, different values */

/* so_np_prep_poll */
#define SO_NP_PREP_FOUND 1
#define SO_NP_PREP_WAIT 0
#define SO_NP_PREP_FAULT (-1)

typedef struct {
	u8 step_idx;
	u8 char_selection;
	u8 char_color_selection;
	u8 stage_selections[2];
} SoGamePrepStep;

typedef struct {
	char match_id[SO_NP_MATCH_ID_MAX];	/* NUL-terminated */
	u32 game_index;		/* 1-based */
	u32 tiebreak_index;
	u32 seconds_remaining;
	u8 stocks_remaining[4];
	u16 current_health[4];	/* percent */
} SoSyncedState;

/* The opponent's game prep steps for the setup under way. Dolphin's queue
 * (GetGamePrepResults) drops every entry before the one asked for, the
 * matching one included only once a later step is asked for, and drops them
 * all when none matches: a poll for an old step then loses the steps after
 * it. Here every step taken is kept by number, and only those below the
 * newest step asked for are out of reach, so the same steps are found and a
 * stale poll loses nothing. Cleared when a game starts (StartSlippiGame). */
typedef struct {
	u32 seen;	/* one bit a step number taken since the clear */
	u8 floor;	/* steps below the newest asked for: discarded */
	u8 top;		/* the newest step taken, and 1 (0: none) */
	u8 fault;	/* a conflict or a step out of order: the setup cannot go on */
	SoGamePrepStep step[SO_NP_PREP_STEPS];
} SoPrepQueue;

/* An opponent's synced state, held from its arrival (it may come before ours
 * is sent) until the next game starts. */
typedef struct {
	u8 valid;
	u8 conflict;	/* a second, different state for the same game came */
	u16 consumed;	/* the newest game (game << 8 | tiebreak) recovered from; 0: none */
	SoSyncedState s;
} SoSyncedSlot;

/* GetDesyncRecoveryState */
typedef struct {
	u8 is_recovering;	/* we sent our synced state: this game restarts from it */
	u8 is_waiting;		/* an opponent's for the same game has not come */
	u8 is_error;		/* the states disagree: the set ends */
	SoSyncedState state;	/* the merged state, once neither waiting nor in error */
} SoDesyncRecovery;

/* ---- 0x85 ------------------------------------------------------------------ */

/* Writes SO_NP_PREP_LEN bytes. */
u32 so_np_prep_encode(const SoGamePrepStep *s, u8 *out);
/* The whole message, id included: SO_NP_MSG_OK, LENGTH or RANGE. */
int so_np_prep_decode(const u8 *msg, u32 len, SoGamePrepStep *out);

void so_np_prep_reset(SoPrepQueue *q);
/* A decoded step from the opponent: OK, DUP, RANGE, ORDER or CONFLICT. */
int so_np_prep_push(SoPrepQueue *q, const SoGamePrepStep *s);
/* GetGamePrepResults: the opponent's step `step_idx`, if it has come.
 * Steps below it are discarded; it stays for the next read. */
int so_np_prep_poll(SoPrepQueue *q, u8 step_idx, SoGamePrepStep *out);

/* ---- 0x86 ------------------------------------------------------------------ */

/* The opponent a message is from: its remote index (0..remote_count-1), or
 * SO_NP_MSG_SENDER. `peer_player` is the player whose connection it came on
 * (0xFF: none of ours). */
int so_np_check_sender(u8 claimed, u8 local_idx, u8 remote_count, u8 peer_player);

/* Writes 0x86 from `sender` into `out` (room for SO_NP_SYNCED_MAX); returns
 * its length, 0 if the match ID is unterminated. */
u32 so_np_synced_encode(u8 sender, const SoSyncedState *s, u8 *out);
/* The whole message, id included: SO_NP_MSG_OK, LENGTH or RANGE. */
int so_np_synced_decode(const u8 *msg, u32 len, u8 *sender, SoSyncedState *out);
/* A decoded state from the opponent of `slot`, for match `match_id` (length
 * `id_len`): OK, DUP, MATCH, STALE or CONFLICT. */
int so_np_synced_accept(SoSyncedSlot *slot, const SoSyncedState *s, const char *match_id, u32 id_len);
/* A game started: what the slot held is used up (or was never needed). */
void so_np_synced_consume(SoSyncedSlot *slot);
/* GetDesyncRecoveryState, from our state (NULL: we sent none) and each
 * opponent's slot. */
void so_np_synced_merge(const SoSyncedState *local, const SoSyncedSlot *remotes, int count, SoDesyncRecovery *out);

#endif
