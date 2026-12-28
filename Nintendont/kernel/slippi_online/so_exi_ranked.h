/* slippi_online/so_exi_ranked.h
 * The EXI device's Ranked side (docs/RANKED_PLAN.md tasks 12-15): what Slippi Dolphin's CEXISlippi
 * does for a Ranked set, as pure steps so_exi.c calls with the client lock held. No I/O, no lock,
 * no allocation, no log: so_exi.c owns those (and the one SoXr, on the online heap from the first
 * Ranked assignment: nothing of it is in the kernel's data).
 *
 * Every step but the overlay of 0xBF needs a live set: one so_xr_assign has opened (task 16's
 * admission does, on the matchmaker's Ranked assignment). With none, every step is a no-op and
 * so_exi.c answers as it always has, so nothing changes outside Ranked.
 *
 * Sources: Ishiiruka 3.7.0 EXI_DeviceSlippi.cpp (Dolphin below): handleOverwriteSelections (0xBF),
 * handleGamePrepStepComplete (0xC0), prepareGamePrepOppStep (0xC1), prepareOnlineMatchState (0xB3:
 * the overlay, desync recovery, ranks), handleReportGame (0xBD), handleCompleteSet (0xC2),
 * handleMatchStatusUpdate (0xC4), handleMatchQuality, shouldSkipOnlineFrame (the 420-pass stall),
 * handleGetRank (0xE3), 0xE4, ~CEXISlippi (abandoned). The layouts are SlippiExiTypes.h's packed
 * structs (docs/EXI_DEVICE_SPEC.md).
 *
 * Where it is stricter than Dolphin, on purpose (each also in so_exi_ranked.c):
 *   0xBF   validated (two set entries, ports 1 and 2 only, characters < 26, colours < 6, a stage of
 *          the match's list); an invalid one ends the lobby at the next ready 0xB3 instead of
 *          reaching the game's match block
 *   0xBD   taken once per (game, tiebreak), only for the play that started, only in mode 0; 0x86 is
 *          sent only for a report the outbox took
 *   0xC2   one terminal status per set (so_ranked.h)
 */
#ifndef SO_EXI_RANKED_H
#define SO_EXI_RANKED_H

#include "global.h"
#include "so_netplay.h"
#include "so_rank.h"
#include "so_ranked.h"
#include "so_ranked_upload.h"

#define SO_XR_BF_LEN 15		/* 0xBF with its opcode: u16 stage, then 4 x (is_set, char, colour) */
#define SO_XR_C1_LEN 6		/* GpFetchStepResponse: found, skip, char, colour, stage[2] */
#define SO_XR_RANKS_LEN 64	/* 0xB3's rank records at 0x3C2: 4 x (f32 rating, u32 updates, u16 global,
				 * u16 regional, f32 mmr) */
#define SO_XR_STALL_PASSES 420	/* Dolphin: a player 60 * 7 passes short of inputs is dropped */
#define SO_XR_CHARS 26		/* the fixed-rules modes' characters (prepareOnlineMatchState) */
#define SO_XR_COLORS 6		/* Melee's most costumes of any character */

/* 0xBF, Dolphin's overwrite_selections: the set entries in port order. */
typedef struct {
	u8 count;	/* entries (0: none, as after 0xBA) */
	u8 bad;		/* the last 0xBF was refused: the lobby ends at the next ready 0xB3 */
	u16 stage;
	u8 chr[2], color[2];
} SoXrOverwrite;

/* Dolphin's recentMmResult, as far as the reports need it after 0xBA: the match's players. */
typedef struct {
	u8 latched;
	u8 player_count;
	char uid[SO_MAX_PLAYERS][64];
	SoRank rank[SO_MAX_PLAYERS];
} SoXrPlayers;

typedef struct SoXr {
	SoRanked set;		/* the set's lifecycle and outbox (the worker drains it) */
	u32 gen;		/* the live set's generation: 0 before the first */
	SoXrOverwrite ow;
	SoXrPlayers players;
	u32 stall_passes;	/* consecutive passes the opponent's inputs held the game (Ranked) */
	u8 setup_game;		/* the game GameSetup is preparing (its 0xC4 game_setup_N), 0: none */
	u8 cp_side;		/* counterpicking: the opponent's steps, 1 {0, 2} or 2 {1, 3}; 0: not yet */
	u8 removed_n;
	u8 removed[4];		/* the stages this setup's strikes (4) or ban (1) took, in order */
	/* The replay: the set's capture (so_ranked_upload.h; task 16 sets it with so_xr_upload once
	 * so_rup_begin_set has run, NULL: no replay), and each report's ticket from so_rup_note_bd, by
	 * report slot ((game - 1) * 5 + tiebreak), -1: none. The game starts are the capture's latch
	 * (SlippiMemoryView), the only one. */
	SoRup *rup;
	s8 ticket[SO_RANKED_MAX_REPORTS];
	SoRankState rank;	/* 0xE3/0xE4 (so_rank.h); task 16 arms it with so_rank_reset */
} SoXr;

/* Results of so_xr_report: */
#define SO_XR_SEND_SYNCED 1	/* queued, and the game ended by method 7: send 0x86 with *sync */

void so_xr_init(SoXr *xr);
/* A new set (so_ranked_assign): its generation is the live one from now on. */
int so_xr_assign(SoXr *xr, const SoRankedAssign *a);
/* Whether a set is live: assigned, and its events are still this set's. */
int so_xr_live(const SoXr *xr);

/* The first connected 0xB3 of the set (Dolphin copies recentMmResult then): its players, kept for
 * the reports after 0xBA. Only a match whose ID is the set's. */
void so_xr_latch(SoXr *xr, const SoMatchResult *m);

/* ---- 0xBF, 0xC1, 0xB3 (task 12) ----------------------------------------------------------- */

/* 0xBF: SO_XR_BF_LEN bytes from the opcode, checked against the match's stages. 0 taken, -1 refused
 * (and `bad` set). */
int so_xr_bf(SoXr *xr, const u8 *req, const u16 *allowed, int allowed_count);
/* 0xBA (Dolphin clears overwrite_selections there). */
void so_xr_bf_clear(SoXr *xr);
/* The overlay on 0xB3's copies of the selections, `ordered` by port (`n` of them), as Dolphin: entry
 * i's character, colour and stage onto selection i. 1 when the lobby must end (a refused 0xBF). */
int so_xr_overlay(const SoXr *xr, SoSelections *const *ordered, int n);
/* An opponent's setup step as 0xC1 found it, checked against GameSetup's steps for the game being
 * prepared (slippi-ssbm-c a8623c8 Scenes/Ranked/GameSetup.c: game 1 strikes in 5 steps, later games
 * counterpick in 4): the step is one GameSetup has, it is the opponent's (remote_idx: 0 or 1, the
 * decider's 0), and what it carries is legal for its kind (stages of `allowed` this setup has not struck or banned, a character of the 26
 * and one of its vanilla colours). 1 when it may reach the game; 0 when the connection must end. */
int so_xr_step_ok(SoXr *xr, const SoGamePrepStep *s, u8 remote_idx, const u16 *allowed, int allowed_count);
/* One of our own steps as 0xC0 sends it: its strikes or ban are noted, so the opponent's later steps
 * may not pick a stage taken away (GameSetup's PrepareStageStep). */
void so_xr_local_step(SoXr *xr, const SoGamePrepStep *s);
/* 0xC1's answer from so_np_game_prep_results' result and step. Six initialized bytes always. */
void so_xr_c1(int res, const SoGamePrepStep *s, u8 *out);
/* The match block's fighters and timer for a ready 0xB3 after the mode's defaults: a recovery's
 * stocks, percents and timer, or 4 stocks and 0% (Dolphin's default state). */
void so_xr_recovery_block(u8 *block, const SoDesyncRecovery *rec);
/* 0xB3's rank records (SO_XR_RANKS_LEN bytes at 0x3C2), by port, from the match (NULL: zeros). */
void so_xr_rank_records(u8 *out, const SoMatchResult *m);

/* ---- the set's events (task 13) ------------------------------------------------------------ */

/* A replay write that starts with 0x35 (SlippiMemoryOnStart's): its Game Start's game and tiebreak
 * start that play when its match ID is the set's (a tiebreak has no 0xC4). so_ranked's result, or
 * SO_RANKED_INVALID for a write without a whole Game Start. (The replay's own latch of the start is
 * so_ranked_upload's.) */
int so_xr_game_info(SoXr *xr, const u8 *buf, u32 len);
/* 0xC4 */
int so_xr_status(SoXr *xr, u8 idx);
/* 0xBD (SO_REPORT_BD_LEN bytes from the opcode). Queued (>= 0, SO_XR_SEND_SYNCED with *sync filled
 * for 0x86: the match ID the set's) or refused (< 0). A queued report's game is noted to the
 * capture (so_rup_note_bd, which reads the ring's cursor now) for its ticket. */
int so_xr_report(SoXr *xr, const u8 *bd, u32 len, SoSyncedState *sync);
/* 0xC2 (its end mode is the byte after the opcode: the game transfers one byte, Dolphin reads two) */
int so_xr_set_complete(SoXr *xr, u8 end_mode);
/* 0xBA */
int so_xr_cleanup(SoXr *xr);

/* ---- quality, stalls, stopping (task 14) --------------------------------------------------- */

/* The local match quality verdict (so_mq_frame returned 2): poor_performance queued. 1 when the
 * caller must disconnect with SO_DISCONNECT_POOR_PERFORMANCE (a live set: whatever the outbox said,
 * the verdict is this console's), 0 outside a set. */
int so_xr_quality(SoXr *xr);
/* One 0xB0 pass of a Ranked game, `stalled` when the opponent's inputs held it at the rollback limit
 * (Dolphin's STALL). 1 when it is the 421st such pass in a row: drop the opponent. */
int so_xr_stall(SoXr *xr, int stalled);
/* A new game: the stall count starts again (Dolphin: frame 1). */
void so_xr_game_start(SoXr *xr);
/* A confirmed local stop (the kernel's exit, Melee's crash or panic): abandoned queued once, if the
 * set is live, unterminated and its connection not cleaned up (Dolphin's ~CEXISlippi). 1 when it was
 * (the caller disconnects the peer), else 0. Never for a wait, a load or a stall. */
int so_xr_local_stop(SoXr *xr);

/* ---- the replay and the rank (tasks 13, 15) ------------------------------------------------ */

/* The set's capture from now on (task 16, after so_rup_begin_set; NULL when it ends). */
void so_xr_upload(SoXr *xr, SoRup *rup);
/* The ticket of a game report (so_rup_upload's), -1 when it has none. */
int so_xr_ticket(const SoXr *xr, u32 game, u32 tiebreak);
/* 0xE4: the newest set's result is looked up (so_rank_fetch). */
int so_xr_fetch_rank(SoXr *xr, u32 now_ms);
/* 0xE3's 16 bytes: the rank state's, both sides shown, when task 16 has armed it for an account;
 * 0 (nothing written) when it has not. */
int so_xr_e3(const SoXr *xr, u8 *out, u32 size);

#endif
