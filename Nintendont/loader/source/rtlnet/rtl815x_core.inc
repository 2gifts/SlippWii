/*
 * rtl815x - Realtek RTL8152 / RTL8153 / RTL8153B / RTL8156(B) USB Ethernet
 * driver for Wii homebrew (libogc).
 *
 * The chip programming sequences (register access, chip init, NIC reset,
 * RX/TX descriptor formats) are ported from FreeBSD's if_ure driver:
 *
 * Copyright (c) 2015-2016 Kevin Lo <kevlo@FreeBSD.org>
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
 * Wii/libogc port: same license.
 *
 * Notes on the Wii side:
 *  - The Wii is big-endian; the chip's registers and descriptors are
 *    little-endian, so everything goes through the get_le32()/put_le32() helpers.
 *  - libogc requires every USB data buffer to be 32-byte aligned.
 *  - Under IOS58 the adapter is reached through /dev/usb/ven (USB 2.0).
 *    Under older IOS it falls back to /dev/usb/oh0 (USB 1.1, slow).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <malloc.h>

#include <gccore.h>
#include <ogc/usb.h>
#include <ogc/lwp.h>
#include <ogc/mutex.h>
#include <ogc/lwp_watchdog.h>

#include "rtl815x.h"
#include "rtl815x_regs.h"

/* ---- MII bits (generic, from IEEE 802.3 clause 22) ---------------------- */
#define MII_BMCR            0x00
#define MII_BMSR            0x01
#define MII_ANAR            0x04
#define MII_100T2CR         0x09
#define BMCR_RESET          0x8000
#define BMCR_AUTOEN         0x1000
#define BMCR_PDOWN          0x0800
#define BMCR_STARTNEG       0x0200
#define ANAR_CSMA           0x0001
#define ANAR_10             0x0020
#define ANAR_10_FD          0x0040
#define ANAR_TX             0x0080
#define ANAR_TX_FD          0x0100
#define ANAR_FC             0x0400
#define ANAR_PAUSE_ASYM     0x0800
#define GTCR_ADV_1000THDX   0x0100
#define GTCR_ADV_1000TFDX   0x0200

#define ETHER_HDR_LEN       14
#define ETHER_CRC_LEN       4
#define ETHER_MTU           1500
#define URE_FRAMELEN(mtu)   ((mtu) + ETHER_HDR_LEN + ETHER_CRC_LEN + 4 /* VLAN */)

#define RXPKT_HDR_LEN       24  /* sizeof(struct ure_rxpkt) */
#define TXPKT_HDR_LEN       8   /* sizeof(struct ure_txpkt) */

#define RX_QUEUE_SLOTS      64
#define RX_THREAD_PRIO      80
#define RX_THREAD_STACK     (16 * 1024)

#define ROUNDUP(x, a)       (((x) + ((a) - 1)) & ~((a) - 1))

/* ---- Supported USB IDs (from FreeBSD's ure_devs table) ------------------ */
static const struct { u16 vid, pid; } rtl_ids[] = {
	{ 0x0bda, 0x8050 }, { 0x0bda, 0x8053 },   /* Realtek RTL8050/RTL8053  */
	{ 0x0bda, 0x8152 }, { 0x0bda, 0x8153 },   /* Realtek RTL8152/RTL8153  */
	{ 0x0bda, 0x8156 },                       /* Realtek RTL8156(B) 2.5G  */
	{ 0x0fe6, 0x9900 },                       /* CoreChips SR9900 (an RTL8152
	                                             workalike; Linux's r8152)  */
	{ 0x13b1, 0x0041 },                       /* Linksys USB3GIGV1        */
	{ 0x2001, 0xb301 },                       /* D-Link DUB-E1312         */
	{ 0x056e, 0x4017 },                       /* Elecom EDC-QUA3C         */
	{ 0x17ef, 0x7205 }, { 0x17ef, 0x720c },   /* Lenovo USB 3.0 Ethernet  */
	{ 0x17ef, 0x720a }, { 0x17ef, 0x3054 },   /* Lenovo OneLink(+)        */
	{ 0x17ef, 0x3062 }, { 0x17ef, 0xa387 },   /* Lenovo USB-C dock        */
	{ 0x17ef, 0xa359 },                       /* Lenovo hybrid dock       */
	{ 0x17ef, 0x3069 }, { 0x17ef, 0x3082 },   /* Lenovo TB3 dock          */
	{ 0x045e, 0x07ab }, { 0x045e, 0x07c6 },   /* Microsoft Surface        */
	{ 0x045e, 0x0c5e },                       /* Microsoft Dev Kit 2023   */
	{ 0x0955, 0x09ff },                       /* NVIDIA RTL8153           */
	{ 0x04e8, 0xa101 },                       /* Samsung RTL8153          */
	{ 0x2357, 0x0601 }, { 0x2357, 0x0602 },   /* TP-Link UE300 etc.       */
};

/* ---- Driver state -------------------------------------------------------- */
static s32  s_fd = -1;
static u16  s_vid, s_pid;
static u8   s_ep_in, s_ep_out;
static u16  s_ep_out_mps = 512;
static int  s_full_speed;           /* 1 when running over OHCI (USB 1.1)   */
static u32  s_flags;                /* URE_FLAG_*                           */
static u32  s_chipver;              /* URE_CHIP_VER_*                       */
static u16  s_ver;                  /* raw version bits                     */
static rtl_chip_t s_chip = RTL_CHIP_UNKNOWN;
static u8   s_mac[6];
static int  s_link;

static u8  *s_ctl;                  /* 32-byte aligned control scratch      */
static u8  *s_tx;                   /* 32-byte aligned TX buffer            */
static u8  *s_rx;                   /* 32-byte aligned RX buffer            */
static u32  s_rx_bufsz;

#ifndef RTL_NO_THREAD
static u8  *s_q;                    /* RX frame queue                       */
static u16  s_qlen[RX_QUEUE_SLOTS];
static volatile int s_qhead, s_qtail;
static mutex_t s_qlock = LWP_MUTEX_NULL;

static lwp_t s_rx_thread = LWP_THREAD_NULL;
static u8   *s_rx_stack;
static volatile int s_running;
#endif

static rtl_stats_t s_stats;
static char s_err[160];
static rtl_log_fn s_log;

/* ---- Small helpers ------------------------------------------------------- */
static u32 get_le32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }
static void put_le32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static void logf_(const char *fmt, ...)
{
	char buf[160];
	va_list ap;
	if (!s_log) return;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	s_log(buf);
}

static int fail(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(s_err, sizeof(s_err), fmt, ap);
	va_end(ap);
	logf_("error: %s", s_err);
	return -1;
}

static void pause_ms(u32 ms) { usleep(ms * 1000); }

/* ---- Register access (vendor control request 0x05) ----------------------- */
static int ure_ctl(int write, u16 val, u16 index, void *buf, u16 len)
{
	s32 r;
	if (len > 64) return -1;
	if (write) {
		memcpy(s_ctl, buf, len);
		r = USB_WriteCtrlMsg(s_fd, USB_CTRLTYPE_DIR_HOST2DEVICE | USB_CTRLTYPE_TYPE_VENDOR | USB_CTRLTYPE_REC_DEVICE,
		                     USB_REQ_SETADDRESS, val, index, len, s_ctl);
	} else {
		memset(s_ctl, 0, len);
		r = USB_ReadCtrlMsg(s_fd, USB_CTRLTYPE_DIR_DEVICE2HOST | USB_CTRLTYPE_TYPE_VENDOR | USB_CTRLTYPE_REC_DEVICE,
		                    USB_REQ_SETADDRESS, val, index, len, s_ctl);
		memcpy(buf, s_ctl, len);
	}
	if (r < 0) {
		s_stats.ctrl_errors++;
		s_stats.last_usb_error = r;
		return r;
	}
	return 0;
}

static int ure_read_mem(u16 addr, u16 index, void *buf, u16 len)  { return ure_ctl(0, addr, index, buf, len); }
static int ure_write_mem(u16 addr, u16 index, void *buf, u16 len) { return ure_ctl(1, addr, index, buf, len); }

static u8 ure_read_1(u16 reg, u16 index)
{
	u8 temp[4];
	u8 shift = (reg & 3) << 3;
	ure_read_mem(reg & ~3, index, temp, 4);
	return (get_le32(temp) >> shift) & 0xff;
}

static u16 ure_read_2(u16 reg, u16 index)
{
	u8 temp[4];
	u8 shift = (reg & 2) << 3;
	ure_read_mem(reg & ~3, index, temp, 4);
	return (get_le32(temp) >> shift) & 0xffff;
}

static u32 ure_read_4(u16 reg, u16 index)
{
	u8 temp[4];
	ure_read_mem(reg, index, temp, 4);
	return get_le32(temp);
}

static int ure_write_1(u16 reg, u16 index, u32 val)
{
	u16 byen = URE_BYTE_EN_BYTE;
	u8 shift = reg & 3;
	u8 temp[4];
	val &= 0xff;
	if (reg & 3) {
		byen <<= shift;
		val <<= (shift << 3);
		reg &= ~3;
	}
	put_le32(temp, val);
	return ure_write_mem(reg, index | byen, temp, 4);
}

static int ure_write_2(u16 reg, u16 index, u32 val)
{
	u16 byen = URE_BYTE_EN_WORD;
	u8 shift = reg & 2;
	u8 temp[4];
	val &= 0xffff;
	if (reg & 2) {
		byen <<= shift;
		val <<= (shift << 3);
		reg &= ~3;
	}
	put_le32(temp, val);
	return ure_write_mem(reg, index | byen, temp, 4);
}

static int ure_write_4(u16 reg, u16 index, u32 val)
{
	u8 temp[4];
	put_le32(temp, val);
	return ure_write_mem(reg, index | URE_BYTE_EN_DWORD, temp, 4);
}

#define URE_SETBIT_1(reg, index, x) ure_write_1(reg, index, ure_read_1(reg, index) | (x))
#define URE_SETBIT_2(reg, index, x) ure_write_2(reg, index, ure_read_2(reg, index) | (x))
#define URE_SETBIT_4(reg, index, x) ure_write_4(reg, index, ure_read_4(reg, index) | (x))
#define URE_CLRBIT_1(reg, index, x) ure_write_1(reg, index, ure_read_1(reg, index) & ~(x))
#define URE_CLRBIT_2(reg, index, x) ure_write_2(reg, index, ure_read_2(reg, index) & ~(x))
#define URE_CLRBIT_4(reg, index, x) ure_write_4(reg, index, ure_read_4(reg, index) & ~(x))

static u16 ure_ocp_reg_read(u16 addr)
{
	ure_write_2(URE_PLA_OCP_GPHY_BASE, URE_MCU_TYPE_PLA, addr & 0xf000);
	return ure_read_2((addr & 0x0fff) | 0xb000, URE_MCU_TYPE_PLA);
}

static void ure_ocp_reg_write(u16 addr, u16 data)
{
	ure_write_2(URE_PLA_OCP_GPHY_BASE, URE_MCU_TYPE_PLA, addr & 0xf000);
	ure_write_2((addr & 0x0fff) | 0xb000, URE_MCU_TYPE_PLA, data);
}

static void ure_sram_write(u16 addr, u16 data)
{
	ure_ocp_reg_write(URE_OCP_SRAM_ADDR, addr);
	ure_ocp_reg_write(URE_OCP_SRAM_DATA, data);
}

/* ---- Chip identification ------------------------------------------------- */
static void ure_read_chipver(void)
{
	s_ver = ure_read_2(URE_PLA_TCR1, URE_MCU_TYPE_PLA) & URE_VERSION_MASK;
	s_chipver = 0;
	s_flags = 0;
	switch (s_ver) {
	case 0x4c00: s_chipver = URE_CHIP_VER_4C00; s_flags = URE_FLAG_8152;  break;
	case 0x4c10: s_chipver = URE_CHIP_VER_4C10; s_flags = URE_FLAG_8152;  break;
	/* 0x4800 is not in if_ure; Linux's r8152 (RTL_VER_07) treats it exactly
	 * as 0x4c10 everywhere, so it does here too. */
	case 0x4800: s_chipver = URE_CHIP_VER_4C10; s_flags = URE_FLAG_8152;  break;
	case 0x5c00: s_chipver = URE_CHIP_VER_5C00; s_flags = URE_FLAG_8153;  break;
	case 0x5c10: s_chipver = URE_CHIP_VER_5C10; s_flags = URE_FLAG_8153;  break;
	case 0x5c20: s_chipver = URE_CHIP_VER_5C20; s_flags = URE_FLAG_8153;  break;
	case 0x5c30: s_chipver = URE_CHIP_VER_5C30; s_flags = URE_FLAG_8153;  break;
	case 0x6000: s_chipver = URE_CHIP_VER_6000; s_flags = URE_FLAG_8153B; break;
	case 0x6010: s_chipver = URE_CHIP_VER_6010; s_flags = URE_FLAG_8153B; break;
	case 0x7020: s_chipver = URE_CHIP_VER_7020; s_flags = URE_FLAG_8156;  break;
	case 0x7030: s_chipver = URE_CHIP_VER_7030; s_flags = URE_FLAG_8156;  break;
	case 0x7400: s_chipver = URE_CHIP_VER_7400; s_flags = URE_FLAG_8156B; break;
	case 0x7410: s_chipver = URE_CHIP_VER_7410; s_flags = URE_FLAG_8156B; break;
	default: break;
	}
	if (s_flags & URE_FLAG_8152)       s_chip = RTL_CHIP_8152;
	else if (s_flags & URE_FLAG_8153)  s_chip = RTL_CHIP_8153;
	else if (s_flags & URE_FLAG_8153B) s_chip = RTL_CHIP_8153B;
	else if (s_flags & URE_FLAG_8156)  s_chip = RTL_CHIP_8156;
	else if (s_flags & URE_FLAG_8156B) s_chip = RTL_CHIP_8156B;
	else                               s_chip = RTL_CHIP_UNKNOWN;
}

/* ---- Chip bring-up (ported from if_ure.c) -------------------------------- */
static int ure_get_link_status(void)
{
	return (ure_read_2(URE_PLA_PHYSTATUS, URE_MCU_TYPE_PLA) & URE_PHYSTATUS_LINK) ? 1 : 0;
}

static void ure_reset(void)
{
	int i;
	ure_write_1(URE_PLA_CR, URE_MCU_TYPE_PLA, URE_CR_RST);
	for (i = 0; i < URE_TIMEOUT; i++) {
		if (!(ure_read_1(URE_PLA_CR, URE_MCU_TYPE_PLA) & URE_CR_RST))
			break;
		pause_ms(10);
	}
	if (i == URE_TIMEOUT)
		logf_("reset never completed");
}

static void ure_disable_teredo(void)
{
	if (s_flags & (URE_FLAG_8153B | URE_FLAG_8156 | URE_FLAG_8156B))
		ure_write_1(URE_PLA_TEREDO_CFG, URE_MCU_TYPE_PLA, 0xff);
	else
		URE_CLRBIT_2(URE_PLA_TEREDO_CFG, URE_MCU_TYPE_PLA,
		    (URE_TEREDO_SEL | URE_TEREDO_RS_EVENT_MASK | URE_OOB_TEREDO_EN));
	ure_write_2(URE_PLA_WDT6_CTRL, URE_MCU_TYPE_PLA, URE_WDT6_SET_MODE);
	ure_write_2(URE_PLA_REALWOW_TIMER, URE_MCU_TYPE_PLA, 0);
	ure_write_4(URE_PLA_TEREDO_TIMER, URE_MCU_TYPE_PLA, 0);
}

static void ure_enable_aldps(int enable)
{
	int i;
	if (enable) {
		ure_ocp_reg_write(URE_OCP_POWER_CFG,
		    ure_ocp_reg_read(URE_OCP_POWER_CFG) | URE_EN_ALDPS);
	} else {
		ure_ocp_reg_write(URE_OCP_ALDPS_CONFIG, URE_ENPDNPS | URE_LINKENA | URE_DIS_SDSAVE);
		for (i = 0; i < 20; i++) {
			pause_ms(1);
			if (ure_ocp_reg_read(0xe000) & 0x0100)
				break;
		}
	}
}

static u16 ure_phy_status(u16 desired)
{
	u16 val = 0;
	int i;
	for (i = 0; i < URE_TIMEOUT; i++) {
		val = ure_ocp_reg_read(URE_OCP_PHY_STATUS) & URE_PHY_STAT_MASK;
		if (desired) {
			if (val == desired)
				break;
		} else if (val == URE_PHY_STAT_LAN_ON || val == URE_PHY_STAT_PWRDN ||
		           val == URE_PHY_STAT_EXT_INIT) {
			break;
		}
		pause_ms(10);
	}
	if (i == URE_TIMEOUT)
		logf_("timeout waiting for phy to stabilize");
	return val;
}

static void ure_wait_link_list_ready(void)
{
	int i;
	for (i = 0; i < URE_TIMEOUT; i++) {
		if (ure_read_1(URE_PLA_OOB_CTRL, URE_MCU_TYPE_PLA) & URE_LINK_LIST_READY)
			break;
		pause_ms(10);
	}
	if (i == URE_TIMEOUT)
		logf_("timeout waiting for OOB control");
}

static void ure_rtl8152_nic_reset(void)
{
	u32 rx_fifo1, rx_fifo2;

	URE_SETBIT_2(URE_PLA_MISC_1, URE_MCU_TYPE_PLA, URE_RXDY_GATED_EN);
	ure_disable_teredo();
	URE_CLRBIT_4(URE_PLA_RCR, URE_MCU_TYPE_PLA, URE_RCR_ACPT_ALL);
	ure_reset();
	ure_write_1(URE_PLA_CR, URE_MCU_TYPE_PLA, 0);
	URE_CLRBIT_1(URE_PLA_OOB_CTRL, URE_MCU_TYPE_PLA, URE_NOW_IS_OOB);
	URE_CLRBIT_2(URE_PLA_SFF_STS_7, URE_MCU_TYPE_PLA, URE_MCU_BORW_EN);
	ure_wait_link_list_ready();
	URE_SETBIT_2(URE_PLA_SFF_STS_7, URE_MCU_TYPE_PLA, URE_RE_INIT_LL);
	ure_wait_link_list_ready();
	URE_CLRBIT_2(URE_PLA_CPCR, URE_MCU_TYPE_PLA, URE_CPCR_RX_VLAN);
	URE_SETBIT_2(URE_PLA_TCR0, URE_MCU_TYPE_PLA, URE_TCR0_AUTO_FIFO);

	/* Configure Rx FIFO threshold. */
	ure_write_4(URE_PLA_RXFIFO_CTRL0, URE_MCU_TYPE_PLA, URE_RXFIFO_THR1_NORMAL);
	if (s_full_speed) {
		rx_fifo1 = URE_RXFIFO_THR2_FULL;
		rx_fifo2 = URE_RXFIFO_THR3_FULL;
	} else {
		rx_fifo1 = URE_RXFIFO_THR2_HIGH;
		rx_fifo2 = URE_RXFIFO_THR3_HIGH;
	}
	ure_write_4(URE_PLA_RXFIFO_CTRL1, URE_MCU_TYPE_PLA, rx_fifo1);
	ure_write_4(URE_PLA_RXFIFO_CTRL2, URE_MCU_TYPE_PLA, rx_fifo2);

	/* Configure Tx FIFO threshold. */
	ure_write_4(URE_PLA_TXFIFO_CTRL, URE_MCU_TYPE_PLA, URE_TXFIFO_THR_NORMAL);
}

static void ure_rtl8152_init(void)
{
	u32 pwrctrl;

	ure_enable_aldps(0);

	if (s_chipver & URE_CHIP_VER_4C00)
		URE_CLRBIT_2(URE_PLA_LED_FEATURE, URE_MCU_TYPE_PLA, URE_LED_MODE_MASK);

	URE_CLRBIT_2(URE_USB_UPS_CTRL, URE_MCU_TYPE_USB, URE_POWER_CUT);
	URE_CLRBIT_2(URE_USB_PM_CTRL_STATUS, URE_MCU_TYPE_USB, URE_RESUME_INDICATE);
	URE_SETBIT_2(URE_PLA_PHY_PWR, URE_MCU_TYPE_PLA, URE_TX_10M_IDLE_EN | URE_PFM_PWM_SWITCH);

	pwrctrl = ure_read_4(URE_PLA_MAC_PWR_CTRL, URE_MCU_TYPE_PLA);
	pwrctrl &= ~URE_MCU_CLK_RATIO_MASK;
	pwrctrl |= URE_MCU_CLK_RATIO | URE_D3_CLK_GATED_EN;
	ure_write_4(URE_PLA_MAC_PWR_CTRL, URE_MCU_TYPE_PLA, pwrctrl);
	ure_write_2(URE_PLA_GPHY_INTR_IMR, URE_MCU_TYPE_PLA,
	    URE_GPHY_STS_MSK | URE_SPEED_DOWN_MSK | URE_SPDWN_RXDV_MSK | URE_SPDWN_LINKCHG_MSK);

	/* Enable Rx aggregation. */
	URE_CLRBIT_2(URE_USB_USB_CTRL, URE_MCU_TYPE_USB, URE_RX_AGG_DISABLE | URE_RX_ZERO_EN);

	ure_enable_aldps(0);
	ure_rtl8152_nic_reset();

	ure_write_1(URE_USB_TX_AGG, URE_MCU_TYPE_USB, URE_TX_AGG_MAX_THRESHOLD);
	ure_write_4(URE_USB_RX_BUF_TH, URE_MCU_TYPE_USB, URE_RX_THR_HIGH);
	ure_write_4(URE_USB_TX_DMA, URE_MCU_TYPE_USB, URE_TEST_MODE_DISABLE | URE_TX_SIZE_ADJUST1);
}

static void ure_rtl8153_init(void)
{
	u16 val;
	u8 u1u2[8];
	int i;

	ure_enable_aldps(0);

	memset(u1u2, 0x00, sizeof(u1u2));
	ure_write_mem(URE_USB_TOLERANCE, URE_MCU_TYPE_USB | URE_BYTE_EN_SIX_BYTES, u1u2, sizeof(u1u2));

	for (i = 0; i < URE_TIMEOUT; i++) {
		if (ure_read_2(URE_PLA_BOOT_CTRL, URE_MCU_TYPE_PLA) & URE_AUTOLOAD_DONE)
			break;
		pause_ms(10);
	}
	if (i == URE_TIMEOUT)
		logf_("timeout waiting for chip autoload");

	for (i = 0; i < URE_TIMEOUT; i++) {
		val = ure_ocp_reg_read(URE_OCP_PHY_STATUS) & URE_PHY_STAT_MASK;
		if (val == URE_PHY_STAT_LAN_ON || val == URE_PHY_STAT_PWRDN)
			break;
		pause_ms(10);
	}
	if (i == URE_TIMEOUT)
		logf_("timeout waiting for phy to stabilize");

	URE_CLRBIT_2(URE_USB_U2P3_CTRL, URE_MCU_TYPE_USB, URE_U2P3_ENABLE);

	if (s_chipver & URE_CHIP_VER_5C10) {
		val = ure_read_2(URE_USB_SSPHYLINK2, URE_MCU_TYPE_USB);
		val &= ~URE_PWD_DN_SCALE_MASK;
		val |= URE_PWD_DN_SCALE(96);
		ure_write_2(URE_USB_SSPHYLINK2, URE_MCU_TYPE_USB, val);
		URE_SETBIT_1(URE_USB_USB2PHY, URE_MCU_TYPE_USB, URE_USB2PHY_L1 | URE_USB2PHY_SUSPEND);
	} else if (s_chipver & URE_CHIP_VER_5C20) {
		URE_CLRBIT_1(URE_PLA_DMY_REG0, URE_MCU_TYPE_PLA, URE_ECM_ALDPS);
	}

	if (s_chipver & (URE_CHIP_VER_5C20 | URE_CHIP_VER_5C30)) {
		val = ure_read_1(URE_USB_CSR_DUMMY1, URE_MCU_TYPE_USB);
		if (ure_read_2(URE_USB_BURST_SIZE, URE_MCU_TYPE_USB) == 0)
			val &= ~URE_DYNAMIC_BURST;
		else
			val |= URE_DYNAMIC_BURST;
		ure_write_1(URE_USB_CSR_DUMMY1, URE_MCU_TYPE_USB, val);
	}

	URE_SETBIT_1(URE_USB_CSR_DUMMY2, URE_MCU_TYPE_USB, URE_EP4_FULL_FC);
	URE_CLRBIT_2(URE_USB_WDT11_CTRL, URE_MCU_TYPE_USB, URE_TIMER11_EN);
	URE_CLRBIT_2(URE_PLA_LED_FEATURE, URE_MCU_TYPE_PLA, URE_LED_MODE_MASK);

	/* The Wii is never a USB 3 host, so this is always the "< SUPER" case. */
	if (s_chipver & URE_CHIP_VER_5C10)
		val = URE_LPM_TIMER_500MS;
	else
		val = URE_LPM_TIMER_500US;
	ure_write_1(URE_USB_LPM_CTRL, URE_MCU_TYPE_USB, val | URE_FIFO_EMPTY_1FB | URE_ROK_EXIT_LPM);

	val = ure_read_2(URE_USB_AFE_CTRL2, URE_MCU_TYPE_USB);
	val &= ~URE_SEN_VAL_MASK;
	val |= URE_SEN_VAL_NORMAL | URE_SEL_RXIDLE;
	ure_write_2(URE_USB_AFE_CTRL2, URE_MCU_TYPE_USB, val);

	ure_write_2(URE_USB_CONNECT_TIMER, URE_MCU_TYPE_USB, 0x0001);

	URE_CLRBIT_2(URE_USB_POWER_CUT, URE_MCU_TYPE_USB, URE_PWR_EN | URE_PHASE2_EN);
	URE_CLRBIT_2(URE_USB_MISC_0, URE_MCU_TYPE_USB, URE_PCUT_STATUS);

	memset(u1u2, 0xff, sizeof(u1u2));
	ure_write_mem(URE_USB_TOLERANCE, URE_MCU_TYPE_USB | URE_BYTE_EN_SIX_BYTES, u1u2, sizeof(u1u2));

	ure_write_2(URE_PLA_MAC_PWR_CTRL, URE_MCU_TYPE_PLA, URE_ALDPS_SPDWN_RATIO);
	ure_write_2(URE_PLA_MAC_PWR_CTRL2, URE_MCU_TYPE_PLA, URE_EEE_SPDWN_RATIO);
	ure_write_2(URE_PLA_MAC_PWR_CTRL3, URE_MCU_TYPE_PLA,
	    URE_PKT_AVAIL_SPDWN_EN | URE_SUSPEND_SPDWN_EN | URE_U1U2_SPDWN_EN | URE_L1_SPDWN_EN);
	ure_write_2(URE_PLA_MAC_PWR_CTRL4, URE_MCU_TYPE_PLA,
	    URE_PWRSAVE_SPDWN_EN | URE_RXDV_SPDWN_EN | URE_TX10MIDLE_EN |
	    URE_TP100_SPDWN_EN | URE_TP500_SPDWN_EN | URE_TP1000_SPDWN_EN | URE_EEE_SPDWN_EN);

	val = ure_read_2(URE_USB_U2P3_CTRL, URE_MCU_TYPE_USB);
	if (!(s_chipver & (URE_CHIP_VER_5C00 | URE_CHIP_VER_5C10)))
		val |= URE_U2P3_ENABLE;
	else
		val &= ~URE_U2P3_ENABLE;
	ure_write_2(URE_USB_U2P3_CTRL, URE_MCU_TYPE_USB, val);

	memset(u1u2, 0x00, sizeof(u1u2));
	ure_write_mem(URE_USB_TOLERANCE, URE_MCU_TYPE_USB | URE_BYTE_EN_SIX_BYTES, u1u2, sizeof(u1u2));

	ure_enable_aldps(0);

	if (s_chipver & (URE_CHIP_VER_5C00 | URE_CHIP_VER_5C10 | URE_CHIP_VER_5C20))
		ure_ocp_reg_write(URE_OCP_ADC_CFG, URE_CKADSEL_L | URE_ADC_EN | URE_EN_EMI_L);
	if (s_chipver & URE_CHIP_VER_5C00)
		ure_ocp_reg_write(URE_OCP_EEE_CFG, ure_ocp_reg_read(URE_OCP_EEE_CFG) & ~URE_CTAP_SHORT_EN);
	ure_ocp_reg_write(URE_OCP_POWER_CFG, ure_ocp_reg_read(URE_OCP_POWER_CFG) | URE_EEE_CLKDIV_EN);
	ure_ocp_reg_write(URE_OCP_DOWN_SPEED, ure_ocp_reg_read(URE_OCP_DOWN_SPEED) | URE_EN_10M_BGOFF);
	ure_ocp_reg_write(URE_OCP_POWER_CFG, ure_ocp_reg_read(URE_OCP_POWER_CFG) | URE_EN_10M_PLLOFF);
	ure_sram_write(URE_SRAM_IMPEDANCE, 0x0b13);
	URE_SETBIT_2(URE_PLA_PHY_PWR, URE_MCU_TYPE_PLA, URE_PFM_PWM_SWITCH);

	/* Enable LPF corner auto tune. */
	ure_sram_write(URE_SRAM_LPF_CFG, 0xf70f);

	/* Adjust 10M amplitude. */
	ure_sram_write(URE_SRAM_10M_AMP1, 0x00af);
	ure_sram_write(URE_SRAM_10M_AMP2, 0x0208);

	ure_rtl8152_nic_reset();

	/* Enable Rx aggregation. */
	URE_CLRBIT_2(URE_USB_USB_CTRL, URE_MCU_TYPE_USB, URE_RX_AGG_DISABLE | URE_RX_ZERO_EN);

	val = ure_read_2(URE_USB_U2P3_CTRL, URE_MCU_TYPE_USB);
	if (!(s_chipver & (URE_CHIP_VER_5C00 | URE_CHIP_VER_5C10)))
		val |= URE_U2P3_ENABLE;
	else
		val &= ~URE_U2P3_ENABLE;
	ure_write_2(URE_USB_U2P3_CTRL, URE_MCU_TYPE_USB, val);

	memset(u1u2, 0xff, sizeof(u1u2));
	ure_write_mem(URE_USB_TOLERANCE, URE_MCU_TYPE_USB | URE_BYTE_EN_SIX_BYTES, u1u2, sizeof(u1u2));
}

/* if_ure's ure_rtl8153b_init, which also brings up the RTL8156(B). */
static void ure_rtl8153b_init(void)
{
	u16 val;
	int i;

	if (s_flags & (URE_FLAG_8156 | URE_FLAG_8156B)) {
		URE_CLRBIT_1(0xd26b, URE_MCU_TYPE_USB, 0x01);
		ure_write_2(0xd32a, URE_MCU_TYPE_USB, 0);
		URE_SETBIT_2(0xcfee, URE_MCU_TYPE_USB, 0x0020);
	}

	if (s_flags & URE_FLAG_8156B)
		URE_SETBIT_2(0xb460, URE_MCU_TYPE_USB, 0x08);

	ure_enable_aldps(0);

	/* Disable U1U2 */
	URE_CLRBIT_2(URE_USB_LPM_CONFIG, URE_MCU_TYPE_USB, URE_LPM_U1U2_EN);

	/* Wait loading flash */
	if (s_chipver == URE_CHIP_VER_7410) {
		if ((ure_read_2(0xd3ae, URE_MCU_TYPE_PLA) & 0x0002) &&
		    !(ure_read_2(0xd284, URE_MCU_TYPE_USB) & 0x0020)) {
			for (i = 0; i < 100; i++) {
				if (ure_read_2(0xd284, URE_MCU_TYPE_USB) & 0x0004)
					break;
				pause_ms(1);
			}
		}
	}

	for (i = 0; i < URE_TIMEOUT; i++) {
		if (ure_read_2(URE_PLA_BOOT_CTRL, URE_MCU_TYPE_PLA) & URE_AUTOLOAD_DONE)
			break;
		pause_ms(10);
	}
	if (i == URE_TIMEOUT)
		logf_("timeout waiting for chip autoload");

	val = ure_phy_status(0);
	/* An RTL8156(B) PHY still in its external init. (if_ure means to do
	 * this but tests it with '&' for '&&', which is never true; Linux's
	 * r8156_init does it, as here.) */
	if (val == URE_PHY_STAT_EXT_INIT && (s_flags & (URE_FLAG_8156 | URE_FLAG_8156B))) {
		ure_ocp_reg_write(0xa468, ure_ocp_reg_read(0xa468) & ~0x0a);
		if (s_flags & URE_FLAG_8156B)
			ure_ocp_reg_write(0xa466, ure_ocp_reg_read(0xa466) & ~0x01);
	}

	val = ure_ocp_reg_read(URE_OCP_BASE_MII + MII_BMCR * 2);
	if (val & BMCR_PDOWN) {
		val &= ~BMCR_PDOWN;
		ure_ocp_reg_write(URE_OCP_BASE_MII + MII_BMCR * 2, val);
	}

	ure_phy_status(URE_PHY_STAT_LAN_ON);

	/* Disable U2P3 */
	URE_CLRBIT_2(URE_USB_U2P3_CTRL, URE_MCU_TYPE_USB, URE_U2P3_ENABLE);

	/* MSC timer, 32760 ms. */
	ure_write_2(URE_USB_MSC_TIMER, URE_MCU_TYPE_USB, 0x0fff);

	/* U1/U2/L1 idle timer, 500 us. */
	ure_write_2(URE_USB_U1U2_TIMER, URE_MCU_TYPE_USB, 500);

	/* Disable power cut */
	URE_CLRBIT_2(URE_USB_POWER_CUT, URE_MCU_TYPE_USB, URE_PWR_EN);
	URE_CLRBIT_2(URE_USB_MISC_0, URE_MCU_TYPE_USB, URE_PCUT_STATUS);

	/* Disable ups */
	URE_CLRBIT_1(URE_USB_POWER_CUT, URE_MCU_TYPE_USB, URE_UPS_EN | URE_USP_PREWAKE);
	URE_CLRBIT_1(0xcfff, URE_MCU_TYPE_USB, 0x01);

	/* Disable queue wake (register types as in the FreeBSD driver) */
	URE_CLRBIT_1(URE_PLA_INDICATE_FALG, URE_MCU_TYPE_USB, URE_UPCOMING_RUNTIME_D3);
	URE_CLRBIT_1(URE_PLA_SUSPEND_FLAG, URE_MCU_TYPE_USB, URE_LINK_CHG_EVENT);
	URE_CLRBIT_2(URE_PLA_EXTRA_STATUS, URE_MCU_TYPE_USB, URE_LINK_CHANGE_FLAG);

	/* Disable runtime suspend */
	ure_write_1(URE_PLA_CRWECR, URE_MCU_TYPE_PLA, URE_CRWECR_CONFIG);
	URE_CLRBIT_2(URE_PLA_CONFIG34, URE_MCU_TYPE_USB, URE_LINK_OFF_WAKE_EN);
	ure_write_1(URE_PLA_CRWECR, URE_MCU_TYPE_PLA, URE_CRWECR_NORAML);

	/* (U1U2 stays disabled: the Wii is a USB 2.0 host.) */

	if (s_flags & URE_FLAG_8156B) {
		URE_CLRBIT_2(0xc010, URE_MCU_TYPE_PLA, 0x0800);
		URE_SETBIT_2(0xe854, URE_MCU_TYPE_PLA, 0x0001);

		/* enable fc timer and set timer to 600 ms. */
		ure_write_2(URE_USB_FC_TIMER, URE_MCU_TYPE_USB, URE_CTRL_TIMER_EN | (600 / 8));

		if (!(ure_read_1(0xdc6b, URE_MCU_TYPE_PLA) & 0x80)) {
			val = ure_read_2(URE_USB_FW_CTRL, URE_MCU_TYPE_USB);
			val |= URE_FLOW_CTRL_PATCH_OPT | 0x0100;
			val &= ~0x08;
			ure_write_2(URE_USB_FW_CTRL, URE_MCU_TYPE_USB, val);
		}

		URE_SETBIT_2(URE_USB_FW_TASK, URE_MCU_TYPE_USB, URE_FC_PATCH_TASK);
	}

	val = ure_read_2(URE_PLA_EXTRA_STATUS, URE_MCU_TYPE_PLA);
	if (ure_get_link_status())
		val |= URE_CUR_LINK_OK;
	else
		val &= ~URE_CUR_LINK_OK;
	val |= URE_POLL_LINK_CHG;
	ure_write_2(URE_PLA_EXTRA_STATUS, URE_MCU_TYPE_PLA, val);

	/* MAC clock speed down */
	if (s_flags & (URE_FLAG_8156 | URE_FLAG_8156B)) {
		ure_write_2(URE_PLA_MAC_PWR_CTRL, URE_MCU_TYPE_PLA, 0x0403);
		val = ure_read_2(URE_PLA_MAC_PWR_CTRL2, URE_MCU_TYPE_PLA);
		val &= ~0xff;
		val |= URE_MAC_CLK_SPDWN_EN | 0x03;
		ure_write_2(URE_PLA_MAC_PWR_CTRL2, URE_MCU_TYPE_PLA, val);
	} else {
		URE_SETBIT_2(URE_PLA_MAC_PWR_CTRL2, URE_MCU_TYPE_USB, URE_MAC_CLK_SPDWN_EN);
	}
	URE_CLRBIT_2(URE_PLA_MAC_PWR_CTRL3, URE_MCU_TYPE_PLA, URE_PLA_MCU_SPDWN_EN);

	/* Enable Rx aggregation. */
	URE_CLRBIT_2(URE_USB_USB_CTRL, URE_MCU_TYPE_USB, URE_RX_AGG_DISABLE | URE_RX_ZERO_EN);

	if (s_flags & URE_FLAG_8156)
		URE_SETBIT_1(0xd4b4, URE_MCU_TYPE_USB, 0x02);

	/* Reset tally */
	URE_SETBIT_2(URE_PLA_RSTTALLY, URE_MCU_TYPE_USB, URE_TALLY_RESET);
}

static void ure_rtl8153b_nic_reset(void)
{
	u16 val;

	/* Disable U1U2 */
	URE_CLRBIT_2(URE_USB_LPM_CONFIG, URE_MCU_TYPE_USB, URE_LPM_U1U2_EN);
	/* Disable U2P3 */
	URE_CLRBIT_2(URE_USB_U2P3_CTRL, URE_MCU_TYPE_USB, URE_U2P3_ENABLE);

	ure_enable_aldps(0);

	/* Enable rxdy_gated */
	URE_SETBIT_2(URE_PLA_MISC_1, URE_MCU_TYPE_PLA, URE_RXDY_GATED_EN);

	ure_disable_teredo();

	URE_CLRBIT_4(URE_PLA_RCR, URE_MCU_TYPE_PLA, URE_RCR_ACPT_ALL);

	ure_reset();

	/* Reset BMU */
	URE_CLRBIT_1(URE_USB_BMU_RESET, URE_MCU_TYPE_USB, URE_BMU_RESET_EP_IN | URE_BMU_RESET_EP_OUT);
	URE_SETBIT_1(URE_USB_BMU_RESET, URE_MCU_TYPE_USB, URE_BMU_RESET_EP_IN | URE_BMU_RESET_EP_OUT);

	URE_CLRBIT_1(URE_PLA_OOB_CTRL, URE_MCU_TYPE_PLA, URE_NOW_IS_OOB);
	URE_CLRBIT_2(URE_PLA_SFF_STS_7, URE_MCU_TYPE_PLA, URE_MCU_BORW_EN);
	if (s_flags & URE_FLAG_8153B) {
		ure_wait_link_list_ready();
		URE_SETBIT_2(URE_PLA_SFF_STS_7, URE_MCU_TYPE_PLA, URE_RE_INIT_LL);
		ure_wait_link_list_ready();
	}

	/* Configure rxvlan: hardware VLAN tagging off */
	val = ure_read_2(0xc012, URE_MCU_TYPE_PLA);
	val &= ~0x00c0;
	ure_write_2(0xc012, URE_MCU_TYPE_PLA, val);

	ure_write_2(URE_PLA_RMS, URE_MCU_TYPE_PLA, URE_FRAMELEN(ETHER_MTU));
	ure_write_1(URE_PLA_MTPS, URE_MCU_TYPE_PLA, URE_MTPS_JUMBO);

	if (s_flags & URE_FLAG_8153B) {
		URE_SETBIT_2(URE_PLA_TCR0, URE_MCU_TYPE_PLA, URE_TCR0_AUTO_FIFO);
		ure_reset();
	}

	/* Configure fc parameter */
	if (s_flags & URE_FLAG_8156) {
		ure_write_2(0xc0a6, URE_MCU_TYPE_PLA, 0x0400);
		ure_write_2(0xc0aa, URE_MCU_TYPE_PLA, 0x0800);
	} else if (s_flags & URE_FLAG_8156B) {
		ure_write_2(0xc0a6, URE_MCU_TYPE_PLA, 0x0200);
		ure_write_2(0xc0aa, URE_MCU_TYPE_PLA, 0x0400);
	}

	/* Configure Rx FIFO threshold. */
	if (s_flags & URE_FLAG_8153B) {
		ure_write_4(URE_PLA_RXFIFO_CTRL0, URE_MCU_TYPE_PLA, URE_RXFIFO_THR1_NORMAL);
		ure_write_2(URE_PLA_RXFIFO_CTRL1, URE_MCU_TYPE_PLA, URE_RXFIFO_THR2_NORMAL);
		ure_write_2(URE_PLA_RXFIFO_CTRL2, URE_MCU_TYPE_PLA, URE_RXFIFO_THR3_NORMAL);
		ure_write_4(URE_USB_RX_BUF_TH, URE_MCU_TYPE_USB, URE_RX_THR_B);
	} else {
		ure_write_2(0xc0a2, URE_MCU_TYPE_PLA,
		    (ure_read_2(0xc0a2, URE_MCU_TYPE_PLA) & ~0xfff) | 0x08);
		ure_write_4(URE_USB_RX_BUF_TH, URE_MCU_TYPE_USB, 0x00600400);
	}

	/* Configure Tx FIFO threshold. */
	if (s_flags & URE_FLAG_8153B) {
		ure_write_4(URE_PLA_TXFIFO_CTRL, URE_MCU_TYPE_PLA, URE_TXFIFO_THR_NORMAL2);
	} else if (s_flags & URE_FLAG_8156) {
		ure_write_2(URE_PLA_TXFIFO_CTRL, URE_MCU_TYPE_PLA, URE_TXFIFO_THR_NORMAL2);
		URE_SETBIT_2(0xd4b4, URE_MCU_TYPE_USB, 0x0002);
	} else if (s_flags & URE_FLAG_8156B) {
		ure_write_2(URE_PLA_TXFIFO_CTRL, URE_MCU_TYPE_PLA, 0x0008);
		ure_write_2(0xe61a, URE_MCU_TYPE_PLA, (URE_FRAMELEN(ETHER_MTU) + 0x100) / 16);
	}

	URE_CLRBIT_2(URE_PLA_MAC_PWR_CTRL3, URE_MCU_TYPE_PLA, URE_PLA_MCU_SPDWN_EN);

	if (s_flags & (URE_FLAG_8156 | URE_FLAG_8156B))
		URE_CLRBIT_2(0xd32a, URE_MCU_TYPE_USB, 0x300);

	ure_enable_aldps(1);

	if (s_flags & (URE_FLAG_8156 | URE_FLAG_8156B)) {
		/* Enable U2P3 */
		URE_SETBIT_2(URE_USB_U2P3_CTRL, URE_MCU_TYPE_USB, URE_U2P3_ENABLE);
	}
}

/* Accept our own address, broadcast and all multicast. */
static void ure_rxfilter(void)
{
	u32 rxmode = ure_read_4(URE_PLA_RCR, URE_MCU_TYPE_PLA);
	rxmode &= ~(URE_RCR_AAP | URE_RCR_AM);
	rxmode |= URE_RCR_APM | URE_RCR_AB | URE_RCR_AM;
	ure_write_4(URE_PLA_MAR0, URE_MCU_TYPE_PLA, 0xffffffff);
	ure_write_4(URE_PLA_MAR4, URE_MCU_TYPE_PLA, 0xffffffff);
	ure_write_4(URE_PLA_RCR, URE_MCU_TYPE_PLA, rxmode);
}

/* Restart autonegotiation, advertising everything the chip can do. */
static void ure_start_autoneg(void)
{
	u16 anar = ANAR_CSMA | ANAR_10 | ANAR_10_FD | ANAR_TX | ANAR_TX_FD | ANAR_FC | ANAR_PAUSE_ASYM;
	ure_ocp_reg_write(URE_OCP_BASE_MII + MII_ANAR * 2, anar);
	if (!(s_flags & URE_FLAG_8152))
		ure_ocp_reg_write(URE_OCP_BASE_MII + MII_100T2CR * 2, GTCR_ADV_1000TFDX | GTCR_ADV_1000THDX);
	if (s_flags & (URE_FLAG_8156 | URE_FLAG_8156B))	/* and 2.5G (if_ure's ure_ifmedia_upd) */
		ure_ocp_reg_write(0xa5d4, ure_ocp_reg_read(0xa5d4) | URE_ADV_2500TFDX);
	ure_ocp_reg_write(URE_OCP_BASE_MII + MII_BMCR * 2, BMCR_AUTOEN | BMCR_STARTNEG);
}

#ifndef RTL_NO_THREAD
/* ---- RX path ------------------------------------------------------------- */
static void rxq_push(const u8 *frame, u32 len)
{
	int next;
	if (len > RTL_MAX_FRAME) {
		s_stats.rx_errors++;
		return;
	}
	LWP_MutexLock(s_qlock);
	next = (s_qhead + 1) % RX_QUEUE_SLOTS;
	if (next == s_qtail) {
		LWP_MutexUnlock(s_qlock);
		s_stats.rx_dropped++;
		return;
	}
	LWP_MutexUnlock(s_qlock);

	/* Only this thread writes slot s_qhead, and the consumer never reads it
	 * until s_qhead moves past it, so the copy can happen unlocked. */
	memcpy(s_q + s_qhead * RTL_MAX_FRAME, frame, len);
	s_qlen[s_qhead] = len;

	LWP_MutexLock(s_qlock);
	s_qhead = next;
	LWP_MutexUnlock(s_qlock);
	s_stats.rx_frames++;
}

/* One bulk-IN transfer holds one or more frames, each preceded by a 24-byte
 * descriptor and padded to 8 bytes. Length in the descriptor includes CRC. */
static void rx_parse(const u8 *buf, int actlen)
{
	int off = 0;
	while (actlen > 0) {
		u32 len;
		if (actlen < RXPKT_HDR_LEN) {
			s_stats.rx_errors++;
			return;
		}
		len = get_le32(buf + off) & URE_RXPKT_LEN_MASK;
		off += RXPKT_HDR_LEN;
		actlen -= RXPKT_HDR_LEN;

		if (len >= URE_RXPKT_LEN_MASK || (int)len > actlen) {
			/* We can't know where the next frame starts; drop the rest. */
			s_stats.rx_errors++;
			return;
		}
		if (len >= ETHER_HDR_LEN + ETHER_CRC_LEN)
			rxq_push(buf + off, len - ETHER_CRC_LEN);

		off += ROUNDUP(len, URE_RXPKT_ALIGN);
		actlen -= ROUNDUP(len, URE_RXPKT_ALIGN);
	}
}

static void *rx_thread(void *arg)
{
	int consecutive_errors = 0;
	(void)arg;
	while (s_running) {
		s32 r = USB_ReadBlkMsg(s_fd, s_ep_in, (u16)s_rx_bufsz, s_rx);
		if (!s_running)
			break;
		if (r < 0) {
			s_stats.rx_errors++;
			s_stats.last_usb_error = r;
			if (++consecutive_errors >= 3) {
				USB_ClearHalt(s_fd, s_ep_in);
				consecutive_errors = 0;
			}
			usleep(20 * 1000);
			continue;
		}
		consecutive_errors = 0;
		s_stats.rx_transfers++;
		if (r > 0)
			rx_parse(s_rx, r);
	}
	return NULL;
}

#endif /* RTL_NO_THREAD */

/* ---- USB discovery ------------------------------------------------------- */
static int id_supported(u16 vid, u16 pid)
{
	unsigned i;
	for (i = 0; i < sizeof(rtl_ids) / sizeof(rtl_ids[0]); i++)
		if (rtl_ids[i].vid == vid && rtl_ids[i].pid == pid)
			return 1;
	return 0;
}

static u16 fix_mps(u16 mps)
{
	/* Valid sizes are 8..1024; if it's outside that, it's byte-swapped. */
	if (mps < 8 || mps > 1024)
		mps = (u16)((mps >> 8) | (mps << 8));
	return mps;
}

/* Fills s_ep_in/s_ep_out from the device's descriptors. Returns the
 * interface class (0xff = vendor mode, which is what we need). */
static int find_endpoints(int *iface_class)
{
	usb_devdesc dd;
	int c, i, e;

	s_ep_in = s_ep_out = 0;
	*iface_class = -1;
	if (USB_GetDescriptors(s_fd, &dd) < 0)
		return fail("couldn't read USB descriptors");

	for (c = 0; c < dd.bNumConfigurations && dd.configurations; c++) {
		usb_configurationdesc *cd = &dd.configurations[c];
		for (i = 0; i < cd->bNumInterfaces && cd->interfaces; i++) {
			usb_interfacedesc *id = &cd->interfaces[i];
			*iface_class = id->bInterfaceClass;
			logf_("config %d iface %d: class %02x, %d endpoints",
			      cd->bConfigurationValue, id->bInterfaceNumber,
			      id->bInterfaceClass, id->bNumEndpoints);
			for (e = 0; e < id->bNumEndpoints && id->endpoints; e++) {
				usb_endpointdesc *ep = &id->endpoints[e];
				if ((ep->bmAttributes & 3) != 2) /* bulk only */
					continue;
				if (ep->bEndpointAddress & USB_ENDPOINT_IN) {
					if (!s_ep_in) s_ep_in = ep->bEndpointAddress;
				} else if (!s_ep_out) {
					s_ep_out = ep->bEndpointAddress;
					s_ep_out_mps = fix_mps(ep->wMaxPacketSize);
				}
			}
			if (s_ep_in && s_ep_out)
				break;
		}
		if (s_ep_in && s_ep_out)
			break;
	}
	USB_FreeDescriptors(&dd);

	if (!s_ep_in || !s_ep_out)
		return fail("no bulk endpoints found (interface class %02x)", *iface_class);
	logf_("bulk IN 0x%02x, bulk OUT 0x%02x (max packet %u)", s_ep_in, s_ep_out, s_ep_out_mps);
	return 0;
}

static int find_and_open(u32 wait_ms)
{
	usb_device_entry list[32];
	u8 count = 0;
	u32 waited = 0;
	int i;

	for (;;) {
		count = 0;
		if (USB_GetDeviceList(list, 32, 0, &count) < 0)
			count = 0;
		for (i = 0; i < count; i++) {
			if (!id_supported(list[i].vid, list[i].pid))
				continue;
			s_vid = list[i].vid;
			s_pid = list[i].pid;
			/* device_id 0 means the old /dev/usb/oh0 interface (USB 1.1). */
			s_full_speed = (list[i].device_id == 0);
			logf_("found %04x:%04x (device id %08x)%s", s_vid, s_pid,
			      (unsigned)list[i].device_id, s_full_speed ? " via USB 1.1 (oh0)" : "");
			if (USB_OpenDevice(list[i].device_id, s_vid, s_pid, &s_fd) < 0 || s_fd == -1) {
				s_fd = -1;
				return fail("found %04x:%04x but couldn't open it", s_vid, s_pid);
			}
			return 0;
		}
		/* A list that has devices but none of ours won't grow one: don't
		 * keep everyone else waiting for the full timeout. */
		if (waited >= wait_ms || (count > 0 && waited >= 300))
			break;
		pause_ms(100);
		waited += 100;
	}

	/* Help the user: list what we did see. */
	for (i = 0; i < count; i++)
		logf_("USB device present: %04x:%04x (not a supported Realtek adapter)",
		      list[i].vid, list[i].pid);
	return fail("no supported Realtek adapter found (%u USB devices seen)", count);
}

/* ---- Public API ---------------------------------------------------------- */
void rtl_set_log(rtl_log_fn fn) { s_log = fn; }
const char *rtl_last_error(void) { return s_err; }
rtl_chip_t rtl_chip(void) { return s_chip; }
u16 rtl_chip_version(void) { return s_ver; }
u16 rtl_usb_vid(void) { return s_vid; }
u16 rtl_usb_pid(void) { return s_pid; }
void rtl_get_mac(u8 mac[6]) { memcpy(mac, s_mac, 6); }
void rtl_get_stats(rtl_stats_t *out) { *out = s_stats; }

const char *rtl_chip_name(void)
{
	switch (s_chip) {
	case RTL_CHIP_8152:  return "RTL8152";
	case RTL_CHIP_8153:  return "RTL8153";
	case RTL_CHIP_8153B: return "RTL8153B";
	case RTL_CHIP_8156:  return "RTL8156";
	case RTL_CHIP_8156B: return "RTL8156B";
	default:             return "unknown";
	}
}

static int alloc_buffers(void)
{
	if (!s_ctl) s_ctl = memalign(32, 64);
	if (!s_tx)  s_tx  = memalign(32, ROUNDUP(TXPKT_HDR_LEN + RTL_MAX_FRAME + 4, 32));
	if (!s_rx)  s_rx  = memalign(32, RTL_RX_XFER_MAX);
#ifndef RTL_NO_THREAD
	if (!s_q)   s_q   = memalign(32, RX_QUEUE_SLOTS * RTL_MAX_FRAME);
	if (!s_rx_stack) s_rx_stack = memalign(32, RX_THREAD_STACK);
	if (!s_q || !s_rx_stack)
		return fail("out of memory");
	if (s_qlock == LWP_MUTEX_NULL)
		LWP_MutexInit(&s_qlock, false);
#endif
	if (!s_ctl || !s_tx || !s_rx)
		return fail("out of memory");
	return 0;
}

/* After the device is open: endpoints, the chip, its MAC address. */
static int open_tail(void)
{
	int iface_class;

	if (find_endpoints(&iface_class) < 0)
		goto err;
	if (iface_class != 0xff) {
		/* Some RTL8153 boards default to a CDC (ECM/NCM) configuration.
		 * The vendor-mode configuration is #1. */
		logf_("interface class %02x is not vendor mode; selecting configuration 1", iface_class);
		USB_SetConfiguration(s_fd, 1);
		pause_ms(200);
		if (find_endpoints(&iface_class) < 0)
			goto err;
		if (iface_class != 0xff) {
			fail("adapter stayed in CDC mode (class %02x); not supported yet", iface_class);
			goto err;
		}
	}

	ure_read_chipver();
	if (s_stats.ctrl_errors) {
		fail("register reads fail (USB error %d)", s_stats.last_usb_error);
		goto err;
	}
	logf_("chip version 0x%04x -> %s", s_ver, rtl_chip_name());
	if (s_chip == RTL_CHIP_UNKNOWN) {
		fail("unsupported chip version 0x%04x", s_ver);
		goto err;
	}

	/* 16 KB for every chip (if_ure reads 32 KB from an RTL8153 and 48 KB from
	 * an RTL8156): reads over 16 KB lose data on the Wii (lwipopts.h), so
	 * rtl_configure sizes the aggregates of the chips that make them bigger
	 * (RTL8153, RTL8153B, RTL8156) to fit 16 KB. */
	s_rx_bufsz = RTL_RX_XFER_MAX;

	if (s_flags & URE_FLAG_8152)
		ure_rtl8152_init();
	else if (s_flags & (URE_FLAG_8153B | URE_FLAG_8156 | URE_FLAG_8156B))
		ure_rtl8153b_init();
	else
		ure_rtl8153_init();

	{
		u8 mac[8];
		if (s_chipver & (URE_CHIP_VER_4C00 | URE_CHIP_VER_4C10))
			ure_read_mem(URE_PLA_IDR, URE_MCU_TYPE_PLA, mac, 8);
		else
			ure_read_mem(URE_PLA_BACKUP, URE_MCU_TYPE_PLA, mac, 8);
		memcpy(s_mac, mac, 6);
	}
	if (!(s_mac[0] | s_mac[1] | s_mac[2] | s_mac[3] | s_mac[4] | s_mac[5])) {
		/* No address programmed: make up a locally administered one. */
		u32 t = (u32)gettime();
		s_mac[0] = 0x02; s_mac[1] = 0x57; /* 'W' */
		s_mac[2] = t >> 24; s_mac[3] = t >> 16; s_mac[4] = t >> 8; s_mac[5] = t;
		logf_("no MAC address in chip; using a random one");
	}
	logf_("MAC %02x:%02x:%02x:%02x:%02x:%02x", s_mac[0], s_mac[1], s_mac[2], s_mac[3], s_mac[4], s_mac[5]);
	if (s_stats.ctrl_errors)
		logf_("warning: %u register accesses failed during init (last error %d)",
		      s_stats.ctrl_errors, s_stats.last_usb_error);
	return 0;

err:
	USB_CloseDevice(&s_fd);
	s_fd = -1;
	return -1;
}

static int open_begin(void)
{
	memset(&s_stats, 0, sizeof(s_stats));
	s_err[0] = 0;
	s_chip = RTL_CHIP_UNKNOWN;
	return alloc_buffers();
}

int rtl_open(u32 wait_ms)
{
	s32 r;

	if (open_begin() < 0)
		return -1;

	r = USB_Initialize();
	if (r < 0)
		return fail("USB_Initialize failed (%d)", r);

	if (find_and_open(wait_ms) < 0)
		return -1;
	return open_tail();
}

int rtl_match(u16 vid, u16 pid)
{
	return id_supported(vid, pid);
}

int rtl_open_device(s32 device_id, u16 vid, u16 pid)
{
	if (open_begin() < 0)
		return -1;
	s_vid = vid;
	s_pid = pid;
	/* device_id 0 means the old /dev/usb/oh0 interface (USB 1.1). */
	s_full_speed = (device_id == 0);
	logf_("found %04x:%04x (device id %08x)%s", s_vid, s_pid,
	      (unsigned)device_id, s_full_speed ? " via USB 1.1 (oh0)" : "");
	if (USB_OpenDevice(device_id, s_vid, s_pid, &s_fd) < 0 || s_fd == -1) {
		s_fd = -1;
		return fail("found %04x:%04x but couldn't open it", s_vid, s_pid);
	}
	return open_tail();
}

void rtl_close(void)
{
	if (s_fd != -1)
		USB_CloseDevice(&s_fd);
	s_fd = -1;
}

u32 rtl_ctrl_errors(void)
{
	return s_stats.ctrl_errors;
}

int rtl_configure(void)
{
	u32 reg;
	u8 mac[8];
	u16 cpcr;

	if (s_fd == -1)
		return fail("device not open");

	if (s_flags & (URE_FLAG_8153B | URE_FLAG_8156 | URE_FLAG_8156B))
		ure_rtl8153b_nic_reset();
	else
		ure_reset();

	/* Set MAC address. */
	memset(mac, 0, sizeof(mac));
	memcpy(mac, s_mac, 6);
	ure_write_1(URE_PLA_CRWECR, URE_MCU_TYPE_PLA, URE_CRWECR_CONFIG);
	ure_write_mem(URE_PLA_IDR, URE_MCU_TYPE_PLA | URE_BYTE_EN_SIX_BYTES, mac, 8);
	ure_write_1(URE_PLA_CRWECR, URE_MCU_TYPE_PLA, URE_CRWECR_NORAML);

	/* RX early (aggregation) timeout and size. */
	if (s_flags & URE_FLAG_8153) {
		reg = (s_full_speed ? URE_COALESCE_SLOW : URE_COALESCE_HIGH) / 8;
		ure_write_2(URE_USB_RX_EARLY_AGG, URE_MCU_TYPE_USB, reg);
		reg = s_rx_bufsz - (URE_FRAMELEN(ETHER_MTU) + RXPKT_HDR_LEN + URE_RXPKT_ALIGN);
		ure_write_2(URE_USB_RX_EARLY_SIZE, URE_MCU_TYPE_USB, reg / 4);
	} else if (s_flags & URE_FLAG_8153B) {
		ure_write_2(URE_USB_RX_EARLY_AGG, URE_MCU_TYPE_USB, 158);
		ure_write_2(URE_USB_RX_EXTRA_AGG_TMR, URE_MCU_TYPE_USB, 1875);
		reg = s_rx_bufsz - (URE_FRAMELEN(ETHER_MTU) + RXPKT_HDR_LEN + URE_RXPKT_ALIGN);
		ure_write_2(URE_USB_RX_EARLY_SIZE, URE_MCU_TYPE_USB, reg / 8);
		ure_write_1(URE_USB_UPT_RXDMA_OWN, URE_MCU_TYPE_USB, URE_OWN_UPDATE | URE_OWN_CLEAR);
	} else if (s_flags & (URE_FLAG_8156 | URE_FLAG_8156B)) {
		/* if_ure sizes this for a 48 KB transfer; the size here is the
		 * buffer the reads use (16 KB, open_tail), so that no aggregate
		 * can be bigger than it. */
		ure_write_2(URE_USB_RX_EARLY_AGG, URE_MCU_TYPE_USB, 80);
		ure_write_2(URE_USB_RX_EXTRA_AGG_TMR, URE_MCU_TYPE_USB, 1875);
		reg = s_rx_bufsz - (URE_FRAMELEN(ETHER_MTU) + RXPKT_HDR_LEN + URE_RXPKT_ALIGN);
		ure_write_2(URE_USB_RX_EARLY_SIZE, URE_MCU_TYPE_USB, reg / 8);
		ure_write_1(URE_USB_UPT_RXDMA_OWN, URE_MCU_TYPE_USB, URE_OWN_UPDATE | URE_OWN_CLEAR);
	}

	if (s_flags & URE_FLAG_8156B) {
		URE_CLRBIT_2(URE_USB_FW_TASK, URE_MCU_TYPE_USB, URE_FC_PATCH_TASK);
		pause_ms(2);
		URE_SETBIT_2(URE_USB_FW_TASK, URE_MCU_TYPE_USB, URE_FC_PATCH_TASK);
	}

	/* Reset the packet filter. */
	URE_CLRBIT_2(URE_PLA_FMC, URE_MCU_TYPE_PLA, URE_FMC_FCR_MCU_EN);
	URE_SETBIT_2(URE_PLA_FMC, URE_MCU_TYPE_PLA, URE_FMC_FCR_MCU_EN);

	/* No hardware VLAN tag stripping. */
	cpcr = ure_read_2(URE_PLA_CPCR, URE_MCU_TYPE_PLA);
	cpcr &= ~URE_CPCR_RX_VLAN;
	ure_write_2(URE_PLA_CPCR, URE_MCU_TYPE_PLA, cpcr);

	/* Enable transmit and receive. */
	URE_SETBIT_1(URE_PLA_CR, URE_MCU_TYPE_PLA, URE_CR_RE | URE_CR_TE);
	URE_CLRBIT_2(URE_PLA_MISC_1, URE_MCU_TYPE_PLA, URE_RXDY_GATED_EN);

	ure_rxfilter();
	ure_start_autoneg();

	USB_ClearHalt(s_fd, s_ep_in);
	USB_ClearHalt(s_fd, s_ep_out);
	return 0;
}

void rtl_get_device(rtl_device_t *out)
{
	memset(out, 0, sizeof(*out));
	out->fd = s_fd;
	out->vid = s_vid;
	out->pid = s_pid;
	out->ep_in = s_ep_in;
	out->ep_out = s_ep_out;
	out->ep_out_mps = s_ep_out_mps;
	out->chip = s_chip;
	out->chip_version = s_ver;
	out->rx_bufsz = s_rx_bufsz;
	out->full_speed = s_full_speed;
	memcpy(out->mac, s_mac, 6);
}

#ifndef RTL_NO_THREAD
int rtl_start(void)
{
	if (rtl_configure() < 0)
		return -1;
	s_qhead = s_qtail = 0;
	s_link = 0;
	s_running = 1;
	if (LWP_CreateThread(&s_rx_thread, rx_thread, NULL, s_rx_stack, RX_THREAD_STACK, RX_THREAD_PRIO) < 0) {
		s_running = 0;
		return fail("couldn't create RX thread");
	}
	logf_("started (RX buffer %u bytes)", s_rx_bufsz);
	return 0;
}

void rtl_stop(void)
{
	if (s_fd == -1)
		return;
	s_running = 0;
	ure_write_1(URE_PLA_CR, URE_MCU_TYPE_PLA, 0); /* RX/TX off */
	/* Closing the device makes the pending bulk read fail, which lets the
	 * RX thread see s_running == 0 and exit. */
	USB_CloseDevice(&s_fd);
	s_fd = -1;
	/* The RX buffer and stack are deliberately not freed: if IOS completes
	 * the cancelled read late it must not land in reused memory. */
}


u8 *rtl_tx_buffer(void) { return s_tx + TXPKT_HDR_LEN; }

int rtl_tx_send(u16 len)
{
	u32 total;
	s32 r;

	if (s_fd == -1 || !s_link)
		return -1;
	if (len > RTL_MAX_FRAME) {
		s_stats.tx_errors++;
		return -1;
	}
	/* Pad runt frames to the 60-byte Ethernet minimum. */
	if (len < 60) {
		memset(s_tx + TXPKT_HDR_LEN + len, 0, 60 - len);
		len = 60;
	}
	/* If the transfer is an exact multiple of the max packet size, the host
	 * would need to send a zero-length packet to end it. Avoid the question
	 * by adding 4 bytes of padding to the frame instead. */
	total = TXPKT_HDR_LEN + len;
	if (s_ep_out_mps && (total % s_ep_out_mps) == 0) {
		memset(s_tx + TXPKT_HDR_LEN + len, 0, 4);
		len += 4;
		total += 4;
	}

	put_le32(s_tx, (len & URE_TXPKT_LEN_MASK) | URE_TKPKT_TX_FS | URE_TKPKT_TX_LS);
	put_le32(s_tx + 4, 0);

	r = USB_WriteBlkMsg(s_fd, s_ep_out, (u16)total, s_tx);
	if (r < 0) {
		s_stats.tx_errors++;
		s_stats.last_usb_error = r;
		return -1;
	}
	s_stats.tx_frames++;
	return 0;
}

int rtl_rx_next(const u8 **data)
{
	int len = 0;
	LWP_MutexLock(s_qlock);
	if (s_qtail != s_qhead) {
		*data = s_q + s_qtail * RTL_MAX_FRAME;
		len = s_qlen[s_qtail];
	}
	LWP_MutexUnlock(s_qlock);
	return len;
}

void rtl_rx_release(void)
{
	LWP_MutexLock(s_qlock);
	if (s_qtail != s_qhead)
		s_qtail = (s_qtail + 1) % RX_QUEUE_SLOTS;
	LWP_MutexUnlock(s_qlock);
}
#endif /* RTL_NO_THREAD */

int rtl_link_poll(int *speed_mbps, int *full_duplex)
{
	u16 st;
	u32 before = s_stats.ctrl_errors;
	if (s_fd == -1)
		return -1;
	st = ure_read_2(URE_PLA_PHYSTATUS, URE_MCU_TYPE_PLA);
	if (s_stats.ctrl_errors != before)
		return -1;
	if ((st & URE_PHYSTATUS_LINK) && !s_link && (s_flags & (URE_FLAG_8156 | URE_FLAG_8156B))) {
		/* if_ure's ure_link_state, when an RTL8156's link comes up */
		URE_SETBIT_1(URE_PLA_CR, URE_MCU_TYPE_PLA, URE_CR_RE | URE_CR_TE);
		if (st & URE_PHYSTATUS_2500MBPS)
			URE_CLRBIT_2(URE_PLA_MAC_PWR_CTRL4, URE_MCU_TYPE_PLA, 0x40);
		else
			URE_SETBIT_2(URE_PLA_MAC_PWR_CTRL4, URE_MCU_TYPE_PLA, 0x40);
	}
	s_link = (st & URE_PHYSTATUS_LINK) ? 1 : 0;
	if (speed_mbps)
		*speed_mbps = (st & URE_PHYSTATUS_2500MBPS) ? 2500 :
		              (st & URE_PHYSTATUS_1000MBPS) ? 1000 :
		              (st & URE_PHYSTATUS_100MBPS) ? 100 :
		              (st & URE_PHYSTATUS_10MBPS) ? 10 : 0;
	if (full_duplex)	/* (2.5G is full duplex only) */
		*full_duplex = (st & (URE_PHYSTATUS_FDX | URE_PHYSTATUS_2500MBPS)) ? 1 : 0;
	return s_link;
}
