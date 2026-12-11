/* The SlippWii loader's USB LAN adapter detection (rtlnet_loader.c) with its
 * drivers (rtl815x_core.inc, ax88179.c), run on emulated big-endian PowerPC
 * (qemu-ppc) against a simulated USB bus: a Realtek RTL815x chip model, an
 * ASIX AX88179 chip model, and other devices. The handoff and the network
 * code's copy land at their real addresses (mapped here).
 *
 * TRACE_OUT=file: also writes every USB request made for a Realtek adapter
 * and the handoff's fields to the file (compared with the pre-refactor
 * loader's, built from the same harness: run.sh). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <sys/mman.h>
#include "gccore.h"
#include "usb_ogc.h"
#include "RtlNet.h"

void RtlNet_Handoff(int usb_in_use);
int rtl_match(u16 vid, u16 pid);
int ax_match(u16 vid, u16 pid);

/* ---- the network code blob ------------------------------------------------------ */
#define BLOB_SIZE 4096
/* (the loader declares it const: the build's bin2s array) */
u8 rtlnet_code_bin[BLOB_SIZE] __attribute__((aligned(4)));
#define blob_storage rtlnet_code_bin
const u32 rtlnet_code_bin_size = BLOB_SIZE;

static void make_blob(void)
{
	u32 i;
	blob_storage[0] = 0x52; blob_storage[1] = 0x4E; blob_storage[2] = 0x45; blob_storage[3] = 0x54;	/* 'RNET', big-endian */
	for (i = 4; i < BLOB_SIZE; i++)
		blob_storage[i] = (u8)(i * 7 + 3);
}

void DCFlushRange(void *p, u32 len) { (void)p; (void)len; }

static int verbose;
void gprintf(const char *fmt, ...)
{
	va_list ap;
	if (!verbose)
		return;
	va_start(ap, fmt);
	printf("    ");
	vprintf(fmt, ap);
	va_end(ap);
}

/* ---- trace ------------------------------------------------------------------------ */
static FILE *trace;
static void tr(const char *fmt, ...)
{
	va_list ap;
	if (!trace)
		return;
	va_start(ap, fmt);
	vfprintf(trace, fmt, ap);
	va_end(ap);
}

/* ---- the bus ---------------------------------------------------------------------- */
enum { DEV_OTHER, DEV_RTL, DEV_AX, DEV_ZEROCD };
typedef struct {
	s32 device_id;
	u16 vid, pid, bcd;
	int kind;
	int swapped_desc;	/* descriptor words byte-swapped (as IOS may hand them) */
	int cdc_until_config;	/* shows a CDC interface until SET_CONFIGURATION 1 */
	int ctrl_fails;		/* every control request fails */
	int bl_fails;		/* (ASIX) the firmware version reads fail */
	int reenum_on_config;	/* SET_CONFIGURATION 1 makes it leave the bus and come back */
	int never_back;		/* (CD) the switch never brings the adapter */
	int open, configured, gone;
	int cbw_ok;		/* (CD) the switch command it got was right */
} Dev;

/* A device that left the bus comes back, as another device, after this many
 * device list reads (the detector reads it every 100 ms). */
static int back_in = -1;
static Dev back_as;

static Dev bus[8];
static int nbus;
static int usb_inits, usb_deinits;
static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("  FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void bus_reset(void) { memset(bus, 0, sizeof(bus)); nbus = 0; usb_inits = usb_deinits = 0; back_in = -1; }
static Dev *bus_add(int kind, u16 vid, u16 pid, u16 bcd)
{
	Dev *d = &bus[nbus];
	memset(d, 0, sizeof(*d));
	d->device_id = 0x1000 + nbus * 0x111;
	d->vid = vid; d->pid = pid; d->bcd = bcd; d->kind = kind;
	nbus++;
	return d;
}
static Dev *dev_of(s32 fd)
{
	int i = fd - 100;
	if (i < 0 || i >= nbus || !bus[i].open) { printf("FAIL: request on fd %d, not an open device\n", fd); exit(1); }
	return &bus[i];
}
#define GONE_ERR (-7022)
/* d leaves the bus (its slot stays, so open descriptors stay valid). */
static void leave_bus(Dev *d, int polls, int kind, u16 vid, u16 pid)
{
	d->gone = 1;
	back_as = *d;
	back_as.gone = 0; back_as.open = 0;
	back_as.kind = kind; back_as.vid = vid; back_as.pid = pid;
	back_as.device_id = d->device_id + 0x5000;
	back_as.cdc_until_config = 0;
	back_in = polls;
}
static void check_align(const void *p) { if (((uintptr_t)p) & 31) { printf("FAIL: unaligned USB buffer %p\n", p); exit(1); } }

s32 USB_OGC_Initialize(void) { usb_inits++; return 0; }
s32 USB_OGC_Deinitialize(void) { usb_deinits++; return 0; }

s32 USB_OGC_GetDeviceList(usb_device_entry *d, u8 n, u8 cls, u8 *cnt)
{
	int i, k = 0;
	(void)cls;
	if (back_in > 0 && --back_in == 0 && nbus < 8) {
		bus[nbus++] = back_as;
		back_in = -1;
	}
	for (i = 0; i < nbus && k < n; i++) {
		if (bus[i].gone)
			continue;
		d[k].device_id = bus[i].device_id;
		d[k].vid = bus[i].vid;
		d[k].pid = bus[i].pid;
		k++;
	}
	*cnt = (u8)k;
	return 0;
}

s32 USB_OGC_OpenDevice(s32 id, u16 vid, u16 pid, s32 *fd)
{
	int i;
	for (i = 0; i < nbus; i++)
		if (bus[i].device_id == id && bus[i].vid == vid && bus[i].pid == pid && !bus[i].gone) {
			if (bus[i].open) { printf("FAIL: device opened twice\n"); exit(1); }
			bus[i].open = 1;
			*fd = 100 + i;
			tr("open %04x:%04x\n", vid, pid);
			return 0;
		}
	*fd = -1;
	return -4;
}

s32 USB_OGC_CloseDevice(s32 *fd)
{
	Dev *d = dev_of(*fd);
	d->open = 0;
	tr("close\n");
	*fd = -1;
	return 0;
}

s32 USB_OGC_SetConfiguration(s32 fd, u8 c)
{
	Dev *d = dev_of(fd);
	tr("setconfig %u\n", c);
	if (d->gone)
		return GONE_ERR;
	if (c == 1)
		d->configured = 1;
	if (c == 1 && d->reenum_on_config)
		leave_bus(d, 3, d->kind, d->vid, d->pid);
	return 0;
}

s32 USB_OGC_ClearHalt(s32 fd, u8 ep) { (void)dev_of(fd); tr("clearhalt %02x\n", ep); return 0; }

static u16 sw(u16 v) { return (u16)((v >> 8) | (v << 8)); }

s32 USB_OGC_GetDescriptors(s32 fd, usb_devdesc *dd)
{
	Dev *d = dev_of(fd);
	usb_configurationdesc *cd = calloc(1, sizeof(*cd));
	usb_interfacedesc *id = calloc(1, sizeof(*id));
	usb_endpointdesc *ep = calloc(3, sizeof(*ep));
	int cdc = d->cdc_until_config && !d->configured;
	if (d->gone) { free(cd); free(id); free(ep); return GONE_ERR; }
	memset(dd, 0, sizeof(*dd));
	dd->idVendor = d->swapped_desc ? sw(d->vid) : d->vid;
	dd->idProduct = d->swapped_desc ? sw(d->pid) : d->pid;
	dd->bcdDevice = d->swapped_desc ? sw(d->bcd) : d->bcd;
	dd->bNumConfigurations = 1;
	dd->configurations = cd;
	cd->bNumInterfaces = 1; cd->bConfigurationValue = 1; cd->interfaces = id;
	id->bInterfaceClass = d->kind == DEV_ZEROCD ? 0x08 : cdc ? 0x02 : 0xff; id->bNumEndpoints = 3; id->endpoints = ep;
	ep[0].bEndpointAddress = 0x81; ep[0].bmAttributes = 2; ep[0].wMaxPacketSize = d->swapped_desc ? sw(512) : 512;
	ep[1].bEndpointAddress = 0x02; ep[1].bmAttributes = 2; ep[1].wMaxPacketSize = d->swapped_desc ? sw(512) : 512;
	ep[2].bEndpointAddress = 0x83; ep[2].bmAttributes = 3; ep[2].wMaxPacketSize = 8;
	return 0;
}

void USB_OGC_FreeDescriptors(usb_devdesc *dd)
{
	free(dd->configurations[0].interfaces[0].endpoints);
	free(dd->configurations[0].interfaces);
	free(dd->configurations);
}

s32 USB_OGC_ReadBlkMsg(s32 fd, u8 ep, u16 len, void *data) { (void)fd; (void)ep; (void)len; (void)data; printf("FAIL: the loader read bulk data\n"); exit(1); }
/* Only the SR9900's CD gets bulk data: the switch command, in a command block. */
s32 USB_OGC_WriteBlkMsg(s32 fd, u8 ep, u16 len, void *data)
{
	Dev *d = dev_of(fd);
	const u8 *b = data;
	static const u8 want[31] = { 'U', 'S', 'B', 'C', 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16, 0xE0 };
	check_align(data);
	if (d->kind != DEV_ZEROCD) { printf("FAIL: the loader wrote bulk data to %04x:%04x\n", d->vid, d->pid); exit(1); }
	d->cbw_ok = ep == 0x02 && len == 31 && !memcmp(b, want, 31);
	if (!d->never_back)
		leave_bus(d, 5, DEV_RTL, 0x0fe6, 0x9900);
	else
		d->gone = 1;
	return len;
}

/* ---- the Realtek chip (as in the rtlnet test app's simulator) ----------------------- */
static u8 pla[65536], usbr[65536], ocp[65536];
static u8 *rtl_byte(u16 index, u16 addr)
{
	if ((index & 0x0100) && addr >= 0xb000 && addr <= 0xbfff) {
		u16 base = (u16)((pla[0xe86c] | (pla[0xe86d] << 8)) & 0xf000);
		return &ocp[(u16)(base + (addr & 0x0fff))];
	}
	return (index & 0x0100) ? &pla[addr] : &usbr[addr];
}
static void rtl_reset(u16 version)
{
	const u8 mac[6] = { 0x00, 0xe0, 0x4c, 0x12, 0x34, 0x56 };
	memset(pla, 0, sizeof(pla)); memset(usbr, 0, sizeof(usbr)); memset(ocp, 0, sizeof(ocp));
	pla[0xe612] = version & 0xff; pla[0xe613] = version >> 8;	/* TCR1 */
	pla[0xe004] = 0x02;	/* BOOT_CTRL autoload done */
	pla[0xe84f] = 0x02;	/* OOB_CTRL link list ready */
	ocp[0xa420] = 3;	/* PHY_STATUS LAN_ON */
	ocp[0xe001] = 0x01;
	pla[0xe908] = 0x02 | 0x08 | 0x01;
	memcpy(&pla[0xd000], mac, 6);
	memcpy(&pla[0xc000], mac, 6);
}
static s32 rtl_ctrl(int in, u8 rt, u8 rq, u16 val, u16 idx, u16 len, u8 *d)
{
	int i;
	if (rq != 0x05 || rt != (in ? 0xc0 : 0x40)) { printf("FAIL: Realtek request %02x/%02x\n", rt, rq); exit(1); }
	if (in) {
		for (i = 0; i < len; i++) d[i] = *rtl_byte(idx, val + i);
	} else {
		u8 byen = idx & 0xff;
		for (i = 0; i < len && i < 8; i++)
			if (byen & (1 << i))
				*rtl_byte(idx, val + i) = d[i];
		if ((idx & 0x0100) && val == 0xe810)
			pla[0xe813] &= ~0x10;	/* PLA_CR's reset bit clears itself */
	}
	return len;
}

/* ---- the ASIX AX88179 chip --------------------------------------------------------------- */
static u8 axmac[256];
static u16 axphy[32];
static int ax_bl_fails;
static char axlog[256][64];
static int naxlog;
static void ax_reset_chip(const u8 *mac)
{
	memset(axmac, 0, sizeof(axmac)); memset(axphy, 0, sizeof(axphy)); naxlog = 0;
	if (mac) memcpy(&axmac[0x10], mac, 6);
	axmac[0x02] = 0x02;	/* PLSR: USB high speed */
	axmac[0x05] = 0x60;	/* CHIP_STATUS: the AX88179A family (an AX88179 reads 0x40) */
	axmac[0x22] = 0x00; axmac[0x23] = 0x00;
	axphy[1] = 0x7949;	/* BMSR: no link yet */
}
static void axl(const char *fmt, ...)
{
	va_list ap;
	if (naxlog >= 256) return;
	va_start(ap, fmt);
	vsnprintf(axlog[naxlog++], 64, fmt, ap);
	va_end(ap);
}
static s32 ax_ctrl(int in, u8 rt, u8 rq, u16 val, u16 idx, u16 len, u8 *d)
{
	int i;
	char hex[40] = "";
	if (rt != (in ? 0xc0 : 0x40)) { printf("FAIL: ASIX request type %02x\n", rt); exit(1); }
	if (!in)
		for (i = 0; i < len && i < 8; i++) sprintf(hex + strlen(hex), "%02x", d[i]);
	if (rq == 0x01) {		/* MAC registers: wValue the register, wIndex the length */
		if (idx != len) { printf("FAIL: ASIX MAC access with wIndex %u, length %u\n", idx, len); exit(1); }
		if (val + len > 256) { printf("FAIL: ASIX MAC register %02x\n", val); exit(1); }
		if (in) memcpy(d, &axmac[val], len); else memcpy(&axmac[val], d, len);
		axl("%s mac %02x %s", in ? "R" : "W", val, hex);
	} else if (rq == 0x02) {	/* PHY: wValue the PHY address, wIndex the register */
		if (val != 3 || len != 2 || idx >= 32) { printf("FAIL: ASIX PHY access v %u i %u len %u\n", val, idx, len); exit(1); }
		if (in) { d[0] = (u8)axphy[idx]; d[1] = (u8)(axphy[idx] >> 8); }
		else axphy[idx] = (u16)(d[0] | (d[1] << 8));
		axl("%s phy %02x %s", in ? "R" : "W", idx, hex);
	} else if (rq == 0x08) {
		axl("%s fwmode v%u i%u %s", in ? "R" : "W", val, idx, hex);
	} else if (rq == 0x2a && in && idx == 1 && len == 1 && val >= 0xfc) {	/* boot loader: firmware version */
		if (ax_bl_fails) return -7005;
		d[0] = val == 0xfc ? 0 : (u8)(0x100 - val);	/* 1.2.3.0 */
		axl("R bl %02x", val);
	} else if (!in && len == 0 && (rq == 0x06 || rq == 0xc0 || rq == 0x0f)) {
		axl("W cmd %02x v%04x i%u", rq, val, idx);
	} else if (rq == 0x31 && !in && val == 0 && idx == 0 && len == 1) {
		axl("W phypower %s", hex);
	} else {
		printf("FAIL: ASIX request %02x\n", rq); exit(1);
	}
	return len;
}

static s32 ctrl(int in, s32 fd, u8 rt, u8 rq, u16 val, u16 idx, u16 len, void *data)
{
	Dev *d = dev_of(fd);
	s32 r;
	check_align(data);
	if (d->ctrl_fails)
		return -7004;
	if (d->gone)
		return GONE_ERR;
	ax_bl_fails = d->bl_fails;
	if (d->kind == DEV_RTL) {
		if (!in) { int i; tr("W %04x %04x %u", val, idx, len); for (i = 0; i < len; i++) tr(" %02x", ((u8 *)data)[i]); tr("\n"); }
		r = rtl_ctrl(in, rt, rq, val, idx, len, data);
		if (in) { int i; tr("R %04x %04x %u ->", val, idx, len); for (i = 0; i < len; i++) tr(" %02x", ((u8 *)data)[i]); tr("\n"); }
		return r;
	}
	if (d->kind == DEV_AX)
		return ax_ctrl(in, rt, rq, val, idx, len, data);
	printf("FAIL: a control request to a device no driver should touch (%04x:%04x)\n", d->vid, d->pid);
	exit(1);
}
s32 USB_OGC_ReadCtrlMsg(s32 fd, u8 rt, u8 rq, u16 v, u16 i, u16 l, void *p) { return ctrl(1, fd, rt, rq, v, i, l, p); }
s32 USB_OGC_WriteCtrlMsg(s32 fd, u8 rt, u8 rq, u16 v, u16 i, u16 l, void *p) { return ctrl(0, fd, rt, rq, v, i, l, p); }

/* (rtl815x_core.inc's thread code is compiled out in the loader) */
s32 LWP_MutexInit(mutex_t *m, bool r) { (void)m; (void)r; return 0; }
s32 LWP_MutexLock(mutex_t m) { (void)m; return 0; }
s32 LWP_MutexUnlock(mutex_t m) { (void)m; return 0; }
s32 LWP_CreateThread(lwp_t *t, void *(*e)(void *), void *a, void *s, u32 sz, u8 p) { (void)t; (void)e; (void)a; (void)s; (void)sz; (void)p; return -1; }

/* ---- checks -------------------------------------------------------------------------------- */
#define H ((RtlNetHandoff *)RTLNET_HANDOFF_PPC)
static int any_open(void) { int i; for (i = 0; i < nbus; i++) if (bus[i].open) return 1; return 0; }

static void check_handoff_common(void)
{
	u32 sum = 0, i;
	const u32 *code = (const u32 *)RTLNET_CODE_PPC;
	CHECK(H->magic == RTLNET_HANDOFF_MAGIC, "no handoff magic");
	CHECK(H->version == RTLNET_HANDOFF_VERSION, "handoff version %u", H->version);
	CHECK(H->code_size == BLOB_SIZE, "code size %u", H->code_size);
	CHECK(memcmp((void *)RTLNET_CODE_PPC, blob_storage, BLOB_SIZE) == 0, "code not copied");
	for (i = 0; i < BLOB_SIZE / 4; i++) sum += code[i];
	CHECK(H->code_sum == sum, "code sum %08x, expected %08x", H->code_sum, sum);
	CHECK(H->ep_in == 0x81 && H->ep_out == 0x02 && H->ep_out_mps == 512, "endpoints %02x/%02x/%u", H->ep_in, H->ep_out, H->ep_out_mps);
}

static void check_no_handoff(void)
{
	static const u8 zero[sizeof(RtlNetHandoff)];
	CHECK(memcmp(H, zero, sizeof(RtlNetHandoff)) == 0, "handoff not empty (magic %08x)", H->magic);
	CHECK(!any_open(), "a device was left open");
}

#ifndef OLD_LOADER
/* What if_axge (and the Wii port's documented differences) make the chip do,
 * in order: chip init, MAC read, then axge_init's register writes, the RX
 * aggregation default, the medium, and the PHY's autonegotiation. */
static const char *ax_expected(int chip179a, int *n)
{
	static char buf[4096];
	buf[0] = 0;
	strcat(buf, "W mac 26 0000|W mac 26 2000|W mac 33 03|");
	if (chip179a) strcat(buf, "W fwmode v0 i1 00|");
	strcat(buf, "R mac 10 |R mac 22 |W mac 22 0000|W mac 10 MAC|W mac 55 34|W mac 54 52|W mac 35 00|W mac 34 00|"
	            "W mac 0b 8a01|W mac 24 00|R mac 24 |W mac 2e 074f000cff|W mac 22 3301|"
	            "W phy 04 e10d|W phy 09 0003|W phy 00 0012|");
	*n = 0;
	{ char *p; for (p = buf; *p; p++) if (*p == '|') (*n)++; }
	return buf;
}

static void check_ax_sequence(int chip179a, const char *machex)
{
	int n, i;
	char exp[4096], got[4096] = "";
	strcpy(exp, ax_expected(chip179a, &n));
	{ char *m = strstr(exp, "MAC"); if (m) { char tail[4096]; strcpy(tail, m + 3); strcpy(m, machex); strcat(exp, tail); } }
	for (i = 0; i < naxlog; i++) { strcat(got, axlog[i]); strcat(got, "|"); }
	CHECK(strcmp(exp, got) == 0, "ASIX register sequence differs\n    expected %s\n    got      %s", exp, got);
}
#endif

/* ---- the tests ----------------------------------------------------------------------------- */
static void start(const char *name)
{
	printf("== %s\n", name);
	memset(H, 0xEE, sizeof(*H));	/* something stale from "an earlier boot" */
	memset((void *)RTLNET_CODE_PPC, 0, 0x10000);
}

#ifndef OLD_LOADER
static void test_ax(const char *name, u16 pid, u16 bcd, int swapped, int expect_chip, int chip179a)
{
	static const u8 mac[6] = { 0x00, 0x0e, 0xc6, 0xab, 0xcd, 0xef };
	int f0 = failures;
	Dev *d;
	start(name);
	bus_reset();
	bus_add(DEV_OTHER, 0x057e, 0x0306, 0x0100);	/* (a Wii Remote dongle, say) */
	d = bus_add(DEV_AX, 0x0b95, pid, bcd);
	d->swapped_desc = swapped;
	ax_reset_chip(mac);
	RtlNet_Handoff(0);
	check_handoff_common();
	CHECK(H->driver == RTLNET_DRIVER_AX88179, "driver %u", H->driver);
	CHECK(H->chip == (u32)expect_chip, "chip %u, expected %u", H->chip, expect_chip);
	CHECK(H->chip_version == bcd, "chip_version %04x", H->chip_version);
	CHECK(H->vid == 0x0b95 && H->pid == pid, "ids %04x:%04x", H->vid, H->pid);
	CHECK(H->device_id == 100 + 1, "device_id %d", H->device_id);
	CHECK(H->rx_bufsz == 0x4000, "rx_bufsz %u", H->rx_bufsz);
	CHECK(memcmp(H->mac, mac, 6) == 0, "MAC");
	CHECK(H->full_speed == 0, "full_speed");
	CHECK(strstr(H->note, expect_chip == RTLNET_CHIP_AX88179A ? "AX88179A set up, 0 register errors" :
	                      expect_chip == RTLNET_CHIP_AX88178A ? "AX88178A set up, 0 register errors" :
	                      "AX88179 set up, 0 register errors") != NULL, "note '%s'", H->note);
	CHECK(bus[1].open, "the adapter should stay open for the kernel");
	CHECK(usb_inits == 1 && usb_deinits == 1, "USB init %d deinit %d", usb_inits, usb_deinits);
	check_ax_sequence(chip179a, "000ec6abcdef");
	/* registers as left */
	CHECK(axmac[0x0b] == 0x8a && axmac[0x0c] == 0x01, "RCR %02x%02x", axmac[0x0c], axmac[0x0b]);
	CHECK(axmac[0x22] == 0x33 && axmac[0x23] == 0x01, "MSR");
	CHECK(axphy[4] == 0x0de1 && axphy[9] == 0x0300 && axphy[0] == 0x1200, "PHY advertisement %04x %04x %04x", axphy[4], axphy[9], axphy[0]);
	if (failures == f0) printf("  ok\n");
}
#endif

static void test_rtl(void)
{
	int f0 = failures;
	/* RTL_VER=<hex>: another chip version, for the trace comparison only */
	u16 ver = getenv("RTL_VER") ? (u16)strtoul(getenv("RTL_VER"), NULL, 16) : 0x5c20;
	start("Realtek RTL8153 (with another device before it)");
	bus_reset();
	bus_add(DEV_OTHER, 0x057e, 0x0306, 0x0100);
	bus_add(DEV_RTL, 0x0bda, (ver >> 8) == 0x4c ? 0x8152 : 0x8153, 0x3000);
	rtl_reset(ver);
	if (getenv("TRACE_OUT")) trace = fopen(getenv("TRACE_OUT"), "w");
	RtlNet_Handoff(1);
	if (trace) {
		const RtlNetHandoff *h = H;
		tr("handoff magic %08x device %d ids %04x:%04x eps %02x/%02x/%u chip %u ver %04x rxbuf %u mac %02x%02x%02x%02x%02x%02x fs %u size %u sum %08x note '%s'\n",
		   h->magic, h->device_id, h->vid, h->pid, h->ep_in, h->ep_out, h->ep_out_mps, h->chip, h->chip_version,
		   h->rx_bufsz, h->mac[0], h->mac[1], h->mac[2], h->mac[3], h->mac[4], h->mac[5], h->full_speed, h->code_size, h->code_sum, h->note);
		fclose(trace);
		trace = NULL;
	}
	if (ver != 0x5c20) {
		printf("  (trace only, version %04x)\n", ver);
		return;
	}
	check_handoff_common();
#ifndef OLD_LOADER
	CHECK(H->driver == RTLNET_DRIVER_RTL815X, "driver %u", H->driver);
#endif
	CHECK(H->chip == RTLNET_CHIP_8153 && H->chip_version == 0x5c20, "chip %u ver %04x", H->chip, H->chip_version);
	CHECK(H->rx_bufsz == 0x4000, "rx_bufsz %u", H->rx_bufsz);
#ifndef OLD_LOADER
	/* aggregates that fit the 16 KB reads (if_ure's sizing, for 16 KB) */
	CHECK((usbr[0xd42e] | (usbr[0xd42f] << 8)) == (0x4000 - (1500 + 14 + 4 + 4 + 24 + 8)) / 4,
	      "RX early size %u", usbr[0xd42e] | (usbr[0xd42f] << 8));
#endif
	CHECK(H->mac[0] == 0x00 && H->mac[1] == 0xe0 && H->mac[5] == 0x56, "MAC");
	CHECK(usb_inits == 1 && usb_deinits == 0, "USB init %d deinit %d (USB in use: no deinit)", usb_inits, usb_deinits);
	if (failures == f0) printf("  ok\n");
}

#ifndef OLD_LOADER
static u16 pla16(u16 a) { return (u16)(pla[a] | (pla[a + 1] << 8)); }
static u16 usb16(u16 a) { return (u16)(usbr[a] | (usbr[a + 1] << 8)); }
static u16 ocp16(u16 a) { return (u16)(ocp[a] | (ocp[a + 1] << 8)); }

/* An RTL8156(B), or an RTL8152 with version 0x4800 or behind the SR9900's
 * ID: the handoff, and the registers the chip family's own steps leave.
 * TRACE8156=dir: writes each one's USB requests there (to read against
 * if_ure). */
static void test_rtl_more(const char *name, u16 vid, u16 pid, u16 ver, int drv, int chip, u16 rxbuf)
{
	int f0 = failures;
	char path[256];
	start(name);
	bus_reset();
	bus_add(DEV_RTL, vid, pid, 0x3000);
	rtl_reset(ver);
	if (getenv("TRACE8156")) {
		snprintf(path, sizeof(path), "%s/trace_%04x_%04x.txt", getenv("TRACE8156"), pid, ver);
		trace = fopen(path, "w");
	}
	RtlNet_Handoff(0);
	if (trace) { fclose(trace); trace = NULL; }
	check_handoff_common();
	CHECK(H->driver == (u32)drv && H->chip == (u32)chip && H->chip_version == ver, "driver %u chip %u version %04x", H->driver, H->chip, H->chip_version);
	CHECK(H->vid == vid && H->pid == pid && H->rx_bufsz == rxbuf, "ids %04x:%04x rx_bufsz %u", H->vid, H->pid, H->rx_bufsz);
	CHECK(strstr(H->note, "set up, 0 register errors") != NULL, "note '%s'", H->note);
	CHECK(H->mac[0] == 0x00 && H->mac[1] == 0xe0 && H->mac[5] == 0x56, "MAC");
	if (drv == RTLNET_DRIVER_RTL8156) {
		u16 early = (u16)((0x4000 - (1500 + 14 + 4 + 4 + 24 + 8)) / 8);
		CHECK(usb16(0xd42c) == 80 && usb16(0xd42e) == early, "RX early agg %u size %u (expected 80, %u)", usb16(0xd42c), usb16(0xd42e), early);
		CHECK(ocp16(0xa5d4) & 0x0080, "2.5G not advertised (a5d4 = %04x)", ocp16(0xa5d4));
		CHECK(ocp16(0xa408) == 0x0de1 && ocp16(0xa412) == 0x0300 && ocp16(0xa400) == 0x1200, "PHY %04x %04x %04x", ocp16(0xa408), ocp16(0xa412), ocp16(0xa400));
		CHECK(pla16(0xe0c0) == 0x0403 && (pla16(0xe0ca) & 0x80ff) == 0x8003, "MAC clock %04x %04x", pla16(0xe0c0), pla16(0xe0ca));
		CHECK(usb16(0xcfee) & 0x0020, "cfee");
		CHECK(usb16(0xb460) & 0x0001, "U2P3 not enabled again (%04x)", usb16(0xb460));
		CHECK((usb16(0xd32a) & 0x0300) == 0, "d32a %04x", usb16(0xd32a));
		CHECK((pla16(0xc0a2) & 0x0fff) == 0x08, "c0a2 %04x", pla16(0xc0a2));
		CHECK(usbr[0xd40c] == 0x00 && usbr[0xd40d] == 0x04 && usbr[0xd40e] == 0x60 && usbr[0xd40f] == 0x00, "RX_BUF_TH");
		CHECK(pla16(0xe618) == 0x0008, "TX FIFO %04x", pla16(0xe618));
		if (chip == RTLNET_CHIP_8156) {
			CHECK(pla16(0xc0a6) == 0x0400 && pla16(0xc0aa) == 0x0800, "fc %04x %04x", pla16(0xc0a6), pla16(0xc0aa));
			CHECK(usbr[0xd4b4] & 0x02, "d4b4");
			CHECK(!(usb16(0xb460) & 0x0008), "8156B-only bit set");
		} else {
			CHECK(pla16(0xc0a6) == 0x0200 && pla16(0xc0aa) == 0x0400, "fc %04x %04x", pla16(0xc0a6), pla16(0xc0aa));
			CHECK(usb16(0xb460) & 0x0008, "b460");
			CHECK(usb16(0xd340) == (0x8000 | 75), "fc timer %04x", usb16(0xd340));
			CHECK(usb16(0xd334) == 0x0101, "FW_CTRL %04x", usb16(0xd334));
			CHECK(usb16(0xd4e8) & 0x0001, "FC patch task");
			CHECK(pla16(0xe854) & 0x0001, "e854");
			CHECK(pla16(0xe61a) == (1522 + 0x100) / 16, "e61a %04x", pla16(0xe61a));
		}
	}
	if (failures == f0) printf("  ok\n");
}

/* The AX88772D/E: Linux's bind and reset, in its order. */
static void test_ax772d(const char *name, int bl_fails)
{
	static const u8 mac[6] = { 0x00, 0x0e, 0xc6, 0x77, 0x2d, 0x01 };
	const char *expect =
		"R mac 05 |R bl fd|R bl fe|R bl ff|R bl fc|W fwmode v1 i0 |W cmd 06 v0000 i0|R mac 10 |W phypower 02|"
		"W phypower 02|W cmd c0 v0500 i0|W mac b9 02|W mac 0b 0000|W mac 54 04|W mac 55 10|W mac 2b 00|"
		"W mac 41 ff|W mac 43 00|W mac 46 00|W mac 9e 00|W mac b1 00|W mac cc 00|W mac 10 000ec6772d01|"
		"W mac 34 00|W mac 35 00|W mac 0b aa00|W mac 24 04|W mac 22 3201|R mac 24 |W cmd 0f v0001 i0|"
		"W phy 04 e10d|W phy 09 0000|W phy 00 0012|";
	char got[4096] = "";
	int f0 = failures, i;
	Dev *d;
	start(name);
	bus_reset();
	d = bus_add(DEV_AX, 0x0b95, 0x1790, 0x0300);
	d->bl_fails = bl_fails;
	ax_reset_chip(mac);
	RtlNet_Handoff(0);
	check_handoff_common();
	CHECK(H->driver == RTLNET_DRIVER_AX88179A && H->chip == RTLNET_CHIP_AX88772D && H->chip_version == 0x0300,
	      "driver %u chip %u version %04x", H->driver, H->chip, H->chip_version);
	CHECK(H->rx_bufsz == 0x4000 && memcmp(H->mac, mac, 6) == 0, "rx_bufsz %u, MAC", H->rx_bufsz);
	CHECK(strstr(H->note, "AX88772D/E set up, 0 register errors") != NULL, "note '%s'", H->note);
	for (i = 0; i < naxlog; i++) {
		if (bl_fails && !strncmp(axlog[i], "R bl", 4))
			continue;
		strcat(got, axlog[i]); strcat(got, "|");
	}
	{
		char exp[4096];
		const char *p = expect;
		exp[0] = 0;
		if (bl_fails) {	/* (the version reads failed: they're not logged) */
			strcpy(exp, "R mac 05 |");
			p = strstr(expect, "W fwmode");
		}
		strcat(exp, p);
		CHECK(!strcmp(exp, got), "register sequence differs\n    expected %s\n    got      %s", exp, got);
	}
	CHECK(axmac[0x0b] == 0xaa && axmac[0x22] == 0x32 && axmac[0x23] == 0x01, "RX_CTL, medium");
	CHECK(axphy[4] == 0x0de1 && axphy[9] == 0 && axphy[0] == 0x1200, "PHY: 10/100 with pause, no gigabit");
	if (failures == f0) printf("  ok\n");
}

/* The SR9900 showing up as its driver CD: switched, then set up as an RTL8152. */
static void test_zerocd(int never_back)
{
	int f0 = failures;
	Dev *cd;
	start(never_back ? "an SR9900 CD that never comes back as an adapter: nothing, after the wait" :
	                   "CoreChips SR9900 as its driver CD: switched to its network mode, then set up");
	bus_reset();
	bus_add(DEV_OTHER, 0x057e, 0x0306, 0x0100);
	cd = bus_add(DEV_ZEROCD, 0x0fe6, 0x9910, 0x0200);
	cd->never_back = never_back;
	rtl_reset(0x4c10);
	RtlNet_Handoff(0);
	CHECK(cd->cbw_ok, "the switch command: a 31-byte command block with SCSI E0h, to the bulk OUT endpoint");
	CHECK(!cd->open, "the CD was left open");
	if (never_back) {
		check_no_handoff();
	} else {
		check_handoff_common();
		CHECK(H->driver == RTLNET_DRIVER_RTL815X && H->chip == RTLNET_CHIP_8152 && H->vid == 0x0fe6 && H->pid == 0x9900,
		      "driver %u chip %u %04x:%04x", H->driver, H->chip, H->vid, H->pid);
		CHECK(H->device_id == 100 + 2, "the adapter that came back (device %d)", H->device_id);
	}
	if (failures == f0) printf("  ok\n");
}

/* An adapter that resets itself when its configuration is selected: looked
 * for again, and set up when it's back. */
static void test_reenum(void)
{
	int f0 = failures;
	Dev *d;
	start("an ASIX adapter that leaves the bus when configuration 1 is selected: set up when it's back");
	bus_reset();
	d = bus_add(DEV_AX, 0x0b95, 0x1790, 0x0200);
	d->cdc_until_config = 1;
	d->reenum_on_config = 1;
	ax_reset_chip((const u8 *)"\x00\x0e\xc6\x01\x02\x03");
	RtlNet_Handoff(0);
	CHECK(H->magic == RTLNET_HANDOFF_MAGIC && H->driver == RTLNET_DRIVER_AX88179 && H->chip == RTLNET_CHIP_AX88179A, "driver %u chip %u", H->driver, H->chip);
	CHECK(H->device_id == 100 + 1 && !bus[0].open && bus[1].open, "the device that came back is the one handed over");
	if (failures == f0) printf("  ok\n");
}

static void test_none(const char *name, int kind_vid_pid)
{
	int f0 = failures;
	start(name);
	bus_reset();
	if (kind_vid_pid == 1) bus_add(DEV_OTHER, 0x0b95, 0x7720, 0x0001);	/* ASIX AX88772: IOS's */
	if (kind_vid_pid == 2) { bus_add(DEV_OTHER, 0x057e, 0x0306, 0); bus_add(DEV_OTHER, 0x0781, 0x5567, 0); }
	RtlNet_Handoff(0);
	check_no_handoff();
	CHECK(usb_deinits == 1, "USB not closed");
	if (failures == f0) printf("  ok\n");
}

static void test_failover(void)
{
	int f0 = failures;
	Dev *bad;
	start("an ASIX adapter that doesn't answer, then a Realtek one: the Realtek one is used");
	bus_reset();
	bad = bus_add(DEV_AX, 0x0b95, 0x1790, 0x0100);
	bad->ctrl_fails = 1;
	bus_add(DEV_RTL, 0x0bda, 0x8152, 0x2000);
	rtl_reset(0x4c10);
	RtlNet_Handoff(0);
	check_handoff_common();
	CHECK(H->driver == RTLNET_DRIVER_RTL815X && H->chip == RTLNET_CHIP_8152, "driver %u chip %u", H->driver, H->chip);
	CHECK(H->rx_bufsz == 0x4000, "8152 rx_bufsz %u", H->rx_bufsz);
	CHECK(!bus[0].open, "the failed ASIX adapter was left open");
	CHECK(bus[1].open, "the Realtek adapter should stay open");
	if (failures == f0) printf("  ok\n");
}

static void test_first_wins(void)
{
	int f0 = failures;
	start("Realtek and ASIX both plugged in: the first in the list is used, the other left alone");
	bus_reset();
	bus_add(DEV_RTL, 0x0bda, 0x8153, 0x3000);
	bus_add(DEV_AX, 0x0b95, 0x1790, 0x0100);
	rtl_reset(0x5c20);
	ax_reset_chip((const u8 *)"\x00\x0e\xc6\x01\x02\x03");
	RtlNet_Handoff(0);
	CHECK(H->magic == RTLNET_HANDOFF_MAGIC && H->driver == RTLNET_DRIVER_RTL815X, "driver %u", H->driver);
	CHECK(naxlog == 0, "the ASIX adapter was touched");
	CHECK(!bus[1].open, "the ASIX adapter was opened");
	if (failures == f0) printf("  ok\n");
}

static void test_ax_cdc(void)
{
	int f0 = failures;
	Dev *d;
	start("ASIX adapter in a CDC configuration: configuration 1 selected, then set up");
	bus_reset();
	d = bus_add(DEV_AX, 0x0b95, 0x1790, 0x0200);
	d->cdc_until_config = 1;
	ax_reset_chip((const u8 *)"\x00\x0e\xc6\x01\x02\x03");
	RtlNet_Handoff(0);
	CHECK(H->magic == RTLNET_HANDOFF_MAGIC && H->driver == RTLNET_DRIVER_AX88179 && H->chip == RTLNET_CHIP_AX88179A, "driver %u chip %u", H->driver, H->chip);
	CHECK(d->configured, "configuration 1 was not selected");
	if (failures == f0) printf("  ok\n");
}

static void test_ax_nomac(void)
{
	int f0 = failures;
	start("ASIX adapter without a MAC address: a locally administered one");
	bus_reset();
	bus_add(DEV_AX, 0x0b95, 0x1790, 0x0100);
	ax_reset_chip(NULL);
	RtlNet_Handoff(0);
	CHECK(H->magic == RTLNET_HANDOFF_MAGIC, "no handoff");
	CHECK(H->mac[0] == 0x02 && H->mac[1] == 0x57, "MAC %02x:%02x", H->mac[0], H->mac[1]);
	CHECK(memcmp(&axmac[0x10], H->mac, 6) == 0, "the made-up MAC was not programmed");
	if (failures == f0) printf("  ok\n");
}

static void test_all_ids(void)
{
	static const u16 ids[][2] = {
		{ 0x0b95, 0x178a }, { 0x0b95, 0x1790 }, { 0x050d, 0x0128 }, { 0x2001, 0x4a00 }, { 0x17ef, 0x304b },
		{ 0x0df6, 0x0072 }, { 0x04e8, 0xa100 }, { 0x0930, 0x0a13 }, { 0x04b4, 0x3610 }, { 0x0711, 0x0179 },
		{ 0x07c9, 0x000e }, { 0x07c9, 0x000f }, { 0x07c9, 0x0010 },
	};
	unsigned i;
	int f0 = failures;
	start("every ASIX ID in the table goes to the ASIX driver; Realtek's and IOS's don't");
	for (i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		bus_reset();
		bus_add(DEV_AX, ids[i][0], ids[i][1], 0x0100);
		ax_reset_chip((const u8 *)"\x00\x0e\xc6\x01\x02\x03");
		RtlNet_Handoff(0);
		CHECK(H->magic == RTLNET_HANDOFF_MAGIC && H->driver == RTLNET_DRIVER_AX88179 && H->vid == ids[i][0] && H->pid == ids[i][1],
		      "%04x:%04x not set up by the ASIX driver", ids[i][0], ids[i][1]);
		CHECK(H->chip == (ids[i][1] == 0x178a && ids[i][0] == 0x0b95 ? RTLNET_CHIP_AX88178A : RTLNET_CHIP_AX88179), "%04x:%04x chip %u", ids[i][0], ids[i][1], H->chip);
	}
	CHECK(!rtl_match(0x0b95, 0x1790) && !rtl_match(0x0b95, 0x7720), "Realtek claims an ASIX ID");
	CHECK(!ax_match(0x0bda, 0x8153) && !ax_match(0x0b95, 0x7720) && !ax_match(0x0b95, 0x772b), "ASIX claims a non-ASIX-gigabit ID");
	if (failures == f0) printf("  ok\n");
}
#endif

int main(void)
{
	if (mmap((void *)0x92B70000, 0x10000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != (void *)0x92B70000 ||
	    mmap((void *)0x932C3000, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != (void *)0x932C3000) {
		printf("can't map the Wii addresses\n");
		return 2;
	}
	verbose = getenv("VERBOSE") != NULL;
	make_blob();
	test_rtl();
#ifndef OLD_LOADER
	test_ax("ASIX AX88179 (bcdDevice 1.00)", 0x1790, 0x0100, 0, RTLNET_CHIP_AX88179, 0);
	test_ax("ASIX AX88179A (bcdDevice 2.00): its AX88179 frame layout selected", 0x1790, 0x0200, 0, RTLNET_CHIP_AX88179A, 1);
	test_ax("ASIX AX88178A", 0x178a, 0x0100, 0, RTLNET_CHIP_AX88178A, 0);
	test_ax("ASIX AX88179A with byte-swapped descriptors", 0x1790, 0x0200, 1, RTLNET_CHIP_AX88179A, 1);
	test_none("an ASIX AX88772 (IOS drives it): left alone", 1);
	test_none("no USB devices at all", 0);
	test_none("only other USB devices", 2);
	test_failover();
	test_first_wins();
	test_ax_cdc();
	test_ax_nomac();
	test_all_ids();
	test_rtl_more("Realtek RTL8156 (0x7020)", 0x0bda, 0x8156, 0x7020, RTLNET_DRIVER_RTL8156, RTLNET_CHIP_8156, 0x4000);
	test_rtl_more("Realtek RTL8156 (0x7030)", 0x0bda, 0x8156, 0x7030, RTLNET_DRIVER_RTL8156, RTLNET_CHIP_8156, 0x4000);
	test_rtl_more("Realtek RTL8156B (0x7400)", 0x0bda, 0x8156, 0x7400, RTLNET_DRIVER_RTL8156, RTLNET_CHIP_8156B, 0x4000);
	test_rtl_more("Realtek RTL8156B (0x7410)", 0x0bda, 0x8156, 0x7410, RTLNET_DRIVER_RTL8156, RTLNET_CHIP_8156B, 0x4000);
	test_rtl_more("Realtek RTL8152 version 0x4800", 0x0bda, 0x8152, 0x4800, RTLNET_DRIVER_RTL815X, RTLNET_CHIP_8152, 0x4000);
	test_rtl_more("CoreChips SR9900 (as an RTL8152B)", 0x0fe6, 0x9900, 0x4c10, RTLNET_DRIVER_RTL815X, RTLNET_CHIP_8152, 0x4000);
	test_ax772d("ASIX AX88772D/E (bcdDevice 3.00): native mode, Linux's sequence", 0);
	test_ax772d("ASIX AX88772D/E whose firmware version can't be read: set up all the same", 1);
	test_zerocd(0);
	test_zerocd(1);
	test_reenum();
#endif
	printf("\n%s (%d failures)\n", failures ? "FAILED" : "ALL PASSED", failures);
	return failures ? 1 : 0;
}
