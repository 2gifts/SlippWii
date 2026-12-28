/* slippi_online/so_ranked_job.h
 * Ranked, end to end (docs/RANKED_PLAN.md task 16): the admission of a Ranked search, the set's
 * assignment, and the worker's jobs that tell Slippi's server about the set (the outbox of
 * so_ranked.h), look the rank up (so_rank.h) and upload the replays (so_ranked_upload.h).
 *
 * Who may play it (so_config_ranked_refused, task 18): a release against Slippi's own services as compiled
 * (SO_RANKED_API_URL, storage.googleapis.com; the kernel's roots), with the player's own account; whether
 * that account may play Ranked is Slippi's server's answer alone. A test build against local services only
 * (so_config_ranked_not_local), with a dummy account.
 *
 * When things happen (each decided and measured, WORK.md "Ranked"):
 *   admission      the search's start (so_client.c begin_search, with its lock dropped, as for the
 *                  matchmaker's own lookup): the prerequisites (so_disc.h), the services' addresses
 *                  (DNS here, never in the game), the replay pool (RAM: the disc cache's top, lent
 *                  from the first admission until another mode's search, so_iso_cache.h; nothing
 *                  on the card) and the heap's parts.
 *   assignment     the matchmaker's Ranked match, read strictly (so_mm_parse_ranked_match): the
 *                  set opens (connecting queued) and its replay capture begins.
 *   the outbox     drained as soon as an event is queued: game_setup_N at GameSetup's load,
 *                  game_start_N at the game's start, each game's report at its end, as Slippi
 *                  Dolphin sends them (job I6, 144/144 posts, no held disc read with the worker at
 *                  0x20).
 *   uploads        each game's replay, compressed into the pool while it was played, as soon as its
 *                  report's URL is back and the console is between games (no game running or
 *                  coming: GameSetup's strikes too): one PUT a game, stopped and made again later if
 *                  the next game comes first; an event of the set waits for it. Its pool space back
 *                  once done with. Never in play.
 *   the profile    the rank the CSS shows when Ranked is first opened (R overwrite_from_server): one GET,
 *                  no play key, once the main menu asks whether the player is signed in (0xB9), with no
 *                  search or match on; a search or a game calls it off, and it goes again after. One that
 *                  fails shows "Failed to get rank", as Slippi Dolphin, and goes again the next time the
 *                  menu or the CSS asks, 5 s, 10 s, ... on.
 *   the rank       0xE4's lookup, after the set's events, before the uploads.
 * Every job runs on the matchmaking worker (so_worker_post) at SO_CPU_WORK_PRIORITY (0x20: at 0x30 a
 * TLS handshake held the game's disc reads 0.6-1.4 s, job I4) with TLS session resumption between
 * its requests (so_tls.h); it holds the client lock only to copy what it sends and to record what
 * came back, never across DNS, TLS, JSON, compression or storage.
 *
 * Threads: so_rkj_admit on the network thread with the client lock NOT held; so_rkj_assign,
 * so_rkj_connect_failed, so_rkj_other_mode and so_rkj_service on the network thread with it held;
 * so_rkj_stop from the kernel's exit (any thread); the jobs on the worker.
 */
#ifndef SO_RANKED_JOB_H
#define SO_RANKED_JOB_H

#include "global.h"
#include "so_config.h"
#include "so_mm.h"
#include "so_ranked.h"

/* ---- pure (unit-tested) ------------------------------------------------------------------------ */

/* What a delivery of event `kind` came to, for so_ranked_done: SO_RANKED_SENT, SO_RANKED_FAILED or
 * SO_RANKED_DENIED; or -1, still pending (nothing of it left, and the job was called off: it goes
 * again later). From so_http_send's result `res` (and the head's `status`), and the answer's body:
 *   a status: data.reportOnlineMatchStatus true (game-reporter queue.rs report_match_status);
 *   a game report: data.reportOnlineGame.success true, its uploadUrl (a string, or null: no upload)
 *   into `url` ("" for none; one too long for `url_size` is no URL);
 *   a GraphQL error, false, an answer that is not that, a delivery that may or may not have arrived
 *   (SO_HTTP_LOST): failed (a game report's then tried again: so_rkj_retry_ms); HTTP 401 or 403: denied. */
int so_rkj_outcome(u8 kind, int res, int status, int cancelled, const u8 *body, u32 len, char *url, u32 url_size);

/* What a game report's answer (`body`) said of its uploadUrl, for the log (never the URL): SO_RKJ_URL_*, and in *n
 * the length of the one so_rkj_outcome took into `url` (_STRING), or of the one too long for it as sent (_TOO_LONG). */
enum { SO_RKJ_URL_UNREAD, SO_RKJ_URL_ABSENT, SO_RKJ_URL_NULL, SO_RKJ_URL_STRING, SO_RKJ_URL_TOO_LONG, SO_RKJ_URL_OTHER };
int so_rkj_url_said(const u8 *body, u32 len, const char *url, u32 *n);

/* After attempt number `tries` at event `kind` came to `out` (so_rkj_outcome) from so_http's `res`: the gap in ms
 * before the next attempt, or 0 for none. As Slippi Dolphin's game-reporter (queue.rs try_send_next_report,
 * process_reports): a game report failed (an error status, GraphQL errors, success false, an answer that is not
 * one, a delivery lost or timed out, a redirect) goes again, the same payload, up to SO_RKJ_GAME_ATTEMPTS in all,
 * 100 ms x the attempts made between them; a status never (report_match_status: one attempt); a denial, a body
 * that could not be made, or the kernel's exit (`stopping`: one attempt, its budget bounded) never. */
int so_rkj_retry_ms(u8 kind, int out, int res, int tries, int stopping);
#define SO_RKJ_GAME_ATTEMPTS 5

/* Of the set's `n` uploads, each one's replay as so_rup_ready says (SO_REP_*; -1: no URL) and its URL's
 * deadline (so_time_ms: its receipt and so_rkj_url_life_ms): the one to make next, the replay ready whose
 * URL expires first (of two together, the first reported), or -1. *ready: those ready; the return's count
 * in *left: those still to make (ready, or waiting for their replay). */
int so_rkj_next_upload(const int *state, const u32 *deadline_ms, int n, int *ready, int *left);

/* An upload URL's life from its receipt, in ms: its own X-Goog-Expires (one, in its query, 1 to 604800
 * decimal seconds, digits only) less SO_RKJ_URL_MARGIN_MS, or 0 when that leaves nothing; without one that
 * reads so (none, two, malformed, out of range), SO_RKJ_URL_MODEL_MS. *read: 1 when the URL said it. The
 * URL is only read. */
u32 so_rkj_url_life_ms(const char *url, int *read);
#define SO_RKJ_URL_MODEL_MS 570000	/* 600 s (tools/sweep/ranked_fake.py), less the margin */
#define SO_RKJ_URL_MARGIN_MS 30000

enum { SO_RKJ_NONE, SO_RKJ_EVENT, SO_RKJ_RANK, SO_RKJ_UPLOAD, SO_RKJ_CLOSE };
/* What the worker does next, by priority: the set's events first, in order (so_ranked_next; at
 * shutdown only `abandoned`, ahead of anything else: RANKED_ARCH.md "Bounded drain" 7), then a rank
 * lookup due, then a game's replay upload whose replay is whole while the console is between games
 * (`uploads_ready`: each game's as soon as it can, not after the set), then, once the set is over and
 * its capture settled with no upload left, the set's close. `ev` is filled for SO_RKJ_EVENT. held: a game is
 * coming or on: a game report's retry waits for the gap between games, as an upload does (so_ranked_next_held). */
int so_rkj_pick(const SoRanked *set, int shutdown, int rank_due, int ended, int settled, int uploads_ready,
	int uploads_left, int held, SoRankedEvent *ev);

/* ---- the kernel's ----------------------------------------------------------------------------- */

#if SO_NO_RANKED
/* The diagnostic kernel (make SO_SELFTEST=1): no Ranked, every search of it refused here. */
#include "string.h"
static inline int so_rkj_admit(const SoConfig *config, const SoUser *user, volatile u8 *cancel, char *why,
	int why_size, void (*pump)(void))
{
	strlcpy(why, "Ranked is not available on SlippWii", why_size);
	return -1;
}
static inline void so_rkj_quiesce(void) {}
static inline void so_rkj_leave(void) {}
static inline int so_rkj_uploads_pending(void) { return 0; }
static inline int so_rkj_search_waits(void) { return 0; }
static inline int so_rkj_assign(const SoMatchResult *m) { return -1; }
static inline void so_rkj_connect_failed(void) {}
static inline void so_rkj_other_mode(void) {}
static inline void so_rkj_service(const SoConfig *config) {}
static inline void so_rkj_want_rank(void) {}
static inline int so_rkj_e3(u8 *out, u32 size) { return 0; }
static inline void so_rkj_watch(const SoConfig *config) {}
static inline void so_rkj_stop(void) {}
static inline int so_rkj_stop_done(void) { return 1; }
#else

/* A Ranked search may start: 0, or < 0 with a short reason for the player in `why`. The last set's
 * work is waited for first (its events; its uploads, at most UPLOAD_WAIT_MS: one pool), then the
 * worker is left to the search (so_rkj_quiesce). The replay pool is lent the first time (and after
 * another mode gave it back), kept for every set after. `cancel` is
 * watched throughout; `pump` is called every 10 ms while it waits (the client's logs go out). */
int so_rkj_admit(const SoConfig *config, const SoUser *user, volatile u8 *cancel, char *why, int why_size,
	void (*pump)(void));
/* Another mode's search start (the network thread, the client lock NOT held): the worker is left to
 * the search. A delivery under way ends first (at most GAME_MS: one called off may have arrived, so it
 * would count as failed); a rank lookup, an upload or a close is called off. Events not begun stay
 * queued and go once the worker is free again (after the match). */
void so_rkj_quiesce(void);
/* Another mode's search starts (after so_rkj_quiesce, the client lock NOT held): the last set given up
 * (its drain stopped, its uploads dropped) and the replay pool given back to the disc cache. */
void so_rkj_leave(void);
/* A Ranked set's uploads are still to make, or the profile is on its way (the kernel's main loop then sleeps as online: so_client.c). */
int so_rkj_uploads_pending(void);
/* A Ranked search is waiting for the last set's uploads (so_rkj_admit): 1, the online CSS says so (0xE6,
 * tools/css_delay/), else 0. */
int so_rkj_search_waits(void);
/* The matchmaker's Ranked match (read strictly): the set opens. 0, or < 0 (nothing opened). */
int so_rkj_assign(const SoMatchResult *m);
/* The set's opponent could not be reached before play: the set closes (its events still go out). */
void so_rkj_connect_failed(void);
/* Another mode's search begins: the last set's uploads are given up (the worker is the search's);
 * its events not sent stay queued and go when the worker is free again. */
void so_rkj_other_mode(void);
/* Each pass of the network thread: the profile, the rank's attempts, the set's end, the worker's next job. */
void so_rkj_service(const SoConfig *config);
/* The main menu is up (0xB9; any thread): the profile may be fetched. */
void so_rkj_want_rank(void);
/* 0xE3's 16 bytes, the client lock held: the player's rank, both sides shown; 0, `out` untouched, where Ranked
 * may not be played (so_config_ranked_refused): so_exi.c's hidden answer. */
int so_rkj_e3(u8 *out, u32 size);
/* The hung-game watchdog (network thread, client lock not held): a live set's game that has made no
 * progress (so_exi_progress_age_ms) for the limit, with the disc idle as long, is stopped as a
 * confirmed local stop (so_exi_ranked_stop). */
void so_rkj_watch(const SoConfig *config);
/* The kernel's exit: `abandoned` (queued by so_exi_ranked_stop) attempted once, ahead of the rest,
 * by the worker. so_rkj_stop_done says when there is nothing more to wait for. */
void so_rkj_stop(void);
int so_rkj_stop_done(void);
#endif

#endif
