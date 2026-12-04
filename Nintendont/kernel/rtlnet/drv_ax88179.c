/* kernel/rtlnet/drv_ax88179.c
 * ASIX AX88178A / AX88179 / AX88179A: the runtime (the loader set the chip
 * up, loader/source/rtlnet/ax88179.c, and put an AX88179A in the AX88179's
 * frame layout). Ported from FreeBSD's if_axge driver:
 *
 * Copyright (c) 2013-2014 Kevin Lo
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 * Wii port: same license.
 *   - receive (axge_rx_frame): a transfer holds the frames, each padded to
 *     8 bytes, then a 4-byte header per frame, then a 4-byte header with the
 *     frame count and where the frame headers start. Without RCR_IPE (the
 *     loader leaves it off) a frame starts right at its place;
 *   - send (axge_bulk_write_callback): an 8-byte header, the frame's length
 *     and 0 (no checksum offload, no segmentation);
 *   - the link: the PHY's registers (IEEE 802.3 clause 22, the resolution of
 *     clause 28 and 40, as FreeBSD's mii layer does for if_axge), and on a
 *     new link the medium and the RX aggregation for its speed
 *     (axge_miibus_statchg). */
#include "global.h"
#include "rtlnet/rtlk_drv.h"

#define AXGE_ACCESS_MAC     0x01
#define AXGE_ACCESS_PHY     0x02
#define AXGE_PHY_ADDR       3

#define AXGE_PLSR           0x02
#define PLSR_USB_HS         0x02
#define PLSR_USB_SS         0x04
#define AXGE_MSR            0x22
#define MSR_GM              0x0001
#define MSR_FD              0x0002
#define MSR_EN_125MHZ       0x0008
#define MSR_RFC             0x0010
#define MSR_TFC             0x0020
#define MSR_RE              0x0100
#define MSR_PS              0x0200
#define AXGE_RX_BULKIN_QCTRL 0x2e

#define AXGE_RX_LEN_MASK    0x1FFF0000u
#define AXGE_RX_LEN_SHIFT   16
#define AXGE_RX_CRC_ERR     0x20000000u
#define AXGE_RX_DROP_PKT    0x80000000u
#define AXGE_TXLEN_MASK     0x0001FFFFu

#define MII_BMSR            0x01
#define MII_ANAR            0x04
#define MII_ANLPAR          0x05
#define MII_100T2CR         0x09
#define MII_100T2SR         0x0a
#define BMSR_ACOMP          0x0020
#define BMSR_LINK           0x0004
#define ANAR_10_FD          0x0040
#define ANAR_TX             0x0080
#define ANAR_TX_FD          0x0100
#define ANAR_T4             0x0200
#define ANAR_FC             0x0400
#define ANAR_PAUSE_ASYM     0x0800
#define GTCR_ADV_1000THDX   0x0100
#define GTCR_ADV_1000TFDX   0x0200
#define GTSR_LP_1000THDX    0x0400
#define GTSR_LP_1000TFDX    0x0800

#define ETHER_HDR_LEN       14

/* if_axge's axge_bulk_size: ctrl, timer (low, high), size, inter-frame gap */
static const u8 bulk_size[4][5] = {
	{ 7, 0x4f, 0x00, 0x12, 0xff },	/* 1000 Mbps on USB 3 */
	{ 7, 0x20, 0x03, 0x16, 0xff },	/* 1000 Mbps on USB 2 */
	{ 7, 0xae, 0x07, 0x18, 0xff },	/* 100 Mbps on USB 2 or 3 */
	{ 7, 0xcc, 0x4c, 0x18, 0x08 },	/* 10 Mbps, or USB 1.1 */
};

static struct {
	int up, speed, fdx;
} ax;

static s32 phy_read(u16 reg, u16 *val)
{
	u8 b[2];
	s32 r = rtlk_ctrl(1, AXGE_ACCESS_PHY, AXGE_PHY_ADDR, reg, 2, b);
	if (r >= 0)
		*val = rtlk_get_le16(b);
	return r;
}

/* What autonegotiation agreed on (802.3 clause 28 and 40: the highest common
 * ability; pause from both sides' pause bits, annex 28B). */
static s32 resolve(int *speed, int *fdx, u16 *pause)
{
	u16 anar, anlpar, gtcr, gtsr, common;
	s32 r;
	if ((r = phy_read(MII_ANAR, &anar)) < 0 || (r = phy_read(MII_ANLPAR, &anlpar)) < 0 ||
	    (r = phy_read(MII_100T2CR, &gtcr)) < 0 || (r = phy_read(MII_100T2SR, &gtsr)) < 0)
		return r;
	common = anar & anlpar;
	if ((gtcr & GTCR_ADV_1000TFDX) && (gtsr & GTSR_LP_1000TFDX)) {
		*speed = 1000; *fdx = 1;
	} else if ((gtcr & GTCR_ADV_1000THDX) && (gtsr & GTSR_LP_1000THDX)) {
		*speed = 1000; *fdx = 0;
	} else if (common & ANAR_TX_FD) {
		*speed = 100; *fdx = 1;
	} else if (common & (ANAR_T4 | ANAR_TX)) {
		*speed = 100; *fdx = 0;
	} else if (common & ANAR_10_FD) {
		*speed = 10; *fdx = 1;
	} else {
		*speed = 10; *fdx = 0;
	}
	*pause = 0;
	if (*fdx && (anar & ANAR_FC)) {
		if (anlpar & ANAR_FC)
			*pause = MSR_RFC | MSR_TFC;	/* both ways */
		else if ((anar & ANAR_PAUSE_ASYM) && (anlpar & ANAR_PAUSE_ASYM))
			*pause = MSR_RFC;		/* we honour the partner's pause frames */
	}
	return 0;
}

/* axge_miibus_statchg: the medium and the RX aggregation for the link. */
static s32 program_link(int speed, int fdx, u16 pause)
{
	u8 plsr = 0, msr[2];
	const u8 *bulk;
	u16 val = MSR_RE;
	s32 r = rtlk_ctrl(1, AXGE_ACCESS_MAC, AXGE_PLSR, 1, 1, &plsr);
	if (r < 0)
		return r;
	if (fdx)
		val |= MSR_FD | pause;
	if (speed == 1000) {
		val |= MSR_GM | MSR_EN_125MHZ;
		bulk = (plsr & PLSR_USB_SS) ? bulk_size[0] : (plsr & PLSR_USB_HS) ? bulk_size[1] : bulk_size[3];
	} else if (speed == 100) {
		val |= MSR_PS;
		bulk = (plsr & (PLSR_USB_SS | PLSR_USB_HS)) ? bulk_size[2] : bulk_size[3];
	} else {
		bulk = bulk_size[3];
	}
	if ((r = rtlk_ctrl(0, AXGE_ACCESS_MAC, AXGE_RX_BULKIN_QCTRL, 5, 5, (void *)bulk)) < 0)
		return r;
	rtlk_put_le16(msr, val);
	return rtlk_ctrl(0, AXGE_ACCESS_MAC, AXGE_MSR, 2, 2, msr);
}

static int ax_link(int *speed, int *fdx)
{
	u16 bmsr, pause;
	s32 r;
	/* The link bit latches a loss until read: the second read is now. */
	if ((r = phy_read(MII_BMSR, &bmsr)) < 0 || (r = phy_read(MII_BMSR, &bmsr)) < 0)
		return r;
	if (!(bmsr & BMSR_LINK) || !(bmsr & BMSR_ACOMP)) {
		ax.up = 0;
		return 0;
	}
	if (!ax.up) {
		int s, f;
		if ((r = resolve(&s, &f, &pause)) < 0 || (r = program_link(s, f, pause)) < 0)
			return r;	/* (tried again at the next poll) */
		ax.up = 1;
		ax.speed = s;
		ax.fdx = f;
	}
	*speed = ax.speed;
	*fdx = ax.fdx;
	return 1;
}

/* axge_rx_frame. A header that doesn't fit ends the transfer. */
static void ax_rx(const u8 *buf, int actlen)
{
	u32 rxhdr, pkt_cnt, hdr_off, pkt_end, pos = 0;
	if (actlen < 4) {
		rtlk_rx_error();
		return;
	}
	rxhdr = rtlk_get_le32(buf + actlen - 4);
	pkt_cnt = rxhdr & 0xFFFF;
	hdr_off = pkt_end = (rxhdr >> 16) & 0xFFFF;
	if (pkt_end > (u32)actlen - 4) {
		rtlk_rx_error();
		return;
	}
	while (pkt_cnt--) {
		u32 status, len;
		if (hdr_off + 4 > (u32)actlen - 4) {
			rtlk_rx_error();
			return;
		}
		status = rtlk_get_le32(buf + hdr_off);
		hdr_off += 4;
		len = (status & AXGE_RX_LEN_MASK) >> AXGE_RX_LEN_SHIFT;
		if (len == 0)		/* newer firmware's dummy header */
			continue;
		if (pos + len > pkt_end) {
			rtlk_rx_error();
			return;
		}
		if ((status & (AXGE_RX_CRC_ERR | AXGE_RX_DROP_PKT)) || len < ETHER_HDR_LEN)
			rtlk_rx_error();
		else
			rtlk_rx_frame(buf + pos, len);
		pos += (len + 7) & ~7u;
	}
}

static void ax_tx_header(u8 *hdr, u32 len)
{
	rtlk_put_le32(hdr, len & AXGE_TXLEN_MASK);
	rtlk_put_le32(hdr + 4, 0);
}

const RtlkDriver rtlk_drv_ax88179 = { "ASIX AX88179", ax_link, ax_rx, ax_tx_header };
