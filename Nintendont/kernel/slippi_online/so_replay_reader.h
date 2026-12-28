/* slippi_online/so_replay_reader.h
 * A reader of the replay ring for Ranked's replay upload (docs/RANKED_PLAN.md invariant 8 "Replay",
 * task 11; docs/RANKED_ARCH.md §2 "Storage contract for task 11"). Pure: it reads the ring through
 * a view (SoRing) and returns each game's raw events, 0x35 through 0x39, in pieces of whole
 * commands; it has no I/O, no lock, no clock and no log. so_ranked_replay.c reads the kernel's ring
 * (SlippiMemory.c's view) with it, on Ranked's drain thread (so_ranked_upload.c).
 *
 * What it reads. Both producers, EXI.c's direct DMA and the engine's queue (so_exi_replay_next,
 * filled by tools/rollback/rollback.c replay_queue with mode-1 writes 0x35-0x3F of at most 0x4000
 * bytes), hand SlippiMemoryWrite whole transfers, one after another from the kernel's main loop:
 * each write starts on a command and may hold many (a rollback re-run's frames come batched). The
 * game's own 0x35 is always the first byte of its write: slippi-ssbm-asm d0ce23a
 * Recording/SendGameInfo.asm builds 0x35 then 0x36 in one buffer from offset 0. Every command's
 * size comes from that game's 0x35 table (Recording.s's payload lengths), the same table Slippi
 * Dolphin parses (Ishiiruka 07b2d287 EXI_DeviceSlippi.cpp DMAWrite, configureCommands).
 *
 * What Slippi uploads. Dolphin pushes every recording command to the reporter
 * (slippi-rust-extensions 934f373 game-reporter/src/lib.rs push_replay_data), starting a fresh
 * buffer at a write that begins with 0x35, and ending with 0x39. So a game's raw stream is exactly
 * the ring's bytes from its 0x35 through its 0x39: what this reader returns, byte for byte.
 *
 * The cursor. One absolute position (u64, as SlipMemCursor), continuous across games and the
 * ring's wrap. It only ever moves forward over bytes it has parsed; it never jumps to the newest
 * game to catch up. Only after framing is lost (an overrun, or a command it cannot size) does it
 * resume, at the OLDEST game start the producer latched (SoRrStarts) that is still in the ring.
 *
 * Lapping. SlippiMemoryWrite copies first and advances the cursor after, so a write in progress
 * can overwrite up to its length of the oldest bytes before the cursor says so. The reader treats
 * bytes within `guard` of being lapped as lost: it checks before and after each copy that
 * cursor - (first byte copied) <= size - guard. With guard at least the largest single write
 * (0x4000 queued, a DMA's length direct) a copy that a write overlapped is always detected.
 */
#ifndef SO_REPLAY_READER_H
#define SO_REPLAY_READER_H

#include "global.h"

#define SO_RR_CMD_DESCRIPTIONS 0x35
#define SO_RR_CMD_GAME_START 0x36
#define SO_RR_CMD_GAME_END 0x39
#define SO_RR_PIECE 4096	/* the biggest command it takes in a stream, and its pieces (the spool's) */
#define SO_RR_STARTS 8	/* game starts the producer keeps for a resync */
#define SO_RR_MATCH_ID_LEN 51

/* Game starts as the producer saw them: SlippiMemoryWrite would call so_rr_note_start with the
 * cursor before a write whose first byte is 0x35 (not wired yet). One writer, one reader. */
typedef struct {
	volatile u32 count;
	volatile u32 hi[SO_RR_STARTS], lo[SO_RR_STARTS];
} SoRrStarts;

void so_rr_note_start(SoRrStarts *s, u64 pos);

/* The ring: its bytes, its size, the write cursor (read as one consistent u64: on the ARM it is
 * two words) and the latched starts (NULL: no resync once framing is lost). */
typedef struct {
	const u8 *base;
	u32 size;
	u32 guard;
	u64 (*cursor)(void *ctx);
	void *ctx;
	const SoRrStarts *starts;
} SoRing;

enum {
	SO_RR_IDLE,	/* between games: the next command should be a 0x35 */
	SO_RR_GAME,	/* in a game: its commands up to its 0x39 */
	SO_RR_LOST,	/* framing lost: waits for a latched start */
};

/* A piece's flags */
#define SO_RR_BEGIN 1	/* the piece is the game's 0x35 (its first bytes) */
#define SO_RR_END 2	/* the piece ends with the game's 0x39: the stream is whole */
#define SO_RR_DROP 4	/* the game (seq) is lost: an overrun or bad framing. No bytes */
#define SO_RR_GAP 8	/* framing was lost at `at` and resumed later: games in between are unknown */
#define SO_RR_ID 16	/* the game's identity (match ID, game, tiebreak) became known with this piece */

typedef struct {
	u32 len;	/* bytes of the game's stream in the buffer, whole commands */
	u32 seq;	/* the game it belongs to: 1 for the first 0x35 read, and so on */
	u32 flags;
	u64 at;	/* the stream position of the piece's first byte (BEGIN: the game's 0x35; GAP: where lost) */
} SoRrPiece;

typedef struct {
	u64 pos;	/* the next byte to parse */
	u16 sizes[256];	/* payload sizes from the current game's 0x35 */
	u8 known[32];	/* a bit per command the table names */
	u8 state;
	u8 have_table;
	u8 id_known;
	u8 gap_pending;
	u32 seq;
	u64 game_start;
	u64 lost_at;
	/* the current game's identity, from its Game Start (SendGameInfo.asm MatchIdStart, GameIndexStart,
	 * TiebreakIndexStart: 0x2BE, 0x2F1, 0x2F5 from its command byte) */
	char match_id[SO_RR_MATCH_ID_LEN + 1];	/* all 51 bytes, and a NUL */
	u32 game_index, tiebreak;
	/* counts, for diagnostics */
	u32 overruns, malformed, resyncs, stray;
} SoReplayReader;

/* Reads from `start`: a write boundary, the ring's cursor when the set's capture begins. */
void so_rr_init(SoReplayReader *r, u64 start);
/* One piece into buf (cap >= SO_RR_PIECE): 1 with *out filled (bytes, a flag alone, or nothing but
 * a change of state: call again), 0 nothing to do yet. Bounded: at most cap bytes copied or passed. */
int so_rr_read(SoReplayReader *r, const SoRing *ring, u8 *buf, u32 cap, SoRrPiece *out);

#endif
