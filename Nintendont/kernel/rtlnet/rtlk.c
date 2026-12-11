/* kernel/rtlnet/rtlk.c
 * The USB LAN adapter's runtime in the kernel, and lwIP on it.
 *
 * The loader has already found the adapter, picked its driver and programmed
 * the chip (loader/source/rtlnet/), and handed the driver, the adapter's IOS
 * device id, endpoints and MAC address over (common/include/RtlNet.h). Here:
 *   - a receive thread keeps a bulk-IN read pending; the driver finds the
 *     frames in each transfer (its chip's format), and they go to lwIP at
 *     once, on that thread;
 *   - lwIP's link output writes a frame after the driver's 8-byte header
 *     with a bulk-OUT transfer, on whichever thread lwIP sends from;
 *   - a timer thread runs lwIP's timers and asks the driver for the link
 *     every half second (DHCP starts when the cable is in).
 * Every lwIP call is made holding rtlk_lock(). What differs between chips is
 * in drv_*.c (rtlk_drv.h). */
#define SO_FILE_ID "rtlnet"
#include "global.h"
#include "string.h"
#include "usb.h"
#include "syscalls.h"
#include "slippi_online/so_platform.h"
#include "../common/include/RtlNet.h"
#include "rtlnet/rtlk.h"
#include "rtlnet/rtlk_drv.h"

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

#define MAX_FRAME           1536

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

static const RtlkDriver *drv;
static struct netif netif;
static SoMutex lock;
static volatile int running;
static volatile int link_up, link_speed, link_fdx;
static u32 last_ip;
static u8 *rx_buf;	/* RTLNET_HEAP_ARM: the adapter's aggregate, 32-byte aligned */
static u8 tx_buf[RTLK_TX_HDR_LEN + MAX_FRAME + 32] __attribute__((aligned(32)));
static u8 ctl_buf[32] __attribute__((aligned(32)));
static u8 rx_stack[STACK_SIZE] __attribute__((aligned(32)));
static u8 timer_stack[STACK_SIZE] __attribute__((aligned(32)));

static struct {
	u32 rx_transfers, rx_frames, rx_dropped, rx_errors;
	u32 tx_frames, tx_errors;
	s32 last_error;
} st;

/* The first transfer the driver found an error in, for the log: its length
 * and its first and last bytes (the timer thread logs it once). */
static struct {
	volatile int state;	/* 0 none yet, 1 to log, 2 logged */
	u32 len;
	u8 head[24], tail[16];
} bad;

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

/* A vendor control request (rtlk_drv.h). Only the timer thread makes them
 * once the threads run (before, rtlk_start), so one buffer does. */
s32 rtlk_ctrl(int in, u8 request, u16 value, u16 index, u16 len, void *data)
{
	s32 r;
	if (len > sizeof(ctl_buf))
		return -1;
	if (in) {
		memset(ctl_buf, 0, len);
		r = USB_ReadCtrlMsg(dev.fd, USB_CTRLTYPE_DIR_DEVICE2HOST | USB_CTRLTYPE_TYPE_VENDOR | USB_CTRLTYPE_REC_DEVICE,
		                    request, value, index, len, ctl_buf);
		if (r >= 0)
			memcpy(data, ctl_buf, len);
	} else {
		memcpy(ctl_buf, data, len);
		r = USB_WriteCtrlMsg(dev.fd, USB_CTRLTYPE_DIR_HOST2DEVICE | USB_CTRLTYPE_TYPE_VENDOR | USB_CTRLTYPE_REC_DEVICE,
		                     request, value, index, len, ctl_buf);
	}
	if (r < 0)
		st.last_error = r;
	return r;
}

/* ---- receive --------------------------------------------------------------- */

void rtlk_rx_error(void)
{
	st.rx_errors++;
}

void rtlk_rx_frame(const u8 *frame, u32 len)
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
			u32 errors = st.rx_errors;
			rtlk_lock();
			drv->rx(rx_buf, r);
			rtlk_unlock();
			if (st.rx_errors != errors && !bad.state) {
				bad.len = (u32)r;
				memset(bad.head, 0, sizeof(bad.head));
				memset(bad.tail, 0, sizeof(bad.tail));
				memcpy(bad.head, rx_buf, r < (s32)sizeof(bad.head) ? (u32)r : sizeof(bad.head));
				if (r >= (s32)sizeof(bad.tail))
					memcpy(bad.tail, rx_buf + r - sizeof(bad.tail), sizeof(bad.tail));
				bad.state = 1;
			}
		}
	}
	return 0;
}

/* ---- transmit ---------------------------------------------------------------- */

u32 rtlk_tx_pad_zlp(u8 *buf, u32 len, u32 mps)
{
	if ((RTLK_TX_HDR_LEN + len) % mps == 0) {
		memset(buf + RTLK_TX_HDR_LEN + len, 0, 4);
		len += 4;
	}
	return len;
}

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
	pbuf_copy_partial(p, tx_buf + RTLK_TX_HDR_LEN, (u16_t)len, ETH_PAD_SIZE);
	if (len < 60) {		/* Ethernet's minimum */
		memset(tx_buf + RTLK_TX_HDR_LEN + len, 0, 60 - len);
		len = 60;
	}
	total = drv->tx_header(tx_buf, len, dev.ep_out_mps);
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
	const RtlNetHandoff *h = (const RtlNetHandoff *)RTLNET_HANDOFF_ARM;
	u32 last_link = 0, last_stats = 0;	/* 0: not yet */
	(void)unused;
	for (;;) {
		u32 now = so_time_ms();
		if (now - last_link >= 500 || !last_link) {
			int speed = 0, fdx = 0, up = drv->link(&speed, &fdx);
			last_link = now ? now : 1;
			rtlk_lock();
			if (up > 0 && !link_up) {
				link_up = 1;
				link_speed = speed;
				link_fdx = fdx;
				netif_set_link_up(&netif);
				dhcp_start(&netif);
				so_log("rtlnet: link up, %d Mbps %s duplex (%s, %04x:%04x chip %u, version %04x)", speed,
				       fdx ? "full" : "half", drv->name, h->vid, h->pid, h->chip, h->chip_version);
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
			if (!last_stats)
				so_log("rtlnet: loader: %.63s", h->note);
			last_stats = now;
			so_log("rtlnet: rx %u frames in %u transfers (dropped %u, errors %u), tx %u (errors %u), last USB error %d",
			       st.rx_frames, st.rx_transfers, st.rx_dropped, st.rx_errors, st.tx_frames, st.tx_errors, (int)st.last_error);
			/* (with every count, so that a report says which adapter it was) */
			so_log("rtlnet: %s, %04x:%04x chip %u (version %04x), %u-byte reads, link %s %d Mbps",
			       drv->name, h->vid, h->pid, h->chip, h->chip_version, dev.rx_bufsz, link_up ? "up" : "down", link_speed);
		}
		if (bad.state == 1) {
			const u8 *a = bad.head, *t = bad.tail;
			bad.state = 2;
			so_log("rtlnet: first bad transfer, %u bytes: %02x%02x%02x%02x %02x%02x%02x%02x %02x%02x%02x%02x %02x%02x%02x%02x "
			       "%02x%02x%02x%02x %02x%02x%02x%02x ... %02x%02x%02x%02x %02x%02x%02x%02x %02x%02x%02x%02x %02x%02x%02x%02x",
			       bad.len, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11],
			       a[12], a[13], a[14], a[15], a[16], a[17], a[18], a[19], a[20], a[21], a[22], a[23],
			       t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11], t[12], t[13], t[14], t[15]);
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
	drv = h->driver == RTLNET_DRIVER_RTL815X ? &rtlk_drv_rtl815x :
	      h->driver == RTLNET_DRIVER_RTL8156 ? &rtlk_drv_rtl8156 :
	      h->driver == RTLNET_DRIVER_AX88179 ? &rtlk_drv_ax88179 :
	      h->driver == RTLNET_DRIVER_AX88179A ? &rtlk_drv_ax88179a : NULL;
	if (!drv) {
		so_log("rtlnet: the loader named driver %u, which this kernel doesn't have", h->driver);
		return -7;
	}
	dev.fd = h->device_id;
	dev.ep_in = h->ep_in;
	dev.ep_out = h->ep_out;
	dev.ep_out_mps = h->ep_out_mps ? h->ep_out_mps : 512;
	dev.rx_bufsz = h->rx_bufsz && h->rx_bufsz <= RTLK_RX_XFER_MAX ? h->rx_bufsz : RTLK_RX_XFER_MAX;
	memcpy(dev.mac, h->mac, 6);
	so_log("rtlnet: %s, %04x:%04x, chip %u (version %04x), device %08x, endpoints %02x/%02x, loader: %.63s",
	       drv->name, h->vid, h->pid, h->chip, h->chip_version, (u32)h->device_id, h->ep_in, h->ep_out, h->note);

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
	if (drv->link(&speed, &fdx) < 0) {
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

/* lwIP's lwip_itoa needs a memmove (arch/cc.h names it this); kernel/string.c
 * has none, and libc's must stay the rest of the kernel's */
void *rtlk_memmove(void *dst, const void *src, size_t n)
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
