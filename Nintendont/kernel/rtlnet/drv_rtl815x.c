/* kernel/rtlnet/drv_rtl815x.c
 * Realtek RTL8152 / RTL8153 / RTL8153B / RTL8156(B): the runtime (the loader set the chip
 * up, loader/source/rtlnet/rtl815x_core.inc). The descriptor formats are
 * FreeBSD's if_ure driver's (BSD licence, Kevin Lo):
 *   - a bulk-IN transfer holds one or more frames, each after a 24-byte
 *     descriptor whose length counts the CRC, padded to 8 bytes;
 *   - a frame to send follows an 8-byte descriptor (length, first, last);
 *   - the link is the PLA_PHYSTATUS register (vendor request 0x05); when an
 *     RTL8156's link comes up the MAC is set for its speed (if_ure's
 *     ure_link_state), so the RTL8156 has a driver entry of its own. */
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
#define PHYSTATUS_2500MBPS  0x0400
#define PLA_CR              0xe813
#define CR_RE               0x08
#define CR_TE               0x04
#define PLA_MAC_PWR_CTRL4   0xe0ce
#define BYTE_EN_BYTE        0x11
#define BYTE_EN_WORD        0x33

/* The 32-bit register holding reg: its bits in clr cleared, those in set set
 * (both in reg's own lane), written back with only reg's bytes enabled (as
 * if_ure's ure_write_1 / ure_write_2). */
static s32 ure_modify(u16 reg, u16 byen, u32 clr, u32 set)
{
	u8 b[4];
	u32 shift = (reg & 3) << 3;
	s32 r = rtlk_ctrl(1, URE_REQ_REG, reg & ~3, MCU_TYPE_PLA, 4, b);
	if (r < 0)
		return r;
	rtlk_put_le32(b, (rtlk_get_le32(b) & ~(clr << shift)) | (set << shift));
	return rtlk_ctrl(0, URE_REQ_REG, reg & ~3, MCU_TYPE_PLA | (byen << (reg & 3)), 4, b);
}

static int link_up8156;

static int link_common(int *speed, int *fdx, int is8156)
{
	u8 b[4];
	u16 v;
	s32 r = rtlk_ctrl(1, URE_REQ_REG, PLA_PHYSTATUS & ~3, MCU_TYPE_PLA, 4, b);
	if (r < 0)
		return r;
	v = (u16)(rtlk_get_le32(b) >> ((PLA_PHYSTATUS & 2) << 3));
	if (is8156) {
		if ((v & PHYSTATUS_LINK) && !link_up8156) {
			/* (a failure is tried again at the next poll) */
			if ((r = ure_modify(PLA_CR, BYTE_EN_BYTE, 0, CR_RE | CR_TE)) < 0 ||
			    (r = (v & PHYSTATUS_2500MBPS) ? ure_modify(PLA_MAC_PWR_CTRL4, BYTE_EN_WORD, 0x40, 0)
			                                  : ure_modify(PLA_MAC_PWR_CTRL4, BYTE_EN_WORD, 0, 0x40)) < 0)
				return r;
		}
		link_up8156 = (v & PHYSTATUS_LINK) ? 1 : 0;
	}
	*speed = (v & PHYSTATUS_2500MBPS) ? 2500 : (v & PHYSTATUS_1000MBPS) ? 1000 :
	         (v & PHYSTATUS_100MBPS) ? 100 : (v & PHYSTATUS_10MBPS) ? 10 : 0;
	*fdx = (v & (PHYSTATUS_FDX | PHYSTATUS_2500MBPS)) ? 1 : 0;	/* 2.5G: full duplex only */
	return (v & PHYSTATUS_LINK) ? 1 : 0;
}

static int rtl_link(int *speed, int *fdx) { return link_common(speed, fdx, 0); }
static int rtl8156_link(int *speed, int *fdx) { return link_common(speed, fdx, 1); }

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

static u32 rtl_tx_header(u8 *buf, u32 len, u32 mps)
{
	len = rtlk_tx_pad_zlp(buf, len, mps);
	rtlk_put_le32(buf, len | TXPKT_TX_FS | TXPKT_TX_LS);
	rtlk_put_le32(buf + 4, 0);
	return RTLK_TX_HDR_LEN + len;
}

const RtlkDriver rtlk_drv_rtl815x = { "Realtek RTL815x", rtl_link, rtl_rx, rtl_tx_header };
const RtlkDriver rtlk_drv_rtl8156 = { "Realtek RTL8156", rtl8156_link, rtl_rx, rtl_tx_header };
