/* kernel/rtlnet/rtlk.c
 * The Realtek USB LAN adapter's runtime in the kernel, and lwIP on it.
 *
 * The loader has already found the adapter and programmed the chip
 * (loader/source/rtlnet/), and handed its IOS device id, endpoints and MAC
 * address over (common/include/RtlNet.h). Here:
 *   - a receive thread keeps a bulk-IN read pending; each transfer holds one
 *     or more frames, each after a 24-byte descriptor (RTL815x's format), and
 *     they go to lwIP at once, on that thread;
 *   - lwIP's link output writes a frame after an 8-byte descriptor with a
 *     bulk-OUT transfer, on whichever thread lwIP sends from;
 *   - a timer thread runs lwIP's timers and reads the link state from the
 *     PHY every half second (DHCP starts when the cable is in).
 * Every lwIP call is made holding rtlk_lock(). The chip's descriptor
 * formats are FreeBSD's if_ure driver's (BSD licence, Kevin Lo), as in the
 * loader's copy of the driver. */
#define SO_FILE_ID "rtlnet"
#include "global.h"
#include "string.h"
#include "usb.h"
#include "syscalls.h"
#include "slippi_online/so_platform.h"
#include "../common/include/RtlNet.h"
#include "rtlnet/rtlk.h"

#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/timeouts.h"
#include "lwip/etharp.h"
#include "netif/ethernet.h"

/* The blob's first words (kernel.ld puts this section first): the loader
 * copies the blob only if it starts with RTLNET_CODE_MAGIC. */
const u32 rtlnet_header[4] __attribute__((section(".rtlnet_header"), used)) = {
	RTLNET_CODE_MAGIC, RTLNET_HANDOFF_VERSION, 0, 0
};

#define RXPKT_HDR_LEN       24
#define TXPKT_HDR_LEN       8
#define RXPKT_LEN_MASK      0x7fff
#define RXPKT_ALIGN         8
#define TXPKT_TX_FS         0x80000000u
#define TXPKT_TX_LS         0x40000000u
#define ETHER_HDR_LEN       14
#define ETHER_CRC_LEN       4
#define MAX_FRAME           1536

#define PLA_PHYSTATUS       0xe908
#define MCU_TYPE_PLA        0x0100
#define PHYSTATUS_FDX       0x0001
#define PHYSTATUS_LINK      0x0002
#define PHYSTATUS_10MBPS    0x0004
#define PHYSTATUS_100MBPS   0x0008
#define PHYSTATUS_1000MBPS  0x0010

#define USBV5_SUSPEND_RESUME 16

/* Thread priorities (IOS: higher runs first). Received frames are handled
 * on the receive thread, above the kernel's main thread (0x50) and Slippi
 * Online's socket threads (0x40), so a datagram reaches its socket at once;
 * the timers only need to run now and then. */
#define RX_PRIORITY         0x58
#define TIMER_PRIORITY      0x48
#define STACK_SIZE          0x1000

static struct {
	s32 fd;
	u8 ep_in, ep_out;
	u16 ep_out_mps;
	u16 rx_bufsz;
	u8 mac[6];
} dev;

static struct netif netif;
static SoMutex lock;
static volatile int running;
static volatile int link_up, link_speed, link_fdx;
static u32 last_ip;
static u8 *rx_buf;	/* RTLNET_HEAP_ARM: the adapter's aggregate, 32-byte aligned */
static u8 tx_buf[TXPKT_HDR_LEN + MAX_FRAME + 32] __attribute__((aligned(32)));
static u8 ctl_buf[32] __attribute__((aligned(32)));
static u8 rx_stack[STACK_SIZE] __attribute__((aligned(32)));
static u8 timer_stack[STACK_SIZE] __attribute__((aligned(32)));

static struct {
	u32 rx_transfers, rx_frames, rx_dropped, rx_errors;
	u32 tx_frames, tx_errors;
	s32 last_error;
} st;

void rtlk_lock(void) { so_mutex_lock(&lock); }
void rtlk_unlock(void) { so_mutex_unlock(&lock); }
struct netif *rtlk_netif(void) { return &netif; }
int rtlk_running(void) { return running; }
int rtlk_link_up(void) { return link_up; }
unsigned int rtlk_random(void) { return so_random(); }

/* lwIP's clock */
u32_t sys_now(void)
{
	return so_time_ms();
}

static u32 get_le32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }
static void put_le32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

/* The PHY's status register (vendor request 0x05, as the loader's driver):
 * 1 link up, 0 down, < 0 a USB error. */
static int read_link(int *speed, int *fdx)
{
	u16 v;
	s32 r = USB_ReadCtrlMsg(dev.fd, USB_CTRLTYPE_DIR_DEVICE2HOST | USB_CTRLTYPE_TYPE_VENDOR | USB_CTRLTYPE_REC_DEVICE,
	                        USB_REQ_SETADDRESS, PLA_PHYSTATUS & ~3, MCU_TYPE_PLA, 4, ctl_buf);
	if (r < 0) {
		st.last_error = r;
		return r;
	}
	v = (u16)(get_le32(ctl_buf) >> ((PLA_PHYSTATUS & 2) << 3));
	*speed = (v & PHYSTATUS_1000MBPS) ? 1000 : (v & PHYSTATUS_100MBPS) ? 100 : (v & PHYSTATUS_10MBPS) ? 10 : 0;
	*fdx = (v & PHYSTATUS_FDX) ? 1 : 0;
	return (v & PHYSTATUS_LINK) ? 1 : 0;
}

/* ---- receive --------------------------------------------------------------- */

static void rx_frame(const u8 *frame, u32 len)
{
	struct pbuf *p;
	if (len > MAX_FRAME) {
		st.rx_errors++;
		return;
	}
	p = pbuf_alloc(PBUF_RAW, (u16_t)(len + ETH_PAD_SIZE), PBUF_POOL);
	if (!p) {
		st.rx_dropped++;
		return;
	}
	pbuf_take_at(p, frame, (u16_t)len, ETH_PAD_SIZE);
	if (netif.input(p, &netif) != ERR_OK)
		pbuf_free(p);
	st.rx_frames++;
}

/* One transfer: frames, each after a 24-byte descriptor whose length counts
 * the CRC, padded to 8 bytes. A bad length leaves the rest unreadable. */
static void rx_parse(const u8 *buf, int actlen)
{
	int off = 0;
	while (actlen > 0) {
		u32 len;
		if (actlen < RXPKT_HDR_LEN) {
			st.rx_errors++;
			return;
		}
		len = get_le32(buf + off) & RXPKT_LEN_MASK;
		off += RXPKT_HDR_LEN;
		actlen -= RXPKT_HDR_LEN;
		if (len >= RXPKT_LEN_MASK || (int)len > actlen) {
			st.rx_errors++;
			return;
		}
		if (len >= ETHER_HDR_LEN + ETHER_CRC_LEN)
			rx_frame(buf + off, len - ETHER_CRC_LEN);
		len = (len + RXPKT_ALIGN - 1) & ~(RXPKT_ALIGN - 1);
		off += len;
		actlen -= len;
	}
}

static u32 rx_thread(void *unused)
{
	(void)unused;
	for (;;) {
		s32 r = USB_ReadBlkMsg(dev.fd, dev.ep_in, dev.rx_bufsz, rx_buf);
		if (r < 0) {
			st.rx_errors++;
			st.last_error = r;
			so_sleep_us(20000);
			continue;
		}
		st.rx_transfers++;
		if (r > 0) {
			rtlk_lock();
			rx_parse(rx_buf, r);
			rtlk_unlock();
		}
	}
	return 0;
}

/* ---- transmit ---------------------------------------------------------------- */

static err_t link_output(struct netif *n, struct pbuf *p)
{
	u32 len, total;
	s32 r;
	(void)n;
	if (!link_up)
		return ERR_IF;
	len = p->tot_len - ETH_PAD_SIZE;
	if (len > MAX_FRAME) {
		st.tx_errors++;
		return ERR_BUF;
	}
	pbuf_copy_partial(p, tx_buf + TXPKT_HDR_LEN, (u16_t)len, ETH_PAD_SIZE);
	if (len < 60) {		/* Ethernet's minimum */
		memset(tx_buf + TXPKT_HDR_LEN + len, 0, 60 - len);
		len = 60;
	}
	/* A transfer that is an exact number of packets would need a zero-length
	 * packet to end it: four bytes of padding make it not one. */
	total = TXPKT_HDR_LEN + len;
	if (dev.ep_out_mps && total % dev.ep_out_mps == 0) {
		memset(tx_buf + total, 0, 4);
		len += 4;
		total += 4;
	}
	put_le32(tx_buf, len | TXPKT_TX_FS | TXPKT_TX_LS);
	put_le32(tx_buf + 4, 0);
	r = USB_WriteBlkMsg(dev.fd, dev.ep_out, (u16)total, tx_buf);
	if (r < 0) {
		st.tx_errors++;
		st.last_error = r;
		return ERR_IF;
	}
	st.tx_frames++;
	return ERR_OK;
}

static err_t netif_setup(struct netif *n)
{
	n->name[0] = 'e';
	n->name[1] = 'n';
	n->output = etharp_output;
	n->linkoutput = link_output;
	n->mtu = 1500;
	n->hwaddr_len = ETH_HWADDR_LEN;
	memcpy(n->hwaddr, dev.mac, 6);
	n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
	netif_set_hostname(n, "wii");
	return ERR_OK;
}

/* ---- timers and the link ------------------------------------------------------ */

static void log_address(void)
{
	u32 ip = ip4_addr_get_u32(netif_ip4_addr(&netif));
	if (ip == last_ip)
		return;
	last_ip = ip;
	if (ip)
		so_log("rtlnet: address %u.%u.%u.%u (DHCP)", ip >> 24, (ip >> 16) & 0xff, (ip >> 8) & 0xff, ip & 0xff);
}

static u32 timer_thread(void *unused)
{
	u32 last_link = 0, last_stats = 0;	/* 0: not yet */
	(void)unused;
	for (;;) {
		u32 now = so_time_ms();
		if (now - last_link >= 500 || !last_link) {
			int speed = 0, fdx = 0, up = read_link(&speed, &fdx);
			last_link = now ? now : 1;
			rtlk_lock();
			if (up > 0 && !link_up) {
				link_up = 1;
				link_speed = speed;
				link_fdx = fdx;
				netif_set_link_up(&netif);
				dhcp_start(&netif);
				so_log("rtlnet: link up, %d Mbps %s duplex", speed, fdx ? "full" : "half");
			} else if (up == 0 && link_up) {
				link_up = 0;
				netif_set_link_down(&netif);
				so_log("rtlnet: link down");
			}
			log_address();
			rtlk_unlock();
		}
		/* (the first time a few seconds in: the log file opens after rtlk_start) */
		if (now - last_stats >= (last_stats ? 60000u : 5000u)) {
			const RtlNetHandoff *h = (const RtlNetHandoff *)RTLNET_HANDOFF_ARM;
			if (!last_stats)
				so_log("rtlnet: %04x:%04x chip %u (version %04x), link %s, %d Mbps; loader: %.63s",
				       h->vid, h->pid, h->chip, h->chip_version, link_up ? "up" : "down", link_speed, h->note);
			last_stats = now;
			so_log("rtlnet: rx %u frames in %u transfers (dropped %u, errors %u), tx %u (errors %u), last USB error %d",
			       st.rx_frames, st.rx_transfers, st.rx_dropped, st.rx_errors, st.tx_frames, st.tx_errors, (int)st.last_error);
		}
		rtlk_lock();
		sys_check_timeouts();
		rtlk_unlock();
		so_sleep_us(10000);
	}
	return 0;
}

/* ---- start ----------------------------------------------------------------------- */

int rtlk_start(void)
{
	const RtlNetHandoff *h = (const RtlNetHandoff *)RTLNET_HANDOFF_ARM;
	s32 ven, res, buf[8] __attribute__((aligned(32)));
	ip4_addr_t dns1, dns2;
	int speed = 0, fdx = 0;

	if (running)
		return 0;
	dev.fd = h->device_id;
	dev.ep_in = h->ep_in;
	dev.ep_out = h->ep_out;
	dev.ep_out_mps = h->ep_out_mps ? h->ep_out_mps : 512;
	dev.rx_bufsz = h->rx_bufsz && h->rx_bufsz <= RTLK_RX_BUFFER_SIZE ? h->rx_bufsz : 0x4000;
	memcpy(dev.mac, h->mac, 6);
	so_log("rtlnet: %04x:%04x, chip %u (version %04x), device %08x, endpoints %02x/%02x, loader: %.63s",
	       h->vid, h->pid, h->chip, h->chip_version, (u32)h->device_id, h->ep_in, h->ep_out, h->note);

	if (so_mutex_init(&lock) < 0)
		return -1;
	ven = USB_Initialize();
	if (ven < 0) {
		so_log("rtlnet: /dev/usb/ven would not open (%d)", (int)ven);
		return -2;
	}
	/* The loader's USB shutdown may have suspended the adapter. */
	memset(buf, 0, sizeof(buf));
	buf[0] = dev.fd;
	buf[2] = 1;
	res = IOS_Ioctl(ven, USBV5_SUSPEND_RESUME, buf, 32, NULL, 0);
	if (read_link(&speed, &fdx) < 0) {
		so_log("rtlnet: the adapter does not answer (resume %d, USB error %d)", (int)res, (int)st.last_error);
		return -3;
	}

	rx_buf = (u8 *)RTLNET_HEAP_ARM;
	lwip_init();
	IP4_ADDR(&dns1, 1, 1, 1, 1);	/* until DHCP names the network's own */
	IP4_ADDR(&dns2, 8, 8, 8, 8);
	dns_setserver(0, &dns1);
	dns_setserver(1, &dns2);
	if (!netif_add(&netif, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4, NULL, netif_setup, ethernet_input)) {
		so_log("rtlnet: netif_add failed");
		return -4;
	}
	netif_set_default(&netif);
	netif_set_up(&netif);
	if (rtlk_sock_init() < 0)
		return -5;

	running = 1;
	if (so_thread_start(rx_thread, NULL, rx_stack + STACK_SIZE, STACK_SIZE, RX_PRIORITY) < 0 ||
	    so_thread_start(timer_thread, NULL, timer_stack + STACK_SIZE, STACK_SIZE, TIMER_PRIORITY) < 0) {
		so_log("rtlnet: threads would not start");
		running = 0;
		return -6;
	}
	so_log("rtlnet: started (link %s)", speed ? "up" : "not up yet");
	return 0;
}

/* lwIP's lwip_itoa needs it; kernel/string.c has none */
void *memmove(void *dst, const void *src, size_t n)
{
	u8 *d = (u8 *)dst;
	const u8 *s = (const u8 *)src;
	if (d < s)
		while (n--)
			*d++ = *s++;
	else
		while (n--)
			d[n] = s[n];
	return dst;
}
