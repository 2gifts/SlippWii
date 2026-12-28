/* slippi_online/so_ranked.h
 * A Ranked set's lifecycle and its outbox: what the kernel must tell Slippi's
 * server about one set, decided from what Melee and the matchmaker say, with
 * no I/O. so_exi.c drives it, so_ranked_job.c drains its outbox (docs/RANKED_PLAN.md, tasks 07, 16).
 *
 * What Slippi Dolphin 3.7.0 sends for a Ranked set, and from where:
 *   connecting               the matchmaker's assignment (SlippiMatchmaking.cpp)
 *   game_setup_N, N = 1..3   0xC4 index 9 + N, from GameSetup's minor_load, not on
 *                            tiebreaks (slippi-ssbm-c Scenes/Ranked/GameSetup.c)
 *   game_start_N             0xC4 index 19 + N, from InitOnlinePlay.asm at
 *                            StartMelee, not on tiebreaks
 *   one game report a game   0xBD, at every played game's end, tiebreaks and
 *                            interrupted games included (StartEngineLoop.asm,
 *                            ReportNoContestLRAS.asm at the game scene's exit)
 *   poor_performance         the match quality verdict (handleMatchQuality)
 *   normal_completion,       0xC2 end mode 0 / anything else
 *   abnormal_completion
 *   abandoned                leaving with a live Ranked assignment (~CEXISlippi)
 * (0xC4's map in EXI_DeviceSlippi.h also has 1, 13-16, 23-26, 30, 31 and 40;
 * Melee never sends those through 0xC4.)
 *
 * A set is best of three (CSSSceneDecide_Adv_IsRanked: max games 3). A tie
 * replays the game as a tiebreak with the same game number and the next
 * tiebreak number; a game ended by method 7 (an exit, a desync) counts as a
 * tie too (SinglesDetermineWinner). GameSetup cleans the connection up once
 * the tiebreak number reaches 5 (GameSetup.c minor_think), so a game number is
 * played at most 5 times: tiebreaks 0..4. The worst set is 15 played games,
 * and the outbox below has a slot for each event it can hold, by key: a
 * duplicate lands on its own slot, so capacity and deduplication hold by
 * construction.
 *
 * Stricter than Dolphin, on purpose: one terminal status a set, the first
 * (Dolphin reports every 0xC2, and can follow a completion with abandoned;
 * 3.7.0 was seen sending its completion twice after a peer vanished in
 * GameSetup, run 20261216-114404);
 * events out of the game's order are refused; a game report must belong to a
 * game that started. The module never decides a winner and never makes up a
 * missing report: what is in the outbox is what the game said.
 */
#ifndef SO_RANKED_H
#define SO_RANKED_H

#include "global.h"

#define SO_RANKED_MAX_GAMES 3		/* best of three */
#define SO_RANKED_PLAYS_PER_GAME 5	/* tiebreaks 0..4 */
#define SO_RANKED_MAX_REPORTS (SO_RANKED_MAX_GAMES * SO_RANKED_PLAYS_PER_GAME)
#define SO_RANKED_STATUS_SLOTS 9	/* connecting, 3 setups, 3 starts, poor_performance, the terminal */
#define SO_RANKED_SLOTS (SO_RANKED_STATUS_SLOTS + SO_RANKED_MAX_REPORTS)
#define SO_RANKED_BD_LEN 369		/* 0xBD with its opcode (SlippiExiTypes.h ReportGameQuery) */
#define SO_RANKED_MATCH_ID_MAX 96	/* the match ID and its NUL (SoMmMatch.match_id) */
#define SO_RANKED_MAX_STAGES 6

/* Results. >= 0 accepted: */
#define SO_RANKED_OK 0		/* taken, and an event queued if it makes one */
#define SO_RANKED_DUP 1		/* already had it: nothing new */
/* < 0 refused, nothing changed: */
#define SO_RANKED_STALE (-1)	/* another set's generation */
#define SO_RANKED_INVALID (-2)	/* malformed or out of range */
#define SO_RANKED_ORDER (-3)	/* not what can come next */
#define SO_RANKED_CONFLICT (-4)	/* contradicts what was already taken */
#define SO_RANKED_BUSY (-5)	/* the last set is unresolved */
#define SO_RANKED_OVER (-6)	/* the set is over */

typedef enum {
	SO_RANKED_IDLE,		/* no set since boot */
	SO_RANKED_ASSIGNED,	/* matched, connecting */
	SO_RANKED_PREPARING,	/* game setup (striking, counterpicks) */
	SO_RANKED_PLAYING,	/* a game is on and its report is still to come */
	SO_RANKED_RESOLVING,	/* the game's report came: a tiebreak, the next game or the end */
	SO_RANKED_RECOVERING,	/* the report said method 7: the replay restarts from synced state */
	SO_RANKED_CLOSED	/* set over or connection cleaned up; late reports still taken */
} SoRankedState;

/* What an event says: index into so_ranked_event_name's table. */
typedef enum {
	SO_RANKED_EV_CONNECTING,
	SO_RANKED_EV_GAME_SETUP_1,
	SO_RANKED_EV_GAME_START_1 = SO_RANKED_EV_GAME_SETUP_1 + SO_RANKED_MAX_GAMES,
	SO_RANKED_EV_POOR_PERFORMANCE = SO_RANKED_EV_GAME_START_1 + SO_RANKED_MAX_GAMES,
	SO_RANKED_EV_NORMAL_COMPLETION,
	SO_RANKED_EV_ABNORMAL_COMPLETION,
	SO_RANKED_EV_ABANDONED,
	SO_RANKED_EV_GAME_REPORT,	/* reportOnlineGame, not a status */
	SO_RANKED_EV_KINDS
} SoRankedEventKind;

enum { SO_RANKED_SLOT_EMPTY, SO_RANKED_SLOT_PENDING, SO_RANKED_SLOT_SENT, SO_RANKED_SLOT_FAILED };
/* how a delivery ended (so_ranked_done) */
enum { SO_RANKED_SENT, SO_RANKED_FAILED, SO_RANKED_DENIED };

typedef struct {
	u8 state;	/* SO_RANKED_SLOT_* */
	u8 kind;	/* SoRankedEventKind */
	u8 game;	/* 1-based, 0 when the event has none */
	u8 tiebreak;
	u8 tries;	/* attempts made at it (so_ranked_tried): a game report's retries resume from them */
	u16 seq;	/* emission order within the set */
} SoRankedSlot;

/* A validated assignment (task 06 checks it against the matchmaker's answer). */
typedef struct {
	const char *match_id;	/* NUL-terminated, shorter than SO_RANKED_MATCH_ID_MAX */
	u32 account_gen;	/* the account this boot signed in with */
	u8 local_port;		/* 1 or 2 */
	u8 is_host;
	u8 stage_count;		/* 0: Slippi's default list */
	u16 stages[SO_RANKED_MAX_STAGES];
	u8 iso_md5[16];
} SoRankedAssign;

typedef struct {
	u8 state;	/* SoRankedState */
	u8 local_port, is_host, stage_count;
	u32 gen;	/* this set's generation; 0 before the first */
	u32 account_gen;
	char match_id[SO_RANKED_MATCH_ID_MAX];
	u16 stages[SO_RANKED_MAX_STAGES];
	u8 iso_md5[16];

	u8 game, tiebreak;	/* the newest game started (0: none) */
	u8 game_open;		/* it has started and its report has not come */
	u8 detached;		/* 0xBA came: the peer is gone */
	u8 failed;		/* a delivery failed for good (diagnostics only: Slippi Dolphin goes on too) */
	u8 denied;		/* the server refused access: nothing more is offered, Ranked shut until boot */
	u16 next_seq;
	SoRankedSlot slot[SO_RANKED_SLOTS];
	u8 report[SO_RANKED_MAX_REPORTS][SO_RANKED_BD_LEN];
} SoRanked;

/* An outbox entry for the worker. Its pointers stay valid until the next
 * so_ranked_assign. */
typedef struct {
	u32 gen, account_gen;
	u8 slot, kind, game, tiebreak;
	const char *match_id;
	const u8 *report;	/* the 0xBD bytes for SO_RANKED_EV_GAME_REPORT, else NULL */
} SoRankedEvent;

void so_ranked_init(SoRanked *r);

/* Whether a new Ranked search may start: no set yet, or the last one is
 * closed and its outbox empty (a delivery that failed for good is no bar:
 * game-reporter queue.rs drops it and goes on), and access was never denied. */
int so_ranked_can_search(const SoRanked *r);

/* A new set (the old one, if any, is retired). Queues connecting. `gen_out`
 * gets the generation every later call for this set passes. */
int so_ranked_assign(SoRanked *r, const SoRankedAssign *a, u32 *gen_out);

/* 0xC4 from Melee: game_setup_N or game_start_N for the next game. */
int so_ranked_on_status(SoRanked *r, u32 gen, u8 status_idx);
/* A game began (its indices from the game's start). Needed for every play:
 * a tiebreak has no 0xC4, and a report is taken only for a play that began.
 * game_start_N (0xC4) also begins game N's tiebreak 0. */
int so_ranked_on_game_start(SoRanked *r, u32 gen, u32 game, u32 tiebreak);
/* 0xBD, all SO_RANKED_BD_LEN bytes from the opcode on. Copied as they are. */
int so_ranked_on_report(SoRanked *r, u32 gen, const u8 *bd, u32 len);
/* 0xC2 with its end mode. */
int so_ranked_on_set_complete(SoRanked *r, u32 gen, u8 end_mode);
/* 0xBA: the connection is cleaned up. Closes the set; a 0xC2 or a late 0xBD
 * may still follow. */
int so_ranked_on_cleanup(SoRanked *r, u32 gen);
/* The local match quality verdict (once a set). */
int so_ranked_on_poor_performance(SoRanked *r, u32 gen);
/* Leaving SlippWii with the set's connection still up (as Dolphin's exit). */
int so_ranked_on_exit(SoRanked *r, u32 gen);

/* The set a rank lookup (0xE4) is about: the newest, closed or not.
 * Returns its match ID, or NULL before any set. */
const char *so_ranked_rank_match(const SoRanked *r, u32 *gen_out);
/* Whether `gen` is the live set's (for callbacks). */
int so_ranked_is_current(const SoRanked *r, u32 gen);

/* The oldest undelivered event: 1 and `ev` filled, or 0. held: a game report
 * already tried (its retry) is passed over, for the next (a retry waits for the
 * gap between games; a first attempt goes as ever). */
int so_ranked_next_held(const SoRanked *r, int held, SoRankedEvent *ev);
#define so_ranked_next(r, ev) so_ranked_next_held((r), 0, (ev))
/* An attempt at a pending slot is made: its count of them, or < 0 (stale, not pending). */
int so_ranked_tried(SoRanked *r, u32 gen, u8 slot);
/* The worker is done with a slot. SO_RANKED_FAILED drops it (said in
 * `failed`); SO_RANKED_DENIED (access refused) also drops everything queued or
 * still to come for the set, and shuts Ranked until boot. */
int so_ranked_done(SoRanked *r, u32 gen, u8 slot, int outcome);

/* The status string the server takes ("connecting" ...), NULL for a game report. */
const char *so_ranked_event_name(u8 kind);

#endif
