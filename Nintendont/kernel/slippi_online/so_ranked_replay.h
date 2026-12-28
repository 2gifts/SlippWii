/* slippi_online/so_ranked_replay.h
 * Ranked's replay capture (docs/RANKED_PLAN.md task 11 and invariant 8 "Replay"). Pure: the ring
 * through so_replay_reader, the replays in a pool of RAM the caller gives, no clock, no lock, no log.
 * so_ranked_upload.c runs it (its drain thread) and uploads what it made (the worker).
 *
 * During play (so_rep_drain, a bounded step on the drain thread at 0x20): every game's raw events,
 * 0x35 through 0x39, compressed as they come (so_gzip: raw DEFLATE, 2 KiB window) into the pool: one
 * FIFO of bytes, each game's stream one span after the last game's (wrapping at the pool's end), the
 * game's descriptor (SoRepGame) saying where. Nothing raw is kept: a game of 0.75-2.96 MB raw is
 * 114-279 KB here, an 8-minute tie 1.43-1.47 MB (J1213-032/-034). No card is touched: in play the card
 * held the disc's reads behind replay writes (J1213-033/-034, Wii 4: 276-575 ms holds, +23 stutter).
 * On the Wii the pool is the disc cache's top, lent during Ranked (so_iso_cache.h): 4,653,056 bytes.
 *
 * The pool's space comes back in capture order once a game is done with (uploaded, its one attempt
 * made, or never to be: so_rep_release). A game that finds no room is lost (that game only: BAD, its
 * span given back at once), and the next game is captured as usual.
 *
 * What Slippi uploads is gzip of its wrapper around the raw events (game-reporter/src/queue.rs
 * add_slp_header_and_footer: '{' 'U' 3 "raw" '[' '$' 'U' '#' 'l', the u32 big-endian byte count, the
 * events, 'U' 8 "metadata" '{' '}' '}'). The count is known only at the game's end, so the pool holds
 * the DEFLATE stream of the events and the footer alone, and the body sent is assembled at the PUT:
 *   the gzip header (10 bytes), a non-final stored block holding the wrapper's 15-byte head (5 + 15),
 *   the game's stream, the gzip trailer (CRC-32 of head, events and footer: combined from the head's
 *   and the stream's; their length).
 * 38 bytes of framing, counted against the PUT's limit (10,000,000: queue.rs try_upload_replay_data,
 * X-Goog-Content-Length-Range 0,10000000): a game whose body would pass it is not uploaded.
 *
 * Its report (BD): so_rep_report gives the game index, tiebreak index, the ring's write cursor at
 * the moment the BD arrived and the producer's latched game starts (SoRrStarts). The BD belongs to
 * the newest game whose 0x35 came before that cursor: exactly the buffer Slippi Dolphin's reporter
 * takes at log_report (slippi-rust-extensions 934f373 game-reporter/src/lib.rs). The Game Start's
 * match ID, game and tiebreak (SendGameInfo.asm; the BD's from InitOnlinePlay.asm
 * FN_HandleGameCompleted) must then agree, or nothing is uploaded. A game whose stream was lost (an
 * overrun, bad framing), would pass the limit, or found the pool full is never uploaded; play goes on.
 *
 * Threads: the drain thread alone changes the capture and the pool's head (so_rep_drain,
 * so_rep_report, so_rep_settle); one thread at a time (the caller's lock) gives space back
 * (so_rep_release, so_rep_reclaim): the pool's tail. The worker only reads a game that is DONE
 * (so_rep_ticket, so_rep_body*), whose fields are final before its state says so, and its span,
 * which nothing writes until it is given back.
 */
#ifndef SO_RANKED_REPLAY_H
#define SO_RANKED_REPLAY_H

#include "global.h"
#include "so_gzip.h"
#include "so_replay_reader.h"

#define SO_REP_SLOTS 15	/* the set's games: three, and up to four replays of each tied one */
#define SO_REP_TICKETS 16	/* BDs: one per game played (15) */
#define SO_REP_PIECE 4096	/* the most a body's piece is (so_rep_body_check, so_rep_body_next) */
#define SO_REP_WRAP_HEAD 15	/* the wrapper's bytes before the events, the count included */
#define SO_REP_WRAP_FOOT 13
#define SO_REP_PUT_LIMIT 10000000u
#define SO_REP_PREFIX 30	/* the gzip header, and the stored block with the wrapper's head */
#define SO_REP_TRAILER 8
#define SO_REP_FRAMING (SO_REP_PREFIX + SO_REP_TRAILER)

enum { SO_REP_FREE, SO_REP_OPEN, SO_REP_DONE, SO_REP_BAD };
/* why a game is BAD */
enum { SO_REP_W_LOST = 1, SO_REP_W_OVERSIZE, SO_REP_W_FULL, SO_REP_W_OFF, SO_REP_W_UNFINISHED, SO_REP_W_DISCARDED };
/* what the capture does with each game (a test's controls: test_ranked_no_capture, test_ranked_discard) */
enum { SO_REP_CAPTURE, SO_REP_OFF, SO_REP_DISCARD };

typedef struct {
	volatile u8 state;
	u8 why;
	u8 id_known, id_ok;	/* the Game Start read; its match ID the set's */
	u8 has_bd;
	u32 seq;
	u32 game, tiebreak;
	u64 start;	/* the stream position of its 0x35 */
	u32 raw_len;	/* the raw events */
	u32 at;	/* its span's first byte, counted from the set's first (the pool's place: at % size) */
	u32 held;	/* bytes of the pool it holds (0 once BAD: given back at once) */
	u32 gz_len, gz_crc;	/* its DEFLATE stream: its bytes, their CRC-32 as written */
	u32 crc;	/* DONE: the gzip trailer's CRC-32 (the wrapper's head, the events, its footer) */
} SoRepGame;

enum { SO_REP_T_WAIT = 1, SO_REP_T_PAIRED, SO_REP_T_NONE };

typedef struct {
	volatile u8 state;
	u8 slot;
	u32 game, tiebreak;
	u64 start;	/* its game's 0x35 */
} SoRepTicket;

typedef struct {
	SoReplayReader rd;
	u8 *pool;	/* the replays' RAM (the caller's: on the Wii lent by the disc cache) */
	u32 size;
	volatile u32 alloc;	/* bytes the set's games took (the drain's: added as written, a BAD game's taken back) */
	volatile u32 freed;	/* bytes given back, game by game in capture order (so_rep_reclaim's) */
	u32 tail;	/* the oldest game not given back (so_rep_reclaim's) */
	volatile u8 released[SO_REP_TICKETS];	/* a ticket done with (so_rep_release's) */
	u32 peak;	/* the most of the pool in use in the set */
	u32 fulls;	/* games lost for want of room */
	char match_id[SO_RR_MATCH_ID_LEN + 1];	/* the set's first 51 bytes (a Game Start's), and a NUL */
	SoRepGame g[SO_REP_SLOTS];
	volatile u32 ng;
	SoRepTicket t[SO_REP_TICKETS];
	volatile u32 nt;
	int cur;	/* the game being read, or -1 */
	u8 full;	/* a game had no descriptor */
	u8 mode;	/* SO_REP_CAPTURE, _OFF (nothing compressed) or _DISCARD (compressed, nothing kept) */
	volatile u8 settled;	/* so_rep_settle: no ticket will pair any more */
	u64 first;	/* where the capture began */
	u32 ended;	/* games that left OPEN (DONE or BAD) */
	u32 limit;	/* a body's most bytes: SO_REP_PUT_LIMIT (a test's own, to try the edge) */
	SoGz gz;	/* the current game's encoder */
	u8 rbuf[SO_RR_PIECE] __attribute__((aligned(32)));
} SoRepCapture;

/* The set's capture, from the ring's cursor `start` (before the set's first game), into `pool` (`size`
 * bytes, all free: the last set's games are all given up). match_id: the set's (the Game Starts must carry
 * it). mode: SO_REP_CAPTURE; _OFF, nothing compressed, every game BAD (SO_REP_W_OFF); _DISCARD, every game
 * compressed and its CRCs made, nothing kept (SO_REP_W_DISCARDED: the encoder's cost alone). */
void so_rep_begin(SoRepCapture *c, u8 *pool, u32 size, const char *match_id, u64 start, int mode);
/* One bounded step: 1 something was read, 0 nothing to do now. At most one piece of the ring read and
 * compressed, its output copied into the pool. */
int so_rep_drain(SoRepCapture *c, const SoRing *ring);
/* A BD: its game and tiebreak indices, the ring's write cursor when it came and the producer's
 * latched starts, read on the producer's thread (the EXI handler's). A ticket (>= 0), or -1 (more
 * BDs than a set can have). */
int so_rep_report(SoRepCapture *c, const SoRrStarts *starts, u32 game, u32 tiebreak, u64 cursor_at_bd);
/* The set's capture is over (the drain has read up to the set's end, or can't): every ticket still
 * waiting, and a game never finished, are not uploadable. */
void so_rep_settle(SoRepCapture *c);

enum { SO_REP_WAIT, SO_REP_READY, SO_REP_NONE };
/* WAIT (its stream is not whole yet, or the reader is behind its BD), READY with *slot (a whole,
 * matching stream: upload it), or NONE (never uploadable). Changes nothing: the worker's. */
int so_rep_ticket(const SoRepCapture *c, int ticket, u32 *slot);

/* A ticket done with (its upload's one attempt made, or none to come: no URL, the report failed, the set
 * given up): its game's span may be given back. Then so_rep_reclaim. One thread at a time (a lock). */
void so_rep_release(SoRepCapture *c, int ticket);
/* The pool's space given back from the oldest game on, while each is done with: BAD, released, or never
 * to be paired (settled with no BD). Stops at the first that is not (capture order). */
void so_rep_reclaim(SoRepCapture *c);
/* Bytes of the pool in use now. */
u32 so_rep_in_use(const SoRepCapture *c);

/* The body of a READY game's PUT: the prefix, the game's stream (its span of the pool), the trailer. */
typedef struct {
	const u8 *pool;
	u32 size;
	u32 at, gz_len, gz_crc;
	u32 len;	/* the body's bytes (SO_REP_FRAMING + gz_len) */
	u32 off;	/* so_rep_body_check: the stream's bytes checked; so_rep_body_next: the body's given */
	u32 crc;
	u8 checked;
	u8 head[SO_REP_PREFIX], tail[SO_REP_TRAILER];
} SoRepBody;

enum { SO_REP_B_MORE = 1, SO_REP_B_DONE = 0, SO_REP_B_INVALID = -1, SO_REP_B_CHECK = -3 };
/* The body of `ticket` (READY, within the limit): 0, or SO_REP_B_INVALID. */
int so_rep_body(SoRepBody *b, const SoRepCapture *c, int ticket);
/* The stream's CRC-32 made again from the pool (SO_REP_PIECE bytes a call) and compared with what was
 * written: MORE, DONE (it may be sent), or SO_REP_B_CHECK (the pool's bytes changed: nothing sent). */
int so_rep_body_check(SoRepBody *b);
/* The body's next bytes into buf (room >= SO_REP_PIECE): their count, 0 at its end, or < 0 (not checked).
 * Pieces: the prefix, the stream's (to the next 4 KiB of the stream, or the pool's end), the trailer. */
int so_rep_body_next(SoRepBody *b, u8 *buf, u32 room);

#endif
