/* slippi_online/so_http.h
 * A small strict HTTPS client for Ranked (docs/RANKED_PLAN.md, task 10): the
 * GraphQL reports and rank lookups (a JSON POST), the users profile (a GET) and
 * the replay upload (a PUT of a body the caller streams in pieces), each as
 * Slippi Dolphin's Rust code makes it (slippi-rust-extensions 934f373).
 *
 * It runs on the matchmaking worker, on so_tls's one stream, between searches
 * (so_worker_post below): never on the pad or frame path, which it shares no
 * state with (so_tls_random: so_tls.h). One request a connection
 * (`Connection: close`): nothing of one request reaches the next.
 *
 * Strict:
 * - TLS always, the certificate checked against the roots and the request's
 *   own host, for each request (so_tls_open); a test root only when given.
 * - One time limit for the connect, the handshake, every send and read, the
 *   head and the body. A name's lookup (IOS's, blocking) is counted in it but
 *   can't be cut short or called off: give the address where time matters.
 * - No redirect is followed (a 3xx is an answer that is not 2xx; counted and
 *   logged as a number, its Location never read).
 * - The client names itself with SO_USER_AGENT (so_config.h). It sends no
 *   credential header and keeps no cookie: the only credential is in a
 *   GraphQL POST's body, which the caller builds and wipes.
 * - The answer's framing must be exact (Content-Length or chunked, not both,
 *   no trailers), its head at most 8 KB, its body at most the caller's room.
 * - Logs hold no URL, host, payload or server text.
 */
#ifndef SO_HTTP_H
#define SO_HTTP_H

#include "global.h"
#include "so_json.h"

enum {
	SO_HTTP_GET,	/* no body */
	SO_HTTP_POST_JSON,	/* Content-Type: application/json (ureq's send_json) */
	SO_HTTP_PUT_GZIP,	/* the replay upload's headers (game-reporter queue.rs try_upload_replay_data) */
};

/* The body of a PUT in pieces: > 0 bytes written to `buf` (at most `size`),
 * 0 the end, < 0 failed. */
typedef int (*SoHttpBody)(void *ctx, u8 *buf, u32 size);

typedef struct {
	const char *host;	/* the origin: the TLS name, the certificate's name, Host */
	u32 addr;	/* its IPv4 address (as so_tcp_open takes it); 0: looked up (so_resolve: blocks, not cut short) */
	u16 port;
	const u8 *test_root;	/* tests only: one more root (so_tls_open); NULL for Slippi's hosts */
	u8 method;	/* SO_HTTP_* */
	const char *target;	/* the path and query, sent byte for byte (a signed URL's) */
	const u8 *body;	/* POST: the body */
	u32 body_len;	/* POST: its length; PUT: the length `more` gives, at most SO_HTTP_PUT_MAX */
	SoHttpBody more;	/* PUT */
	void *ctx;
	u8 *answer;	/* a 2xx answer's body (not terminated); NULL with answer_size 0 */
	u32 answer_size;
	u32 time_ms;	/* the whole exchange */
} SoHttpRequest;

typedef struct {
	int status;	/* the answer's HTTP status, 0 when no whole head came */
	u32 length;	/* bytes of the body in `answer` */
	u16 suite;	/* the TLS cipher suite agreed (IANA's number; 0: no handshake finished) */
	u8 resumed;	/* the TLS session was resumed (so_tls_resume) */
} SoHttpAnswer;

#define SO_HTTP_PUT_MAX 10000000	/* X-Goog-Content-Length-Range: 0,10000000 */

/* One request and its answer, on the calling thread (the worker's); `cancel`
 * calls it off within a step of the stream (as so_tls). Returns 0 for a 2xx
 * answer whose body is in `answer`, or < 0:
 *   SO_HTTP_UNSENT   no byte of the request left (lookup, connect, handshake,
 *                    time or cancel before it): safe to send again;
 *   SO_HTTP_LOST     some or all of it left and no whole, framed answer came
 *                    (cut, late, cancelled, malformed, too long): delivery
 *                    unknown, never to be sent again blindly;
 *   SO_HTTP_REFUSED  a whole head that is not 2xx (its status in `a`): a 3xx
 *                    included, not followed;
 *   SO_HTTP_INVALID  a request this client will not make (nothing sent). */
int so_http_request(const SoHttpRequest *r, SoHttpAnswer *a, volatile int *cancel);
/* A PUT (the replay's) offers only ChaCha20-Poly1305 (so_tls_chacha); a handshake refused under it (not
 * a certificate's fault, not a timeout or a cancel) is made again once with every suite, within r->time_ms. */

/* so_http_request again while it ends SO_HTTP_UNSENT, `attempts` in all, after
 * 100, 200, 300... ms (game-reporter's gaps); each attempt has r->time_ms. */
int so_http_send(const SoHttpRequest *r, SoHttpAnswer *a, volatile int *cancel, int attempts);

/* Redirects answered since boot (none is followed). */
extern u32 so_http_redirects;

#define SO_HTTP_UNSENT -2300
#define SO_HTTP_LOST -2301
#define SO_HTTP_REFUSED -2302
#define SO_HTTP_INVALID -2303
#define SO_HTTP_GRAPHQL_ERRORS -2304
#define SO_HTTP_BAD_ANSWER -2305

/* ---- no I/O (unit-tested) -------------------------------------------------- */

/* A GraphQL answer's value at data.<field>, as Slippi's GraphQLBuilder reads
 * it: SO_HTTP_GRAPHQL_ERRORS when `errors` is a non-empty list (it wins over
 * any data), SO_HTTP_BAD_ANSWER when the body is not a JSON object or has no
 * such field; 0 and `out` otherwise (null included: the caller's to judge).
 * Read with SoJson's `dolphin` rules: a key written twice counts at its last
 * copy, as a JSON map that keeps the last insert reads it, and a string read
 * from `out` that holds \u0000 is refused rather than cut at it. */
int so_http_graphql(const u8 *body, u32 len, const char *field, SoJson *out);

/* An upload URL (https://host[:port]/path?query) in parts, the target kept byte
 * for byte: 0, or SO_HTTP_INVALID (another scheme, a user part, a host that is
 * not lower-case letters, digits, dots and dashes, a target with a space, a
 * control byte or a fragment, or parts too long). Which hosts may be used is
 * the caller's to check. */
int so_http_split_url(const char *url, char *host, u32 host_size, u16 *port, char *target, u32 target_size);

/* ---- the worker (so_mm_ws.c) ----------------------------------------------- */

/* A job for the matchmaking worker: it runs on that thread, with its stack and
 * the stream, and must end soon after `*cancel` is set. */
typedef void (*SoWorkerJob)(void *ctx, volatile int *cancel);
/* Starts the job when the worker is idle (no search, no job): 0; -1 when busy
 * or no worker can start. From the network thread, as so_mm_start. A search
 * started later calls the job off and waits for it. */
int so_worker_post(SoWorkerJob job, void *ctx);
/* A job posted has not ended. */
int so_worker_busy(void);
/* Calls the job off (it ends within a step of the stream). */
void so_worker_cancel(void);

#endif
