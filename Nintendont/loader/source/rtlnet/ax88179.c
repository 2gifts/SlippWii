/*
 * loader/source/rtlnet/ax88179.c
 * ASIX AX88178A / AX88179 / AX88179A USB gigabit Ethernet: the loader's part
 * (common/include/RtlNet.h has the whole picture; the runtime, receive and
 * send framing and the link, is kernel/rtlnet/drv_ax88179.c).
 *
 * The chip programming (register access, power-up, RX filter, medium, the
 * firmware mode of the AX88179A, the USB IDs) is ported from FreeBSD's
 * if_axge driver:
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
 * Wii port: same license. What differs from if_axge:
 *  - no USB SET_CONFIGURATION before the power-up (if_axge's axge_reset);
 *    the chip is powered up once (axge_chip_init), as Linux's driver does;
 *  - no checksum offload (lwIP checks and makes its own checksums);
 *  - every multicast frame is accepted rather than a hash of the joined
 *    groups (lwIP joins none);
 *  - the PHY is programmed directly (advertise 10/100/1000, both pause
 *    bits, restart autonegotiation) rather than through FreeBSD's mii layer;
 *  - the RX aggregation gets a default before the link is up (the kernel
 *    sets the one for the link's speed when the link comes up, as if_axge's
 *    axge_miibus_statchg does).
 */
#include <gccore.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <malloc.h>
#include <unistd.h>
#include <ogc/lwp_watchdog.h>

#include "usb_ogc.h"
#include "ax88179.h"

/* ---- registers (if_axgereg.h) ---------------------------------------------- */
#define AXGE_ACCESS_MAC		0x01
#define AXGE_ACCESS_PHY		0x02
#define AXGE_FW_MODE		0x08
#define AXGE_FW_MODE_178A179	0x0000

#define AXGE_PLSR		0x02
#define AXGE_RCR		0x0b
#define RCR_ACPT_ALL_MCAST	0x0002
#define RCR_ACPT_BCAST		0x0008
#define RCR_START		0x0080
#define RCR_DROP_CRCERR		0x0100
#define AXGE_NIDR		0x10
#define AXGE_MSR		0x22
#define MSR_GM			0x0001
#define MSR_FD			0x0002
#define MSR_RFC			0x0010
#define MSR_TFC			0x0020
#define MSR_RE			0x0100
#define AXGE_MMSR		0x24
#define AXGE_EPPRCR		0x26
#define EPPRCR_IPRL		0x0020
#define AXGE_RX_BULKIN_QCTRL	0x2e
#define AXGE_CLK_SELECT		0x33
#define AXGE_CLK_SELECT_BCS	0x01
#define AXGE_CLK_SELECT_ACS	0x02
#define AXGE_CRCR		0x34
#define AXGE_CTCR		0x35
#define AXGE_PWLHR		0x54
#define AXGE_PWLLR		0x55
#define AXGE_PHY_ADDR		3

/* ---- MII (IEEE 802.3 clause 22) ----------------------------------------------- */
#define MII_BMCR		0x00
#define MII_ANAR		0x04
#define MII_100T2CR		0x09
#define BMCR_AUTOEN		0x1000
#define BMCR_STARTNEG		0x0200
#define ANAR_CSMA		0x0001
#define ANAR_10			0x0020
#define ANAR_10_FD		0x0040
#define ANAR_TX			0x0080
#define ANAR_TX_FD		0x0100
#define ANAR_FC			0x0400
#define ANAR_PAUSE_ASYM		0x0800
#define GTCR_ADV_1000THDX	0x0100
#define GTCR_ADV_1000TFDX	0x0200

/* if_axge's axge_bulk_size[0]: what Linux's driver also sets at reset. The
 * kernel replaces it with the one for the link's speed (drv_ax88179.c). */
static const u8 bulk_default[5] = { 7, 0x4f, 0x00, 0x12, 0xff };

/* ---- USB IDs: FreeBSD's axge_devs, and the adapters Linux's ax88179_178a
 * drives with the same chip core (all in their vendor-class configuration) */
static const struct { u16 vid, pid; } ax_ids[] = {
	{ 0x0b95, 0x178a },	/* ASIX AX88178A */
	{ 0x0b95, 0x1790 },	/* ASIX AX88179 / AX88179A */
	{ 0x050d, 0x0128 },	/* Belkin B2B128 */
	{ 0x2001, 0x4a00 },	/* D-Link DUB-1312 */
	{ 0x17ef, 0x304b },	/* Lenovo USB 3.0 Ethernet */
	{ 0x0df6, 0x0072 },	/* Sitecom LN-032 */
	{ 0x04e8, 0xa100 },	/* Samsung */
	{ 0x0930, 0x0a13 },	/* Toshiba */
	{ 0x04b4, 0x3610 },	/* Cypress GX3 */
	{ 0x0711, 0x0179 },	/* Magic Control Technology */
	{ 0x07c9, 0x000e },	/* Allied Telesis AT-UMC2000 */
	{ 0x07c9, 0x000f },	/* Allied Telesis AT-UMC200 */
	{ 0x07c9, 0x0010 },	/* Allied Telesis AT-UMC2000/SP */
};

/* ---- state ------------------------------------------------------------------------ */
static s32 s_fd = -1;
static u16 s_vid, s_pid, s_bcd;
static u8 s_ep_in, s_ep_out;
static u16 s_ep_out_mps = 512;
static int s_full_speed;
static int s_chip;
static u8 s_mac[6];
static u8 *s_ctl;		/* 32-byte aligned control buffer */
static u32 s_ctrl_errors;
static s32 s_last_usb_error;
static char s_err[128];
static ax_log_fn s_log;

static void logf_(const char *fmt, ...)
{
	char buf[160];
	va_list ap;
	if (!s_log)
		return;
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

/* ---- register access (if_axge's axge_read_mem / axge_write_mem): the
 * register in wValue, the length (or, for the PHY, the register) in wIndex */
static int ax_read_mem(u8 cmd, u16 index, u16 val, void *buf, u16 len)
{
	s32 r;
	if (len > 32)
		return -1;
	memset(s_ctl, 0, len);
	r = USB_OGC_ReadCtrlMsg(s_fd, USB_CTRLTYPE_DIR_DEVICE2HOST | USB_CTRLTYPE_TYPE_VENDOR | USB_CTRLTYPE_REC_DEVICE,
	                        cmd, val, index, len, s_ctl);
	if (r < 0) {
		s_ctrl_errors++;
		s_last_usb_error = r;
		memset(buf, 0, len);
		return r;
	}
	memcpy(buf, s_ctl, len);
	return 0;
}

static int ax_write_mem(u8 cmd, u16 index, u16 val, const void *buf, u16 len)
{
	s32 r;
	if (len > 32)
		return -1;
	memcpy(s_ctl, buf, len);
	r = USB_OGC_WriteCtrlMsg(s_fd, USB_CTRLTYPE_DIR_HOST2DEVICE | USB_CTRLTYPE_TYPE_VENDOR | USB_CTRLTYPE_REC_DEVICE,
	                         cmd, val, index, len, s_ctl);
	if (r < 0) {
		s_ctrl_errors++;
		s_last_usb_error = r;
		return r;
	}
	return 0;
}

static u8 ax_read_cmd_1(u8 cmd, u16 reg)
{
	u8 v = 0;
	ax_read_mem(cmd, 1, reg, &v, 1);
	return v;
}

static void ax_write_cmd_1(u8 cmd, u16 reg, u8 val)
{
	ax_write_mem(cmd, 1, reg, &val, 1);
}

static u16 ax_read_cmd_2(u8 cmd, u16 index, u16 reg)
{
	u8 v[2] = { 0, 0 };
	ax_read_mem(cmd, index, reg, v, 2);
	return (u16)(v[0] | (v[1] << 8));	/* the chip is little-endian */
}

static void ax_write_cmd_2(u8 cmd, u16 index, u16 reg, u16 val)
{
	u8 v[2];
	v[0] = (u8)val;
	v[1] = (u8)(val >> 8);
	ax_write_mem(cmd, index, reg, v, 2);
}

static void phy_write(u16 reg, u16 val)
{
	ax_write_cmd_2(AXGE_ACCESS_PHY, reg, AXGE_PHY_ADDR, val);
}

/* ---- USB IDs, endpoints ------------------------------------------------------------- */
int ax_match(u16 vid, u16 pid)
{
	unsigned i;
	for (i = 0; i < sizeof(ax_ids) / sizeof(ax_ids[0]); i++)
		if (ax_ids[i].vid == vid && ax_ids[i].pid == pid)
			return 1;
	return 0;
}

static u16 swap16(u16 v) { return (u16)((v >> 8) | (v << 8)); }

static u16 fix_mps(u16 mps)
{
	/* Valid sizes are 8..1024; outside that, it's byte-swapped. */
	if (mps < 8 || mps > 1024)
		mps = swap16(mps);
	return mps;
}

/* The bulk endpoints of the vendor-class interface, and bcdDevice. Returns
 * 0xff when found; else the class of the last interface seen (0x100: no
 * interface; 0x101: a vendor one without both bulk endpoints), or -1 when the
 * descriptors can't be read. */
static int find_endpoints(void)
{
	usb_devdesc dd;
	int c, i, e, cls = 0x100;

	s_ep_in = s_ep_out = 0;
	if (USB_OGC_GetDescriptors(s_fd, &dd) < 0)
		return fail("couldn't read the USB descriptors");
	/* The descriptor's words arrive in either order depending on the USB
	 * interface (USBV5 or OH0): the vendor ID it carries tells which. */
	s_bcd = dd.idVendor == s_vid ? dd.bcdDevice : swap16(dd.bcdDevice);

	for (c = 0; c < dd.bNumConfigurations && dd.configurations; c++) {
		usb_configurationdesc *cd = &dd.configurations[c];
		for (i = 0; i < cd->bNumInterfaces && cd->interfaces; i++) {
			usb_interfacedesc *id = &cd->interfaces[i];
			cls = id->bInterfaceClass;
			logf_("config %d iface %d: class %02x, %d endpoints", cd->bConfigurationValue,
			      id->bInterfaceNumber, id->bInterfaceClass, id->bNumEndpoints);
			if (cls != 0xff)
				continue;
			for (e = 0; e < id->bNumEndpoints && id->endpoints; e++) {
				usb_endpointdesc *ep = &id->endpoints[e];
				if ((ep->bmAttributes & 3) != 2)	/* bulk only */
					continue;
				if (ep->bEndpointAddress & USB_ENDPOINT_IN) {
					if (!s_ep_in)
						s_ep_in = ep->bEndpointAddress;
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
	USB_OGC_FreeDescriptors(&dd);
	if (s_ep_in && s_ep_out) {
		logf_("bulk IN 0x%02x, bulk OUT 0x%02x (max packet %u), bcdDevice %04x",
		      s_ep_in, s_ep_out, s_ep_out_mps, s_bcd);
		return 0xff;
	}
	return cls == 0xff ? 0x101 : cls;
}

/* ---- the chip -------------------------------------------------------------------------- */

/* if_axge's axge_chip_init: power the PHY up, select the clocks, and put an
 * AX88179A in the firmware mode whose frame layout is the AX88179's. */
static void chip_init(void)
{
	ax_write_cmd_2(AXGE_ACCESS_MAC, 2, AXGE_EPPRCR, 0);
	ax_write_cmd_2(AXGE_ACCESS_MAC, 2, AXGE_EPPRCR, EPPRCR_IPRL);
	pause_ms(250);
	ax_write_cmd_1(AXGE_ACCESS_MAC, AXGE_CLK_SELECT, AXGE_CLK_SELECT_ACS | AXGE_CLK_SELECT_BCS);
	pause_ms(100);
	if (s_chip == AX_CHIP_179A)
		ax_write_cmd_1(AXGE_FW_MODE, AXGE_FW_MODE_178A179, 0);
}

const char *ax_chip_name(void)
{
	switch (s_chip) {
	case AX_CHIP_178A: return "AX88178A";
	case AX_CHIP_179:  return "AX88179";
	case AX_CHIP_179A: return "AX88179A";
	default:           return "ASIX (unknown)";
	}
}

int ax_open_device(s32 device_id, u16 vid, u16 pid)
{
	int cls;

	s_err[0] = 0;
	s_ctrl_errors = 0;
	s_last_usb_error = 0;
	s_chip = 0;
	if (!s_ctl)
		s_ctl = memalign(32, 32);
	if (!s_ctl)
		return fail("out of memory");

	s_vid = vid;
	s_pid = pid;
	/* device_id 0 means the old /dev/usb/oh0 interface (USB 1.1). */
	s_full_speed = (device_id == 0);
	logf_("found %04x:%04x (device id %08x)%s", vid, pid, (unsigned)device_id,
	      s_full_speed ? " via USB 1.1 (oh0)" : "");
	if (USB_OGC_OpenDevice(device_id, vid, pid, &s_fd) < 0 || s_fd == -1) {
		s_fd = -1;
		return fail("found %04x:%04x but couldn't open it", vid, pid);
	}

	cls = find_endpoints();
	if (cls >= 0 && cls < 0xff) {
		/* Not in its vendor configuration (an AX88179A can also offer a
		 * CDC one): the vendor configuration is #1. */
		logf_("interface class %02x is not vendor mode; selecting configuration 1", cls);
		USB_OGC_SetConfiguration(s_fd, 1);
		pause_ms(200);
		cls = find_endpoints();
	}
	if (cls != 0xff) {
		if (cls == 0x100)
			fail("the adapter shows no interfaces");
		else if (cls == 0x101)
			fail("its vendor-mode interface has no bulk endpoints");
		else if (cls >= 0)
			fail("no vendor-mode interface with bulk endpoints (class %02x)", cls);
		goto err;
	}

	/* if_axge's table: the AX88179 with bcdDevice 1.00 or lower, the AX88179A
	 * with 2.00 or higher (an AX88179 is assumed in between). */
	if (pid == 0x178a)
		s_chip = AX_CHIP_178A;
	else if (pid == 0x1790 && s_bcd >= 0x0200)
		s_chip = AX_CHIP_179A;
	else
		s_chip = AX_CHIP_179;

	chip_init();
	ax_read_mem(AXGE_ACCESS_MAC, 6, AXGE_NIDR, s_mac, 6);
	if (s_ctrl_errors) {
		fail("register access fails (%u errors, USB error %d)", (unsigned)s_ctrl_errors, (int)s_last_usb_error);
		goto err;
	}
	if (!(s_mac[0] | s_mac[1] | s_mac[2] | s_mac[3] | s_mac[4] | s_mac[5]) || (s_mac[0] & 1)) {
		/* No usable address programmed: make up a locally administered one. */
		u32 t = (u32)gettime();
		s_mac[0] = 0x02; s_mac[1] = 0x57;	/* 'W' */
		s_mac[2] = t >> 24; s_mac[3] = t >> 16; s_mac[4] = t >> 8; s_mac[5] = t;
		logf_("no MAC address in the chip; using a random one");
	}
	logf_("%s, MAC %02x:%02x:%02x:%02x:%02x:%02x", ax_chip_name(),
	      s_mac[0], s_mac[1], s_mac[2], s_mac[3], s_mac[4], s_mac[5]);
	return 0;

err:
	ax_close();
	return -1;
}

/* if_axge's axge_init and axge_rxfilter, then the PHY's autonegotiation. */
int ax_configure(void)
{
	u16 msr;

	if (s_fd == -1)
		return fail("device not open");

	/* Stop receiving while the MAC is set up (axge_stop). */
	msr = ax_read_cmd_2(AXGE_ACCESS_MAC, 2, AXGE_MSR);
	ax_write_cmd_2(AXGE_ACCESS_MAC, 2, AXGE_MSR, msr & ~MSR_RE);

	/* The MAC address, the pause thresholds, no checksum offload. */
	ax_write_mem(AXGE_ACCESS_MAC, 6, AXGE_NIDR, s_mac, 6);
	ax_write_cmd_1(AXGE_ACCESS_MAC, AXGE_PWLLR, 0x34);
	ax_write_cmd_1(AXGE_ACCESS_MAC, AXGE_PWLHR, 0x52);
	ax_write_cmd_1(AXGE_ACCESS_MAC, AXGE_CTCR, 0);
	ax_write_cmd_1(AXGE_ACCESS_MAC, AXGE_CRCR, 0);

	/* Our address, broadcast and all multicast; no RCR_IPE, so no padding
	 * bytes before the frames (the kernel's framing relies on it). */
	ax_write_cmd_2(AXGE_ACCESS_MAC, 2, AXGE_RCR,
	               RCR_DROP_CRCERR | RCR_START | RCR_ACPT_BCAST | RCR_ACPT_ALL_MCAST);

	/* No wake-up functions. */
	ax_write_cmd_1(AXGE_ACCESS_MAC, AXGE_MMSR, 0);
	(void)ax_read_cmd_1(AXGE_ACCESS_MAC, AXGE_MMSR);

	/* RX aggregation, until the kernel sets the link's own. */
	ax_write_mem(AXGE_ACCESS_MAC, 5, AXGE_RX_BULKIN_QCTRL, bulk_default, 5);

	/* The default medium, receiving (the kernel sets the link's own). */
	ax_write_cmd_2(AXGE_ACCESS_MAC, 2, AXGE_MSR, MSR_GM | MSR_FD | MSR_RFC | MSR_TFC | MSR_RE);

	/* Advertise everything the PHY can do, and (re)start autonegotiation. */
	phy_write(MII_ANAR, ANAR_CSMA | ANAR_10 | ANAR_10_FD | ANAR_TX | ANAR_TX_FD | ANAR_FC | ANAR_PAUSE_ASYM);
	phy_write(MII_100T2CR, GTCR_ADV_1000TFDX | GTCR_ADV_1000THDX);
	phy_write(MII_BMCR, BMCR_AUTOEN | BMCR_STARTNEG);

	USB_OGC_ClearHalt(s_fd, s_ep_in);
	USB_OGC_ClearHalt(s_fd, s_ep_out);
	if (s_ctrl_errors)
		logf_("warning: %u register accesses failed (last USB error %d)", (unsigned)s_ctrl_errors, (int)s_last_usb_error);
	return 0;
}

void ax_get_device(ax_device_t *out)
{
	memset(out, 0, sizeof(*out));
	out->fd = s_fd;
	out->vid = s_vid;
	out->pid = s_pid;
	out->ep_in = s_ep_in;
	out->ep_out = s_ep_out;
	out->ep_out_mps = s_ep_out_mps;
	out->chip = s_chip;
	out->bcd_device = s_bcd;
	out->full_speed = s_full_speed;
	memcpy(out->mac, s_mac, 6);
}

void ax_close(void)
{
	if (s_fd != -1)
		USB_OGC_CloseDevice(&s_fd);
	s_fd = -1;
}

const char *ax_last_error(void) { return s_err; }
u32 ax_ctrl_errors(void) { return s_ctrl_errors; }
void ax_set_log(ax_log_fn fn) { s_log = fn; }
