/* The USB LAN path of the kernel (MOCK_CHIP=ax: the ASIX driver; ax772d: the
 * ASIX native-mode one with an AX88772D; rtl8156: the RTL8156 one; else the
 * Realtek one; MOCK_CHIP=bad: a handoff naming no driver), end to end, on a real network
 * (a TAP device, Linux's stack on the other side), through SlippWii's own
 * net.c, so_socket.c and so_tcp.c. Build and run: run.sh */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include "global.h"
#include "string.h"
#include "net.h"
#include "../common/include/RtlNet.h"
#include "rtlnet/rtlk.h"
#include "slippi_online/so_platform.h"
#include "slippi_online/so_alloc.h"
#include "slippi_online/so_socket.h"
#include "slippi_online/so_tcp.h"

int tap_open(const char *name);
int host_tcp_echo(int port);
int host_udp_echo(int port);
int host_tcp_exchange(unsigned ip, int port, const char *msg, char *out, int out_size);
int host_tcp_exchange_all(unsigned ip, int port, const char *msg, char *out, int out_size);
int host_bcast_listen(int port);
int host_bcast_take(char *out, int out_size, int timeout_ms);
extern s32 top_fd;
extern volatile u32 mock_rx_transfers, mock_rx_frames, mock_tx_frames, mock_aggregated, mock_bad_tx;
extern int host_log_echo;
extern volatile int mock_speed;
extern volatile u16 mock_ax_msr;
extern volatile u8 mock_ax_bulk[5];
extern volatile u32 mock_ax_programs, mock_ax_dummies;
extern volatile u8 mock_axmac[256];
extern volatile u32 mock_772d_dropped, mock_8156_programs;
extern volatile u8 mock_8156_pla[8];
static int ax, bad, ax772d, r8156;

static int failures;
#define CHECK(c, ...) do { if (c) { printf("  ok: "); printf(__VA_ARGS__); printf("\n"); } \
	else { printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } fflush(stdout); } while (0)

static void *map_at(u32 addr, u32 size)
{
	void *p = mmap((void *)addr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	if (p != (void *)addr) {
		printf("FAIL: can't map %08x\n", addr);
		exit(1);
	}
	return p;
}

/* The loader's part: the handoff and the code blob's first words */
static void fake_loader(void)
{
	RtlNetHandoff *h = (RtlNetHandoff *)map_at(RTLNET_HANDOFF_ARM & ~0xFFF, 0x1000) + 0;
	u32 *code = (u32 *)map_at(RTLNET_CODE_ARM, RTLNET_CODE_SIZE), sum = 0, i;
	static const u8 mac[6] = { 0x02, 0x57, 0x11, 0x22, 0x33, 0x44 };
	map_at(RTLNET_HEAP_ARM, RTLNET_HEAP_SIZE);
	h = (RtlNetHandoff *)RTLNET_HANDOFF_ARM;
	for (i = 0; i < 64; i++)
		code[i] = i == 0 ? RTLNET_CODE_MAGIC : i * 0x01010101u;
	for (i = 0; i < 64; i++)
		sum += code[i];
	memset(h, 0, sizeof(*h));
	h->version = RTLNET_HANDOFF_VERSION;
	h->device_id = 0x1234;
	h->ep_in = 0x81;
	h->ep_out = 0x02;
	h->ep_out_mps = 512;
	if (ax772d) {
		h->driver = RTLNET_DRIVER_AX88179A;
		h->vid = 0x0b95;
		h->pid = 0x1790;
		h->chip = RTLNET_CHIP_AX88772D;
		h->chip_version = 0x0300;
		h->rx_bufsz = 0x4000;
		strcpy(h->note, "AX88772D/E set up, 0 register errors");
	} else if (r8156) {
		h->driver = RTLNET_DRIVER_RTL8156;
		h->vid = 0x0bda;
		h->pid = 0x8156;
		h->chip = RTLNET_CHIP_8156B;
		h->chip_version = 0x7410;
		h->rx_bufsz = 0x8000;	/* (more than the kernel reads: it must read 16 KB) */
		strcpy(h->note, "RTL8156B set up, 0 register errors");
	} else if (ax) {
		h->driver = RTLNET_DRIVER_AX88179;
		h->vid = 0x0b95;
		h->pid = 0x1790;
		h->chip = RTLNET_CHIP_AX88179;
		h->chip_version = 0x0100;
		h->rx_bufsz = 0x4000;
		strcpy(h->note, "AX88179 set up, 0 register errors");
	} else {
		h->driver = bad ? 9 : RTLNET_DRIVER_RTL815X;
		h->vid = 0x0bda;
		h->pid = 0x8153;
		h->chip = RTLNET_CHIP_8153;
		h->chip_version = 0x5c20;
		h->rx_bufsz = 0x4000;
		strcpy(h->note, "RTL8153 set up, 0 register errors");
	}
	memcpy(h->mac, mac, 6);
	h->code_size = 256;
	h->code_sum = sum;
	h->magic = RTLNET_HANDOFF_MAGIC;
}

/* ---- the console mirroring's server role (net.c's wrappers, as SlippiNetwork.c) ---- */
static volatile int server_state;	/* 1 listening, 2 done, -1 failed */
static char server_got[64];
/* A replay message as big as SlippiNetwork.c sends (up to MAX_TX_SIZE, 25000, plus its header),
 * in one sendto() whose count it doesn't look at: a blocking send must queue it all */
static u8 big_msg[30000];
static volatile s32 big_sent;
static u32 server_thread(void *unused)
{
	struct sockaddr_in a;
	struct pollsd pd;
	s32 s, c, n;
	u32 one = 1;
	(void)unused;
	s = socket(top_fd, AF_INET, SOCK_STREAM, IPPROTO_IP);
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = 51441;
	a.sin_addr.s_addr = INADDR_ANY;
	if (s < 0 || bind(top_fd, s, (struct sockaddr *)&a) < 0 || listen(top_fd, s, 1) < 0) {
		server_state = -1;
		return 0;
	}
	server_state = 1;
	c = accept(top_fd, s);
	if (c < 0) {
		server_state = -1;
		return 0;
	}
	setsockopt(top_fd, c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	pd.socket = c;
	pd.events = POLLIN;
	pd.revents = 0;
	n = poll(top_fd, &pd, 1, 3000);
	if (n != 1 || !(pd.revents & POLLIN)) {
		server_state = -1;
		return 0;
	}
	n = recvfrom(top_fd, c, server_got, sizeof(server_got) - 1, 0);
	if (n > 0)
		server_got[n] = 0;
	sendto(top_fd, c, "mirror-hello", 12, 0);
	big_sent = sendto(top_fd, c, big_msg, sizeof(big_msg), 0);
	close(top_fd, c);
	close(top_fd, s);
	server_state = 2;
	return 0;
}

int main(void)
{
	u32 ip = 0, addr = 0, start;
	int i, r;
	static u8 arena[0x80000] __attribute__((aligned(32)));
	static u8 out[70000], back[70000];
	char reply[128];

	host_log_echo = getenv("QUIET") ? 0 : 1;
	ax = getenv("MOCK_CHIP") && !strcmp(getenv("MOCK_CHIP"), "ax");
	ax772d = getenv("MOCK_CHIP") && !strcmp(getenv("MOCK_CHIP"), "ax772d");
	r8156 = getenv("MOCK_CHIP") && !strcmp(getenv("MOCK_CHIP"), "rtl8156");
	bad = getenv("MOCK_CHIP") && !strcmp(getenv("MOCK_CHIP"), "bad");
	printf("### the %s\n", ax ? "ASIX AX88179 driver" : ax772d ? "ASIX AX88772D (native mode) driver" : r8156 ? "Realtek RTL8156 driver" :
	       bad ? "handoff with an unknown driver" : "Realtek RTL815x driver");
	if (bad) {
		fake_loader();
		CHECK(rtlnet_present() == 0, "a handoff naming a driver this kernel lacks is refused (IOS's network is used)");
		printf("\n%s (%d failures)\n", failures ? "FAILED" : "ALL PASSED", failures);
		fflush(stdout);
		_exit(failures ? 1 : 0);
	}
	if (tap_open("rtltap0") < 0 || host_tcp_echo(9000) < 0 || host_udp_echo(9001) < 0 || host_bcast_listen(20582) < 0) {
		printf("FAIL: host setup\n");
		return 1;
	}
	fake_loader();
	so_alloc_init(arena, sizeof(arena));

	printf("== start\n");
	CHECK(rtlnet_present() == 1, "the loader's handoff and code are recognised");
	NCDInit();
	CHECK(top_fd == RTLNET_TOP_FD, "NCDInit leaves IOS's network alone (top_fd %x)", (unsigned)top_fd);
	CHECK(rtlk_start() == 0, "rtlk_start");
	{
		u32 link, flags;
		u8 raw[3];
		int got = so_net_link(&link, &flags, raw);
		CHECK(!so_net_is_wifi(got, link, flags), "so_net_link says wired (got %d, link %u, flags %02x)", got, link, flags);
	}

	printf("== DHCP\n");
	for (start = so_time_ms(); !(ip = so_local_ip()) && so_time_ms() - start < 20000; )
		so_sleep_us(100000);
	CHECK(ip && (ip >> 8) == 0x0A4D00, "an address from DHCP: %u.%u.%u.%u (%u ms)", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255,
	      so_time_ms() - start);
	if (!ip)
		return 1;
	if (ax) {
		static const u8 b100[5] = { 7, 0xae, 0x07, 0x0c, 0xff };
		CHECK(mock_ax_msr == (0x0100 | 0x0200 | 0x0002 | 0x0030) && !memcmp((const void *)mock_ax_bulk, b100, 5) && mock_ax_programs == 1,
		      "ASIX: medium %04x for 100 Mbps full duplex with pause, its RX aggregation, programmed once (%u)", mock_ax_msr, mock_ax_programs);
	}
	if (ax772d) {
		static const u8 b100[5] = { 5, 0xC0, 0x04, 0x06, 0x0F };
		volatile u8 *m = mock_axmac;
		CHECK(mock_ax_msr == (0x0100 | 0x0002 | 0x0030) && !memcmp((const void *)mock_ax_bulk, b100, 5) && mock_ax_programs == 1,
		      "AX88772D: medium %04x for 100 Mbps full duplex with pause, its RX aggregation, programmed once (%u)", mock_ax_msr, mock_ax_programs);
		CHECK(m[0x0b] == 0xaa && m[0x0c] == 0 && m[0xb7] == 3 && m[0x6d] == 0x78 && m[0x6e] == 0x70 && m[0x6f] == 0 && m[0xc0] == 0x40 &&
		      m[0xb5] == 0xa5 && m[0x54] == 0x10 && m[0x55] == 0x04 && m[0x0d] == 0 && m[0xf9] == 7 && m[0xb8] == 0x29 && m[0x0e] == 0,
		      "AX88772D: the rest of Linux's link-up programming");
	}
	if (r8156) {
		CHECK((mock_8156_pla[3] & 0x0c) == 0x0c && !(mock_8156_pla[6] & 0x40) && mock_8156_programs == 1,
		      "RTL8156: RX/TX on, MAC_PWR_CTRL4 bit 6 clear for 2.5G, set once (%u)", mock_8156_programs);
		CHECK(rtlk_link_up(), "RTL8156: the link is up");
	}

	printf("== DNS\n");
	r = so_resolve("mm.slippwii.test", &addr);
	CHECK(r == 0 && addr == 0x0A4D0001, "so_resolve(mm.slippwii.test) -> %08x (%d)", addr, r);
	r = so_resolve("does-not-exist.slippwii.test", &addr);
	CHECK(r < 0, "an unknown name fails (%d)", r);

	printf("== TCP (so_tcp, as matchmaking's connection)\n");
	r = so_tcp_open(0x0A4D0001, 9000, 5000, NULL);
	CHECK(r == 0, "so_tcp_open to 10.77.0.1:9000 (%d)", r);
	for (i = 0; i < (int)sizeof(out); i++)
		out[i] = (u8)(i * 7 + 3);
	r = so_tcp_send(out, sizeof(out), 10000);
	CHECK(r == (int)sizeof(out), "so_tcp_send of %u bytes (%d)", (unsigned)sizeof(out), r);
	{
		u32 got = 0;
		for (start = so_time_ms(); got < sizeof(back) && so_time_ms() - start < 10000; ) {
			r = so_tcp_recv(back + got, sizeof(back) - got, 1000);
			if (r < 0)
				break;
			got += (u32)r;
		}
		CHECK(got == sizeof(back) && !memcmp(out, back, sizeof(back)), "the echo came back whole (%u bytes)", got);
	}
	so_tcp_close();
	r = so_tcp_open(0x0A4D0001, 9999, 3000, NULL);
	CHECK(r < 0, "a closed port is refused (%d)", r);

	printf("== UDP (so_socket, as netplay)\n");
	CHECK(so_socket_init() == 0, "so_socket_init");
	{
		static SoEvent wake;	/* as the client does: so_socket_wait sleeps on it */
		so_event_init(&wake);
		so_socket_set_wake(&wake);
	}
	r = so_socket_open(51442);
	CHECK(r == 0, "so_socket_open(51442) (%d)", r);
	{
		/* a burst, read as it comes back (as the game's loop does) */
		int sent = 0, received = 0, good = 0;
		SoSocketStats ss;
		u32 tx0 = mock_tx_frames, rx0 = mock_rx_frames;
		for (i = 0; i < 200 || (received < sent && i < 2000); i++) {
			u8 buf[256];
			u32 from;
			u16 port;
			u64 at;
			int n;
			if (i < 200) {
				u8 msg[64];
				memset(msg, i, sizeof(msg));
				if (so_socket_send(0x0A4D0001, 9001, msg, sizeof(msg)) >= 0)
					sent++;
				so_sleep_us(1000);	/* 1000 a second: netplay sends a few a frame */
			} else {
				so_socket_wait(5000);
			}
			while ((n = so_socket_receive(&from, &port, buf, sizeof(buf), &at)) > 0) {
				received++;
				if (n == 64 && from == 0x0A4D0001 && port == 9001 && buf[0] == buf[63])
					good++;
			}
		}
		{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); fprintf(stderr, "%5ld.%03ld burst loop ends\n", (long)(t.tv_sec % 100000), t.tv_nsec / 1000000); }
		so_socket_stats_peek(&ss);
		printf("    so_socket: sent %u dropped %u errors %u | received %u dropped %u errors %u | adapter tx %u rx %u\n",
		       ss.sent, ss.send_dropped, ss.send_errors, ss.received, ss.receive_dropped, ss.receive_errors, mock_tx_frames - tx0, mock_rx_frames - rx0);
		CHECK(sent == 200 && received == sent && good == received,
		      "200 datagrams out at 1 ms apart, %d echoed back intact (%d sent, %d received, %u dropped by so_socket's ring)",
		      good, sent, received, (unsigned)ss.receive_dropped);
	}
	{
		/* round trips, one at a time: the latency the path adds */
		u64 total = 0, worst = 0;
		int done = 0;
		for (i = 0; i < 50; i++) {
			u8 msg[32] = { 0xAB }, buf[64];
			u32 from;
			u16 port;
			u64 at, t0 = so_time_us();
			so_socket_send(0x0A4D0001, 9001, msg, sizeof(msg));
			for (;;) {
				int n = so_socket_receive(&from, &port, buf, sizeof(buf), &at);
				if (n > 0) {
					u64 rtt = so_time_us() - t0;
					total += rtt;
					if (rtt > worst)
						worst = rtt;
					done++;
					break;
				}
				if (so_time_us() - t0 > 1000000)
					break;
				so_socket_wait(2000);
			}
		}
		CHECK(done == 50, "50 ping-pongs: average %llu us, worst %llu us (under QEMU)", done ? total / done : 0, worst);
	}
	so_socket_close();

	printf("== TCP server (net.c, as console mirroring)\n");
	for (i = 0; i < (int)sizeof(big_msg); i++)
		big_msg[i] = (u8)(i * 7 + 3);
	so_thread_start(server_thread, NULL, NULL, 0, 0x40);
	for (start = so_time_ms(); !server_state && so_time_ms() - start < 2000; )
		so_sleep_us(10000);
	CHECK(server_state == 1, "listening on 51441");
	{
		static char all[12 + sizeof(big_msg) + 16];
		r = host_tcp_exchange_all(ip, 51441, "launcher-hello", all, sizeof(all));
		for (start = so_time_ms(); server_state == 1 && so_time_ms() - start < 3000; )
			so_sleep_us(10000);
		memcpy(reply, all, 12);
		reply[12] = 0;
		CHECK(r >= 12 && !strcmp(reply, "mirror-hello") && !strcmp(server_got, "launcher-hello") && server_state == 2,
		      "a PC connected; poll, recvfrom and sendto worked (got \"%s\", sent \"%s\")", server_got, reply);
		CHECK(big_sent == (s32)sizeof(big_msg) && r == 12 + (int)sizeof(big_msg) && !memcmp(all + 12, big_msg, sizeof(big_msg)),
		      "one blocking sendto() of %u bytes sends them all, as IOS's does (it returned %d; the PC got %d of %u)",
		      (unsigned)sizeof(big_msg), (int)big_sent, r - 12, (unsigned)sizeof(big_msg));
	}

	printf("== broadcast (net.c, as the LAN discovery)\n");
	{
		struct sockaddr_in a;
		s32 s = socket(top_fd, AF_INET, SOCK_DGRAM, IPPROTO_IP);
		memset(&a, 0, sizeof(a));
		a.sin_family = AF_INET;
		a.sin_port = 20582;
		a.sin_addr.s_addr = 0xFFFFFFFF;
		r = connect(top_fd, s, (struct sockaddr *)&a);
		sendto(top_fd, s, "SLIP_READY", 10, 0);
		r = host_bcast_take(reply, sizeof(reply), 2000);
		CHECK(r == 10 && !strcmp(reply, "SLIP_READY"), "a broadcast reached the LAN (%d bytes)", r);
		close(top_fd, s);
	}

	printf("== cable out and back in\n");
	{
		extern volatile int mock_link;
		mock_link = 0;
		for (start = so_time_ms(); rtlk_link_up() && so_time_ms() - start < 3000; )
			so_sleep_us(50000);
		CHECK(!rtlk_link_up(), "the link goes down");
		r = so_tcp_open(0x0A4D0001, 9000, 2000, NULL);
		CHECK(r < 0, "a connection fails while it's down (%d)", r);
		if (ax || r8156)
			mock_speed = 1000;	/* plugged into a gigabit switch this time */
		if (ax772d)
			mock_speed = 10;	/* or a 10 Mbps hub */
		mock_link = 1;
		for (start = so_time_ms(); !rtlk_link_up() && so_time_ms() - start < 3000; )
			so_sleep_us(50000);
		CHECK(rtlk_link_up(), "and comes back");
		for (start = so_time_ms(); !(ip = so_local_ip()) && so_time_ms() - start < 15000; )
			so_sleep_us(100000);
		r = so_tcp_open(0x0A4D0001, 9000, 5000, NULL);
		CHECK(ip && r == 0, "with an address again (%u.%u.%u.%u) and a working connection (%d)", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255, r);
		so_tcp_close();
		if (ax) {
			static const u8 b1000hs[5] = { 7, 0x20, 0x03, 0x0c, 0xff };
			CHECK(mock_ax_msr == (0x0100 | 0x0001 | 0x0008 | 0x0002 | 0x0030) && !memcmp((const void *)mock_ax_bulk, b1000hs, 5) && mock_ax_programs == 2,
			      "ASIX: reprogrammed for the new link, 1000 Mbps on USB 2 (medium %04x, %u times)", mock_ax_msr, mock_ax_programs);
		}
		if (ax772d) {
			static const u8 b10[5] = { 7, 0x00, 0x00, 0x03, 0x3F };
			volatile u8 *m = mock_axmac;
			CHECK(mock_ax_msr == (0x0100 | 0x0002) && !memcmp((const void *)mock_ax_bulk, b10, 5) && mock_ax_programs == 2 &&
			      m[0x6d] == 0xfa && m[0x6e] == 0x70 && m[0x6f] == 0xff && m[0xc0] == 0xfa && m[0x0b] == 0xaa && m[0xb7] == 3,
			      "AX88772D: reprogrammed for the new link, 10 Mbps full, no pause (medium %04x, %u times)", mock_ax_msr, mock_ax_programs);
		}
		if (r8156)
			CHECK((mock_8156_pla[6] & 0x40) && mock_8156_programs == 2, "RTL8156: MAC_PWR_CTRL4 bit 6 set for 1000 Mbps (%u)", mock_8156_programs);
	}

	printf("== the adapter\n");
	CHECK(mock_bad_tx == 0, "every TX descriptor well formed (%u frames sent)", mock_tx_frames);
	CHECK(mock_rx_frames > 0, "%u frames received in %u transfers (%u of them aggregated)", mock_rx_frames, mock_rx_transfers, mock_aggregated);
	if (ax)
		CHECK(mock_ax_dummies > 0, "newer firmware's dummy headers were in the mix (%u)", mock_ax_dummies);
	if (ax772d) {
		CHECK(mock_772d_dropped > 0, "frames the chip marked to drop were in the mix (%u; drvtest checks they are skipped)", mock_772d_dropped);
	}

	printf("\n%s (%d failures)\n", failures ? "FAILED" : "ALL PASSED", failures);
	fflush(stdout);
	_exit(failures ? 1 : 0);
}
