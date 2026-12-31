/* slippi_online/so_netplay.h
 * Peer-to-peer netplay: Slippi Dolphin's SlippiNetplayClient (Ishiiruka
 * v3.6.4) in C, so the Wii speaks exactly what a PC running Slippi expects.
 *
 * Wire format (SFML packets: big-endian, a u8 message id first):
 *   0x80 pad          s32 frame, u8 player, s32 checksum frame, u32 checksum,
 *                     then 8-byte pads newest first   unsequenced, channel 1
 *   0x81 pad ack      s32 frame, u8 player            unsequenced, channel 2
 *   0x82 selections   u8 char, u8 color, u8 char selected, u8 player,
 *                     u16 stage, u8 stage selected, u32 rng offset, u8 team,
 *                     u8 alt stage mode                reliable, channel 0
 *   0x83 connection selected                           reliable, channel 0
 *   0x84 chat         s32 message id, u8 player        reliable, channel 0
 *   0x85 game prep step, 0x86 synced game state        reliable, channel 0
 *                     (Ranked only: their bytes and checks in so_np_ranked.h)
 *
 * Every peer connects to every other peer at the same time (that is what
 * hole-punches the NATs), so a peer can end up with two connections to one
 * opponent; the lower player index keeps one and closes the rest, as Dolphin
 * does.
 *
 * Not thread-safe: the client calls everything under its lock. Sends are
 * flushed at once, so a pad goes out as soon as the game hands it over.
 */
#ifndef SO_NETPLAY_H
#define SO_NETPLAY_H

#include "global.h"
#include "so_mm.h"
#include "so_pads.h"
#include "so_np_ranked.h"

#define SO_REMOTE_MAX 3

typedef enum {
	SO_NP_IDLE,
	SO_NP_CONNECTING,
	SO_NP_CONNECTED,
	SO_NP_FAILED,	/* could not reach every opponent within 8 s */
	SO_NP_DISCONNECTED,
} SoNpStatus;

/* Dolphin's SlippiDisconnectReason, carried in the ENet disconnect data. */
enum {
	SO_DISCONNECT_UNSPECIFIED = 0,
	SO_DISCONNECT_POOR_PERFORMANCE = 1,
};

typedef struct {
	u8 player_idx;
	u8 character_id;
	u8 character_color;
	u8 team_id;
	u8 is_character_selected;
	u16 stage_id;
	u8 is_stage_selected;
	u8 alt_stage_mode;
	u32 rng_offset;
} SoSelections;

typedef struct {
	u32 pad_packets_sent, pad_packets_received, pad_packets_stale, pad_packets_bad;
	u32 acks_sent, acks_received;
	u32 resends;	/* pad packets sent without a new pad */
	u32 test_dropped;
	u32 drop_reports;	/* (Slippi 3.6.5) reports that a player dropped, from the others */
	u32 ranked_rejects;	/* 0x85/0x86 dropped by so_np_ranked.c's checks */
} SoNpStats;

int so_np_init(void);

/* Connects to the opponents of `match` from local UDP port `port`
 * (config: packet logging and the test drop rate). */
int so_np_start(const SoMatchResult *match, u16 port, const SoConfig *config);
/* Services ENet (never blocks). */
void so_np_poll(void);
/* How long the network thread may sleep before so_np_poll() has timed work
 * (a held ack), capped at `idle_us`. */
u32 so_np_wait_hint_us(u32 idle_us);
/* Disconnects (without waiting) and frees the socket. */
void so_np_stop(void);

SoNpStatus so_np_status(void);
u8 so_np_remote_count(void);
u32 so_np_slowest_ping_ms(void);	/* the lobby's slowest opponent: its round trip */
u8 so_np_local_player_idx(void);
int so_np_is_decider(void);
/* Remote index (0..count-1) <-> player index (0..3). */
u8 so_np_remote_player_idx(int remote);
int so_np_player_active(u8 player_idx);
u32 so_np_disconnect_reason(void);

/* ---- game ---------------------------------------------------------------- */

/* Resets per-game state before a game starts (StartSlippiGame). */
void so_np_start_game(void);

/* The first pads Slippi's TriggerSendInput clears, whatever the controller says:
 * those for frames under START_SYNC_FRAME. The game is frozen until a few frames
 * later ("Clear all inputs during freeze time"). */
#define SO_NP_FROZEN_PADS_END 78
/* How many of them go out while the game still loads, for an opponent that would give up (send_wait_pad). Not
 * more than the least delay, 1: later ones are for frames the game itself polls. Against several opponents one more: the
 * pad of the game's own first poll, for frame 1 + the delay, is empty too (Slippi clears the frozen frames' inputs, and its
 * random byte comes from the answer before it, a buffer still zeroed). Four players' files take twice as long to load, and
 * at 1.3 MB/s 14.4 MB took 14 s: the lobby was lost at 12 (2026-12-29). */
#define SO_NP_WAIT_PADS 1
#define SO_NP_WAIT_PADS_MORE 2
/* Whether the frozen frames' pads may go out ahead of the game (see so_netplay.c) */
void so_np_allow_frozen_pads(int allow);
/* The game has reached the pad for this frame: no more go out ahead of it. Returns
 * the newest that did, which the game need not send (0: none). */
s32 so_np_frozen_pads_sent(s32 frame);
/* The time sync's newest reading of the opponent, in us: negative when we are behind.
 * (One opponent: a game of more does not send pads ahead.) */
s32 so_np_newest_offset_us(void);
void so_np_ack_back(int frames);

/* Queues our pad (NULL: resend what is not yet acked) and sends every
 * un-acked pad to each opponent (SendSlippiPad). */
void so_np_send_pad(const SoLocalPad *pad);
int so_np_send_pad_now(const SoLocalPad *pad);
void so_np_echo_pad(s32 frame);

/* Lockstep access to an opponent's pads. */
int so_np_remote_pad(int remote, s32 frame, u8 *out);
/* (3.7.0) The inputs the game is to predict the 7 frames after `latest_frame` with, from the opponent's
 * input suggestions where one applies (so_suggest_fill); returns how many slots were filled. */
u32 so_np_suggest_fill(int remote, s32 latest_frame, u8 *out, u32 stride);
/* At a game's end: each opponent's suggestions, for the log. */
void so_np_suggest_report(void);
/* (3.7.0) Sends an input suggestion of ours (so_exi.c), unsequenced as pads are; and whether this game
 * uses them at all (input_suggestions, no bot in it). */
void so_np_send_suggestion(s32 target, u32 seq, const u8 *pad);
int so_np_suggest_on(void);
s32 so_np_remote_head_frame(int remote);
/* More than one opponent, waiting: when the input of `frame` came from `remote`, so_np_watched_us
 * (0: not yet). The client lock held. */
/* tests (test_mute_frame): no pad sent from now on */
void so_np_test_mute(void);
void so_np_watch(int remote, s32 frame);
u64 so_np_watched_us(int remote);
/* 1 in the first game against this opponent (so_pads.h, so_peer_first_game). */
int so_np_first_game(void);
/* These PowerPC words (head_word 0: none) follow opponent 0's newest input frame, and the
 * newest frame whose input is not the one before it; late_word, how long after this side's read for the same frame
 * (at `delay` delay frames) those inputs come lately, in us (so_pads.h, so_input_late). */
void so_np_publish_head(u32 head_word, u32 changed_word, u32 late_word, s32 delay);
/* The opponent's inputs for the engine's rollbacks (rollback.c, rb_refresh), in the ring at `ring`
 * (PowerPC memory, so_netplay.c): emptied, and filled from now on in mode `mode` (0: not at all). */
void so_np_publish_refresh(u32 ring, int mode);
/* After those two, with several opponents: the same words and rings for the second and third at `at`, and in count_word how
 * many opponents there are (at 0, or one opponent: 0, and the engine goes by the first's alone). */
void so_np_publish_more(u32 at, u32 count_word);
/* ... and that this one has left: the game waits for no input of its */
void so_np_publish_gone(int remote);
/* The game's poll, the client's lock held: the first opponent's inputs the receive thread has and the network thread has
 * not yet, into the queue the answer is made from (the engine's words name them already). */
void so_np_take_early(void);
/* Logs this game's times from a pad packet's arrival to its inputs in those rings (so_netplay.c, refresh_lat). */
void so_np_refresh_report(void);
void so_np_remote_checksum(int remote, s32 *frame, u32 *checksum);

/* How far we run ahead of the slowest opponent (CalcTimeOffsetUs); 0 when every opponent is a bot. */
s32 so_np_time_offset_us(void);
/* The same by the newest samples alone (so_time_sync_recent) */
s32 so_np_recent_offset_us(void);
/* The same of one opponent, 0 with no sample */
s32 so_np_offset_of(int remote);
u32 so_np_ping_us(int remote);	/* (the last pad's round trip, as it was) */
/* The slowest opponent's last round trips and their middle, and how many since so_np_start_game: a game's timing
 * goes by these (so_exi.c, direct_wanted). */
const SoPingMid *so_np_ping_mid(void);
/* How long ago the oldest of our pads not yet acked by `remote` was sent, against its smoothed
 * round trip: microseconds past it (0: nothing unacked, or not past). */
u32 so_np_unacked_over_us(int remote);
/* Average ping over the samples since the last call, in microseconds. */
u32 so_np_take_avg_ping_us(void);

/* ---- menus --------------------------------------------------------------- */

void so_np_set_selections(const SoSelections *s);
const SoSelections *so_np_local_selections(void);
const SoSelections *so_np_remote_selections(int remote);

void so_np_send_chat(int message_id);
/* Returns the last chat message received (0: none) and clears it. */
int so_np_take_chat(u8 *player_idx);

void so_np_send_connection_selected(void);
int so_np_connection_selected(void);

/* ---- Ranked (so_np_ranked.h) ----------------------------------------------- */

/* SendGamePrepStep: a step of ours, to the opponent. */
void so_np_send_game_prep_step(const SoGamePrepStep *s);
/* GetGamePrepResults: the opponent's step `step_idx` (SO_NP_PREP_FOUND, it
 * stays for the next read), not yet (SO_NP_PREP_WAIT), or SO_NP_PREP_FAULT:
 * the opponent sent a step that contradicts one it sent, or out of order.
 * Steps are kept from their arrival until the next game starts, whatever
 * else happens before (a late game report included). */
int so_np_game_prep_results(u8 step_idx, SoGamePrepStep *out);
/* SendSyncedGameState: ours, sent as the game ends by method 7; from then
 * until the next game starts, this game is being recovered. */
void so_np_send_synced_state(const SoSyncedState *s);
/* The opponent's, as it came (1), or none held (0). */
int so_np_remote_synced_state(int remote, SoSyncedState *out);
/* GetDesyncRecoveryState */
void so_np_desync_recovery(SoDesyncRecovery *out);

/* Disconnects every opponent and tells them why. */
void so_np_force_disconnect(u32 reason);
void so_np_drop_player(int remote);	/* one opponent of several: the game goes on with the others */
/* (Slippi 3.6.5) The frame an opponent that has left is out of the game from:
 * its last input's and 16, once the players have told each other which
 * inputs they have of it; 0 before, and for one still here. */
s32 so_np_despawn_frame(int remote);
/* (Slippi 3.6.5) Before a frame's inputs are taken: an opponent that has
 * left, once settled, goes on with its last input up to `frame`. */
void so_np_fill_dropped(s32 frame);

void so_np_stats(SoNpStats *out);

#endif
