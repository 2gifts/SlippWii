/* Host unit tests for the netplay's own state (so_netplay.c, in here as it is), with ENet replaced by
 * a few stubs: which frame an ack names from one game to the next, and the round trips a game's timing
 * goes by.
 */
#include "../so_netplay.c"
#include "test.h"
#include "host_platform.h"
#include "so_config.h"

static ENetHost host;
static ENetPeer peers[2];
static int peers_used;
static ENetPacket packet;
static u8 packet_data[256];
static s32 acked_frame;	/* the frame the last ack sent names */
static int pads_sent;	/* pad packets, and the last one's frame */
static s32 pad_sent;
u64 so_enet_arrived_us;
const char *volatile so_phase;

ENetHost *enet_host_create(const ENetAddress *a, size_t peer_count, size_t channels, enet_uint32 in, enet_uint32 out)
{
	return &host;
}
void enet_host_destroy(ENetHost *h) {}
void enet_host_flush(ENetHost *h) {}
int enet_host_service(ENetHost *h, ENetEvent *event, enet_uint32 timeout) { return 0; }
ENetPeer *enet_host_connect(ENetHost *h, const ENetAddress *address, size_t channels, enet_uint32 data)
{
	ENetPeer *p = &peers[peers_used++ & 1];
	memset(p, 0, sizeof(*p));
	p->address = *address;
	return p;
}
void enet_peer_disconnect(ENetPeer *p, enet_uint32 data) {}
void enet_peer_disconnect_now(ENetPeer *p, enet_uint32 data) {}
void enet_peer_throttle_configure(ENetPeer *p, enet_uint32 interval, enet_uint32 up, enet_uint32 down) {}
ENetPacket *enet_packet_create(const void *data, size_t len, enet_uint32 flags)
{
	memcpy(packet_data, data, len);
	packet.data = packet_data;
	packet.dataLength = len;
	return &packet;
}
void enet_packet_destroy(ENetPacket *p) {}
int enet_peer_send(ENetPeer *p, enet_uint8 channel, ENetPacket *sent)
{
	if (sent->data[0] == MSG_PAD_ACK)
		acked_frame = (s32)so_get_u32(sent->data + 1);
	if (sent->data[0] == MSG_PAD) {
		pads_sent++;
		pad_sent = (s32)so_get_u32(sent->data + 1);
	}
	return 0;
}
void so_socket_set_rx_hook(void (*hook)(const u8 *data, u32 len, u32 addr, u16 port)) {}
u32 so_exi_pad_soon_us(void) { return 0; }
static u8 urgent[16];	/* the receive thread's ack, held for a pad */
static u32 urgent_len;
int so_socket_send_urgent(u32 addr, u16 port, const void *data, u32 len, u32 hold_us)
{
	memcpy(urgent, data, len);
	return (int)(urgent_len = len);
}
u32 so_socket_urgent_take(u8 *out, u32 from)
{
	u32 len = urgent_len ? urgent_len - from : 0;
	memcpy(out, urgent + from, len);
	urgent_len = 0;
	return len;
}
static u8 now_data[SO_DATAGRAM_MAX];	/* so_np_send_pad_now's datagram */
static u32 now_len, now_addr, now_port;
static int now_full;
u8 *so_socket_pad_begin(void) { return now_full ? NULL : now_data; }
void so_socket_pad_end(u32 addr, u16 port, u32 len, u64 from_us)
{
	now_addr = addr;
	now_port = port;
	now_len = len;
}
void so_pf_want_char(int who, u8 character, u8 color) {}
void so_pf_want_stage(u16 stage) {}
void so_set_ppc_word(u32 addr, u32 value) {}
void so_ppc_set_block(u32 addr, const void *data, u32 len) {}

/* Connected to an opponent: this side is player 1, the opponent player 2. */
static void connect_to(const char *code)
{
	static SoMatchResult match;
	SoConfig config;
	so_config_defaults(&config);
	memset(&match, 0, sizeof(match));
	match.player_count = 2;
	match.players[0].port = 1;
	match.players[0].is_local = 1;
	match.players[1].port = 2;
	match.players[1].addr = 0x0A000002;
	match.players[1].udp_port = 2626;
	strlcpy(match.players[1].connect_code, code, sizeof(match.players[1].connect_code));
	CHECK_INT(so_np_start(&match, 2626, &config), 0);
}

/* The opponent's selections: the next game's state starts here. */
static void selections(void)
{
	u8 m[14] = { MSG_SELECTIONS };
	m[4] = 1;
	on_data(m, sizeof(m), np->server[0], so_time_us());
}

/* The opponent's pad for `frame` (that one alone in its packet); the frame our ack of it names. */
static s32 ack_of(s32 frame)
{
	u8 m[14 + SO_PAD_SIZE] = { MSG_PAD };
	so_put_u32(m + 1, (u32)frame);
	m[5] = 1;
	acked_frame = -99;
	on_data(m, 14 + so_pad_wire, np->server[0], so_time_us());
	return acked_frame;
}

static void test_ack_back(void)
{
	s32 f;
	connect_to("ONE#1");
	selections();
	CHECK_INT(ack_of(1), 1);
	/* a game's first seconds: the acks name an older frame (so_exi.c, start_steer) */
	so_np_ack_back(3);
	for (f = 2; f <= 300; f++)
		CHECK_INT(ack_of(f), f - 3);
	/* the opponent quits there: its next game's acks, before this side's frame 1, name its own frames */
	selections();
	for (f = 1; f <= 40; f++)
		CHECK_INT(ack_of(f), f);
	/* and the next opponent's, with no selections of the last one after the game */
	so_np_ack_back(5);
	CHECK_INT(ack_of(41), 36);
	so_np_stop();
	connect_to("TWO#2");
	CHECK_INT(ack_of(1), 1);
	so_np_stop();
}

/* Our pad for `frame`, and the opponent's ack of it `rtt_us` later. */
static void pad_acked(s32 frame, u32 rtt_us)
{
	SoLocalPad pad;
	u8 m[6] = { MSG_PAD_ACK };
	memset(&pad, 0, sizeof(pad));
	pad.frame = frame;
	so_np_send_pad(&pad);
	test_advance_us(rtt_us);
	so_put_u32(m + 1, (u32)frame);
	m[5] = 1;
	on_data(m, sizeof(m), np->server[0], so_time_us());
}

static void test_ping_of_game(void)
{
	s32 f;
	connect_to("ONE#1");
	selections();
	so_np_start_game();
	CHECK_INT(so_np_ping_mid()->mid, 0);
	for (f = 1; f <= 20; f++)
		pad_acked(f, f == 20 ? 300000 : 76000);
	CHECK_INT(so_np_ping_us(0), 300000);
	CHECK_INT(so_np_ping_mid()->mid, 76000);
	CHECK_INT(so_np_ping_mid()->game, 20);
	/* a rematch: the last game's ping until its own come, and none counted yet */
	selections();
	so_np_start_game();
	CHECK_INT(so_np_ping_mid()->mid, 76000);
	CHECK_INT(so_np_ping_mid()->game, 0);
	/* another opponent: not measured */
	connect_to("TWO#2");
	CHECK_INT(so_np_ping_mid()->mid, 0);
	so_np_stop();
}

/* The network thread for `ms`, a tick each 10 ms */
static void ticks(u32 ms)
{
	for (; ms; ms -= 10) {
		test_advance_us(10000);
		so_np_poll();
	}
}

static void pad_ack(s32 frame)
{
	u8 m[6] = { MSG_PAD_ACK };
	so_put_u32(m + 1, (u32)frame);
	m[5] = 1;
	on_data(m, sizeof(m), np->server[0], so_time_us());
}

/* A slow load: the opponent, whose game has started, gets one empty pad after 5 s, sent again until it acks it */
/* A pad sent from the main thread is, byte for byte, what ENet would have been given, in the datagram it would have made. */
static void test_pad_now(void)
{
	SoLocalPad pad;
	static u8 usual[256];
	u32 len;
	int i;
	connect_to("ONE#1");
	selections();
	np->status = SO_NP_CONNECTED;
	np->server[0]->state = ENET_PEER_STATE_CONNECTED;
	np->server[0]->outgoingPeerID = 3;
	np->server[0]->outgoingSessionID = 2;
	np->server[0]->outgoingUnsequencedGroup = 0x1FE;
	memset(&pad, 0, sizeof(pad));
	pad.frame = 1;
	CHECK_INT(so_np_send_pad_now(&pad), 0);	/* a game's first goes the usual way */
	so_np_send_pad(&pad);
	pad.frame = 2;
	CHECK_INT(so_np_send_pad_now(&pad), 0);	/* nothing known of the opponent's connection yet */
	so_np_send_pad(&pad);
	ack_of(1);
	pad_ack(1);
	CHECK_INT(fa.on, 1);
	for (i = 0; i < SO_PAD_SIZE; i++)
		pad.pad[i] = (u8)(0x31 + i);
	pad.frame = 3;
	pad.checksum_frame = 1;
	pad.checksum = 0x12345678;
	host_mutex_taken = 1;
	CHECK_INT(so_np_send_pad_now(&pad), 0);	/* (a lock is another thread's) */
	host_mutex_taken = 0;
	now_full = 1;
	CHECK_INT(so_np_send_pad_now(&pad), 0);	/* (no room) */
	now_full = 0;
	CHECK_INT(np->last_pad.frame, 2);	/* and none of these has taken it */
	CHECK_INT(so_np_send_pad_now(&pad), 1);
	CHECK_INT(np->last_frame[0], 3);
	CHECK_INT(np->server[0]->outgoingUnsequencedGroup, 0x1FF);
	so_np_send_pad(NULL);	/* the same pads, by ENet */
	len = (u32)packet.dataLength;
	memcpy(usual, packet_data, len);
	CHECK_INT(usual[0], MSG_PAD);
	CHECK_INT(now_len, len + 10);
	CHECK_INT(memcmp(now_data + 10, usual, len), 0);
	CHECK_INT(now_data[0] << 8 | now_data[1], 2 << ENET_PROTOCOL_HEADER_SESSION_SHIFT | 3);
	CHECK_INT(now_data[2], ENET_PROTOCOL_COMMAND_SEND_UNSEQUENCED | ENET_PROTOCOL_COMMAND_FLAG_UNSEQUENCED);
	CHECK_INT(now_data[3], 1);
	CHECK_INT(now_data[4] | now_data[5], 0);
	CHECK_INT(now_data[6] << 8 | now_data[7], 0x1FF);
	CHECK_INT(now_data[8] << 8 | now_data[9], (int)len);
	CHECK(now_addr == np->server[0]->address.host && now_port == np->server[0]->address.port);
	/* an ack held for the pad goes in its datagram, a command of its own */
	{
		u8 d[UNSEQ_HEAD + 14 + SO_PAD_SIZE] = { 0 };
		const u8 *a;
		d[0] = (u8)(fa.in_header >> 8);
		d[1] = (u8)fa.in_header;
		d[2] = ENET_PROTOCOL_COMMAND_SEND_UNSEQUENCED | ENET_PROTOCOL_COMMAND_FLAG_UNSEQUENCED;
		d[3] = 1;
		d[9] = 14 + so_pad_wire;
		d[10] = MSG_PAD;
		so_put_u32(d + 11, 2);
		d[15] = 1;
		fast_ack_hook(d, UNSEQ_HEAD + 14 + so_pad_wire, fa.addr, fa.port);
		CHECK_INT(urgent_len, ACK_SIZE);
		CHECK_INT(fa.acked, 2);
		pad.frame = 4;
		CHECK_INT(so_np_send_pad_now(&pad), 1);
		len = UNSEQ_HEAD + (u32)(now_data[8] << 8 | now_data[9]);
		CHECK_INT(now_len, len + ACK_SIZE - 2);
		a = now_data + len;
		CHECK_INT(a[0], ENET_PROTOCOL_COMMAND_SEND_UNSEQUENCED | ENET_PROTOCOL_COMMAND_FLAG_UNSEQUENCED);
		CHECK_INT(a[1], 2);
		CHECK_INT(a[6] << 8 | a[7], 6);
		CHECK_INT(a[8], MSG_PAD_ACK);
		CHECK_INT((s32)so_get_u32(a + 9), 2);
		CHECK_INT(a[13], 0);
		CHECK_INT(a[4] << 8 | a[5], (now_data[6] << 8 | now_data[7]) - 1);	/* (its group is the one before) */
		/* the same datagram again, late, or one of a group ENet has had: not looked at, whatever its frame */
		so_put_u32(d + 11, 3);
		d[7] = 5;
		np->server[0]->unsequencedWindow[0] |= 1 << 5;
		fast_ack_hook(d, UNSEQ_HEAD + 14 + so_pad_wire, fa.addr, fa.port);
		CHECK_INT(fa.acked, 2);
		CHECK_INT(urgent_len, 0);
		np->server[0]->incomingUnsequencedGroup = 1024;
		CHECK_INT(group_new(np->server[0], 1023), 0);	/* the block before */
		CHECK_INT(group_new(np->server[0], 1024 + 6), 1);
		CHECK_INT(group_new(np->server[0], 2048), 1);
		np->server[0]->incomingUnsequencedGroup = 0xFC00;
		CHECK_INT(group_new(np->server[0], 3), 1);	/* (the count comes round) */
		np->server[0]->incomingUnsequencedGroup = 0;
		np->server[0]->unsequencedWindow[0] = 0;
		d[7] = 6;
		fast_ack_hook(d, UNSEQ_HEAD + 14 + so_pad_wire, fa.addr, fa.port);
		CHECK_INT(fa.acked, 3);
		urgent_len = 0;
	}
	pad.frame = 6;
	CHECK_INT(so_np_send_pad_now(&pad), 0);	/* a frame skipped: filled the usual way */
	pad.frame = 4;
	CHECK_INT(so_np_send_pad_now(&pad), 0);	/* one sent already */
	pad.frame = 5;
	np->server[0]->state = ENET_PEER_STATE_DISCONNECTED;
	CHECK_INT(so_np_send_pad_now(&pad), 0);
	so_np_stop();
}

static void test_wait_pads(void)
{
	SoLocalPad pad;
	int game;
	s32 f;
	connect_to("ONE#1");
	np->status = SO_NP_CONNECTED;
	for (game = 0; game < 2; game++) {
		selections();
		pads_sent = 0;
		ticks(20000);
		CHECK_INT(pads_sent, 0);	/* (its game has not started) */
		for (f = 1; f <= 8; f++)
			ack_of(f);
		so_np_poll();	/* (twice in one ms) */
		so_np_poll();
		CHECK_INT(pads_sent, 0);
		ticks(4900);
		CHECK_INT(pads_sent, 0);	/* (a load as any other) */
		ticks(300);
		CHECK(pads_sent >= 1);
		CHECK_INT(pad_sent, 1);
		ticks(1000);
		CHECK(pads_sent >= 8);	/* (not acked yet) */
		pad_ack(1);
		pads_sent = 0;
		ticks(20000);
		CHECK_INT(pads_sent, 0);	/* (no second) */
		/* the game's first poll: from there its own pads, after those */
		so_np_start_game();
		CHECK_INT(so_np_frozen_pads_sent(2), 1);
		pads_sent = 0;
		ticks(20000);
		CHECK_INT(pads_sent, 0);
		memset(&pad, 0, sizeof(pad));
		pad.frame = 2;
		so_np_send_pad(&pad);
		CHECK_INT(pad_sent, pad.frame);
		CHECK_INT(np->pad_gaps, 0);
		pad_ack(pad.frame);
	}
	/* three opponents: the second is the first to wait, and one that has left is not sent for */
	selections();
	np->remote_count = 3;
	np->player_active[so_np_remote_player_idx(1)] = np->player_active[so_np_remote_player_idx(2)] = 1;
	so_remote_pads_reset(&np->remote_pads[1]);
	so_remote_pads_reset(&np->remote_pads[2]);
	pads_sent = 0;
	ticks(20000);
	CHECK_INT(pads_sent, 0);
	np->remote_pads[1].head_frame = 7;
	ticks(4900);
	CHECK_INT(pads_sent, 0);
	ticks(300);
	CHECK(pads_sent >= 1);
	CHECK_INT(np->frozen_head, 1);
	np->last_acked[0] = np->last_acked[1] = 1;
	pads_sent = 0;
	ticks(1000);
	CHECK(pads_sent >= 8);	/* (the third has not acked it) */
	np->player_active[so_np_remote_player_idx(2)] = 0;
	pads_sent = 0;
	ticks(3000);
	CHECK_INT(pads_sent, 0);
	ticks(1200);	/* (5 s on: one more, and no third) */
	CHECK_INT(np->frozen_head, 2);
	np->last_acked[0] = np->last_acked[1] = 2;
	pads_sent = 0;
	ticks(20000);
	CHECK_INT(pads_sent, 0);
	np->remote_count = 1;
	so_np_stop();
}

void test_netplay(void)
{
	static u8 arena[65536] __attribute__((aligned(32)));
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	test_set_time_us(1000000);
	CHECK_INT(so_np_init(), 0);
	test_ack_back();
	test_ping_of_game();
	test_wait_pads();
	test_pad_now();
}
