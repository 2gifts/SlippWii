/* slippi_online/so_exi.h
 * Slippi Dolphin's online EXI device (CEXISlippi's online commands) for the
 * Nintendont kernel, so Melee running Slippi's online codeset drives the
 * client. The command layouts are in docs/EXI_DEVICE_SPEC.md (repository root).
 *
 * The game issues each online command as its own DMA write, usually followed
 * at once by a read, with interrupts off: so_exi_write prepares the answer
 * and so_exi_read hands it over, both without waiting for the network.
 *
 * The Wii plays in lockstep: 0xB0 answers SKIP until the opponent's input
 * for the frame has arrived, so the game never predicts, and never asks for
 * the savestates (0xB1/0xB2) a rollback would need.
 *
 * Called from the kernel's EXI handler only (one thread).
 */
#ifndef SO_EXI_H
#define SO_EXI_H

#include "global.h"

/* True when Melee runs Slippi's online codeset (so_client_online_game),
 * whose slot-B traffic needs no EXI interrupts. */
int so_exi_online_mode(void);

/* True for the commands so_exi handles (the rest is replay data). */
int so_exi_is_online_command(u8 cmd);
/* Bytes of a command the device reads from memory, command byte included:
 * at least the DMA length, and more for 0xC2 and the file commands (the
 * caller makes that much memory readable). */
u32 so_exi_request_size(u8 cmd);

/* Handles one command; `request` starts with the command byte. */
void so_exi_write(const u8 *request, u32 dma_len);
/* Copies the prepared answer into `out` (zero-padded to `len`) and returns
 * `len`. Returns 0, leaving `out` alone as Dolphin does, when no command
 * prepared one. The answer stays: a repeated read returns the same bytes. */
u32 so_exi_read(u8 *out, u32 len);
/* After the kernel acknowledged a transfer (the game runs on): sends what
 * the last 0xB0 queued, once the game has read its answer. The 0xB0
 * handshake itself never waits for the network: the game waits for it with
 * interrupts off, every frame. */
void so_exi_after_ack(void);
/* Once the scratch is the engine's (ISO.c), before the game runs: its words from the
 * kernel cleared, MEM2 outliving reboots (in tests, junk first: test_scratch_junk). */
void so_exi_scratch_boot(void);
/* 1: the game's next poll is about due, so the main loop should not sleep. */
int so_exi_poll_due(void);
u32 so_exi_loop_nap(u32 usual_us);
/* EXI.c: the ticks for which it is to look at nothing but the game's next command, which comes about now (0: none). */
u32 so_exi_watch(void);
u32 so_exi_pad_soon_us(void);	/* so_hw_pad_soon, in a game */
int so_exi_file_busy(void);	/* main.c: a file load in a game: no sleep */
/* DI.c: a disc read's data has been copied into the game's memory (by this kernel: the game's CPU,
 * and so the rollback engine's page table, sees no write) */
void so_exi_disc_read(u32 dest, u32 length, u32 offset);

/* The direct-code history (connect-code autocomplete) is kept on the SD card,
 * as Slippi Dolphin keeps direct-codes.json: when a search added a code, this
 * writes it out (from the network thread, never in the game's EXI path). */
void so_exi_save_history(void);

/* The slot's other traffic (replay data) was written: reads are not ours
 * again until the next online command, so nothing else on the slot (the
 * memory card library's probes) ever gets an answer meant for the game. */
void so_exi_other_write(void);
const u8 *so_exi_replay_next(u32 *len);

/* Counters for diagnostics. */
typedef struct {
	u32 commands, reads;
	u32 b0_polls, b0_skips, b0_frames;
	u32 early_pads, early_wrong;	/* pads sent ahead of their 0xB0, and wrongly */
	u32 savestate_requests;	/* 0xB1/0xB2: never expected in lockstep */
	u32 unknown;
	u32 file_loads;
	u32 disc_files;	/* 0xD1 answered 0: the disc's file stands */
	u8 last_command;
	/* Melee's crash report (0xDF, from tools/ppc/crash_report.s): the
	 * faulting instruction and data address; 0 until a crash. */
	u32 crash_srr0, crash_dar;
	/* Diagnostics heartbeats (0xDE) and the last one's position. */
	u32 heartbeats, heartbeat_pc;
	u32 panics;	/* Melee's HSD_Panic/OSPanic reports (0xDA) */
} SoExiStats;
void so_exi_stats(SoExiStats *out);

/* The game's last polls and the engine's last captures and loads, to the log. */
void so_exi_report_last(void);
/* A game out of step with an opponent's: said, and its file started (the network thread; so_logfile.c) */
void so_exi_desync_service(void);
/* A game set up and not started: said, with the kernel's side of the disc, as a desync is (the
 * network thread) */
void so_exi_start_watch(void);
/* The game's 0xB0 polls so far: one a frame in a match (so_diag.c: a game that has stopped). */
u32 so_exi_poll_count(void);
/* How long ago the last one was, in ms (0xFFFFFFFF: there has been none) */
u32 so_exi_poll_age_ms(void);
/* ms since the game last made progress: a command from its main thread (not a heartbeat, an early pad
 * or a poll of a frame already polled: those come from interrupts) or a replay write; 0xFFFFFFFF none
 * yet. Ranked's hung-game watchdog (so_ranked_job.h so_rkj_watch). */
u32 so_exi_progress_age_ms(void);
/* 1 while the game is in an online match's scene (a word of its memory) */
/* A game's frames have begun and its end is not logged yet (the scene of a match lasts past it) */
int so_exi_game_running(void);
/* Every player has picked: the game's files are about to load (until its first poll) */
int so_exi_game_coming(void);
int so_exi_in_match(void);
u32 so_exi_echo_gap(s32 frame);	/* so_client.c: the gap of the frame's second pad packet, in microseconds (0: none) */
u32 so_exi_echo_again(void);	/* and a third's after it (0: none) */

/* ---- Ranked (so_exi_ranked.h; docs/RANKED_PLAN.md tasks 12-15) ---------------------------------
 * The device's Ranked state, on the online heap from the first call (a failed allocation is NULL,
 * and Ranked must then not be admitted). Task 16's admission calls it, then so_xr_assign with the
 * client lock held, and so_xr_upload once the set's capture has begun (so_rup_begin_set): each
 * queued 0xBD then takes its ticket (so_rup_note_bd), read back with so_xr_ticket. The worker drains
 * the outbox (so_ranked_next/done) and runs the rank lookup (so_rank_tick/answer), all with the
 * client lock held around each call. Until a set is assigned nothing here changes the device. */
struct SoXr *so_exi_ranked(void);
/* A replay write that begins with a game's 0x35 and its 0x36 (SlippiMemoryOnStart, set at the first
 * so_exi_ranked: on the kernel's main loop): in a Ranked set its Game Start starts that play. */
void so_exi_replay_start(const u8 *buf, u32 len);
/* A confirmed local stop with a live Ranked set (the kernel's exit, Melee's crash or panic):
 * abandoned is queued once and the opponent is disconnected (Dolphin's ~CEXISlippi). The worker
 * gets the one attempt within the exit's budget. Nothing outside a live set. */
void so_exi_ranked_stop(const char *why);

#endif
