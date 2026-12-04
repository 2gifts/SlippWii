/* kernel/rtlnet/drv_rtl815x.c
 * Realtek RTL8152 / RTL8153 / RTL8153B: the runtime (the loader set the chip
 * up, loader/source/rtlnet/rtl815x_core.inc). The descriptor formats are
 * FreeBSD's if_ure driver's (BSD licence, Kevin Lo):
 *   - a bulk-IN transfer holds one or more frames, each after a 24-byte
 *     descriptor whose length counts the CRC, padded to 8 bytes;
 *   - a frame to send follows an 8-byte descriptor (length, first, last);
 *   - the link is the PLA_PHYSTATUS register (vendor request 0x05). */
#include "global.h"
#include "rtlnet/rtlk_drv.h"

#define RXPKT_HDR_LEN       24
#define RXPKT_LEN_MASK      0x7fff
#define RXPKT_ALIGN         8
#define TXPKT_TX_FS         0x80000000u
#define TXPKT_TX_LS         0x40000000u
#define ETHER_HDR_LEN       14
#define ETHER_CRC_LEN       4

#define URE_REQ_REG         0x05
#define PLA_PHYSTATUS       0xe908
#define MCU_TYPE_PLA        0x0100
#define PHYSTATUS_FDX       0x0001
#define PHYSTATUS_LINK      0x0002
#define PHYSTATUS_10MBPS    0x0004
#define PHYSTATUS_100MBPS   0x0008
#define PHYSTATUS_1000MBPS  0x0010

static int rtl_link(int *speed, int *fdx)
{
	u8 b[4];
	u16 v;
	s32 r = rtlk_ctrl(1, URE_REQ_REG, PLA_PHYSTATUS & ~3, MCU_TYPE_PLA, 4, b);
	if (r < 0)
		return r;
	v = (u16)(rtlk_get_le32(b) >> ((PLA_PHYSTATUS & 2) << 3));
	*speed = (v & PHYSTATUS_1000MBPS) ? 1000 : (v & PHYSTATUS_100MBPS) ? 100 : (v & PHYSTATUS_10MBPS) ? 10 : 0;
	*fdx = (v & PHYSTATUS_FDX) ? 1 : 0;
	return (v & PHYSTATUS_LINK) ? 1 : 0;
}

/* A bad length leaves the rest of the transfer unreadable. */
static void rtl_rx(const u8 *buf, int actlen)
{
	int off = 0;
	while (actlen > 0) {
		u32 len;
		if (actlen < RXPKT_HDR_LEN) {
			rtlk_rx_error();
			return;
		}
		len = rtlk_get_le32(buf + off) & RXPKT_LEN_MASK;
		off += RXPKT_HDR_LEN;
		actlen -= RXPKT_HDR_LEN;
		if (len >= RXPKT_LEN_MASK || (int)len > actlen) {
			rtlk_rx_error();
			return;
		}
		if (len >= ETHER_HDR_LEN + ETHER_CRC_LEN)
			rtlk_rx_frame(buf + off, len - ETHER_CRC_LEN);
		len = (len + RXPKT_ALIGN - 1) & ~(RXPKT_ALIGN - 1);
		off += len;
		actlen -= len;
	}
}

static void rtl_tx_header(u8 *hdr, u32 len)
{
	rtlk_put_le32(hdr, len | TXPKT_TX_FS | TXPKT_TX_LS);
	rtlk_put_le32(hdr + 4, 0);
}

const RtlkDriver rtlk_drv_rtl815x = { "Realtek RTL815x", rtl_link, rtl_rx, rtl_tx_header };
