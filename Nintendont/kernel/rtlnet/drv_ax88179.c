/* kernel/rtlnet/drv_ax88179.c
 * ASIX AX88178A / AX88179 / AX88179A: the runtime (the loader set the chip
 * up, loader/source/rtlnet/ax88179.c, and put an AX88179A in the AX88179's
 * frame layout). Ported from FreeBSD's if_axge driver (below); and, at the
 * end, the AX88772D/E in the AX88179A family's native mode (rtlk_drv_ax88179a,
 * after Linux's driver for that family; see there).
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
#include "string.h"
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

/* if_axge's axge_bulk_size: ctrl, timer (low, high), size, inter-frame gap;
 * with the size capped at AX_AGG_SIZE_MAX. An aggregate is at most (size + 2)
 * KB (Linux's driver reads 1024 * (size + 2) bytes); if_axge's sizes (up to
 * 0x18, 26 KB) don't fit the 16 KB reads the Wii can make (rtlk.c,
 * RTLK_RX_XFER_MAX), 0x0c (14 KB) does with room to spare. */
#define AX_AGG_SIZE_MAX     0x0c
static const u8 bulk_size[4][5] = {
	{ 7, 0x4f, 0x00, AX_AGG_SIZE_MAX, 0xff },	/* 1000 Mbps on USB 3 (if_axge: 0x12) */
	{ 7, 0x20, 0x03, AX_AGG_SIZE_MAX, 0xff },	/* 1000 Mbps on USB 2 (0x16) */
	{ 7, 0xae, 0x07, AX_AGG_SIZE_MAX, 0xff },	/* 100 Mbps on USB 2 or 3 (0x18) */
	{ 7, 0xcc, 0x4c, AX_AGG_SIZE_MAX, 0x08 },	/* 10 Mbps, or USB 1.1 (0x18) */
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
 * ability; pause from both sides' pause bits, annex 28B). gig: whether the
 * MAC does 1000 Mbps (the PHY's gigabit registers are read only then). */
static s32 resolve(int *speed, int *fdx, u16 *pause, int gig)
{
	u16 anar, anlpar, gtcr = 0, gtsr = 0, common;
	s32 r;
	if ((r = phy_read(MII_ANAR, &anar)) < 0 || (r = phy_read(MII_ANLPAR, &anlpar)) < 0)
		return r;
	if (gig && ((r = phy_read(MII_100T2CR, &gtcr)) < 0 || (r = phy_read(MII_100T2SR, &gtsr)) < 0))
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

static s32 program_native(int speed, int fdx, u16 pause);

/* native: the AX88772D/E in native mode (100 Mbps at most). */
static int link_common(int *speed, int *fdx, int native)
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
		if ((r = resolve(&s, &f, &pause, !native)) < 0 ||
		    (r = native ? program_native(s, f, pause) : program_link(s, f, pause)) < 0)
			return r;	/* (tried again at the next poll) */
		ax.up = 1;
		ax.speed = s;
		ax.fdx = f;
	}
	*speed = ax.speed;
	*fdx = ax.fdx;
	return 1;
}

static int ax_link(int *speed, int *fdx) { return link_common(speed, fdx, 0); }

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

static u32 ax_tx_header(u8 *buf, u32 len, u32 mps)
{
	len = rtlk_tx_pad_zlp(buf, len, mps);
	rtlk_put_le32(buf, len & AXGE_TXLEN_MASK);
	rtlk_put_le32(buf + 4, 0);
	return RTLK_TX_HDR_LEN + len;
}

const RtlkDriver rtlk_drv_ax88179 = { "ASIX AX88179", ax_link, ax_rx, ax_tx_header };

/* ---- the AX88179A family's native mode: the AX88772D/E --------------------------
 * After Linux's driver for the family ("ax88179_178a: Add support for
 * AX88179A-based chips", Birger Koblitz, based on ASIX's driver), GPL-2.0-or-
 * later like this project, so this part is under the GPL:
 *   - receive (ax88179a_rx_fixup): the frames, each padded to 8 bytes, then
 *     an 8-byte descriptor per frame, then an 8-byte header with the frame
 *     count and where the descriptors start;
 *   - send (ax88179a_tx_fixup): an 8-byte descriptor (the frame's length),
 *     the frame padded to 8 bytes, and 8 bytes more (marked to drop) when
 *     the transfer would be a whole number of packets;
 *   - the link: the PHY as above; on a new link the MAC is set for it
 *     (ax88179a_mac_link_up). */
#define AX_RX_CTL                   0x0b
#define AX_RX_CTL_RUN               0x00aa	/* START | AP | AB | AMALL, as the loader */
#define AX88179A_ETH_TX_GAP         0x0d
#define AX88179A_BFM_DATA           0x0e
#define AX_PAUSE_WATERLVL_LOW       0x54
#define AX88179A_MAC_RX_STATUS_CDC  0x6d
#define AX88179A_MAC_CDC_DELAY_TX   0xb5
#define AX88179A_MAC_PATH           0xb7
#define AX_MAC_RX_TX_PATH_READY     0x03
#define AX88179A_NEW_PAUSE_CTRL     0xb8
#define AX88179A_MAC_RX_DATA_CDC_CNT 0xc0
#define AX88179A_EP5_EHR            0xf9
#define PLSR_USB_FS                 0x01

#define AX179A_RX_PD_RX_OK          0x00000800u
#define AX179A_RX_PD_DROP           0x80000000u
#define AX179A_TX_DESC_LEN_MASK     0x001FFFFFu
#define AX179A_TX_DESC_DROP_PADD    0x10000000u

/* Linux's AX88772D_BULKIN_SIZE: 100 Mbps full / half duplex on USB 2.0,
 * and 10 Mbps or USB 1.1 */
static const u8 bulk_772d[3][5] = {
	{ 5, 0xC0, 0x04, 0x06, 0x0F },
	{ 7, 0xC0, 0x04, 0x06, 0x0F },
	{ 7, 0x00, 0x00, 0x03, 0x3F },
};

static s32 mac_w(u16 reg, u16 len, u32 val)
{
	u8 b[4];
	rtlk_put_le32(b, val);
	return rtlk_ctrl(0, AXGE_ACCESS_MAC, reg, len, len, b);
}

/* ax88179a_mac_link_up, for 10 or 100 Mbps. */
static s32 program_native(int speed, int fdx, u16 pause)
{
	u8 plsr = 0;
	u16 mode = MSR_RE | pause;	/* (pause has the flow control bits; fdx only) */
	const u8 *bulk;
	s32 r;
	/* Stop RX/TX for the link configuration. */
	if ((r = mac_w(AX_RX_CTL, 2, 0)) < 0 || (r = mac_w(AX88179A_MAC_PATH, 1, 0)) < 0 ||
	    (r = mac_w(AX88179A_MAC_CDC_DELAY_TX, 1, 0xa5)) < 0 ||
	    (r = mac_w(AX_PAUSE_WATERLVL_LOW, 2, 0x0410)) < 0 ||
	    (r = mac_w(AX88179A_ETH_TX_GAP, 1, 0)) < 0 || (r = mac_w(AX88179A_EP5_EHR, 1, 0x07)) < 0 ||
	    (r = mac_w(AX88179A_NEW_PAUSE_CTRL, 1, 0x29)) < 0)
		return r;
	/* LSOFC word count 7 (3 << 5), CRC append (0x10) */
	if (speed == 100)
		r = mac_w(AX88179A_MAC_RX_STATUS_CDC, 3, 0x007078);
	else
		r = mac_w(AX88179A_MAC_RX_STATUS_CDC, 3, 0xff70fa);
	if (r < 0 || (r = mac_w(AX88179A_MAC_RX_DATA_CDC_CNT, 1, speed == 100 ? 0x40 : 0xfa)) < 0)
		return r;
	if ((r = rtlk_ctrl(1, AXGE_ACCESS_MAC, AXGE_PLSR, 1, 1, &plsr)) < 0)
		return r;
	/* (Linux's ax88179a_bulkin_config; a link that is on neither USB 2.0
	 * nor 1.1, which Linux has no entry for, gets the slow one too) */
	bulk = (speed == 100 && (plsr & PLSR_USB_HS) && !(plsr & PLSR_USB_FS)) ? bulk_772d[fdx ? 0 : 1] : bulk_772d[2];
	if ((r = rtlk_ctrl(0, AXGE_ACCESS_MAC, AXGE_RX_BULKIN_QCTRL, 5, 5, (void *)bulk)) < 0 ||
	    (r = mac_w(AX88179A_BFM_DATA, 1, 0)) < 0)
		return r;
	if (fdx)
		mode |= MSR_FD;
	if ((r = mac_w(AXGE_MSR, 2, mode)) < 0 || (r = mac_w(AX_RX_CTL, 2, AX_RX_CTL_RUN)) < 0)
		return r;
	return mac_w(AX88179A_MAC_PATH, 1, AX_MAC_RX_TX_PATH_READY);
}

static int ax179a_link(int *speed, int *fdx) { return link_common(speed, fdx, 1); }

/* ax88179a_rx_fixup. A header or descriptor that doesn't fit ends the
 * transfer; a frame the chip marks bad is skipped. */
static void ax179a_rx(const u8 *buf, int actlen)
{
	u32 rxhdr, pkt_cnt, desc, d, pos = 0;
	if (actlen < 8) {
		rtlk_rx_error();
		return;
	}
	actlen -= 8;
	rxhdr = rtlk_get_le32(buf + actlen);	/* (both fields are in the low word) */
	pkt_cnt = rxhdr & 0x1FFF;
	desc = rxhdr >> 13;
	if (!pkt_cnt || pkt_cnt * 8 > (u32)actlen || desc != (u32)actlen - pkt_cnt * 8) {
		rtlk_rx_error();
		return;
	}
	for (d = desc; pkt_cnt--; d += 8) {
		u32 pd = rtlk_get_le32(buf + d);	/* (the fields used are in the low word) */
		u32 len = (pd >> 16) & 0x7FFF;
		u32 padded = (len + 7) & 0x7FFF8;
		if (pos + padded > desc || (!pkt_cnt && pos + padded != desc)) {
			rtlk_rx_error();
			return;
		}
		if ((pd & AX179A_RX_PD_DROP) || !(pd & AX179A_RX_PD_RX_OK) || len < 2 + ETHER_HDR_LEN)
			rtlk_rx_error();
		else
			rtlk_rx_frame(buf + pos, len);
		pos += padded;
	}
}

static u32 ax179a_tx_header(u8 *buf, u32 len, u32 mps)
{
	u32 desc = len & AX179A_TX_DESC_LEN_MASK;
	u32 pad = (8 - ((len + RTLK_TX_HDR_LEN) & 7)) & 7;
	if ((RTLK_TX_HDR_LEN + len + pad) % mps == 0) {
		pad += 8;
		desc |= AX179A_TX_DESC_DROP_PADD;
	}
	memset(buf + RTLK_TX_HDR_LEN + len, 0, pad);
	rtlk_put_le32(buf, desc);
	rtlk_put_le32(buf + 4, 0);
	return RTLK_TX_HDR_LEN + len + pad;
}

const RtlkDriver rtlk_drv_ax88179a = { "ASIX AX88772D/E", ax179a_link, ax179a_rx, ax179a_tx_header };
