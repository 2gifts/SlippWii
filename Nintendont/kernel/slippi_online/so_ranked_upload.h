/* slippi_online/so_ranked_upload.h
 * Ranked's replay, from the ring to the signed upload URL (docs/RANKED_ARCH.md §2 and "Bounded drain";
 * docs/RANKED_PLAN.md invariants 7 "Worker" and 8 "Replay"). It joins the capture (so_ranked_replay.h)
 * to the kernel: the ring (SlippiMemory.c), a drain thread, the replay pool (RAM: on the Wii the disc
 * cache's top, lent during Ranked, so_iso_cache.h), the worker's job for the PUT (so_http.h).
 *
 * Who calls what (so_ranked_job.c):
 *
 *   once a boot                  so_rup_new
 *   the set's start              so_rup_begin_set over the pool (the ring's cursor then is where the
 *                                capture begins: before the set's first 0x35), and so_rup_drain_thread
 *   each BD (the EXI handler)    so_rup_note_bd: its index in the set is its game's ticket
 *   during play                  the drain thread: so_rup_drain_step every few ms, at 0x20: it reads the
 *                                ring and compresses each game into the pool as it is played
 *   each game's report answered  so_rup_upload(ticket, uploadUrl) on the worker, as soon as that game's
 *                                replay is whole and the console is between games (`quiet`), earliest
 *                                deadline first: a game's URL does not wait for the set's end (two 8-minute
 *                                games would outlast a URL's 570 s, or its own X-Goog-Expires); a next game coming stops
 *                                it at once (so_rup_cut: its TLS setup, or the body at its next piece; a body
 *                                sent whole still waits for its answer)
 *   each game done with          so_rup_release (its upload made, or none to come), under the client
 *                                lock: its span of the pool given back, in capture order
 *   the set's teardown           so_rup_end_set; the drain reads up to the cursor then and settles
 *                                (so_rup_settled): what is still waiting then is never uploaded
 *   shutdown, another mode       so_worker_cancel (the upload ends within a piece), so_rup_stop
 *
 * Threads: the capture is the drain thread's; the worker only reads a game that is DONE, and its span
 * (so_ranked_replay.h); the pool's space comes back under the client lock (so_rup_release). The EXI handler only adds to the BD queue (one writer, one reader). The drain
 * cannot be a worker job: the worker's one job slot carries the reports during play (job I6).
 *
 * What it never does: send a report, or send a game twice. An upload that fails is that game's replay
 * lost, and nothing else: the report it came from stands (Dolphin's reporter does the same, game-reporter
 * queue.rs try_upload_replay_data, one PUT). One exception: a PUT the next game stopped before its body
 * had all gone (SO_RUP_CUT: in its TLS setup or its body) was never a whole request, so it is not the
 * game's attempt: it is made again between the next games, while its URL lasts (Google's storage keeps
 * no part of a PUT that did not end). A body sent whole whose answer never came is the attempt.
 *
 * The CPU-heavy work (the compression, the PUT's encryption) runs at SO_CPU_WORK_PRIORITY (0x20; at
 * 0x30 it held the game's disc reads, job I4). Nothing here touches the card.
 */
#ifndef SO_RANKED_UPLOAD_H
#define SO_RANKED_UPLOAD_H

#include "global.h"
#include "so_ranked_replay.h"

typedef struct SoRup SoRup;

#define SO_RUP_BDS 16	/* BDs a set can have (15) */
#define SO_RUP_RING_GUARD 0x10000	/* so_replay_reader.h's guard: above the queue's writes (0x4000) and the
				 * direct path's replay DMAs (one command or frame's batch, far below) */
#define SO_RUP_DRAIN_STACK 0x1000

/* The capture's state (about 41 KB on the ARM) on the online heap. NULL: no room. */
SoRup *so_rup_new(void);
/* Freed (the drain stopped first: so_rup_stop). */
void so_rup_free(SoRup *u);

/* The producer's latch of game starts (on the heap from the first so_rup_new, for the boot): handed to
 * SlippiMemory.c once (SlippiMemoryView), which latches every 0x35 into it from then on. */
SoRrStarts *so_rup_starts(void);

/* The set's capture begins at the ring's cursor now, into `pool` (`size` bytes, all the set's: the last
 * set's replays are given up by then). ring: SlippiMemory.c's view (SlippiMemoryView). mode: SO_REP_CAPTURE,
 * or a test's control: SO_REP_OFF (nothing compressed), SO_REP_DISCARD (compressed, nothing kept); neither
 * needs a pool. */
void so_rup_begin_set(SoRup *u, const SoRing *ring, const char *match_id, int mode, u8 *pool, u32 size);
/* A BD (game and tiebreak indices as the game gave them), on the EXI handler's thread: its index in the
 * set (its ticket for so_rup_upload), or -1 (more than a set has: never uploaded). */
int so_rup_note_bd(SoRup *u, u32 game, u32 tiebreak);
/* The set's teardown: the drain reads what the ring holds now, then settles. */
void so_rup_end_set(SoRup *u);
/* One bounded step of the drain (the BDs queued, one piece of at most 4 KiB read and compressed into the
 * pool): 1 something done, 0 nothing to do now. The drain thread's; the
 * tests call it directly. */
int so_rup_drain_step(SoRup *u);
/* The drain has settled: the capture is final. */
int so_rup_settled(const SoRup *u);
/* A ticket's replay: SO_REP_WAIT, SO_REP_READY (it may be uploaded now) or SO_REP_NONE. */
int so_rup_ready(const SoRup *u, int ticket);
/* A ticket done with (its upload's attempt made, or none to come): its game's span may come back to the
 * pool (so_rep_release). And the pool's space given back so far as games are done with (so_rep_reclaim).
 * Under the client lock (the worker and the network thread both call them). */
void so_rup_release(SoRup *u, int ticket);
void so_rup_reclaim(SoRup *u);
/* The upload under way stops for a game coming (the network thread): a body not all sent is SO_RUP_CUT,
 * made again later; one sent whole waits for its answer (the worker idle in it), never thrown away. 1 when
 * nothing of the body has gone yet (its TLS setup, its check): then so_worker_cancel too, as only a cancel
 * stops those; in the body, put_piece stops at its next 4 KiB piece. */
int so_rup_cut(SoRup *u);
/* How long the upload under way has waited for its answer since its body's last byte went: 0 while the body
 * is still going (or none is under way). At SO_RUP_ANSWER_LIMIT_MS the PUT is cancelled (so_rkj_service): its
 * one attempt made (SO_RUP_PUT_FAILED, never sent again), the set's events free to go. */
u32 so_rup_answer_wait_ms(const SoRup *u);
#define SO_RUP_ANSWER_LIMIT_MS 10000
/* The drain thread (once a boot; its 4 KiB stack on the heap, at SO_CPU_WORK_PRIORITY) now drains u:
 * 0, or < 0. */
int so_rup_drain_thread(SoRup *u);
/* The drain stops (shutdown, a set abandoned): after it returns no step runs on u. */
void so_rup_stop(SoRup *u);

typedef struct {
	u32 deadline_ms;	/* so_time_ms by which all must be done (the URL's lifetime): required, it ends
			 * the waits for quiet and bounds the PUT (0: refused, SO_RUP_TIMED_OUT, nothing done).
			 * No fixed budget of its own: out of a set the kernel's main loop runs every 20 us and
			 * the PUT gets what CPU is left, 26-33 KB/s measured (J1213-033: an 8-minute tie's
			 * 1.46 MB needed over 45 s on all three Wiis), 100-170 KB/s while searching */
	const char *const *hosts;	/* the storage hosts a URL may name (exact; port 443): so_rup_hosts */
	u32 nhosts;
	u32 addr;	/* the host's address, looked up before (0: so_http looks it up, uncancellable) */
	const u8 *test_root;	/* tests only (task 01's gate): so_tls_open's */
	u16 test_port;	/* tests only: the port a test host may use besides 443 */
} SoRupUpload;

/* The storage hosts a release accepts. TO CONFIRM with Slippi or the maintainer's live check
 * (docs/RANKED_PLAN.md, "Decisions before exposure": permitted signed storage hosts): Google Cloud
 * Storage's, from the URLs' V4 signature shape (tools/sweep/ranked_fake.py), not from a real URL. */
extern const char *const so_rup_hosts[];
extern const u32 so_rup_nhosts;

enum {
	SO_RUP_OK = 0,
	SO_RUP_NOT_READY = -1,	/* its replay is not whole yet: call again later */
	SO_RUP_BAD_URL = -2,	/* not https to an agreed host (nothing sent) */
	SO_RUP_NO_REPLAY = -3,	/* never uploadable (lost, overrun, too big, the pool full, no capture) */
	SO_RUP_CHECK_FAILED = -4,	/* the pool's bytes are not what was written (nothing sent) */
	SO_RUP_TIMED_OUT = -6,	/* the deadline passed (nothing sent) */
	SO_RUP_CANCELLED = -7,
	SO_RUP_PUT_FAILED = -8,	/* the PUT: so_http's result in so_rup_stats' last_http */
	SO_RUP_ALREADY = -9,	/* this ticket had its one attempt */
	SO_RUP_CUT = -10,	/* the next game came before the body had all gone (in its TLS setup or its body):
			 * not an attempt, again later */
};

/* The upload of the game of `ticket` to `url` (its report's uploadUrl), on the worker: its span of the
 * pool checked by CRC-32, then one PUT of the body (so_ranked_replay.h). quiet: the console is between
 * games (the check's pieces, the PUT's start and each piece of its body wait for it; NULL: always).
 * in_play: a game is on its way or playing (the PUT stops: SO_RUP_CUT; NULL: never). cancel: the worker's
 * (with so_rup_cut first, a cut; else SO_RUP_CANCELLED). The URL's copy is wiped before it returns; the
 * caller wipes its own. */
int so_rup_upload(SoRup *u, int ticket, const char *url, const SoRupUpload *o, int (*quiet)(void),
	int (*in_play)(void), volatile int *cancel);
/* The kernel's `quiet` and `in_play` (so_client.c sets them; 0 until then): between games is no game
 * running or set up to come, and the card's lock not wanted. */
extern int (*so_rup_quiet)(void);
extern int (*so_rup_in_play)(void);
/* host:port may be sent a replay: one of `hosts` exactly, on 443 (or test_port when given). */
int so_rup_host_ok(const char *host, u16 port, const SoRupUpload *o);

typedef struct {
	u32 pieces, bytes;	/* the drain: pieces read, raw bytes read */
	u32 lag_max;	/* the drain's most bytes behind the ring's cursor (half the ring: 1.25 MiB, never) */
	u32 pool_size, pool_peak, pool_fulls, pool_in_use;	/* the pool: its bytes, the most in use in the set, games it had no
					 * room for */
	u32 bds, bds_dropped;
	u32 steps_max_us;	/* the longest drain step (a piece compressed and copied) */
	u32 work_us;	/* the drain's time in steps that did something (the encoder's CPU) */
	u32 overruns, malformed;	/* the reader's */
	u32 body_len, check_ms, waits, put_ms;	/* the last upload: its body, the check, its waits, the PUT */
	u32 sent;	/* the last upload: the body's bytes handed to the connection */
	int last_http, last_status;
	u16 suite;	/* the last upload's TLS cipher suite (0: no handshake), and whether its session was resumed */
	u8 resumed;
} SoRupStats;
void so_rup_stats(const SoRup *u, SoRupStats *out);
/* Games of the set that left OPEN (DONE or BAD), and game k's numbers (for its log line). */
u32 so_rup_ended(const SoRup *u);
const SoRepGame *so_rup_game(const SoRup *u, u32 k);

#endif
