/* slippi_online/so_netplay.c
 * Peer-to-peer netplay (see so_netplay.h). Function names in comments refer
 * to Slippi Dolphin's SlippiNetplayClient, which this follows step by step.
 */
#include "so_netplay.h"
#include "so_suggest.h"
#include "so_prefetch.h"
#include "so_alloc.h"
#include "so_platform.h"
#include "so_util.h"
#include "so_socket.h"
#include "so_exi.h"
#include "string.h"
#include "enet/enet.h"

#define CONNECT_TIMEOUT_MS 8000
#define MAX_CONNECTIONS 16
#define CHAT_DISABLED 0x10	/* SlippiPremadeText::CHAT_MSG_CHAT_DISABLED */
/* More than one opponent: an ack waits for the next pad to its opponent and goes in that datagram
 * (ENet puts what is queued for a peer in one). IOS takes 2 to 3.5 ms for each datagram, one at a
 * time: a pad and an ack apart to each of three opponents are six a frame, more than a frame's worth
 * (the first Teams game, 2026-11-14: 285 a second, every pad 46 ms in the queue). A pad goes out
 * every frame, so the ack is at most a frame late; without one for this long, it goes by itself. */
#define HELD_ACK_US 20000

enum {
	MSG_PAD = 0x80,
	MSG_PAD_ACK = 0x81,
	MSG_SELECTIONS = 0x82,
	MSG_CONNECTION_SELECTED = 0x83,
	MSG_CHAT = 0x84,
	MSG_GAME_PREP_STEP = SO_NP_MSG_GAME_PREP_STEP,
	MSG_SYNCED_STATE = SO_NP_MSG_SYNCED_STATE,
	/* from Slippi 3.6.5 */
	MSG_PAD_SUGGESTION = 0x87,
	MSG_PLAYER_DROP = 0x88,
};

/* One ENet connection to an opponent (Dolphin's activeConnections). */
typedef struct {
	ENetPeer *peer;
	u32 host;
	u16 port;
	u8 player_idx;
	u8 disconnected;
} Connection;

typedef struct {
	SoNpStatus status;
	ENetHost *host;
	u8 remote_count;
	u8 local_idx;
	u8 decider;
	u8 log_packets;
	u8 drop_pct;
	u16 ack_delay_us;
	u8 fast_ack;
	/* With ack_delay_us: the newest ack, held back until our next send
	 * (ENet sends whatever it has queued on every service call). */
	u8 ack_pending;
	s32 ack_frame;
	ENetPeer *ack_peer;
	u64 ack_due_us;
	u16 lobby_rtt_ms[SO_REMOTE_MAX];	/* (so_np_slowest_ping_ms) ENet's shortest round trip to each so far */
	u32 ping_smooth_us[SO_REMOTE_MAX];	/* each opponent's pads' round trip, a sixteenth of the way a pad */
	struct {	/* (HELD_ACK_US) per opponent: its newest pad's ack, for the next datagram to it */
		u8 pending;
		s32 frame;
		u64 due_us;
	} held_ack[SO_REMOTE_MAX];
	u32 started_ms;

	ENetPeer *server[SO_REMOTE_MAX];	/* the connection used per opponent */
	ENetAddress remote_addr[SO_REMOTE_MAX];
	u8 connected[SO_REMOTE_MAX];
	Connection conns[MAX_CONNECTIONS];
	u8 player_active[SO_MAX_PLAYERS];
	SoLocalPad last_pad;	/* the newest pad pushed this game (frame 0: none yet) */
	u32 pad_gaps, pad_late;	/* (pads for frames already sent: refused, so_local_pads_push) */
	u32 disconnect_reason;	/* ours, or the one an opponent sent */
	u32 pending_reason;	/* sent with our disconnects */

	/* game */
	int game_started;
	/* How many frames older than the newest the frame an ack names is (so_exi.c, start_steer): Dolphin
	 * times its ping by the frame an ack names, so each one reads there as 8.3 ms further behind. For the
	 * game it was set in: the next one's first acks go out while this side still loads (on_selections). */
	s32 ack_back;
	s32 frozen_head;	/* the newest pad sent ahead of the game (send_frozen_pads) */
	u8 frozen_on, frozen_game_on;
	u32 wait_ms, wait_sent_ms;	/* send_wait_pad: since when the opponent waits for a pad (so_time_ms; 0: it doesn't), the last send */
	u8 next;	/* the opponents speak Slippi 3.6.5 or later (so_config_next) */
	/* (3.6.5) a player lost in a game of several: when (so_time_ms; 0: not lost), and the frame it
	 * is out of the game from once that is settled (process_drops) */
	u32 drop_ms[SO_MAX_PLAYERS];
	s32 despawn_frame[SO_MAX_PLAYERS];
	s32 newest_offset_us;
	/* so_np_watch: the frame an input is waited for, per opponent, and when it came (0: not yet) */
	s32 watch_frame[SO_REMOTE_MAX];
	u64 watch_us[SO_REMOTE_MAX];
	u32 head_word, changed_word, late_word;	/* so_np_publish_head */
	s32 head_delay, late_us[SO_REMOTE_MAX];
	u32 more_at;	/* so_np_publish_more (0: one opponent, or none told) */
	u32 refresh_ring;	/* so_np_publish_refresh (0: none) */
	u8 refresh_early;	/* rollback_refresh_early: the receive thread's ring too (early_put) */
	/* The receive thread's own copy of the first opponent's queue, ahead of remote_pads by what the network thread has
	 * yet to take (early_tell: in a game only it writes there), what the engine's words say, and the newest frame of
	 * on_pad's when a poll of the game's took more from there (so_np_take_early; 0: it didn't) */
	SoRemotePads early_pads;
	s32 told_head, told_changed, early_from;
	u32 early_taken;
	SoLocalPads local_pads;
	SoRemotePads remote_pads[SO_REMOTE_MAX];
	SoAckTimers ack_timers[SO_REMOTE_MAX];
	SoTimeSync time_sync[SO_REMOTE_MAX];
	s32 last_frame[SO_REMOTE_MAX];	/* lastFrameTiming */
	u64 last_frame_us[SO_REMOTE_MAX];
	s32 last_acked[SO_REMOTE_MAX];
	u32 ping_us[SO_REMOTE_MAX];
	SoPingMid ping_mid;	/* the slowest opponent's: so_np_ping_mid */
	u64 ping_sum_us;
	u32 ping_count;
	s32 checksum_frame[SO_REMOTE_MAX];
	u32 checksum[SO_REMOTE_MAX];

	/* menus */
	SoSelections local_sel;
	SoSelections remote_sel[SO_REMOTE_MAX];
	int chat_message;
	u8 chat_player;
	int connection_selected;
	/* Ranked (so_np_ranked.h): the opponent's game prep steps; each opponent's synced state, and
	 * ours once sent (recovering); the match's ID, which an opponent's must be */
	SoPrepQueue prep;
	SoSyncedSlot synced[SO_REMOTE_MAX];
	SoSyncedState local_synced;
	u8 recovering;
	u8 match_id_len;
	char match_id[SO_NP_MATCH_ID_MAX];

	/* (3.7.0) input suggestions: each opponent's, for the inputs the game predicts with (so_suggest.c) */
	u8 suggest_on;
	SoSuggestRemote suggest[SO_REMOTE_MAX];
	/* every opponent a registered bot account: so_np_time_offset_us */
	u8 bots_only;

	SoNpStats stats;
	u8 packet[16 + SO_LOCAL_PAD_RING * SO_PAD_SIZE];
} Netplay;

static Netplay *np;

/* ---- helpers ------------------------------------------------------------- */

/* PlayerIdxFromPort: player index -> remote index. */
static u8 remote_from_player(u8 player)
{
	return player > np->local_idx ? (u8)(player - 1) : player;
}

u8 so_np_remote_player_idx(int remote)
{
	return (u8)(remote >= np->local_idx ? remote + 1 : remote);
}

static int same_address(const ENetPeer *a, u32 host, u16 port)
{
	return a && a->address.host == host && a->address.port == port;
}

static Connection *find_connection(const ENetPeer *peer)
{
	int i;
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		Connection *c = &np->conns[i];
		if (c->peer == peer && c->host == peer->address.host && c->port == peer->address.port)
			return c;
	}
	return NULL;
}

static void add_connection(ENetPeer *peer, u8 player_idx)
{
	Connection *c = find_connection(peer);
	int i;
	if (!c) {
		/* A free slot, else one whose connection is over. */
		for (i = 0; i < MAX_CONNECTIONS && !c; i++)
			if (!np->conns[i].peer)
				c = &np->conns[i];
		for (i = 0; i < MAX_CONNECTIONS && !c; i++)
			if (np->conns[i].disconnected)
				c = &np->conns[i];
		if (!c) {
			so_log("np: too many connections; ignoring one");
			return;
		}
	}
	c->peer = peer;
	c->host = peer->address.host;
	c->port = peer->address.port;
	c->player_idx = player_idx;
	c->disconnected = 0;
	np->player_active[player_idx] = 1;
}

/* AreAllPeersDisconnectedForKey */
static int all_disconnected_for(u32 host, u16 port)
{
	int i;
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		const Connection *c = &np->conns[i];
		if (c->peer && c->host == host && c->port == port && !c->disconnected)
			return 0;
	}
	return 1;
}

static int all_disconnected(void)
{
	int i;
	for (i = 0; i < MAX_CONNECTIONS; i++)
		if (np->conns[i].peer && !np->conns[i].disconnected)
			return 0;
	return 1;
}

static const char *ip_text(u32 host, char *buf)
{
	so_format_ipv4(host, buf, 16);
	return buf;
}

static void send_to_peer(ENetPeer *peer, const u8 *data, u32 len, u8 channel, u32 flags)
{
	ENetPacket *packet = enet_packet_create(data, len, flags);
	if (!packet)
		return;
	if (enet_peer_send(peer, channel, packet) < 0)
		enet_packet_destroy(packet);	/* not connected: ENet did not take it */
}

void so_np_ack_back(int frames)
{
	np->ack_back = np->remote_count == 1 ? frames : 0;
}

static void send_ack(ENetPeer *peer, s32 frame)
{
	u8 ack[6];
	ack[0] = MSG_PAD_ACK;
	so_put_u32(ack + 1, (u32)(frame - np->ack_back));
	ack[5] = np->local_idx;
	send_to_peer(peer, ack, sizeof(ack), 2, ENET_PACKET_FLAG_UNSEQUENCED);
	np->stats.acks_sent++;
}

/* Sends everything queued, a held-back ack included: queued together, ENet
 * puts them in one datagram per peer. */
static void flush(void)
{
	if (np->ack_pending) {
		np->ack_pending = 0;
		send_ack(np->ack_peer, np->ack_frame);
	}
	enet_host_flush(np->host);
}

/* The opponent's inputs for the engine's rollbacks (rollback.c, rb_refresh; so_np_publish_refresh): in
 * MEM2 that only the kernel writes, a 32-byte line with the mode and the newest frame put there, then
 * REFRESH_N entries of 16 bytes, each a frame and its pad (the 9 bytes kept, then 3 zero bytes, as in the
 * game's answer). An entry is made unreadable, then filled, then given its frame, each write flushed: the
 * engine reads the frame before and after the pad, and takes the pad only if both are the frame it wants.
 * Only pads already in the queue the game's answers are made from (so_remote_pads_add), for one opponent:
 * the engine uses them only as predictions, which Slippi checks against the answers as any other. */
#define REFRESH_N 16
#define REFRESH_NONE 0x80000000u
/* The receive thread's own ring (early_put), in the lines after (kernel-written only too): the newest frame
 * put there at EARLY_HEAD, EARLY_N entries as above at EARLY_AT. Only that thread writes it, so the two
 * rings never have two writers; the engine looks there for a frame the queue's has not got yet. */
#define EARLY_HEAD 0x120	/* (0x1159FF60) */
#define EARLY_AT 0x180	/* (0x1159FFC0, to the replay ring's 0x115A0000) */
#define EARLY_N 4

static void refresh_put(u32 at, s32 frame, const u8 *pad, u32 len)
{
	u8 block[12];
	memset(block, 0, sizeof(block));
	memcpy(block, pad, len);
	so_set_ppc_word(at, REFRESH_NONE);
	so_ppc_set_block(at + 4, block, sizeof(block));
	so_set_ppc_word(at, (u32)frame);
}

/* From a pad packet's arrival (the receive hook's time, or ENet's for the queue) to its inputs in a ring, this
 * game: [0] the queue's (on_pad, the head word set), [1] the receive thread's (early_put). so_np_refresh_report */
typedef struct {
	u32 packets, frames, sum_us, max_us, under[5];	/* (under 0.5/1/2/4 ms/more) */
} RefreshLat;
static RefreshLat refresh_lat[2];

static void refresh_lat_add(RefreshLat *l, s32 frames, u64 since_us)
{
	u32 us = (u32)(so_time_us() - since_us);
	l->packets++;
	l->frames += (u32)frames;
	l->sum_us += us;
	if (us > l->max_us)
		l->max_us = us;
	l->under[us < 500 ? 0 : us < 1000 ? 1 : us < 2000 ? 2 : us < 4000 ? 3 : 4]++;
}

/* ---- the fast ack ----------------------------------------------------------
 * The opponent measures its ping by our acks, and Dolphin's time sync takes our
 * pads to have left half that ping before they came: every ms an ack waits here
 * puts our pads half a ms late on the PC (its rollbacks deeper). Acked the usual
 * way, a pad packet waits for the network thread, ENet's service and the send
 * queue: 3.5-6 ms in all, of which IOS's sendto is ~1.5. So the receive thread
 * acks it as it arrives, once it is queued: the same ENet datagram send_ack makes
 * (unsequenced, channel 2, the group from ENet's own counter), sent before the
 * send queue. The network thread then skips that ack. One opponent only.
 *
 * An ack makes the sender drop those frames for good, so only what will surely be
 * kept is acked: a packet in the receive queue, that ENet will take (this peer, its
 * session) and on_pad too (the opponent's player index), no more than FA_AHEAD frames
 * past what the network thread has stored (a stalled thread: the usual acks, later).
 * fa is published and torn down under unseq_lock, which the hook holds throughout. */
#define FA_AHEAD 8
static struct {
	int on;
	u32 addr;
	u16 port;
	u16 in_header;		/* the header (peer ID, session) on what they send us */
	u16 out_header;		/* and on what we send them: their ID for us, the session */
	u8 local_idx, remote_player;
	ENetPeer *peer;
	volatile s32 acked;	/* the newest frame acked, this game */
	u32 sent, busy, held;
	s32 early;	/* the newest frame early_put put in its ring, this game (0: none) */
} fa;
static SoMutex unseq_lock;
static int unseq_lock_ok;

static void fa_lock(void)
{
	if (unseq_lock_ok)
		so_mutex_lock(&unseq_lock);
}

static int fa_try(void)
{
	return unseq_lock_ok && so_mutex_try(&unseq_lock);
}

static void fa_unlock(void)
{
	if (unseq_lock_ok)
		so_mutex_unlock(&unseq_lock);
}

/* ENet's unsequenced groups (peer.c), for its sends and the fast acks alike: the
 * receiver drops a group it has seen */
enet_uint16 so_enet_next_unsequenced_group(ENetPeer *peer)
{
	enet_uint16 g;
	fa_lock();
	g = ++peer->outgoingUnsequencedGroup;
	fa_unlock();
	return g;
}

/* The head of the datagram ENet makes of one unsequenced packet of `len` bytes, its next group with it (fa_lock held) */
#define UNSEQ_HEAD 10
#define ACK_SIZE (UNSEQ_HEAD + 6)	/* (a pad's ack so: fast_ack_hook) */
static void unseq_head(u8 *out, u8 channel, u32 len)
{
	u32 g = ++fa.peer->outgoingUnsequencedGroup;
	out[0] = (u8)(fa.out_header >> 8);
	out[1] = (u8)fa.out_header;
	out[2] = ENET_PROTOCOL_COMMAND_SEND_UNSEQUENCED | ENET_PROTOCOL_COMMAND_FLAG_UNSEQUENCED;
	out[3] = channel;
	out[4] = out[5] = 0;	/* reliable sequence number: 0 for these */
	out[6] = (u8)(g >> 8);
	out[7] = (u8)g;
	out[8] = (u8)(len >> 8);
	out[9] = (u8)len;
}

static u32 be16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }

/* 1: ENet has not had this group of the opponent's, and will take it (enet_protocol_handle_send_unsequenced): one sent
 * twice on its way, and late, may be the last game's, its inputs for a frame of this one */
static int group_new(const ENetPeer *p, u32 group)
{
	u32 index = group % ENET_PEER_UNSEQUENCED_WINDOW_SIZE, base = p->incomingUnsequencedGroup;
	if (group - index == base)
		return !(p->unsequencedWindow[index / 32] & (1u << (index % 32)));
	return (group < base ? group + 0x10000 : group) < base + ENET_PEER_FREE_UNSEQUENCED_WINDOWS * ENET_PEER_UNSEQUENCED_WINDOW_SIZE;
}

/* The receive thread, every datagram: the newest pad frame in it, if it is the
 * opponent's pad packet (else 0) */
static s32 pad_frame_in(const u8 *d, u32 len, const u8 **msg, u32 *msg_len)
{
	u32 off, header = len >= 2 ? be16(d) : 0;
	s32 newest = 0;
	if (len < 2 || (header & ~(u32)ENET_PROTOCOL_HEADER_FLAG_MASK) != fa.in_header ||
	    (header & ENET_PROTOCOL_HEADER_FLAG_COMPRESSED))
		return 0;
	off = header & ENET_PROTOCOL_HEADER_FLAG_SENT_TIME ? 4 : 2;
	while (off + 4 <= len) {
		u32 cmd = d[off] & ENET_PROTOCOL_COMMAND_MASK, size = 0, data = 0;
		switch (cmd) {
		case ENET_PROTOCOL_COMMAND_ACKNOWLEDGE: size = 8; break;
		case ENET_PROTOCOL_COMMAND_DISCONNECT: size = 8; break;
		case ENET_PROTOCOL_COMMAND_PING: size = 4; break;
		case ENET_PROTOCOL_COMMAND_BANDWIDTH_LIMIT: size = 12; break;
		case ENET_PROTOCOL_COMMAND_THROTTLE_CONFIGURE: size = 16; break;
		case ENET_PROTOCOL_COMMAND_SEND_RELIABLE:
			if (off + 6 > len)
				return newest;
			size = 6;
			data = be16(d + off + 4);
			break;
		case ENET_PROTOCOL_COMMAND_SEND_UNRELIABLE:
		case ENET_PROTOCOL_COMMAND_SEND_UNSEQUENCED:
			if (off + 8 > len)
				return newest;
			size = 8;
			data = be16(d + off + 6);
			break;
		case ENET_PROTOCOL_COMMAND_SEND_FRAGMENT:
		case ENET_PROTOCOL_COMMAND_SEND_UNRELIABLE_FRAGMENT:
			if (off + 8 > len)
				return newest;
			size = 24;
			data = be16(d + off + 6);
			break;
		default:
			return newest;	/* (connect and verify: not in a game) */
		}
		if (off + size + data > len)
			return newest;
		/* (MSG_PAD: frame u32, player, checksum frame, checksum, the pads) */
		if (cmd == ENET_PROTOCOL_COMMAND_SEND_UNSEQUENCED && d[off + 1] == 1 && data >= 14 &&
		    d[off + size] == MSG_PAD && d[off + size + 5] == fa.remote_player && group_new(fa.peer, be16(d + off + 4))) {
			const u8 *m = d + off + size;
			s32 f = (s32)((u32)m[1] << 24 | (u32)m[2] << 16 | (u32)m[3] << 8 | m[4]);
			if (f > newest) {
				newest = f;
				*msg = m;
				*msg_len = data;
			}
		}
		off += size + data;
	}
	return newest;
}

/* (frames count from 1 again each game: a frame far below the last acked starts one) */
static int fa_already(s32 frame)
{
	return frame <= fa.acked && fa.acked - frame < 600;
}

/* The engine's words (so_np_publish_head), by either thread that has inputs for them: the changed one first, so what the
 * head brings is known by the time it is seen. No lock: a packet comes to the receive thread first, and the network thread,
 * which may cut in on it here, gets it only once that has told of it (rx_head, so_socket.c). It may have an older one, so
 * each is noted before it is told: else that one's put the word back. */
static void tell_engine(s32 changed, s32 head)
{
	if (changed > np->told_changed) {
		np->told_changed = changed;
		so_set_ppc_word(np->changed_word, (u32)changed);
	}
	if (head > np->told_head) {
		np->told_head = head;
		so_set_ppc_word(np->head_word, (u32)head);
	}
}

/* The newest of frames `from` on, as far as the queue's head, whose input isn't the one of the frame before it (0: none):
 * where the game's prediction was wrong. (The inputs: a pad's random bits always differ.) */
static s32 changed_since(const SoRemotePads *q, s32 from)
{
	s32 f, changed = 0;
	u8 pad[SO_PAD_SIZE], before[SO_PAD_SIZE];
	for (f = from; f <= q->head_frame; f++)
		if (so_remote_pads_get(q, f, pad) == 0 && so_remote_pads_get(q, f - 1, before) == 0 && memcmp(pad, before, SO_PAD_INPUT))
			changed = f;
	return changed;
}

/* A pad packet's inputs for the game at once: the engine's words by the receive thread itself, and the pads at the game's
 * next poll (so_np_take_early). They waited for the network thread, which takes a packet when its ack has left: 1.3 to
 * 1.8 ms on average, so much later every wait's end and every rollback's start. The last thing the hook does: the game's
 * poll may come of it at once, and the kernel's main loop with it, ahead of this thread. */
static void early_tell(const u8 *m, u32 len, s32 newest)
{
	SoRemotePads *q = &np->early_pads;
	s32 from, changed;
	u8 pad[SO_PAD_SIZE];
	if (!np->head_word)
		return;
	if (!q->head_frame) {	/* (none had come yet when this game's began: so_np_publish_refresh) */
		from = np->remote_pads[0].head_frame;
		if (from <= 0 || so_remote_pads_get(&np->remote_pads[0], from, pad) != 0)
			return;
		so_remote_pads_push(q, from, pad);
	}
	/* (what the network thread has and this has not: a packet the hook left to it) */
	while (so_remote_pads_get(&np->remote_pads[0], q->head_frame + 1, pad) == 0)
		so_remote_pads_push(q, q->head_frame + 1, pad);
	from = q->head_frame + 1;
	if (so_remote_pads_add(q, newest, m + 14, len - 14) <= 0)
		return;
	changed = changed_since(q, from);
	/* (a frame the game may have predicted with a suggestion is taken for one that changed: whether it was the right one
	 * is worked out in on_pad) */
	if (np->suggest_on && so_suggest_any(&np->suggest[0], newest))
		changed = newest;
	tell_engine(changed, newest);
	so_main_loop_wake();
}

/* The receive thread, a pad packet's ack queued (fast_ack_hook): its newest inputs, the ones the queue
 * has not got, into the ring of its own for the engine's rollbacks, ahead of the network thread (which
 * takes the packet once that ack has left: 2 ms or more). The packet is checked as the hook's and
 * so_remote_pads_add's checks would take it; the inputs stay predictions to the game all the same. */
static void early_put(const u8 *m, u32 len, u64 since_us)
{
	u32 ring = np->refresh_ring;
	s32 newest, f, first;
	if (!ring || !np->refresh_early || !m)
		return;
	newest = (s32)so_get_u32(m + 1);
	first = so_pad_msg_first(m, len, np->remote_pads[0].head_frame, EARLY_N);
	if (!first || newest <= fa.early)
		return;
	if (first <= fa.early)
		first = fa.early + 1;	/* (put there already) */
	for (f = first; f <= newest; f++)	/* (as so_remote_pads_add keeps them: a 3.6.4 pad's 9th byte 0) */
		refresh_put(ring + EARLY_AT + ((u32)f % EARLY_N) * 16, f, m + 14 + (u32)(newest - f) * so_pad_wire, so_pad_wire);
	so_set_ppc_word(ring + EARLY_HEAD, (u32)newest);
	fa.early = newest;
	refresh_lat_add(&refresh_lat[1], newest - first + 1, since_us);
	early_tell(m, len, newest);
}

/* so_socket's receive hook: the datagram is queued */
static void fast_ack_hook(const u8 *d, u32 len, u32 addr, u16 port)
{
	u8 out[ACK_SIZE];
	const u8 *m = NULL;
	u32 m_len = 0;
	s32 frame, head;
	u64 since;
	if (!fa.on)
		return;
	since = so_time_us();
	fa_lock();
	if (!fa.on || addr != fa.addr || port != fa.port || np->remote_count != 1)
		goto out;
	frame = pad_frame_in(d, len, &m, &m_len);
	if (frame <= 0 || fa_already(frame))
		goto out;
	head = np->remote_pads[0].head_frame;
	if (frame > head + FA_AHEAD) {
		fa.held++;	/* (the network thread behind: it acks this one) */
		goto early;
	}
	if (((fa.peer->outgoingUnsequencedGroup + 1) & 1023) < 16) {
		fa.held++;	/* (a new block of groups: out of order, it could push ENet's own queued ones out) */
		goto early;
	}
	unseq_head(out, 2, 6);	/* (channel 2, as send_ack) */
	out[10] = MSG_PAD_ACK;
	so_put_u32(out + 11, (u32)(frame - np->ack_back));
	out[15] = fa.local_idx;
	/* (sent now, it would keep a pad about to be read waiting for all of its own sendto, 1 to 3 ms. Not held at the end of a
	 * block of groups: the pad, first in the datagram, could open the next, and the receiver drops what is behind it) */
	if (so_socket_send_urgent(addr, port, out, sizeof(out),
	    (fa.peer->outgoingUnsequencedGroup & 1023) >= 1008 ? 0 : so_exi_pad_soon_us()) == (int)sizeof(out)) {
		fa.acked = frame;
		fa.sent++;
	} else {
		fa.busy++;	/* (the group is spent: the receiver takes a gap) */
	}
early:
	early_put(m, m_len, since);
out:
	fa_unlock();
}

static void fast_ack_off(void)
{
	fa_lock();
	fa.on = 0;
	fa_unlock();
}

/* The network thread, on each pad packet: what the receive thread needs */
static void fast_ack_publish(ENetPeer *peer)
{
	u16 in_header, out_header;
	if (!np->fast_ack || np->remote_count != 1 || peer != np->server[0] ||
	    peer->state != ENET_PEER_STATE_CONNECTED || peer->outgoingPeerID >= ENET_PROTOCOL_MAXIMUM_PEER_ID) {
		if (fa.on)
			fast_ack_off();
		return;
	}
	in_header = (u16)(peer->incomingPeerID | peer->incomingSessionID << ENET_PROTOCOL_HEADER_SESSION_SHIFT);
	out_header = (u16)(peer->outgoingPeerID | peer->outgoingSessionID << ENET_PROTOCOL_HEADER_SESSION_SHIFT);
	if (fa.on && fa.peer == peer && fa.in_header == in_header && fa.out_header == out_header &&
	    fa.addr == peer->address.host && fa.port == peer->address.port)
		return;
	fa_lock();
	fa.addr = peer->address.host;
	fa.port = peer->address.port;
	fa.in_header = in_header;
	fa.out_header = out_header;
	fa.local_idx = np->local_idx;
	fa.remote_player = so_np_remote_player_idx(0);
	fa.peer = peer;
	fa.on = 1;
	fa_unlock();
}

/* Acks a pad packet. Acking only the newest frame is enough: the sender
 * keeps its highest acked frame, and its ping timer skips older entries. */
static void ack_pad(ENetPeer *peer, s32 frame, u64 now_us)
{
	if (fa.on && peer == fa.peer && fa_already(frame))
		return;	/* (the receive thread did) */
	if (np->remote_count > 1) {
		int i;
		for (i = 0; i < np->remote_count; i++)
			if (np->server[i] == peer) {
				if (!np->held_ack[i].pending)
					np->held_ack[i].due_us = now_us + HELD_ACK_US;
				np->held_ack[i].pending = 1;
				np->held_ack[i].frame = frame;
				return;
			}
	}
	if (!np->ack_delay_us) {
		send_ack(peer, frame);
		flush();
		return;
	}
	if (np->ack_pending && np->ack_peer != peer)
		flush();	/* another opponent's: send it first */
	if (!np->ack_pending)
		np->ack_due_us = now_us + np->ack_delay_us;
	np->ack_pending = 1;
	np->ack_peer = peer;
	np->ack_frame = frame;
}

/* Send: to the chosen connection of every opponent still connected. Pads
 * and acks go unsequenced on channel 1; everything else reliable on 0. */
static void send_all(const u8 *data, u32 len)
{
	int unreliable = data[0] == MSG_PAD || data[0] == MSG_PAD_ACK || data[0] == MSG_PAD_SUGGESTION, i;
	for (i = 0; i < np->remote_count; i++) {
		Connection *c;
		if (!np->server[i])
			continue;
		c = find_connection(np->server[i]);
		if (c && c->disconnected)
			continue;
		if (data[0] == MSG_PAD && np->held_ack[i].pending) {
			np->held_ack[i].pending = 0;
			send_ack(np->server[i], np->held_ack[i].frame);	/* (in this pad's datagram) */
		}
		send_to_peer(np->server[i], data, len, unreliable ? 1 : 0,
			unreliable ? ENET_PACKET_FLAG_UNSEQUENCED : ENET_PACKET_FLAG_RELIABLE);
	}
	flush();
}

/* Big-endian packet reader; `ok` turns 0 when the packet runs out. */
typedef struct {
	const u8 *p;
	u32 left;
	int ok;
} Reader;

static u8 rd_u8(Reader *r)
{
	if (r->left < 1) {
		r->ok = 0;
		return 0;
	}
	r->left--;
	return *r->p++;
}

static u16 rd_u16(Reader *r)
{
	u16 v;
	if (r->left < 2) {
		r->ok = 0;
		return 0;
	}
	v = so_get_u16(r->p);
	r->p += 2;
	r->left -= 2;
	return v;
}

static u32 rd_u32(Reader *r)
{
	u32 v;
	if (r->left < 4) {
		r->ok = 0;
		return 0;
	}
	v = so_get_u32(r->p);
	r->p += 4;
	r->left -= 4;
	return v;
}

/* ---- receiving (OnData) -------------------------------------------------- */

static int frozen_pads_allowed;

s32 so_np_newest_offset_us(void)
{
	return np->newest_offset_us;
}

/* What must start afresh before a game's first pad goes out */
static void restart_sending(void)
{
	u64 now = so_time_us();
	int i;
	np->game_started = 0;
	if (fa.sent || fa.busy || fa.held)
		so_log("np: fast acks since the last game's start: %u sent, %u left to the network thread (%u slot taken)",
			(unsigned)fa.sent, (unsigned)(fa.busy + fa.held), (unsigned)fa.busy);
	fa.sent = fa.busy = fa.held = 0;
	fa.acked = 0;	/* (frames count from 1 again) */
	so_local_pads_reset(&np->local_pads);
	np->last_pad.frame = 0;
	np->pad_gaps = np->pad_late = 0;
	for (i = 0; i < np->remote_count; i++) {
		np->last_frame[i] = 0;
		np->last_frame_us[i] = now;
		np->last_acked[i] = 0;
		so_ack_timers_reset(&np->ack_timers[i]);
	}
}

/* A Wii reads its disc slower than a PC, so the opponent reaches its first frames
 * first, and without our pads it could only stop at its rollback limit and wait.
 * But the pads for those frames are known: Slippi's own code clears them, for both
 * players (SO_NP_FROZEN_PADS_END). So while our game loads they go out on the
 * opponent's time, each new pad of its bringing ours up to where it must be by
 * now. The game then runs the frames it missed two to a refresh (so_exi.c), and
 * sends on from there. To the opponent this is a player on time from the first
 * frame. The first newer than we can vouch for waits for the game, as ever. */
/* A game gains one frame a refresh, so one starting at frame N is level at 2N, and
 * the pads it cannot send ahead of itself begin at SO_NP_FROZEN_PADS_END. Later than
 * this and the opponent would stop for it at its rollback limit just after those: as
 * GO comes up, where a player sees it. It had better wait here, frozen anyway. */
#define FROZEN_PADS_BEFORE_GAME 34

static void send_frozen_pads(int remote)
{
	SoLocalPad pad;
	s32 head = np->remote_pads[remote].head_frame, to, f;
	if (!np->frozen_on || np->remote_count != 1 || head >= SO_NP_FROZEN_PADS_END)
		return;
	/* (its newest is half a round trip old; a frame ahead rather than behind, as Dolphin
	 * stops for an opponent over 10 ms late, and only speeds up for one early) */
	to = head + (s32)(np->ping_us[remote] / 2 / SO_FRAME_US) + 1;
	if (to > (np->frozen_game_on ? SO_NP_FROZEN_PADS_END - 1 : FROZEN_PADS_BEFORE_GAME))
		to = np->frozen_game_on ? SO_NP_FROZEN_PADS_END - 1 : FROZEN_PADS_BEFORE_GAME;
	if (to <= np->frozen_head)
		return;
	if (!np->frozen_head)
		restart_sending();
	memset(&pad, 0, sizeof(pad));
	for (f = np->frozen_head + 1; f < to; f++) {
		pad.frame = f;
		so_local_pads_push(&np->local_pads, &pad);
	}
	pad.frame = to;
	np->frozen_head = to;
	so_np_send_pad(&pad);
}

/* Slippi Dolphin gives up an opponent whose pads have not moved for 7 s (420 stalled frames), and starts that
 * count again at each new one. A game with 10 MB to load takes longer on a slow card (1.5 MB/s: 2 of 6 games with
 * Sheik on one test Wii were lost before they began, 2026-12-26; an SD read that hung 11.7 s cost a player one). So
 * once the opponent has waited 5 s it gets the pad of the first frame, empty as the game will have it (a frame the
 * delay leaves without an input: the first of `delay_pads`, so_exi.c, sent early). It then waits up to 12 s in all,
 * and stands one frame further on when the game starts. One only: a Wii that hangs in a load must not hold a PC
 * player for long. */
#define WAIT_PAD_MS 5000
#define WAIT_PAD_RESEND_MS 100	/* until it is acked: a pad lost would cost the game */

/* Several opponents (Teams on a slow card: all three gave the Wii up as its first game began, 2026-12-29): from the
 * first of them that waits, and until each still there has it. */
static void send_wait_pad(void)
{
	SoLocalPad pad;
	u32 now = so_time_ms();
	int i, waits = 0, unacked = 0;
	if (np->status != SO_NP_CONNECTED || np->frozen_on || np->frozen_game_on)
		return;
	for (i = 0; i < np->remote_count; i++) {
		if (np->remote_count > 1 && !np->player_active[so_np_remote_player_idx(i)])
			continue;
		waits |= np->remote_pads[i].head_frame > 0;
		unacked |= np->last_acked[i] < np->frozen_head;
	}
	if (!waits)
		return;
	if (!np->wait_ms) {
		np->wait_ms = now | 1;
	} else if ((s32)(now - np->wait_ms) >= WAIT_PAD_MS && np->frozen_head < (np->remote_count > 1 ? SO_NP_WAIT_PADS_MORE : SO_NP_WAIT_PADS)) {
		if (!np->frozen_head)
			restart_sending();
		memset(&pad, 0, sizeof(pad));
		pad.frame = ++np->frozen_head;
		so_log("np: the game still loads: an empty pad for frame %d, or the opponent gives up", (int)pad.frame);
		so_np_send_pad(&pad);
		np->wait_ms = np->wait_sent_ms = now | 1;	/* (the next one, if any: as long again) */
	} else if (unacked && now - np->wait_sent_ms >= WAIT_PAD_RESEND_MS) {
		so_np_send_pad(NULL);
		np->wait_sent_ms = now;
	}
}

/* The words and ring of the second and third opponents (rollback.c, T_MORE), as the first's from so_np_publish_refresh's
 * ring on: + 4 the newest in it, + 16 its newest input's frame (MORE_GONE: it has left), + 20 the newest changed one's,
 * + 32 the ring. The network thread's alone. */
#define MORE_SIZE 0x120
#define MORE_HEAD 16
#define MORE_CHANGED 20
#define MORE_GONE 0x7FFFFFFFu

/* How long after the read the latest opponent's inputs come: a frame needs them all */
static s32 latest_us(void)
{
	s32 us = np->late_us[0];
	int i;
	for (i = 1; np->more_at && i < np->remote_count; i++)
		if (np->player_active[so_np_remote_player_idx(i)] &&
		    (np->late_us[i] > us || !np->player_active[so_np_remote_player_idx(0)]))
			us = np->late_us[i];
	return us;
}

static void on_pad(Reader *r, ENetPeer *peer, u64 now_us)
{
	s32 frame = (s32)rd_u32(r), checksum_frame;
	u8 player = rd_u8(r), remote;
	u32 checksum;
	int i, live = 0, current_live = 0, conn_idx = 0, added;
	s64 offset;
	checksum_frame = (s32)rd_u32(r);
	checksum = rd_u32(r);
	remote = remote_from_player(player);
	if (!r->ok || remote >= np->remote_count) {
		np->stats.pad_packets_bad++;
		return;
	}
	np->stats.pad_packets_received++;
	/* (3.6.5) The others have been told which inputs we have of a player that left: no more are taken. */
	if (np->next && !np->player_active[player])
		return;

	/* Two connections to the same opponent: the lower player index keeps
	 * this one and closes the others. */
	for (i = 0; i < np->remote_count; i++)
		if (same_address(np->server[i], peer->address.host, peer->address.port)) {
			conn_idx = i;
			break;
		}
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		Connection *c = &np->conns[i];
		if (!c->peer || c->disconnected || c->host != peer->address.host || c->port != peer->address.port)
			continue;
		live++;
		if (c->peer == peer)
			current_live = 1;
	}
	if (current_live && live > 1 && np->local_idx < player) {
		char ip[16];
		np->server[conn_idx] = peer;
		so_log("np: closing duplicate connections to %s:%u", ip_text(peer->address.host, ip),
			(unsigned)peer->address.port);
		for (i = 0; i < MAX_CONNECTIONS; i++) {
			Connection *c = &np->conns[i];
			if (!c->peer || c->disconnected || c->peer == peer || c->host != peer->address.host ||
			    c->port != peer->address.port)
				continue;
			enet_peer_disconnect(c->peer, 0);
			c->disconnected = 1;
		}
	}

	/* When their pad left them, compared with when ours for the same frame
	 * left us. Before our game starts, "now" stands for frame 0. */
	if (np->game_started)
		offset = so_time_sync_sample(now_us, np->ping_us[remote], frame, np->last_frame[remote],
			np->last_frame_us[remote]);
	else
		offset = so_time_sync_sample(now_us, np->ping_us[remote], frame, 0, now_us);
	so_time_sync_add(&np->time_sync[remote], (s32)offset);
	np->newest_offset_us = (s32)offset;

	/* (several opponents: the engine is told of each, so_np_publish_more) */
	u32 more = remote && np->more_at ? np->more_at + (remote - 1) * MORE_SIZE : 0;
	s32 old_head = !remote && np->early_from ? np->early_from : np->remote_pads[remote].head_frame;

	added = so_remote_pads_add(&np->remote_pads[remote], frame, r->p, r->left);
	if (added < 0) {
		np->stats.pad_packets_bad++;
		so_log("np: bad pad packet (frame %d, %u bytes of pads)", (int)frame, (unsigned)r->left);
		return;
	}
	if (!remote && np->early_from) {	/* (a poll of the game's has them, or some: new here all the same) */
		added = frame > old_head ? (int)(frame - old_head) : 0;
		np->early_from = np->remote_pads[0].head_frame > old_head + added ? old_head + added : 0;
	}
	np->checksum_frame[remote] = checksum_frame;
	np->checksum[remote] = checksum;
	if (np->log_packets)
		so_log("np: pad %d from player %u (+%d)", (int)frame, (unsigned)player, added);
	if (added > 0 && np->suggest_on) {
		/* (the suggestions are checked against the real inputs, as Slippi Dolphin does: a player whose
		 * suggestions keep being wrong has them ignored for the game) */
		s32 f;
		u8 pad[SO_PAD_SIZE];
		for (f = old_head + 1; f <= frame; f++)
			if (so_remote_pads_get(&np->remote_pads[remote], f, pad) == 0 &&
			    so_suggest_on_real(&np->suggest[remote], f, pad))
				so_log("np: player %u's input suggestions are wrong too often: not used in this game", (unsigned)player);
	}

	fast_ack_publish(peer);

	/* Ack only packets that brought new frames. */
	if (added > 0) {
		if (np->watch_frame[remote] && np->remote_pads[remote].head_frame >= np->watch_frame[remote]) {
			np->watch_us[remote] = now_us;
			np->watch_frame[remote] = 0;
		}
		if ((remote == 0 || more) && np->head_word) {
			u32 ring = remote ? more : np->refresh_ring;
			s32 f, changed = changed_since(&np->remote_pads[remote], old_head + 1);
			u8 pad[SO_PAD_SIZE];
			/* (and a frame the game predicted with a suggestion that was wrong, though the input is the one
			 * before it: the game rolls back there too, and a wait for a late input must not count on a
			 * frame with no rollback. 2026-12-01: 7 of 10 late frames since b125r came after a wait, into a
			 * pass of 2 or 3 loops.) */
			if (np->suggest_on && np->suggest[remote].wrong_frame > old_head && np->suggest[remote].wrong_frame > changed)
				changed = np->suggest[remote].wrong_frame;
			if (ring) {
				s32 head = np->remote_pads[remote].head_frame;
				for (f = old_head + 1 > head - REFRESH_N + 1 ? old_head + 1 : head - REFRESH_N + 1; f <= head; f++)
					if (so_remote_pads_get(&np->remote_pads[remote], f, pad) == 0)
						refresh_put(ring + 32 + ((u32)f % REFRESH_N) * 16, f, pad, SO_PAD_SIZE);
				so_set_ppc_word(ring + 4, (u32)head);
			}
			np->late_us[remote] = so_input_late(np->late_us[remote], (s32)offset, np->ping_us[remote], np->head_delay);
			so_set_ppc_word(np->late_word, (u32)latest_us());
			if (remote) {	/* (the changed one first, as tell_engine) */
				if (changed)
					so_set_ppc_word(more + MORE_CHANGED, (u32)changed);
				so_set_ppc_word(more + MORE_HEAD, (u32)np->remote_pads[remote].head_frame);
			} else {
				tell_engine(changed, np->remote_pads[0].head_frame);
			}
			if (np->refresh_ring) {	/* (from ENet's arrival as it is, not as the time sync takes it: a
						 * service that read two datagrams times the first from the second's) */
				extern u64 so_enet_arrived_us;
				refresh_lat_add(&refresh_lat[0], added, so_enet_arrived_us ? so_enet_arrived_us : now_us);
			}
		}
		ack_pad(peer, frame, now_us);
		send_frozen_pads(remote);
	} else {
		np->stats.pad_packets_stale++;
	}
}

static void on_ack(Reader *r, u64 now_us)
{
	s32 frame = (s32)rd_u32(r);
	u8 remote = remote_from_player(rd_u8(r));
	s64 rtt;
	int i;
	if (!r->ok || remote >= np->remote_count)
		return;
	np->stats.acks_received++;
	if (frame > np->last_acked[remote])
		np->last_acked[remote] = frame;
	rtt = so_ack_timers_ack(&np->ack_timers[remote], frame, now_us);
	if (rtt >= 0) {
		np->ping_us[remote] = (u32)rtt;
		np->ping_sum_us += (u64)rtt;
		np->ping_count++;
		/* (so_np_slowest_ping_ms: one pad's round trip can be anything, a game's last ones most of all) */
		np->ping_smooth_us[remote] = np->ping_smooth_us[remote] ?
			(u32)((s32)np->ping_smooth_us[remote] + ((s32)rtt - (s32)np->ping_smooth_us[remote]) / 16) : (u32)rtt;
		/* (several opponents: the slowest one's still there, as a frame waits for the last input) */
		for (i = 0; i < np->remote_count && (np->ping_smooth_us[i] <= np->ping_smooth_us[remote] ||
			!np->player_active[so_np_remote_player_idx(i)]); i++)
			;
		if (i == np->remote_count)
			so_ping_mid_add(&np->ping_mid, (u32)rtt);
	}
}

/* SlippiPlayerSelections::Merge */
static void merge_selections(SoSelections *into, const SoSelections *s)
{
	into->rng_offset = s->rng_offset;
	if (s->is_stage_selected) {
		into->stage_id = s->stage_id;
		into->is_stage_selected = 1;
		into->alt_stage_mode = s->alt_stage_mode;
	}
	if (s->is_character_selected) {
		into->character_id = s->character_id;
		into->character_color = s->character_color;
		into->team_id = s->team_id;
		into->is_character_selected = 1;
	}
}

static void reset_selections(SoSelections *s)
{
	u8 player = s->player_idx, alt = s->alt_stage_mode;
	memset(s, 0, sizeof(*s));
	s->player_idx = player;
	s->alt_stage_mode = alt;	/* Reset() keeps it */
}

static void on_selections(Reader *r)
{
	SoSelections s;
	u8 remote;
	memset(&s, 0, sizeof(s));
	s.character_id = rd_u8(r);
	s.character_color = rd_u8(r);
	s.is_character_selected = rd_u8(r) != 0;
	s.player_idx = rd_u8(r);
	s.stage_id = rd_u16(r);
	s.is_stage_selected = rd_u8(r) != 0;
	s.rng_offset = rd_u32(r);
	s.team_id = rd_u8(r);
	s.alt_stage_mode = rd_u8(r);
	remote = remote_from_player(s.player_idx);
	if (!r->ok || remote >= np->remote_count) {
		so_log("np: bad selections packet");
		return;
	}
	so_log("np: selections from player %u: char %u/%u%s, team %u, stage %u%s", (unsigned)s.player_idx,
		(unsigned)s.character_id, (unsigned)s.character_color, s.is_character_selected ? " (picked)" : "",
		(unsigned)s.team_id, (unsigned)s.stage_id, s.is_stage_selected ? " (picked)" : "");
	merge_selections(&np->remote_sel[remote], &s);
	if (s.is_character_selected)
		so_pf_want_char(1, s.character_id, s.character_color);
	if (s.is_stage_selected)
		so_pf_want_stage(s.stage_id);
	/* The next game cannot start before this message, so the per-game
	 * remote state restarts here. */
	np->game_started = 0;
	np->ack_back = 0;
	so_remote_pads_reset(&np->remote_pads[remote]);
	if (!remote) {
		fa_lock();
		so_remote_pads_reset(&np->early_pads);
		np->early_from = np->told_head = np->told_changed = 0;
		fa_unlock();
	}
	np->frozen_head = 0;
	np->frozen_on = frozen_pads_allowed;
	np->frozen_game_on = 0;
	np->wait_ms = 0;
}

static int chat_id_allowed(int id)
{
	static const u8 allowed[] = { 136, 129, 130, 132, 34, 40, 33, 36, 72, 66, 68, 65, 24, 18, 20, 17,
		CHAT_DISABLED };
	unsigned i;
	for (i = 0; i < sizeof(allowed); i++)
		if (allowed[i] == id)
			return 1;
	return 0;
}

static void on_chat(Reader *r)
{
	int id = (int)rd_u32(r);
	u8 player = rd_u8(r);
	/* (the player, as Slippi Dolphin checks it from 3.7.0: the game shows who wrote by this number
	 * as it is, so it must be an opponent's) */
	if (!r->ok || !chat_id_allowed(id) || player == np->local_idx || remote_from_player(player) >= np->remote_count) {
		so_log("np: bad chat message %d from player %u", id, (unsigned)player);
		return;
	}
	np->chat_message = id;
	np->chat_player = player;
}

static void on_suggestion(Reader *r)
{
	u8 player = rd_u8(r), remote = remote_from_player(player);
	s32 target = (s32)rd_u32(r);
	u32 seq = rd_u32(r);
	if (!r->ok || r->left < SO_SUGGEST_PAD || player == np->local_idx || remote >= np->remote_count) {
		np->stats.pad_packets_bad++;
		return;
	}
	if (np->suggest_on)
		so_suggest_on_suggestion(&np->suggest[remote], target, seq, r->p);
}

/* The player whose live connection `peer` is (0xFF: none of ours). */
static u8 peer_player(const ENetPeer *peer)
{
	const Connection *c = find_connection(peer);
	int i;
	if (!c || c->disconnected)
		return 0xFF;
	for (i = 0; i < np->remote_count; i++)
		if (same_address(np->server[i], peer->address.host, peer->address.port))
			return np->player_active[so_np_remote_player_idx(i)] ? so_np_remote_player_idx(i) : 0xFF;
	return 0xFF;
}

static void ranked_reject(const char *what, int why)
{
	if (np->stats.ranked_rejects++ < 8)
		so_log("np: %s dropped (%d)", what, why);
}

/* 0x85, a singles message: no sender in it, the connection it came on is the opponent. */
static void on_game_prep_step(const u8 *data, u32 len, ENetPeer *peer)
{
	SoGamePrepStep s;
	int res = so_np_prep_decode(data, len, &s);
	if (res >= 0 && (np->remote_count != 1 || peer_player(peer) != so_np_remote_player_idx(0)))
		res = SO_NP_MSG_SENDER;
	if (res >= 0)
		res = so_np_prep_push(&np->prep, &s);
	if (res < 0)
		ranked_reject("a game prep step", res);
}

static void on_synced_state(const u8 *data, u32 len, ENetPeer *peer)
{
	SoSyncedState s;
	u8 sender = 0xFF;
	int remote = SO_NP_MSG_LENGTH, res = so_np_synced_decode(data, len, &sender, &s);
	if (res >= 0)
		res = remote = so_np_check_sender(sender, np->local_idx, np->remote_count, peer_player(peer));
	if (res >= 0)
		res = so_np_synced_accept(&np->synced[remote], &s, np->match_id, np->match_id_len);
	if (res < 0)
		ranked_reject("a synced state", res);
	else if (res == SO_NP_MSG_OK)
		so_log("np: player %u's synced state: game %u, tiebreak %u", (unsigned)sender + 1, (unsigned)s.game_index,
			(unsigned)s.tiebreak_index);
}

/* ---- a player lost in a game of several (Slippi 3.6.5: SlippiNetplay.cpp, ProcessPlayerDrops) ----
 * Each player tells the others the last inputs it has of the one that left (64 at most). After 300 ms,
 * time for those reports to come, the newest input anyone had is its last: it is repeated from there
 * (so_np_fill_dropped), and 16 frames on (twice the rollback limit and 2) its character leaves the
 * game, on the same frame for everybody. A report that comes later than that leaves players with
 * different inputs: the checksums find that out. */
#define DROP_REPORT_WAIT_MS 300
#define DROP_DESPAWN_FRAMES (2 * 7 + 2)

static void set_disconnected(void);

static void lose_player(u8 idx)
{
	int i, left = 0;
	np->player_active[idx] = 0;
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		Connection *c = &np->conns[i];
		if (c->peer && !c->disconnected && c->player_idx == idx) {
			enet_peer_disconnect(c->peer, 0);
			c->disconnected = 1;
		}
	}
	for (i = 0; i < np->remote_count; i++)
		left += np->player_active[so_np_remote_player_idx(i)];
	if (!left && np->status == SO_NP_CONNECTED)
		set_disconnected();
}

static void send_drop_report(u8 port)
{
	u8 *out = np->packet;	/* (3 + SO_DROP_REPORT_MAX bytes of it) */
	out[0] = MSG_PLAYER_DROP;
	out[1] = np->local_idx;
	out[2] = port;
	send_all(out, 3 + (u32)so_drop_report_encode(&np->remote_pads[remote_from_player(port)], out + 3));
}

static void process_drops(void)
{
	u32 now = so_time_ms();
	int i;
	if (!np->next || np->remote_count < 2)
		return;
	for (i = 0; i < np->remote_count; i++) {
		u8 port = so_np_remote_player_idx(i);
		const SoRemotePads *q = &np->remote_pads[i];
		s32 last = q->count ? q->head_frame : 0;
		if (np->player_active[port])
			continue;
		/* (we are the one leaving, or nothing is being played: nobody to tell) */
		if (np->status != SO_NP_CONNECTED)
			return;
		if (!np->drop_ms[port]) {
			np->drop_ms[port] = now ? now : 1;	/* (0: not lost; never later than now, for the wait below) */
			so_log("np: player %u is lost; its last input here: frame %d", (unsigned)port + 1, (int)last);
			send_drop_report(port);
		}
		if (np->despawn_frame[port] || (s32)(now - np->drop_ms[port]) < DROP_REPORT_WAIT_MS)
			continue;
		np->despawn_frame[port] = last + DROP_DESPAWN_FRAMES;
		so_log("np: settled on player %u: its last input is frame %d, it is out of the game from frame %d",
			(unsigned)port + 1, (int)last, (int)np->despawn_frame[port]);
	}
}

static void on_player_drop(Reader *r)
{
	u8 sender = rd_u8(r), dropped = rd_u8(r), count;
	s32 last = (s32)rd_u32(r);
	const u8 *inputs;
	int added;
	count = rd_u8(r);
	inputs = r->p;
	np->stats.drop_reports++;
	if (!np->next || !r->ok || r->left < (u32)count * so_pad_wire || sender >= SO_MAX_PLAYERS || dropped >= SO_MAX_PLAYERS ||
	    sender == np->local_idx || sender == dropped || last < 0 || remote_from_player(sender) >= np->remote_count ||
	    (dropped != np->local_idx && remote_from_player(dropped) >= np->remote_count)) {
		so_log("np: a drop report that makes no sense (from %u about %u, last frame %d)", (unsigned)sender + 1,
			(unsigned)dropped + 1, (int)last);
		return;
	}
	/* About us: the others see to it. From a player we have lost: no say (or two that lost each
	 * other would take each other out). */
	if (dropped == np->local_idx || !np->player_active[sender])
		return;
	/* Lost to one is lost to all, whether or not our own connection to it still stands; and the
	 * others are told what we have of it. */
	lose_player(dropped);
	process_drops();
	if (np->despawn_frame[dropped]) {
		if (last + DROP_DESPAWN_FRAMES > np->despawn_frame[dropped])
			so_log("np: player %u's report about player %u came too late (its last frame %d; settled: out from %d)",
				(unsigned)sender + 1, (unsigned)dropped + 1, (int)last, (int)np->despawn_frame[dropped]);
		return;
	}
	/* the inputs we were missing: as real as if the player had sent them */
	added = so_drop_report_apply(&np->remote_pads[remote_from_player(dropped)], last, inputs, count);
	if (added < 0)
		so_log("np: a drop report with too many frames (to frame %d)", (int)last);
	else if (added)
		so_log("np: player %u's report gave %d more inputs of player %u (to frame %d)", (unsigned)sender + 1,
			added, (unsigned)dropped + 1, (int)last);
}

static void on_data(const u8 *data, u32 len, ENetPeer *peer, u64 now_us)
{
	Reader r;
	r.p = data;
	r.left = len;
	r.ok = 1;
	switch (rd_u8(&r)) {
	case MSG_PAD:
		on_pad(&r, peer, now_us);
		break;
	case MSG_PAD_ACK:
		on_ack(&r, now_us);
		break;
	case MSG_SELECTIONS:
		on_selections(&r);
		break;
	case MSG_CHAT:
		on_chat(&r);
		break;
	case MSG_CONNECTION_SELECTED:
		np->connection_selected = 1;
		break;
	case MSG_GAME_PREP_STEP:
		on_game_prep_step(data, len, peer);
		break;
	case MSG_SYNCED_STATE:
		on_synced_state(data, len, peer);
		break;
	case MSG_PAD_SUGGESTION:
		/* (3.7.0) What the opponent's controller has read since its last frame's pad, for the frames
		 * from `target` on: the game predicts with it. Only a better guess, checked against the real
		 * input as any prediction is (so_suggest.c). */
		on_suggestion(&r);
		break;
	case MSG_PLAYER_DROP:
		on_player_drop(&r);
		break;
	default:
		if (r.ok)
			so_log("np: unknown message 0x%02x", data[0]);
		break;
	}
}

/* ---- connection events (ThreadFunc) -------------------------------------- */

/* The remote whose matchmaking address is the peer's; 0 if none matches. */
static int remote_for_address(const ENetPeer *peer, int use_server)
{
	int i;
	for (i = 0; i < np->remote_count; i++) {
		if (use_server ? same_address(np->server[i], peer->address.host, peer->address.port) :
				(np->remote_addr[i].host == peer->address.host &&
				 np->remote_addr[i].port == peer->address.port))
			return i;
	}
	return 0;
}

static void on_connect(ENetPeer *peer)
{
	char ip[16];
	int i, remote;
	if (np->status == SO_NP_CONNECTING) {
		remote = remote_for_address(peer, 0);
		add_connection(peer, so_np_remote_player_idx(remote));
		so_log("np: connection with %s:%u", ip_text(peer->address.host, ip), (unsigned)peer->address.port);
		/* Already connected to this address: use the newer connection. */
		for (i = 0; i < np->remote_count; i++) {
			if (np->connected[i] && same_address(np->server[i], peer->address.host, peer->address.port)) {
				np->server[i] = peer;
				return;
			}
		}
		/* Match by IP only: some routers change the port. */
		for (i = 0; i < np->remote_count; i++) {
			if (np->remote_addr[i].host == peer->address.host && !np->connected[i]) {
				np->server[i] = peer;
				np->connected[i] = 1;
				break;
			}
		}
	} else {
		remote = remote_for_address(peer, 1);
		if (np->next && np->drop_ms[so_np_remote_player_idx(remote)]) {
			/* (3.6.5) a player that was lost stays lost: the others have gone on without it */
			so_log("np: a new connection from player %u, which was lost: refused", (unsigned)so_np_remote_player_idx(remote) + 1);
			enet_peer_disconnect(peer, 0);
			return;
		}
		add_connection(peer, so_np_remote_player_idx(remote));
		so_log("np: late connection with %s:%u", ip_text(peer->address.host, ip), (unsigned)peer->address.port);
	}
}

static void disconnect_all(void)
{
	int i;
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		Connection *c = &np->conns[i];
		if (c->peer && !c->disconnected) {
			enet_peer_disconnect(c->peer, np->pending_reason);
			c->disconnected = 1;
		}
	}
	flush();
}

static void set_disconnected(void)
{
	if (np->status == SO_NP_DISCONNECTED)
		return;
	np->status = SO_NP_DISCONNECTED;
	disconnect_all();
}

static void on_disconnect(ENetPeer *peer, u32 data)
{
	Connection *c = find_connection(peer);
	char ip[16];
	int i, is_server = 0, all_for_key;
	u32 host = peer->address.host;
	u16 port = peer->address.port;
	so_log("np: %s:%u disconnected (reason %u)", ip_text(host, ip), (unsigned)port, (unsigned)data);
	if (fa.on && fa.peer == peer)
		fast_ack_off();
	if (np->status != SO_NP_CONNECTED)
		return;	/* during the connect phase only the timeout matters */
	if (c)
		c->disconnected = 1;
	all_for_key = all_disconnected_for(host, port);
	/* Only a connection we actually play over counts; a failed duplicate
	 * from a port-changing router does not. */
	for (i = 0; i < np->remote_count; i++)
		if (same_address(np->server[i], host, port))
			is_server = 1;
	if (is_server && data)
		np->disconnect_reason = data;
	/* (3.6.5: a player counts as lost only by such a connection, as losing it makes everyone drop it) */
	if (all_for_key && c && (is_server || !np->next)) {
		if (np->player_active[c->player_idx])
			so_log("np: no connection left with player %u: it has left", (unsigned)c->player_idx + 1);
		if (np->next)
			lose_player(c->player_idx);	/* (and any other connection to it closed, as Dolphin) */
		else
			np->player_active[c->player_idx] = 0;
	}
	if (is_server && all_for_key && all_disconnected())
		set_disconnected();
}

/* ---- API ----------------------------------------------------------------- */

int so_np_init(void)
{
	if (!np) {
		np = (Netplay *)so_malloc(sizeof(Netplay));
		if (!np)
			return -1;
		memset(np, 0, sizeof(*np));
		if (!unseq_lock_ok && so_mutex_init(&unseq_lock) >= 0)
			unseq_lock_ok = 1;
		so_socket_set_rx_hook(fast_ack_hook);
	}
	return 0;
}

/* so_np_first_game: the opponent's games (so_pads.h; it outlives a connection) */
static SoPeerGames peer;

int so_np_first_game(void)
{
	return so_peer_first_game(&peer);
}

int so_np_start(const SoMatchResult *match, u16 port, const SoConfig *config)
{
	ENetAddress bind_address;
	char ip[16];
	int i, remote = 0;
	if (!np && so_np_init() < 0)
		return -1;
	so_np_stop();
	memset(np, 0, sizeof(*np));
	np->local_idx = match->local_player_index;
	np->decider = match->is_host;
	np->log_packets = config->log_packets;
	/* (3.7.0: Slippi Dolphin uses and sends none in a game with a bot, a registered bot account) */
	np->suggest_on = config->input_suggestions != 0;
	np->bots_only = match->player_count > 1;
	for (i = 0; i < (int)match->player_count; i++) {
		if (match->players[i].is_bot)
			np->suggest_on = 0;
		else if (!match->players[i].is_local)
			np->bots_only = 0;
	}
	np->drop_pct = config->test_drop_pct;
	np->ack_delay_us = config->ack_delay_us;
	np->fast_ack = config->fast_ack && !config->ack_delay_us && !config->test_drop_pct;
	np->refresh_early = config->rollback_refresh_early;
	np->next = (u8)so_config_next(config);
	so_pad_wire = np->next ? SO_PAD_SIZE : SO_PAD_INPUT;
	fast_ack_off();
	fa.acked = 0;
	np->local_sel.player_idx = np->local_idx;
	while (np->match_id_len < sizeof(np->match_id) - 1 && match->match_id[np->match_id_len]) {
		np->match_id[np->match_id_len] = match->match_id[np->match_id_len];
		np->match_id_len++;
	}

	/* The same port matchmaking used: that is the one the NATs opened. */
	bind_address.host = ENET_HOST_ANY;
	bind_address.port = port;
	np->host = enet_host_create(&bind_address, 10, 3, 0, 0);
	if (!np->host) {
		so_log("np: could not create the ENet host");
		np->status = SO_NP_FAILED;
		return -2;
	}

	for (i = 0; i < match->player_count && remote < SO_REMOTE_MAX; i++) {
		const SoMmPlayer *p = &match->players[i];
		if (p->port - 1 == np->local_idx)
			continue;
		np->remote_addr[remote].host = p->addr;
		np->remote_addr[remote].port = p->udp_port;
		if (!remote)
			so_peer_connected(&peer, p->connect_code);
		np->remote_sel[remote].player_idx = so_np_remote_player_idx(remote);
		np->server[remote] = enet_host_connect(np->host, &np->remote_addr[remote], 3, 0);
		if (np->server[remote])
			add_connection(np->server[remote], so_np_remote_player_idx(remote));
		so_log_private("np: connecting to %s (%s) at %s:%u", p->display_name, p->connect_code, ip_text(p->addr, ip),
			(unsigned)p->udp_port);
		so_log("np: connecting to an opponent at %s:%u", ip_text(p->addr, ip), (unsigned)p->udp_port);
		remote++;
	}
	np->remote_count = (u8)remote;
	enet_host_flush(np->host);
	np->started_ms = so_time_ms();
	np->status = SO_NP_CONNECTING;
	return 0;
}

void so_np_poll(void)
{
	ENetEvent event;
	int i, all;
	if (!np || !np->host)
		return;
	while (enet_host_service(np->host, &event, 0) > 0) {
		switch (event.type) {
		case ENET_EVENT_TYPE_CONNECT:
			/* ENet's throttle drops unreliable packets, a pad here and there, when the ping
			 * swings: each costs the opponent a rollback. What isn't acked goes with the next
			 * pad; this side's alone, so the opponent's sends are as against a PC. */
			if (np->next) {
				/* (Slippi Dolphin does this itself from 3.6.5 on, and tells the peer to as well) */
				enet_peer_throttle_configure(event.peer, ENET_PEER_PACKET_THROTTLE_INTERVAL,
					ENET_PEER_PACKET_THROTTLE_ACCELERATION, 0);
			} else {
				event.peer->packetThrottleAcceleration = 0;
				event.peer->packetThrottleDeceleration = 0;
			}
			on_connect(event.peer);
			break;
		case ENET_EVENT_TYPE_RECEIVE:
			{
				extern u64 so_enet_arrived_us;
				u64 now = so_time_us(), at = so_enet_arrived_us;
				on_data(event.packet->data, (u32)event.packet->dataLength, event.peer,
					at && now - at < 20000 ? at : now);
			}
			enet_packet_destroy(event.packet);
			break;
		case ENET_EVENT_TYPE_DISCONNECT:
			on_disconnect(event.peer, event.data);
			break;
		default:
			break;
		}
	}

	if (np->ack_pending && so_time_us() >= np->ack_due_us)
		flush();
	if (np->remote_count > 1) {
		u64 now = so_time_us();
		int late = 0;
		for (i = 0; i < np->remote_count; i++)
			if (np->held_ack[i].pending && now >= np->held_ack[i].due_us && np->server[i]) {
				np->held_ack[i].pending = 0;
				send_ack(np->server[i], np->held_ack[i].frame);
				late = 1;
			}
		if (late)
			enet_host_flush(np->host);
	}

	process_drops();
	send_wait_pad();

	if (np->status == SO_NP_CONNECTING) {
		all = 1;
		for (i = 0; i < np->remote_count; i++)
			if (!np->connected[i])
				all = 0;
		if (all) {
			np->status = SO_NP_CONNECTED;
			SO_PHASE("np connected");
			so_log("np: connected to %d opponent%s", np->remote_count, np->remote_count == 1 ? "" : "s");
		} else if (so_time_ms() - np->started_ms >= CONNECT_TIMEOUT_MS) {
			np->status = SO_NP_FAILED;
			so_log("np: could not connect to every opponent");
		}
	}
}

void so_np_stop(void)
{
	int i;
	fast_ack_off();	/* (before the host goes: a hook in progress finishes first) */
	if (!np || !np->host)
		return;
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		Connection *c = &np->conns[i];
		if (c->peer && !c->disconnected)
			enet_peer_disconnect_now(c->peer, np->pending_reason);
	}
	enet_host_destroy(np->host);
	np->host = NULL;
	np->ack_pending = 0;
	memset(np->held_ack, 0, sizeof(np->held_ack));
	if (np->status == SO_NP_CONNECTING || np->status == SO_NP_CONNECTED)
		np->status = SO_NP_DISCONNECTED;
}

SoNpStatus so_np_status(void)
{
	return np ? np->status : SO_NP_IDLE;
}

u8 so_np_remote_count(void)
{
	return np ? np->remote_count : 0;
}

u8 so_np_local_player_idx(void)
{
	return np ? np->local_idx : 0;
}

u32 so_np_wait_hint_us(u32 idle_us)
{
	u64 now, left, due = 0;
	int i;
	if (!np)
		return idle_us;
	if (np->ack_pending)
		due = np->ack_due_us;
	for (i = 0; i < np->remote_count; i++)
		if (np->held_ack[i].pending && (!due || np->held_ack[i].due_us < due))
			due = np->held_ack[i].due_us;
	if (!due)
		return idle_us;
	now = so_time_us();
	if (due <= now)
		return 0;
	left = due - now;
	return left < idle_us ? (u32)left : idle_us;
}

int so_np_is_decider(void)
{
	return np && np->decider;
}

int so_np_player_active(u8 player_idx)
{
	return np && player_idx < SO_MAX_PLAYERS && np->player_active[player_idx];
}

u32 so_np_disconnect_reason(void)
{
	return np ? np->disconnect_reason : 0;
}

/* ---- game ---------------------------------------------------------------- */

void so_np_allow_frozen_pads(int allow)
{
	frozen_pads_allowed = allow;
}

s32 so_np_frozen_pads_sent(s32 frame)
{
	np->frozen_game_on = 1;
	if (frame >= np->frozen_head)
		np->frozen_on = 0;
	return np->frozen_head;
}

void so_np_start_game(void)
{
	int i;
	so_peer_game_started(&peer);
	np->ping_mid.game = 0;
	for (i = 0; i < SO_REMOTE_MAX; i++)
		so_suggest_reset(&np->suggest[i]);
	if (!np->frozen_head)	/* (or its pads are on their way already) */
		restart_sending();
	for (i = 0; i < np->remote_count; i++)
		reset_selections(&np->remote_sel[i]);
	/* StartSlippiGame: the steps were for this game's setup, a recovery is under way (this game) or
	 * over; the next setup's steps cannot have come yet, as the opponent cannot end a game we have
	 * not started. */
	so_np_prep_reset(&np->prep);
	for (i = 0; i < SO_REMOTE_MAX; i++)
		so_np_synced_consume(&np->synced[i]);
	np->recovering = 0;
	reset_selections(&np->local_sel);
}

/* The game's next pad into the queue of those not acked */
static void pad_take(const SoLocalPad *pad)
{
	/* The opponent reads a packet's pads as every frame from the last it has to the
	 * packet's newest: a frame skipped here and it stops reading ours for good, held
	 * at its rollback limit ("packet too small to read pad buffer"; seen after games
	 * that end by stocks, the frame numbers 3 ahead from the first frame after).
	 * Skipped frames get the last pad again, as Dolphin fills a dropped player's. */
	s32 last = np->last_pad.frame;
	if (last > 0 && pad->frame > last + 1 && pad->frame - last <= 120) {
		SoLocalPad fill = np->last_pad;
		if (!np->pad_gaps++)
			so_log("np: pad for frame %d after %d: the frames between filled", (int)pad->frame, (int)last);
		for (fill.frame = last + 1; fill.frame < pad->frame; fill.frame++)
			so_local_pads_push(&np->local_pads, &fill);
	}
	if (pad->frame > last)
		np->last_pad = *pad;
	if (!so_local_pads_push(&np->local_pads, pad) && !np->pad_late++)
		so_log("np: pad for frame %d after %d: not sent (its frame went already)", (int)pad->frame, (int)last);
}

/* That queue's packet: its length, 0 for none */
static u32 pad_packet(u8 *out, u32 size)
{
	s32 min_acked = 0x7FFFFFFF;
	int i, len, any = 0;
	/* Drop what every active opponent has acked. */
	for (i = 0; i < np->remote_count; i++) {
		if (!np->player_active[so_np_remote_player_idx(i)])
			continue;
		any = 1;
		if (np->last_acked[i] < min_acked)
			min_acked = np->last_acked[i];
	}
	so_local_pads_drop_acked(&np->local_pads, any ? min_acked : 0x7FFFFFFF);
	len = so_local_pads_encode(&np->local_pads, np->local_idx, out, size);
	return len > 0 ? (u32)len : 0;
}

/* It is on its way */
static void pad_went(void)
{
	s32 frame = so_local_pads_newest(&np->local_pads)->frame;
	u64 now = so_time_us();
	int i;
	np->stats.pad_packets_sent++;
	np->game_started = 1;
	for (i = 0; i < np->remote_count; i++) {
		np->last_frame[i] = frame;
		np->last_frame_us[i] = now;
		so_ack_timers_push(&np->ack_timers[i], frame, now);
	}
}

void so_np_send_pad(const SoLocalPad *pad)
{
	u32 len;
	if (np->status == SO_NP_FAILED || np->status == SO_NP_DISCONNECTED || !np->host)
		return;
	if (pad)
		pad_take(pad);
	else
		np->stats.resends++;
	len = pad_packet(np->packet, sizeof(np->packet));
	if (!len)
		return;
	if (np->drop_pct && so_random() % 100 < np->drop_pct)
		np->stats.test_dropped++;	/* tests: lose this packet on purpose */
	else
		send_all(np->packet, len);
	pad_went();
}

/* The same for the game's next pad in a game under way, from the kernel's main thread (which has the client's lock), without
 * the network thread and ENet: the datagram ENet would make of it, as the fast ack's. A pad waited 0.45 ms for the two, all
 * of it this processor's work, before the sender had it. Never waits; 0: not sent, it goes the usual way. */
int so_np_send_pad_now(const SoLocalPad *pad)
{
	u64 from = so_time_us();
	u32 len = 0;
	u8 *out;
	if (!np || np->status != SO_NP_CONNECTED || !np->host || np->remote_count != 1 || !np->game_started ||
	    pad->frame != np->last_pad.frame + 1 || np->ack_pending || np->held_ack[0].pending || np->drop_pct ||
	    !np->player_active[so_np_remote_player_idx(0)] || !fa_try())
		return 0;
	if (fa.on && fa.peer == np->server[0] && fa.peer->state == ENET_PEER_STATE_CONNECTED && (out = so_socket_pad_begin())) {
		pad_take(pad);
		len = pad_packet(out + UNSEQ_HEAD, SO_DATAGRAM_MAX - UNSEQ_HEAD - ACK_SIZE);
		if (len) {
			unseq_head(out, 1, len);
			len += UNSEQ_HEAD;
			len += so_socket_urgent_take(out + len, 2);	/* (an ack held for it: a second command) */
			pad_went();
		}
		so_socket_pad_end(fa.addr, fa.port, len, from);
	}
	fa_unlock();
	return len != 0;
}

/* `frame`'s packet again, as it was sent, and nothing else of a send: not this side's own
 * frame time, nor a timer for the ack (the second pad packet, so_client.c). */
void so_np_echo_pad(s32 frame)
{
	int len;
	if (np->status == SO_NP_FAILED || np->status == SO_NP_DISCONNECTED || !np->host || np->remote_count != 1 || np->drop_pct == 100)
		return;	/* (100: so_np_test_mute. One opponent: with more, the Wii waits for inputs and its delay is the lobby's) */
	len = so_local_pads_encode_again(&np->local_pads, frame, np->local_idx, np->packet, sizeof(np->packet));
	if (len > 0)
		send_all(np->packet, (u32)len);
}

u32 so_np_suggest_fill(int remote, s32 latest_frame, u8 *out, u32 stride)
{
	if (!np->suggest_on || remote < 0 || remote >= np->remote_count)
		return 0;
	return so_suggest_fill(&np->suggest[remote], latest_frame, out, stride);
}

void so_np_suggest_report(void)
{
	int i;
	if (!np || !np->suggest_on)
		return;
	for (i = 0; i < np->remote_count; i++) {
		const SoSuggestRemote *s = &np->suggest[i];
		so_log("game suggestions from player %u: %u received, %u kept, %u answers predicted with them, %u wrong where the input had not changed%s",
			(unsigned)so_np_remote_player_idx(i), (unsigned)s->received, (unsigned)s->taken, (unsigned)s->used,
			(unsigned)s->wrong_unchanged,
			s->ignored ? "; ignored from then on (too many wrong)" : "");
	}
}

int so_np_remote_pad(int remote, s32 frame, u8 *out)
{
	if (remote < 0 || remote >= np->remote_count)
		return -1;
	return so_remote_pads_get(&np->remote_pads[remote], frame, out);
}

void so_np_publish_head(u32 head_word, u32 changed_word, u32 late_word, s32 delay)
{
	fa_lock();	/* (early_tell; the caller has set the words) */
	np->head_word = head_word;
	np->changed_word = changed_word;
	np->told_head = np->told_changed = np->remote_pads[0].head_frame;
	fa_unlock();
	np->late_word = late_word;
	np->head_delay = delay;
	memset(np->late_us, 0, sizeof(np->late_us));
	np->more_at = 0;
	so_set_ppc_word(late_word, 0);
}

void so_np_publish_more(u32 at, u32 count_word)
{
	int i, k;
	if (!at || np->remote_count < 2) {
		np->more_at = 0;
		so_set_ppc_word(count_word, 0);
		return;
	}
	for (i = 1; i < np->remote_count; i++) {
		u32 more = at + (i - 1) * MORE_SIZE;
		so_set_ppc_word(more + 4, REFRESH_NONE);
		for (k = 0; k < REFRESH_N; k++)
			so_set_ppc_word(more + 32 + k * 16, REFRESH_NONE);
		so_set_ppc_word(more + MORE_CHANGED, (u32)np->remote_pads[i].head_frame);
		so_set_ppc_word(more + MORE_HEAD, (u32)np->remote_pads[i].head_frame);
	}
	np->more_at = at;
	so_set_ppc_word(count_word, (u32)np->remote_count);
}

void so_np_publish_gone(int remote)
{
	if (!np->more_at)
		return;
	so_set_ppc_word(remote ? np->more_at + (remote - 1) * MORE_SIZE + MORE_CHANGED : np->changed_word, 0);
	so_set_ppc_word(remote ? np->more_at + (remote - 1) * MORE_SIZE + MORE_HEAD : np->head_word, MORE_GONE);
}

void so_np_publish_refresh(u32 ring, int mode)
{
	u32 i;
	fa_lock();	/* (early_put, on the receive thread, holds it throughout) */
	if (np)
		np->refresh_ring = 0;
	fa.early = 0;
	if (!mode)	/* (a game's first frame) */
		memset(refresh_lat, 0, sizeof(refresh_lat));
	so_set_ppc_word(ring, 0);
	so_set_ppc_word(ring + 4, REFRESH_NONE);
	so_set_ppc_word(ring + EARLY_HEAD, REFRESH_NONE);
	for (i = 0; i < REFRESH_N; i++)
		so_set_ppc_word(ring + 32 + i * 16, REFRESH_NONE);
	for (i = 0; i < EARLY_N; i++)
		so_set_ppc_word(ring + EARLY_AT + i * 16, REFRESH_NONE);
	if (mode && np) {
		np->early_pads = np->remote_pads[0];
		np->early_taken = 0;
		np->refresh_ring = ring;
		so_set_ppc_word(ring, (u32)mode);
	}
	fa_unlock();
}

void so_np_take_early(void)
{
	/* (no lock: this would wait behind the network threads for the receive thread, below them all, to let go of it, as it
	 * has just told the engine of the very input this is for. A frame counts there once its pad is in: so_remote_pads_add) */
	SoRemotePads *q = &np->remote_pads[0];
	u8 pad[SO_PAD_SIZE];
	if (!np->refresh_ring)
		return;
	while (so_remote_pads_get(&np->early_pads, q->head_frame + 1, pad) == 0) {
		if (!np->early_from)
			np->early_from = q->head_frame;
		so_remote_pads_push(q, q->head_frame + 1, pad);
		np->early_taken++;
	}
}

void so_np_refresh_report(void)
{
	int k;
	for (k = 0; k < 2; k++) {
		RefreshLat *l = &refresh_lat[k];
		if (l->packets)
			so_log("game refresh %s: %u packets, %u inputs, from arrival %u us on average (at most %u); "
				"under 0.5/1/2/4 ms/more: %u %u %u %u %u", k ? "early" : "queue", (unsigned)l->packets,
				(unsigned)l->frames, (unsigned)(l->sum_us / l->packets), (unsigned)l->max_us,
				(unsigned)l->under[0], (unsigned)l->under[1], (unsigned)l->under[2], (unsigned)l->under[3],
				(unsigned)l->under[4]);
	}
	so_log("game inputs taken by a poll before the network thread had them: %u", (unsigned)np->early_taken);
}

void so_np_test_mute(void)
{
	np->drop_pct = 100;
}

void so_np_watch(int remote, s32 frame)
{
	np->watch_frame[remote] = frame;
	np->watch_us[remote] = 0;
}

u64 so_np_watched_us(int remote)
{
	return np->watch_us[remote];
}

s32 so_np_remote_head_frame(int remote)
{
	return remote >= 0 && remote < np->remote_count ? np->remote_pads[remote].head_frame : 0;
}

void so_np_remote_checksum(int remote, s32 *frame, u32 *checksum)
{
	*frame = np->checksum_frame[remote];
	*checksum = np->checksum[remote];
}

static s32 offset_by(s32 (*of)(const SoTimeSync *s, int *valid))
{
	s32 best = 0;
	int i, have = 0, valid;
	/* A bot may run ahead on purpose, to give its delay frames to us. Slippi Dolphin then keeps its own
	 * pace (opponentRunahead); chasing it, the Wii ran the whole game 11% fast at the time sync's cap
	 * (a player's log, 2026-11-24). So against bots alone the Wii reads itself level. */
	if (np->bots_only)
		return 0;
	for (i = 0; i < np->remote_count; i++) {
		s32 offset;
		if (!np->player_active[so_np_remote_player_idx(i)])
			continue;
		offset = of(&np->time_sync[i], &valid);
		if (!valid)
			continue;
		if (!have || offset < best)
			best = offset;
		have = 1;
	}
	return best;
}

/* One opponent's own, of its 10 newest pads; 0 with none */
s32 so_np_offset_of(int remote)
{
	int valid = 0;
	s32 offset = remote < np->remote_count ? so_time_sync_recent(&np->time_sync[remote], &valid) : 0;
	return valid ? offset : 0;
}

s32 so_np_time_offset_us(void)
{
	return offset_by(so_time_sync_offset);
}

s32 so_np_recent_offset_us(void)
{
	return offset_by(so_time_sync_recent);
}

u32 so_np_ping_us(int remote)
{
	return remote >= 0 && remote < np->remote_count ? np->ping_us[remote] : 0;
}

const SoPingMid *so_np_ping_mid(void)
{
	return &np->ping_mid;
}

u32 so_np_unacked_over_us(int remote)
{
	if (remote < 0 || remote >= np->remote_count || !np->ping_smooth_us[remote])
		return 0;
	return so_ack_timers_over_us(&np->ack_timers[remote], so_time_us(), np->ping_smooth_us[remote]);
}

/* The slowest opponent's round trip, ms: the last game's pads' own (smoothed), or, in a lobby that
 * has not played yet, ENet's: the shortest of its acknowledgements' round trips so far (one for each
 * of its pings, every half second from the connection on, and for each message of the lobby's). Not
 * ENet's mean: it starts at 500 ms and comes down an eighth of the way a sample, so a lobby of 5 s
 * still read 170 ms over (the first game of one took a delay of 6 frames at 60 ms of ping). Called
 * with each of the lobby's match state answers, which is what keeps the shortest. */
u32 so_np_slowest_ping_ms(void)
{
	u32 most = 0;
	int i;
	if (!np)
		return 0;
	for (i = 0; i < np->remote_count; i++) {
		u32 sample = np->server[i] ? np->server[i]->sampleRoundTripTime : 0, ms;
		if (sample && (!np->lobby_rtt_ms[i] || sample < np->lobby_rtt_ms[i]))
			np->lobby_rtt_ms[i] = (u16)(sample > 0xFFFF ? 0xFFFF : sample);
		ms = np->ping_smooth_us[i] ? np->ping_smooth_us[i] / 1000 : np->lobby_rtt_ms[i];
		if (ms > most)
			most = ms;
	}
	return most;
}

u32 so_np_take_avg_ping_us(void)
{
	u32 avg = np->ping_count ? (u32)(np->ping_sum_us / np->ping_count) : 0;
	np->ping_sum_us = 0;
	np->ping_count = 0;
	return avg;
}

/* ---- menus --------------------------------------------------------------- */

void so_np_set_selections(const SoSelections *s)
{
	SoSelections *l = &np->local_sel;
	u8 *p = np->packet;
	merge_selections(l, s);
	l->player_idx = np->local_idx;
	p[0] = MSG_SELECTIONS;
	p[1] = l->character_id;
	p[2] = l->character_color;
	p[3] = l->is_character_selected;
	p[4] = l->player_idx;
	so_put_u16(p + 5, l->stage_id);
	p[7] = l->is_stage_selected;
	so_put_u32(p + 8, l->rng_offset);
	p[12] = l->team_id;
	p[13] = l->alt_stage_mode;
	send_all(p, 14);
}

const SoSelections *so_np_local_selections(void)
{
	return &np->local_sel;
}

const SoSelections *so_np_remote_selections(int remote)
{
	return &np->remote_sel[remote];
}

void so_np_send_suggestion(s32 target, u32 seq, const u8 *pad)
{
	u8 p[2 + 4 + 4 + SO_SUGGEST_PAD];
	if (!np || !np->suggest_on || np->status != SO_NP_CONNECTED || !np->host)
		return;
	p[0] = MSG_PAD_SUGGESTION;
	p[1] = np->local_idx;
	so_put_u32(p + 2, (u32)target);
	so_put_u32(p + 6, seq);
	memcpy(p + 10, pad, SO_SUGGEST_PAD);
	send_all(p, sizeof(p));
}

int so_np_suggest_on(void)
{
	return np && np->suggest_on;
}

void so_np_send_chat(int message_id)
{
	u8 p[6];
	p[0] = MSG_CHAT;
	so_put_u32(p + 1, (u32)message_id);
	p[5] = np->local_idx;
	send_all(p, sizeof(p));
}

int so_np_take_chat(u8 *player_idx)
{
	int id = np->chat_message;
	*player_idx = np->chat_player;
	np->chat_message = 0;
	np->chat_player = 0;
	return id;
}

void so_np_send_connection_selected(void)
{
	u8 p = MSG_CONNECTION_SELECTED;
	np->connection_selected = 1;
	send_all(&p, 1);
}

int so_np_connection_selected(void)
{
	return np->connection_selected;
}

void so_np_send_game_prep_step(const SoGamePrepStep *s)
{
	u8 p[SO_NP_PREP_LEN];
	send_all(p, so_np_prep_encode(s, p));
}

int so_np_game_prep_results(u8 step_idx, SoGamePrepStep *out)
{
	return so_np_prep_poll(&np->prep, step_idx, out);
}

void so_np_send_synced_state(const SoSyncedState *s)
{
	u8 p[SO_NP_SYNCED_MAX];
	u32 n = so_np_synced_encode(np->local_idx, s, p);
	np->local_synced = *s;
	np->local_synced.match_id[SO_NP_MATCH_ID_MAX - 1] = 0;	/* (an unterminated one then matches no opponent's) */
	np->recovering = 1;
	if (n)
		send_all(p, n);
	else
		so_log("np: a synced state with an unterminated match ID; not sent");
}

int so_np_remote_synced_state(int remote, SoSyncedState *out)
{
	if (remote < 0 || remote >= np->remote_count || !np->synced[remote].valid)
		return 0;
	*out = np->synced[remote].s;
	return 1;
}

void so_np_desync_recovery(SoDesyncRecovery *out)
{
	so_np_synced_merge(np->recovering ? &np->local_synced : NULL, np->synced, np->remote_count, out);
}

/* ForceDisconnectPlayer: one opponent of several taken for gone (no input from it for 7 s). Its
 * connections close and the game goes on with the others; the last one gone ends it. */
void so_np_drop_player(int remote)
{
	if (!np || remote < 0 || remote >= np->remote_count)
		return;
	lose_player(so_np_remote_player_idx(remote));
}

s32 so_np_despawn_frame(int remote)
{
	if (!np || remote < 0 || remote >= np->remote_count)
		return 0;
	return np->despawn_frame[so_np_remote_player_idx(remote)];
}

void so_np_fill_dropped(s32 frame)
{
	int i;
	if (!np || !np->next)
		return;
	for (i = 0; i < np->remote_count; i++)
		if (np->despawn_frame[so_np_remote_player_idx(i)])
			so_remote_pads_repeat(&np->remote_pads[i], frame);
}

void so_np_force_disconnect(u32 reason)
{
	int i;
	np->pending_reason = reason;
	np->disconnect_reason = reason;
	/* (the status first, as Dolphin: process_drops tells "we are leaving" from "they dropped" by it,
	 * and would report the players marked gone below to each other) */
	if (np->status == SO_NP_CONNECTED)
		set_disconnected();
	for (i = 0; i < np->remote_count; i++)
		np->player_active[so_np_remote_player_idx(i)] = 0;
}

void so_np_stats(SoNpStats *out)
{
	*out = np->stats;
}
