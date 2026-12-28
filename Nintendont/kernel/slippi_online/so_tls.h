/* slippi_online/so_tls.h
 * A byte stream to a server: TLS 1.2 over so_tcp, or plain TCP (a test
 * server's ws://). One stream at a time, used from the matchmaking worker
 * thread only (so_tcp.h); every call returns within its timeout.
 *
 * TLS is BearSSL (MIT licence, as in the loader's updater), with the
 * smallest profile a current HTTPS host accepts: ECDHE with RSA or ECDSA
 * certificates, AES-GCM or ChaCha20-Poly1305. Unlike the updater, this
 * checks the server: its chain must end at one of the roots compiled in
 * (so_tls_roots.inc: the authorities Slippi's hosts use and the likeliest
 * to follow) and its certificate must name the host. A certificate's dates
 * are not checked (tools/build_bearssl.py says why).
 */
#ifndef SO_TLS_H
#define SO_TLS_H

#include "global.h"

/* Connects, and with `secure` runs the TLS handshake as `host`. Returns 0,
 * or < 0: so_tcp's errors, SO_TLS_FAILED (so_tls_error says why), or
 * SO_TLS_NO_MEMORY. `test_root` (tests): one more root for this stream only,
 * a P-256 key (65 bytes: 04, X, Y) whose certificate is named
 * "CN=SlippWii Test Root"; NULL for Slippi's hosts (so_mm_ws.c, so_http.c).
 * The connect and the handshake each have `timeout_ms`, within so_tls_limit's. */
int so_tls_open(const char *host, u32 addr, u16 port, int secure, const u8 *test_root, u32 timeout_ms,
	volatile int *cancel);
/* Bounds the next stream (from now to its so_tls_close) to `ms` in all: every
 * wait, the connect, the handshake, each send and read, ends by then, and a
 * send is called off by so_tls_open's `cancel` too (so_http.c). Without it, the
 * stream's calls wait as long as each is given (the matchmaking WebSocket). */
void so_tls_limit(u32 ms);
/* Lets the next stream (from now to its so_tls_close) resume a TLS session: so_tls_open offers the
 * session kept from the last full handshake with the same host, port and roots (an abbreviated
 * handshake: no key exchange, no certificate checked again: the server proves it holds that
 * session's secret), and a full handshake keeps its session for the next. A server that declines
 * gets a full handshake on the same connection. Opt-in per stream (so_http.c's requests): the
 * matchmaking WebSocket never asks, and is unchanged. The sessions (two hosts, on the online heap,
 * kept for the boot) hold no key but the session's own master secret, wiped when replaced. */
void so_tls_resume(void);
/* Lets the next stream (from now to its so_tls_close) offer only the ChaCha20-Poly1305 suites, the
 * cheapest to run without AES hardware (Starlet's, 2026-12-17: a server that prefers AES-GCM made a
 * replay's PUT CPU-bound). A kept session of another suite is not offered with it. A server that has
 * no ChaCha refuses the handshake: so_http.c then opens again with every suite (the replay's PUT). */
void so_tls_chacha(void);
/* Sends all of `data` (and flushes). Returns len, or < 0. */
int so_tls_write(const u8 *data, u32 len);
/* > 0 the bytes read, 0 none within the timeout, < 0 closed or failed. */
int so_tls_read(u8 *buf, u32 size, u32 timeout_ms);
void so_tls_close(void);

#define SO_TLS_FAILED -2100
#define SO_TLS_NO_MEMORY -2101

/* BearSSL's error for the stream (0: none; 62: the chain does not end at a
 * root we know; 56: the certificate is for another name). */
int so_tls_error(void);

/* Stirs timing and other unpredictable bytes into the seed of the next
 * handshake's random numbers. */
void so_tls_add_entropy(const void *data, u32 len);

/* Random bytes that cannot be worked out from the ones given before: for the bits a game sends
 * with each pad from Slippi 3.6.5 on, which the opponent sees (so_random's generator could be
 * read back from them). One caller's thread at a time: so_exi.c's, on the pad path. Its state is
 * its own; a handshake on the worker only leaves it a seed (so_tls.c, handoff) and never waits on
 * it or changes it, so TLS work runs beside play. */
void so_tls_random(u8 *out, u32 len);

typedef struct {
	u32 connect_ms;	/* the TCP connection */
	u32 handshake_ms;	/* from there to the end of the handshake */
	u16 suite;	/* the cipher suite agreed (IANA's number) */
	u16 version;	/* 0x0303: TLS 1.2 */
	u32 received, sent;	/* bytes on the wire */
	u8 offered, resumed;	/* a kept session was offered; the server took it (so_tls_resume) */
} SoTlsStats;
void so_tls_stats(SoTlsStats *out);

#endif
