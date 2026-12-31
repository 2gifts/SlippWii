/* slippi_online/so_pads.h
 * The bookkeeping behind Slippi's pad exchange, without any networking, so it
 * can be unit-tested on a PC. Each piece mirrors a part of Slippi Dolphin's
 * SlippiNetplayClient (Ishiiruka v3.6.4):
 *
 *   SoLocalPads   localPadQueue: our pads not yet acked by every peer, sent
 *                 newest first in each pad packet.
 *   SoRemotePads  remotePadQueue: one peer's pads by frame. The newest frame
 *                 is the "head"; a packet adds the frames after it.
 *   SoAckTimers   ackTimers: send times of pad packets, matched to acks for
 *                 the ping.
 *   SoTimeSync    frameOffsetData: how far ahead of a peer we run, from the
 *                 arrival times of its pad packets.
 *
 * Frames are Melee's online frame numbers (the first game frame is 1).
 */
#ifndef SO_PADS_H
#define SO_PADS_H

#include "global.h"

#define SO_PAD_INPUT 8	/* the inputs of one pad */
/* Bytes kept of one pad: the inputs and, from Slippi 3.6.5 on, the frame's
 * "RNG bits" (random bits that go into the game's seed when a player rolls a
 * turnip, a Judge or a misfire); 0 where the opponent speaks 3.6.4. */
#define SO_PAD_SIZE 9
/* Bytes of one pad on the wire: 8 as Slippi Dolphin 3.6.4 sends them (the
 * inputs), 9 from 3.6.5 on. Set before a connection (so_np_start). */
extern u8 so_pad_wire;
#define SO_PADS_MAX_PER_PACKET 128	/* Dolphin rejects packets with more */
#define SO_FRAME_US 16683	/* one frame at 59.94 Hz */

/* ---- local pads ---------------------------------------------------------- */

#define SO_LOCAL_PAD_RING 256	/* > 128 un-acked frames + slack */

typedef struct {
	s32 frame;
	s32 checksum_frame;
	u32 checksum;
	u8 pad[SO_PAD_SIZE];
} SoLocalPad;

typedef struct {
	SoLocalPad ring[SO_LOCAL_PAD_RING];
	u32 head;	/* index after the newest pad */
	u32 count;
} SoLocalPads;

void so_local_pads_reset(SoLocalPads *q);
/* Queues the pad for `frame` (frames must increase). */
/* Only a pad newer than the newest: a packet is its newest pad's frame and every pad before it,
 * one frame each (so_local_pads_encode), so one out of order would move every pad not yet acked
 * onto another frame. 0: not taken. */
int so_local_pads_push(SoLocalPads *q, const SoLocalPad *pad);
/* Drops pads older than `min_acked_frame`, which is first raised to
 * newest - 128 so a peer that stops acking cannot grow the queue. */
void so_local_pads_drop_acked(SoLocalPads *q, s32 min_acked_frame);
const SoLocalPad *so_local_pads_newest(const SoLocalPads *q);
/* The i-th newest pad (0 = newest). */
const SoLocalPad *so_local_pads_at(const SoLocalPads *q, u32 i);

/* Writes a 0x80 pad packet (message id included) with every queued pad,
 * newest first; returns its length, 0 when the queue is empty, or -1 when
 * `size` is too small. */
int so_local_pads_encode(const SoLocalPads *q, u8 player_idx, u8 *out, int size);
/* The packet that went when `frame` was the newest, again; 0: that pad is no longer kept */
int so_local_pads_encode_again(const SoLocalPads *q, s32 frame, u8 player_idx, u8 *out, int size);

/* ---- remote pads --------------------------------------------------------- */

#define SO_REMOTE_PAD_RING 256

typedef struct {
	u8 pads[SO_REMOTE_PAD_RING][SO_PAD_SIZE];
	s32 head_frame;	/* newest queued frame; 0 when empty */
	u32 count;	/* frames held, at most the ring size */
} SoRemotePads;

void so_remote_pads_reset(SoRemotePads *q);

/* Adds the pads of one pad packet: `newest_frame` and `pads` as received
 * (newest first, `pad_bytes` bytes). Returns the number of new frames
 * (Dolphin's inputsToCopy; 0 for an old packet, which must not be acked),
 * or -1 when the packet is too short for that many frames or claims more
 * than 128. */
int so_remote_pads_add(SoRemotePads *q, s32 newest_frame, const u8 *pads, u32 pad_bytes);

/* Adds one pad (SO_PAD_SIZE bytes) as the newest: `frame` is the one after
 * the newest queued (inputs of a player who left, from another's report, or
 * its last one repeated). */
void so_remote_pads_push(SoRemotePads *q, s32 frame, const u8 *pad);

/* A pad message (0x80, its id included, `len` bytes) as so_remote_pads_add would take it into a queue
 * whose newest frame is `head`: the first of its frames past `head` to copy, the newest `most` at most
 * (pad i, frame newest - i, is at m + 14 + i * so_pad_wire); 0 when it brings none or would be refused. */
s32 so_pad_msg_first(const u8 *m, u32 len, s32 head, s32 most);

/* Copies the pad for `frame`; returns 0, or -1 if it has not arrived (or
 * has left the ring). */
int so_remote_pads_get(const SoRemotePads *q, s32 frame, u8 *out);

/* Repeats the newest pad up to `frame` (a player who left: its last input held; nothing queued
 * counts as a pad of zeros at frame 0). */
void so_remote_pads_repeat(SoRemotePads *q, s32 frame);

/* ---- a lost player's inputs (Slippi 3.6.5's drop report, 0x88) ------------ */

#define SO_DROP_REPORT_INPUTS 64	/* the most one report carries */
#define SO_DROP_REPORT_MAX (5 + SO_DROP_REPORT_INPUTS * SO_PAD_SIZE)

/* What a drop report says of the queue of the player that left, after its three bytes of ids: the
 * newest frame held (s32; 0 with none), how many pads follow (u8), and those, newest first, in
 * wire size. Returns its length (`out`: SO_DROP_REPORT_MAX bytes). */
int so_drop_report_encode(const SoRemotePads *q, u8 *out);

/* Takes from another player's report the frames past this queue's newest: `last` its newest frame,
 * `inputs` its `count` pads, newest first (the caller has checked they are all there). Returns how
 * many frames were added (0: it had nothing new), or -1 for a report more than 128 frames ahead,
 * which nothing is taken from. A frame the report does not reach back to gets the pad before it
 * (the queue has no gaps). */
int so_drop_report_apply(SoRemotePads *q, s32 last, const u8 *inputs, u32 count);

/* ---- ack timers ---------------------------------------------------------- */

#define SO_ACK_TIMER_RING 256

typedef struct {
	s32 frame[SO_ACK_TIMER_RING];
	u64 sent_us[SO_ACK_TIMER_RING];
	u32 head, count;
} SoAckTimers;

void so_ack_timers_reset(SoAckTimers *t);
void so_ack_timers_push(SoAckTimers *t, s32 frame, u64 sent_us);
/* Returns the round trip for an ack of `frame`, or -1 when that frame's send
 * time is not known; older entries are discarded either way. */
s64 so_ack_timers_ack(SoAckTimers *t, s32 frame, u64 now_us);
/* How long ago the oldest send not yet acked went, past `ping_us`: 0 with nothing unacked, or
 * not past it. Normally under 0: that send went less than a round trip ago. */
u32 so_ack_timers_over_us(const SoAckTimers *t, u64 now_us, u32 ping_us);

/* ---- time sync ----------------------------------------------------------- */

#define SO_TIME_SYNC_SAMPLES 30	/* SLIPPI_ONLINE_LOCKSTEP_INTERVAL */

typedef struct {
	s32 samples[SO_TIME_SYNC_SAMPLES];
	u32 count, next;
} SoTimeSync;

void so_time_sync_reset(SoTimeSync *s);
void so_time_sync_add(SoTimeSync *s, s32 offset_us);
/* The mean of the middle third of the samples (Dolphin's
 * CalcTimeOffsetUs); `*valid` is 0 when there are too few samples. */
s32 so_time_sync_offset(const SoTimeSync *s, int *valid);
/* The middle one of the newest three: where the game is now, not over the last half second */
s32 so_time_sync_recent(const SoTimeSync *s, int *valid);

/* The offset sample for one received pad packet, as in OnData: positive when
 * we run ahead of the peer. `local_frame`/`local_sent_us` are our newest
 * sent frame and its send time; `ping_us` is the latest round trip. */
s32 so_time_sync_sample(u64 arrived_us, u32 ping_us, s32 remote_frame, s32 local_frame, u64 local_sent_us);

/* How long after this side's read for a frame the opponent's input for it comes, in us, lately: `late_us` with the
 * newest packet's sample (the one above, by the same ping) taken in, at `delay` delay frames of this side's. */
#define SO_INPUT_LATE_MOST_US 120000
s32 so_input_late(s32 late_us, s32 offset_us, u32 ping_us, s32 delay);

/* The middle of the last round trips (of two, the lower), for a game's timing: one pad's own can be anything, a
 * connection's first and a game's last ones most of all, and a mean carries such a one for a second. */
#define SO_PING_MID 15
typedef struct {
	u32 us[SO_PING_MID];
	u32 added;	/* on this connection */
	u32 game;	/* and since this game's start (its owner clears it) */
	u32 mid;	/* 0: none measured yet */
	s32 spread;	/* from the second least of them to the second most, us: its mean over a second or so */
	u8 unsteady;	/* over SO_PING_UNSTEADY_US of that, until under SO_PING_STEADY_US */
} SoPingMid;
#define SO_PING_UNSTEADY_US 10000
#define SO_PING_STEADY_US 7000

void so_ping_mid_add(SoPingMid *p, u32 rtt_us);

/* ---- frames a refresh sooner: the ping's part ----------------------------- */

/* The engine's tick (the frames it has started) at which it begins a game's timing by the kernel's word
 * (rollback.c, POLL_EARLY_FROM, direct_begin) */
#define SO_DIRECT_BEGIN 40
/* How the rollback engine starts a game with rollback_direct 1 (so_exi.c, direct_wanted; rollback.c,
 * direct_track), by the ping (measured: not 0) and the limit for this delay:
 *   1  under the limit: the skip in the countdown, unless the opponent's games say the frames do not fit;
 *   3  up to try_ms over it (rollback_direct_try_ms; 0, as set: no such band): only against an
 *      opponent whose last game was counted and fits;
 *   0  further over it: never.
 * `was` is what it said last: once 1 or 3, the same until 5 ms over that band's end. */
u32 so_direct_mode(u32 ping_us, s32 limit_ms, s32 try_ms, u32 was);

/* From how many frames behind, at a frame's read, the opponent's newest input is a network event (a lag spike, a
 * stall of its game: so_exi.c, depth_note), by the ping and the delay: 50 ms over the ping's own way here. 5 to about
 * 100 ms of ping at 1 delay frame, then 6, and 7 from about 135, the most a game runs at (ROLLBACK_MAX_FRAMES). */
#define SO_NET_DEEP_US 50000
s32 so_net_deep(u32 ping_us, s32 delay);
/* Full 3-level step decision (step 0: 1, step 1: 0x401, try: 3, step 2: 0) with independent
 * 5 ms hysteresis per level (`*was` preserves the early/step-1 flag in bit 7 so a step-1
 * reading cannot falsely unlock step-0's +5 ms hysteresis band on the next call). */
u32 so_direct_band(u32 ping_us, s32 limit_ms, s32 try_ms, s32 early_ms, u8 *was);

/* That decision in a game, at each poll: `tick` the frames the engine has started. Until the engine begins the
 * game by it (SO_DIRECT_BEGIN) it follows the ping, 3 with none measured yet; from then on it is what the engine
 * read, to the game's end: a ping crossing a band's edge in play would move the pad's read by 8 ms, or have a
 * frame left out. Not held before it goes by SO_PING_SURE round trips of this game (over half of SoPingMid's): a
 * new connection's first comes as its first game starts, maybe after that tick, and followed as it comes it can
 * still have its skip in the countdown. For the same reason a 0 (a lag spike just then) may still become 1 until
 * SO_DIRECT_UP_LAST: the engine has its skip some 8 frames later (rollback.c, DIRECT_START), and players move from
 * 84. The step is the engine's from SO_DIRECT_BEGIN on, whatever a later ping says. After SO_DIRECT_UP_LAST it is held by however
 * few round trips there were; only a 3, none yet, still takes the first.
 * `was` (so_direct_band's) goes from game to game: the level the last one was held at. */
#define SO_PING_SURE 8
#define SO_DIRECT_UP_LAST 75
typedef struct {
	u32 word;	/* what it said last */
	u8 was;		/* so_direct_band's state with it */
	u8 sure;	/* by SO_PING_SURE round trips of this game */
} SoDirectGame;

u32 so_direct_in_game(SoDirectGame *g, u32 tick, const SoPingMid *ping, s32 limit_ms, s32 try_ms, s32 early_ms, u8 *was);

/* ---- an opponent's games ------------------------------------------------- */

/* Whose games the rollback engine has counted (rollback.c, direct_track: the work of the last game's
 * frames says how the next game starts). An opponent is a hash of the connect code, which is kept
 * nowhere else and said nowhere. */
typedef struct {
	u32 connected;	/* this connection's opponent */
	u32 played;	/* the opponent of the last game started */
	u32 games;	/* the games started against them, one after another */
} SoPeerGames;

void so_peer_connected(SoPeerGames *g, const char *connect_code);
void so_peer_game_started(SoPeerGames *g);
/* 1 until a second game in a row against this opponent has started. By the connect code, so across
 * connections (a rematch through matchmaking is the same opponent); and by games, not by connections (one
 * that ended before a game counted nothing). */
int so_peer_first_game(const SoPeerGames *g);

/* ---- the second pad packet's gap (so_exi.c, echo_steer) -------------------- */

/* The full gap through the countdown (before frame SO_ECHO_FROM) of a game at its first timing step;
 * on high-effective-ping step-0 games (`pre_ok`), late countdown (SO_ECHO_PRE_FROM..SO_ECHO_FROM - 1)
 * collects up to SO_ECHO_PRE_MAX frames of sustained depth so the first 2 ms reduction can fire at
 * frame 96 (once play confirms at least 4 more deep frames in 84..95), then 128 -> 160 -> 192.
 * From SO_ECHO_FROM through SO_ECHO_FAST_UNTIL, each 32-frame window with at least SO_ECHO_FAST_DEEP
 * frames predicted two deep (sustained depth pressure) takes 2 ms off right away, and from
 * SO_ECHO_STEADY_FROM onward 4 frames of 128 still take 2 ms off (so many and the Wii's passes are
 * too deep for its refresh); SO_ECHO_STEP_US, steady, off that step. Depth from a network event does
 * not count: a poll with the opponent SO_NET_DEEP frames or more behind (rollback.c's NET_DEEP) and
 * SO_NET_OVER more than the least of the last 128-frame window (the connection's own level: at 170 ms
 * and more 5 behind is every frame's, and the gap must still close there) drops its window's counts,
 * and none is counted for SO_NET_GRACE frames after.
 * (Until 2026-12-02 each lag spike took 2 ms, never given back: relay spikes every 10 s or so at 70 ms
 * closed the gap in half the games at step 0, and the PC's rollbacks went from 901 a minute to 1163.) */
#define SO_ECHO_PING_MS 50	/* none under this ping on a steady connection (so_client.c, echo_plan) */
#define SO_ECHO_US 8000
#define SO_ECHO_STEP_US 5000
#define SO_ECHO_PRE_FROM 64
#define SO_ECHO_PRE_MAX 12
#define SO_ECHO_FROM 84
#define SO_ECHO_STEADY_FROM 200
#define SO_ECHO_FAST_UNTIL 600
#define SO_ECHO_FAST_DEEP 16
#define SO_NET_DEEP 5
#define SO_NET_GRACE 120
#define SO_NET_OVER 4
typedef struct {
	s32 calm_until;	/* no depth counted before this frame */
	u16 gap;	/* us */
	u8 deep;	/* frames predicted two deep in this window of 128 */
	u8 low, low_last;	/* the least behind in this window, and in the last */
	u8 fast_deep;	/* frames predicted two deep in this startup window of 32 */
	u8 tight, light, heavy;	/* so_echo_room: this game's passes leave no room for them; leave plenty; don't, as far as is known */
	u8 pull;	/* so_echo_pull: under way; 2: the strong one */
	u8 lead_known;
	s16 to;		/* so_echo_room: how far ahead this side may be brought, us; 0: not at all */
	s32 from;	/* so_echo_room: a pull begins with less of a lead than this, us (behind: negative) */
	u16 pulled;	/* its frames so far */
	u16 pulls;	/* how many in this game (the log's) */
	u16 far;	/* ... and the frames of the strong ones */
	s32 lead;	/* how far this side is ahead, smoothed, us */
} SoEchoSteer;

/* The engine's word (T_PASS2: the mean time in us of a pass of 3 or 4 loops, after its pad's read | how many << 16), before each so_echo_steer. Two
 * deep is what the full gap costs the Wii and what it saves the PC, and a pass of 3 loops has the room for it in most
 * games: only where those average over SO_ECHO_ROOM_US does the gap close as above. In mirror matches at 66 ms
 * (J1226-002) the gap held in every game took the PC's rollbacks from 1172 a minute to 513; Game & Watch's and
 * Luigi's passes average 9.7 and 10.8 ms, none late in 8 games with it; Ice Climbers' and Peach's 12.9 to 13.8, 31
 * late. Most characters are light: Fox, Falco and Pikachu 10.0, Marth 11.2, Yoshi 11.5, Samus 12.4 (J1226-010).
 * A game's first passes are slower (up to 2 ms at frame 96: Marth 13.2 there), so a mean of few must say more. Where
 * it has settled under SO_ECHO_LIGHT_US, what was taken off comes back, 2 ms a window. */
#define SO_ECHO_ROOM_US 12000
#define SO_ECHO_ROOM_SOON_US 13000	/* the mean of under SO_ECHO_ROOM_SURE passes */
#define SO_ECHO_ROOM_FIRST_US 14000	/* ... of under SO_ECHO_ROOM_SOON */
#define SO_ECHO_ROOM_PASSES 4
#define SO_ECHO_ROOM_SOON 12
#define SO_ECHO_ROOM_SURE 48
#define SO_ECHO_LIGHT_US 11500
#define SO_ECHO_LIGHT_PASSES 16
void so_echo_room(SoEchoSteer *s, u32 pass3, s32 ping_us);	/* (less 33 ms for each delay frame over 1) */

/* Slippi Dolphin runs faster when it reads itself behind, and slower only from 8 ms ahead: anywhere between it
 * stays. At SO_ECHO_US it reads itself ahead by 4 ms less this side's own lead, so where a game's start leaves this
 * side up to 4 ms behind, or the two clocks take it there in a minute or two, it stays there, its inputs that much
 * later at the PC. And the lead is what the PC feels: this side's inputs leave some 3.7 ms later than a PC's, and as far
 * ahead as that they reach it as a PC's would. Rollbacks a minute at 66 ms by the lead (28 games, J1226-002 and -011):
 * 1650 at -0.5 ms, 1100 at 1, 1000 to 1400 at 2, 300 at 3, 35 to 180 from 3.5 on; between two PCs 50.
 * So a side more than SO_ECHO_PULL_BACK_US short of so_echo_room's `to`, at its first timing step and at the full gap, sends
 * each pad two more times, SO_ECHO_PULL_US after the first (or `to` and SO_ECHO_PULL_OVER_US) and SO_ECHO_PULL_AGAIN_US after
 * that: the middle of Dolphin's readings is then the second one, it reads itself that far ahead less the lead, and runs 0.1%
 * slower until this side is there: a ms or so a second. Once there, a gap of twice `to` (SO_ECHO_LEAST_US at the least)
 * holds it: with less of a lead Dolphin stays, with more it runs faster. (It takes a packet's time by the frame it names, so
 * one after the next pad's says the same.) More than SO_ECHO_FAR_US short, as after a stall, the two go SO_ECHO_FAR_GAP_US after
 * the first until SO_ECHO_FAR_OFF_US short: twice as fast, 3 ms a second, under two thirds of the most Dolphin slows by. At the
 * usual pace 5 ms took 3 to 5 s, the PC running a frame again on most of them, and another stall within them cost the
 * Wii a whole frame (fine_sync; J1228-058, -062). One that hasn't worked in SO_ECHO_PULL_MOST frames (a console, not a PC) is the
 * game's last.
 * Returns 1 or 2 while pulling; so_echo_steer's frame, after it. `offset_us`: the newest reading; `may`: one opponent,
 * the first timing step.
 *
 * `to`: what the PC gains by a lead this side pays for, as the opponent's inputs come that much later here. Each side's
 * count of frames to run again goes up by one with each refresh its inputs' way takes, all within some 3 ms of it, and is
 * flat between. The PC's steps are at SO_ECHO_NEED_US of half the ping less the lead, and each 16.7 ms further; this
 * side's at some 31 ms of half the ping and the lead, and each 14.3 further (a frame more to run again is 2.4 ms less to
 * wait in). So the lead is what is over the PC's last step (`way`), but no further than this side's next one, which is
 * SO_ECHO_OWN_US less `way` from here, and SO_ECHO_OWN_LESS_US less for each frame the PC runs again already; SO_ECHO_LEAD_US
 * at the most; and none where that leaves the PC more than SO_ECHO_SHORT_US over its step all the same. A ms at least from a
 * little before a step on (SO_ECHO_LEAD_FROM_US): at 60 ms of ping, 1.7 ms behind, the PC had 84 rollbacks a minute, and
 * none from level on, where 2 to 3 ahead a quarter of this side's went two frames back (J1227-002). To 8 ms wherever the
 * PC's step was within 12 it was 0.33 frames again an input there at 80 ms (1.06 with none; two PCs 0.6 at 72, 1.1 at 86)
 * and 2.2 a rollback here (2.07), and at 116 ms 2.06 (2.28; 2.27) and 3.3 (3.0): J1227-003, -007, -010. In a game too heavy
 * for it (so_echo_room) there is none, and the gap is the full one, as it was until 2026-12-27 in every game.
 *
 * `from`: with a lead to keep, SO_ECHO_PULL_BACK_US less than it. With none, this side may lag as far as the PC's next step:
 * SO_ECHO_LAG_SPARE_US before that it is brought level. Dolphin alone lets it lag 4 to 8 ms, and until 2026-12-28 the Wii's
 * own frames made that up, each a line short, which some receivers drop (rollback.c, sync_early). */
#define SO_ECHO_LEAD_US 8000
#define SO_ECHO_NEED_US 30600
#define SO_ECHO_OWN_US 17400
#define SO_ECHO_OWN_LESS_US 2400
#define SO_ECHO_SHORT_US 5000
#define SO_ECHO_SHORT_BACK_US 1000	/* (one that has a lead keeps it to this much further) */
#define SO_ECHO_LEAD_LEAST_US 1000
#define SO_ECHO_LEAD_FROM_US -2500
#define SO_ECHO_LEAST_US 3000
#define SO_ECHO_PULL_FROM 140	/* (at its frame 120 Dolphin still halts a frame when it reads itself 10 ms ahead; never after) */
#define SO_ECHO_PULL_SEED 90
#define SO_ECHO_PULL_US 13000
#define SO_ECHO_PULL_OVER_US 8750	/* (Dolphin runs slower from 8 ms ahead) */
#define SO_ECHO_PULL_AGAIN_US 1500
#define SO_ECHO_PULL_BACK_US 1250
#define SO_ECHO_FAR_US 3000
#define SO_ECHO_FAR_OFF_US 1500	/* (Dolphin sets its speed twice a second) */
#define SO_ECHO_FAR_GAP_US 27000	/* (between two pads, clear of their acks) */
#define SO_ECHO_PULL_MOST 1200
#define SO_ECHO_LAG_SPARE_US 1000
int so_echo_pull(SoEchoSteer *s, s32 frame, s32 offset_us, int may);
u32 so_echo_hold(const SoEchoSteer *s);	/* the second packet's gap with no pull, as Dolphin's middle readings are to have it */
/* `frame`'s own (0: none). A gap over SO_ECHO_CLEAR_US put it on its way as the next pad left, or its opponent's ack before
 * that: one at a time goes through IOS, and at 80 ms of ping the pads left 3.2 ms after their read, 2.2 at 60 and 86, and the
 * acks so late that the lead was lost and pulled back 27 times a game (J1227-007, -011, -015). There it goes after the next
 * pad, but for one frame in SO_ECHO_AFTER_BUT: of Dolphin's middle third of 30 readings 4 in 10 are then second ones, not
 * 5, which reads as a gap of 15.2 ms does. */
#define SO_ECHO_CLEAR_US 12500
#define SO_ECHO_AFTER_US 19000
#define SO_ECHO_AFTER_BUT 8
u32 so_echo_second(const SoEchoSteer *s, s32 frame);

/* Effective ping at which a step-0 game begins under sustained 2+ deep rollback pressure
 * (delay 1 at >= 58 ms, delay 2 at >= 91 ms; each delay frame above 1 covers 33 ms RTT).
 * Low/medium-ping and off-step (step >= 1) games stay strictly on baseline startup behavior. */
#define SO_STARTUP_PING_MS 58
int so_startup_high_ping(u32 ping_us, u8 delay, int off_step);

/* DIRECT_HOLD_1F (bit 11 of T_DIRECT). At tick 40 the pad's read moves earlier, which puts this side that much
 * further ahead: `shift_us`, 7 ms at step 0, 15 at step 1 (rollback.c, poll_early_on). Holding one refresh there, in the
 * still picture of the countdown, takes 16.7 back. It is held when that leaves this side no further behind than
 * SO_STARTUP_HOLD_LEAST_US: from an offset of 5.7 ms on at step 0, -2.3 at step 1. Further behind than about 6 ms
 * Dolphin halts a frame (its own reading, 4 ms more, over 10) and this side is 11 ahead as play begins.
 *
 * The offset: the middle of the readings since Dolphin's halt at its frame 30 is over (SO_START_OFFSETS_FROM),
 * decided again at each poll until the engine takes it. Until 2026-12-26 a single reading of 4 ms from frame 36 on
 * latched it for good. They scatter by 3 ms, and of 18 games latched at 37 or later (62 to 86 ms, J1225-014 to -025) 5
 * jumped a frame and 7 were 4.5 ms behind or more; of 109 latched at 36, none and 1. Step 1 had no hold: 13 to 22
 * ms ahead in its first second, up to 11 frames late there. */
#define SO_STARTUP_HOLD_LEAST_US (-4000)
int so_startup_hold_1f(u32 ping_us, u8 delay, int off_step, s32 offset_us, s32 shift_us);

#define SO_START_OFFSETS_FROM 35
#define SO_START_OFFSETS 7
typedef struct {
	s32 us[SO_START_OFFSETS];	/* in order of size */
	s32 last;	/* the frame of the last one */
	s32 read;	/* and what it was: the same again is no new packet's */
	u32 n;
} SoStartOffsets;

/* One more reading (one a frame); their middle. Before SO_START_OFFSETS_FROM the reading itself. */
s32 so_start_offsets(SoStartOffsets *o, s32 frame, s32 newest_offset_us);

/* At each frame's poll: `behind` the opponent's newest input that many frames back, `off_step` the game off its
 * first timing step, `pre_ok` high-effective-ping step-0 late-countdown collection enabled. The gap now. */
u32 so_echo_steer(SoEchoSteer *s, s32 frame, s32 behind, int off_step, int pre_ok);

/* ---- the start's ACK steer (so_exi.c, start_steer) ------------------------- */

#define SO_STEER_FIRST 40	/* (its first decision) */
#define SO_STEER_LAST 600
#define SO_STEER_TO_US 6500
#define SO_STEER_FAST_TO_US 2500
#define SO_STEER_LEVEL 4000	/* (this reading, where Dolphin's own is 0 at SO_ECHO_US; half of any other gap: `echo_gap`) */
#define SO_STEER_SEED 36

typedef struct {
	s32 x, sum, rate, last;
	s32 ahead;	/* as far ahead as this side is to stay (SoEchoSteer's `to`, its owner's to set): not steered nearer than that */
	u8 n, k;
} SoStartSteer;

/* What Dolphin is already on track to take back from its current and pending 30-frame windows. */
s32 so_start_steer_coming(const SoStartSteer *s);

/* Updates startup ACK steering for `frame`. Returns the new `ack_back` (0..5) when a decision or
 * end-of-window clear occurred, or -1 when `ack_back` is unchanged. When `fast_startup` is set
 * (step 0 at high effective ping), pre-frame-120 decisions target SO_STEER_FAST_TO_US, account for
 * the signed `poll_shift_us` phase shift at frame 40 (`+poll_early_us` normally, or
 * `poll_early_us - SO_FRAME_US` when DIRECT_HOLD_1F holds 1 refresh at poll_early_on), and round
 * toward Dolphin's 50 ms 1% speedup cap; from frame 120 onward the strict 22 ms cap (under
 * Dolphin's 26.7 ms advance rule) is unchanged. */
int so_start_steer_step(SoStartSteer *s, s32 frame, s32 newest_offset_us, u32 echo_gap,
			s32 poll_shift_us, int fast_startup);

/* Whether DIRECT_HOLD_1F may still be decided at this poll: from frame SO_STARTUP_HOLD_FROM until the engine's
 * tick SO_DIRECT_BEGIN (`tick`: the frames it has started), where it reads the word, and not once the steer has
 * decided at its frame 40, with or without the hold's refresh in poll_shift_us: a hold after that is the same
 * offset taken back twice. (The game a frame behind its polls: a hold latched at 41, 18 ms after a steer of 5
 * frames, run 20261225-155657.) */
#define SO_STARTUP_HOLD_FROM 36
int so_startup_hold_open(const SoStartSteer *s, s32 frame, u32 tick);

#endif
