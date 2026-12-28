/* slippi_online/so_mm.h
 * Matchmaking client: Slippi's WebSocket service, as Slippi Dolphin after
 * 3.6.4 queues (so_mm_ws.c; config->mm_url names it), as a non-blocking
 * state machine. Slippi 3.6.4's ENet service (mm.slippi.gg:43113) is
 * retired: a config that names no service fails the search (so_client.c).
 *
 * Driven from the network thread: so_mm_poll() never blocks. Not
 * thread-safe; the client serialises access.
 */
#ifndef SO_MM_H
#define SO_MM_H

#include "global.h"
#include "so_config.h"
#include "so_stun.h"

/* Dolphin's OnlinePlayMode. */
enum {
	SO_MODE_RANKED = 0,
	SO_MODE_UNRANKED = 1,
	SO_MODE_DIRECT = 2,
	SO_MODE_TEAMS = 3,
	SO_MODE_PARTY = 4,
};

#define SO_MAX_PLAYERS 4
#define SO_CONNECT_CODE_MAX 24	/* game bytes: 8 full-width Shift-JIS chars + slack */
#define SO_CHAT_MESSAGES 16
#define SO_CHAT_TEXT_MAX 32
#define SO_MAX_STAGES 32
/* A match ID and its NUL: the same bound as so_np_ranked.h's and so_ranked.h's
 * (tests/test_next.c checks). A Ranked assignment with a longer ID is refused,
 * never cut. */
#define SO_MATCH_ID_MAX 96

/* What Dolphin reads of a player's rank (SlippiMatchmaking::handleMatchmaking,
 * players[].rank into SlippiUser::UserInfo's floats and ints). All zero when the record is not an object (absent, null):
 * unranked and unplaced, as in Dolphin (under 5 updates is unranked). The
 * tier is the reader's to work out (slippi-rust-extensions
 * user/src/rank_fetcher/rank.rs). Read in every mode. */
typedef struct {	/* (five 32-bit fields, read in this order: so_mm_msg.c) */
	u32 rating;	/* f32 bits: the ordinal */
	u32 mmr;	/* f32 bits */
	/* Dolphin's ints, as read (so_json_get_long): the replay narrows them as
	 * EXI.cpp does (u32 count, u16 placements), the tier reads them whole */
	s32 update_count;
	s32 global_placement;	/* 0: none */
	s32 regional_placement;
} SoRank;

typedef struct {
	u8 mode;
	/* The connect code exactly as the game hands it over (full-width
	 * Shift-JIS from the name entry screen); sent as a byte array. */
	u8 connect_code[SO_CONNECT_CODE_MAX];
	u8 connect_code_len;
} SoSearch;

typedef struct {
	char uid[64];
	char display_name[64];
	char connect_code[16];
	u8 port;	/* 1-4 */
	u8 is_local;
	u8 is_bot;
	u8 has_chat_messages;	/* 0: use the defaults */
	char chat_messages[SO_CHAT_MESSAGES][SO_CHAT_TEXT_MAX];
	SoRank rank;
	u32 addr;	/* remote players: where to connect (LAN or external) */
	u16 udp_port;
} SoMmPlayer;

typedef struct {
	char match_id[SO_MATCH_ID_MAX];
	u8 player_count;
	SoMmPlayer players[SO_MAX_PLAYERS];	/* in the server's order (by port) */
	u8 local_player_index;	/* port - 1 */
	u8 is_host;	/* the "decider" */
	u8 stage_count;
	u16 stages[SO_MAX_STAGES];
	u32 items;
} SoMatchResult;

typedef enum {
	SO_MM_IDLE,
	SO_MM_CONNECTING,	/* connecting to the service */
	SO_MM_JOINING,	/* join sent */
	SO_MM_SEARCHING,	/* in the queue */
	SO_MM_MATCHED,	/* result ready; the socket is free for netplay */
	SO_MM_ERROR,
} SoMmState;

/* Starts a search at the service config->mm_url names: `server` is its
 * resolved address, `port` the session socket's (netplay reuses it), which
 * must be open, and `stun` what so_stun_discover learned of it. Returns 0,
 * or < 0 with an error message. */
int so_mm_start(const SoConfig *config, const SoUser *user, const SoSearch *search, u32 server, u16 port,
	const SoStun *stun);
void so_mm_poll(void);
/* Leaves the queue and frees the socket. */
void so_mm_stop(void);

SoMmState so_mm_state(void);
/* The error text shown to the player (the server's own text when it sent
 * one), valid in SO_MM_ERROR. */
const char *so_mm_error(void);
/* The latest version the server named with its error ("" when it named
 * none): the server turns a version it no longer supports away with one. */
const char *so_mm_latest_version(void);
/* NULL before the first search. */
const SoMatchResult *so_mm_result(void);

/* ---- the service's messages (so_mm_msg.c; no networking, unit-tested) ---- */

/* "wss://host[:port]/path" or "ws://..." into its parts (the port the
 * scheme's own when none is written). Returns 0, or < 0. */
int so_mm_parse_url(const char *url, int *secure, char *host, int host_size, u16 *port, char *path, int path_size);
/* The first message on a new connection. `port` is the session socket's;
 * `lan_address` "a.b.c.d:port" or "". Returns the length, or -1. */
int so_mm_build_join(char *out, int size, const SoConfig *config, const SoUser *user, const SoSearch *search,
	const char *lan_address, u16 port, const SoStun *stun);
/* The first message when taking a ticket up again after a lost connection. */
int so_mm_build_resume(char *out, int size, const char *ticket_id, const char *token);
enum { SO_MMWS_MALFORMED, SO_MMWS_OTHER, SO_MMWS_JOINED, SO_MMWS_STATUS, SO_MMWS_MATCH, SO_MMWS_ERROR };
/* What a message of the service is, by its "type". */
int so_mm_ws_kind(const char *text, u32 len);
int so_mm_parse_joined(const char *text, u32 len, char *ticket_id, int ticket_size, char *token, int token_size);
/* An `error` message: its text for the player, and the latest version when
 * the service named one ("" otherwise). */
void so_mm_parse_ws_error(const char *text, u32 len, char *error, int error_size, char *latest_version,
	int latest_version_size);
/* A `match` message into `result`: 0, or < 0 with `error` set. */
int so_mm_parse_match_ws(const char *text, u32 len, SoMatchResult *result, char *error, int error_size);
/* The same for a Ranked search by `local_uid`, read as Slippi Dolphin reads
 * it (a key written twice counts at its last) and refused (< 0, `error`
 * set) only where Dolphin would not get the same match or we could not
 * carry it safely: a string that does not fit or holds a \u0000 (refused,
 * never cut); no "mode.ranked" in
 * the ID (Dolphin's own test; a requirement, never a permission); anything
 * but two players at ports 1 and 2 in that order with distinct UIDs, the
 * one flagged local being `local_uid` (NULL: none); a port or stage beyond
 * the width it is kept in. isHost, the stage list, items, addresses and
 * rank records are taken as Dolphin takes them. */
int so_mm_parse_ranked_match(const char *text, u32 len, const char *local_uid, SoMatchResult *result,
	char *error, int error_size);

#endif
