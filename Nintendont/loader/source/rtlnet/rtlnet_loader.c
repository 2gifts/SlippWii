/* loader/source/rtlnet/rtlnet_loader.c
 * USB LAN adapters IOS can't drive, the loader's part (common/include/RtlNet.h
 * has the whole picture).
 *
 * After the IOS reload, before the devices are closed and the kernel starts:
 * look through the USB devices for an adapter one of the drivers below knows
 * (by its USB IDs), program the chip with that driver, copy the kernel's
 * network code (kernel/rtlnet, every driver's runtime, built into
 * data/rtlnet_code.bin) to RTLNET_CODE_PPC, and leave the kernel what it
 * needs to carry on: the driver, the adapter's device id, endpoints and MAC
 * address. With no such adapter the handoff stays empty and the kernel uses
 * IOS's network stack as always (an ASIX AX88772, which IOS drives, is in no
 * driver's table).
 *
 * The drivers:
 *   Realtek RTL8152/8153/8153B, RTL8156(B), CoreChips SR9900
 *                               rtl815x_core.inc (built here without its
 *                               receive thread), kernel/rtlnet/drv_rtl815x.c
 *   ASIX AX88178A/179/179A, AX88772D/E
 *                               ax88179.c, kernel/rtlnet/drv_ax88179.c
 * A driver is one entry in drivers[]: its ID check, its set-up, and what the
 * handoff gets from it. One more entry isn't a driver: it switches an
 * SR9900 that shows up as its driver CD into its network mode, after which
 * the devices are looked through again. */
#include <gccore.h>
#include <string.h>
#include <stdio.h>

#include "exi.h"
#include "usb_ogc.h"
#include "../../../common/include/RtlNet.h"
#include "rtlnet_code_bin.h"
#include "rtlnet_loader.h"
#include "ax88179.h"

/* The Realtek driver talks to USB with libogc's names; the loader has its own
 * copy of libogc's USB code (usb.c), with these. */
#define RTL_NO_THREAD
#define USB_Initialize      USB_OGC_Initialize
#define USB_OpenDevice      USB_OGC_OpenDevice
#define USB_CloseDevice     USB_OGC_CloseDevice
#define USB_GetDescriptors  USB_OGC_GetDescriptors
#define USB_FreeDescriptors USB_OGC_FreeDescriptors
#define USB_GetDeviceList   USB_OGC_GetDeviceList
#define USB_ReadBlkMsg      USB_OGC_ReadBlkMsg
#define USB_WriteBlkMsg     USB_OGC_WriteBlkMsg
#define USB_ReadCtrlMsg     USB_OGC_ReadCtrlMsg
#define USB_WriteCtrlMsg    USB_OGC_WriteCtrlMsg
#define USB_SetConfiguration USB_OGC_SetConfiguration
#define USB_ClearHalt       USB_OGC_ClearHalt
#include "rtl815x_core.inc"

/* How long to wait for the USB devices to appear after the IOS reload, and
 * for how long a list without any adapter we know is given to change; and,
 * after an adapter was switched to its network mode (or went away while
 * being set up), for it to come back. */
#define WAIT_MS         1000
#define WAIT_OTHERS_MS  300
#define WAIT_AGAIN_MS   5000

/* A set-up's result: the device was switched (or reset itself) and will
 * come back as another device: look again. */
#define SETUP_LOOK_AGAIN 1

static void log_line(const char *msg)
{
	gprintf("rtlnet: %s\r\n", msg);
}

/* ---- the drivers ------------------------------------------------------------------- */

typedef struct {
	const char *name;
	int (*match)(u16 vid, u16 pid);
	/* Opens and sets up the adapter; on success fills in the handoff's
	 * device fields (all but magic, version, code and note). 0, -1, or
	 * SETUP_LOOK_AGAIN. */
	int (*setup)(s32 device_id, u16 vid, u16 pid, RtlNetHandoff *h);
	const char *(*last_error)(void);
} Driver;

static int rtl_setup(s32 device_id, u16 vid, u16 pid, RtlNetHandoff *h)
{
	rtl_device_t d;
	rtl_set_log(log_line);
	if (rtl_open_device(device_id, vid, pid) < 0)
		return -1;
	if (rtl_configure() < 0) {
		rtl_close();
		return -1;
	}
	rtl_get_device(&d);
	h->driver = (d.chip == RTL_CHIP_8156 || d.chip == RTL_CHIP_8156B) ? RTLNET_DRIVER_RTL8156 : RTLNET_DRIVER_RTL815X;
	h->device_id = d.fd;
	h->vid = d.vid;
	h->pid = d.pid;
	h->ep_in = d.ep_in;
	h->ep_out = d.ep_out;
	h->ep_out_mps = d.ep_out_mps;
	h->chip = d.chip == RTL_CHIP_8152 ? RTLNET_CHIP_8152 : d.chip == RTL_CHIP_8153 ? RTLNET_CHIP_8153 :
	          d.chip == RTL_CHIP_8153B ? RTLNET_CHIP_8153B : d.chip == RTL_CHIP_8156 ? RTLNET_CHIP_8156 : RTLNET_CHIP_8156B;
	h->chip_version = d.chip_version;
	h->rx_bufsz = (u16)d.rx_bufsz;
	memcpy(h->mac, d.mac, 6);
	h->full_speed = (u8)d.full_speed;
	snprintf(h->note, sizeof(h->note), "%s set up, %u register errors", rtl_chip_name(), (unsigned)rtl_ctrl_errors());
	return 0;
}

static int ax_setup(s32 device_id, u16 vid, u16 pid, RtlNetHandoff *h)
{
	ax_device_t d;
	ax_set_log(log_line);
	if (ax_open_device(device_id, vid, pid) < 0)
		return -1;
	if (ax_configure() < 0) {
		ax_close();
		return -1;
	}
	ax_get_device(&d);
	h->driver = d.chip == AX_CHIP_772D ? RTLNET_DRIVER_AX88179A : RTLNET_DRIVER_AX88179;
	h->device_id = d.fd;
	h->vid = d.vid;
	h->pid = d.pid;
	h->ep_in = d.ep_in;
	h->ep_out = d.ep_out;
	h->ep_out_mps = d.ep_out_mps;
	h->chip = d.chip == AX_CHIP_178A ? RTLNET_CHIP_AX88178A : d.chip == AX_CHIP_179A ? RTLNET_CHIP_AX88179A :
	          d.chip == AX_CHIP_772D ? RTLNET_CHIP_AX88772D : RTLNET_CHIP_AX88179;
	h->chip_version = d.bcd_device;
	/* 16 KB, the biggest read IOS gets right (kernel/rtlnet/lwipopts.h):
	 * the kernel sets the aggregates to fit it (14 KB at most on an
	 * AX88179; on an AX88772D Linux's size 0x06, in 2 KB units by its
	 * AX88179A table, about 14 KB too: drv_ax88179.c). */
	h->rx_bufsz = 0x4000;
	memcpy(h->mac, d.mac, 6);
	h->full_speed = (u8)d.full_speed;
	snprintf(h->note, sizeof(h->note), "%s set up, %u register errors", ax_chip_name(), (unsigned)ax_ctrl_errors());
	return 0;
}

/* ---- the SR9900's CD mode -------------------------------------------------------- */
/* A CoreChips SR9900 can first show up as a CD drive (0fe6:9910) holding its
 * Windows driver; its maker's tool switches it to the network adapter
 * (0fe6:9900) with the vendor SCSI command E0h, no data, sent here in a USB
 * mass storage command block. The chip leaves the bus to switch, so there's
 * no status to read. */
static char zerocd_err[64];

static int zerocd_match(u16 vid, u16 pid)
{
	return vid == 0x0fe6 && pid == 0x9910;
}

static int zerocd_setup(s32 device_id, u16 vid, u16 pid, RtlNetHandoff *h)
{
	static u8 cbw[32] __attribute__((aligned(32)));
	usb_devdesc dd;
	s32 fd = -1, r;
	u8 ep_out = 0;
	int c, i, e;
	(void)h;

	zerocd_err[0] = 0;
	if (USB_OGC_OpenDevice(device_id, vid, pid, &fd) < 0 || fd == -1) {
		snprintf(zerocd_err, sizeof(zerocd_err), "couldn't open it");
		return -1;
	}
	if (USB_OGC_GetDescriptors(fd, &dd) >= 0) {
		for (c = 0; c < dd.bNumConfigurations && dd.configurations && !ep_out; c++) {
			usb_configurationdesc *cd = &dd.configurations[c];
			for (i = 0; i < cd->bNumInterfaces && cd->interfaces && !ep_out; i++) {
				usb_interfacedesc *id = &cd->interfaces[i];
				if (id->bInterfaceClass != 0x08)	/* mass storage */
					continue;
				for (e = 0; e < id->bNumEndpoints && id->endpoints; e++) {
					usb_endpointdesc *ep = &id->endpoints[e];
					if ((ep->bmAttributes & 3) == 2 && !(ep->bEndpointAddress & USB_ENDPOINT_IN)) {
						ep_out = ep->bEndpointAddress;
						break;
					}
				}
			}
		}
		USB_OGC_FreeDescriptors(&dd);
	}
	if (!ep_out) {
		USB_OGC_CloseDevice(&fd);
		snprintf(zerocd_err, sizeof(zerocd_err), "no mass storage bulk OUT endpoint");
		return -1;
	}
	memset(cbw, 0, sizeof(cbw));
	cbw[0] = 'U'; cbw[1] = 'S'; cbw[2] = 'B'; cbw[3] = 'C';	/* signature */
	cbw[4] = 0x01;			/* tag; no data, host to device, LUN 0 */
	cbw[14] = 16;			/* command length */
	cbw[15] = 0xE0;			/* the switch */
	r = USB_OGC_WriteBlkMsg(fd, ep_out, 31, cbw);
	USB_OGC_CloseDevice(&fd);
	gprintf("rtlnet: 0fe6:9910: sent the SR9900 network mode switch (%d)\r\n", (int)r);
	if (r < 0) {
		snprintf(zerocd_err, sizeof(zerocd_err), "the switch command failed (%d)", (int)r);
		return -1;
	}
	return SETUP_LOOK_AGAIN;
}

static const char *zerocd_last_error(void) { return zerocd_err; }

/* (the mode switch is last: it only matches the CD's ID) */
static const Driver drivers[] = {
	{ "Realtek RTL815x", rtl_match, rtl_setup, rtl_last_error },
	{ "ASIX AX88179",    ax_match,  ax_setup,  ax_last_error },
	{ "SR9900 mode switch", zerocd_match, zerocd_setup, zerocd_last_error },
};
#define SWITCH_DRIVER (&drivers[2])
#define DRIVER_COUNT (sizeof(drivers) / sizeof(drivers[0]))

static const Driver *driver_for(u16 vid, u16 pid)
{
	unsigned i;
	for (i = 0; i < DRIVER_COUNT; i++)
		if (drivers[i].match(vid, pid))
			return &drivers[i];
	return NULL;
}

/* ---- detection ----------------------------------------------------------------------- */

/* Whether the list holds device_id. */
static int listed(const usb_device_entry *list, u8 count, s32 device_id)
{
	int i;
	for (i = 0; i < count; i++)
		if (list[i].device_id == device_id)
			return 1;
	return 0;
}

/* Finds the first adapter a driver knows and sets it up, filling in h's
 * device fields. 0, or -1 (nothing found, or every adapter found failed).
 * A second round looks again when the first switched an adapter into its
 * network mode, or an adapter left the bus while being set up (it may have
 * reset itself into the configuration it was set to). */
static int detect(RtlNetHandoff *h)
{
	usb_device_entry list[32], after[32];
	u8 count = 0, n_after = 0;
	int round;

	for (round = 0; round < 2; round++) {
		u32 waited = 0;
		int i, known, again = 0;

		for (;;) {
			count = 0;
			known = 0;
			if (USB_OGC_GetDeviceList(list, 32, 0, &count) < 0)
				count = 0;
			for (i = 0; i < count; i++) {
				const Driver *d = driver_for(list[i].vid, list[i].pid);
				/* (the second round waits for an adapter, not the CD) */
				if (d && !(round && d == SWITCH_DRIVER))
					known++;
			}
			if (known)
				break;
			/* A list that has devices but none we know won't grow one: don't
			 * keep everyone else waiting for the full time. */
			if (round ? waited >= WAIT_AGAIN_MS
			          : (waited >= WAIT_MS || (count > 0 && waited >= WAIT_OTHERS_MS))) {
				for (i = 0; i < count; i++)
					gprintf("rtlnet: USB device %04x:%04x: no driver here\r\n", list[i].vid, list[i].pid);
				gprintf("rtlnet: no adapter found (%u USB devices)\r\n", (unsigned)count);
				return -1;
			}
			usleep(100 * 1000);
			waited += 100;
		}

		/* Every known adapter in turn, until one is set up. */
		for (i = 0; i < count; i++) {
			const Driver *d = driver_for(list[i].vid, list[i].pid);
			int r;
			if (!d || (round && d == SWITCH_DRIVER))
				continue;
			gprintf("rtlnet: %04x:%04x: the %s driver\r\n", list[i].vid, list[i].pid, d->name);
			memset(h, 0, sizeof(*h));
			r = d->setup(list[i].device_id, list[i].vid, list[i].pid, h);
			if (r == 0)
				return 0;
			if (r == SETUP_LOOK_AGAIN)
				again = 1;
			else
				gprintf("rtlnet: %04x:%04x: %s\r\n", list[i].vid, list[i].pid, d->last_error());
		}
		memset(h, 0, sizeof(*h));
		if (round || again)
			continue;

		/* Did an adapter that failed leave the bus? */
		usleep(500 * 1000);
		n_after = 0;
		if (USB_OGC_GetDeviceList(after, 32, 0, &n_after) < 0)
			break;
		for (i = 0; i < count; i++)
			if (driver_for(list[i].vid, list[i].pid) && !listed(after, n_after, list[i].device_id))
				again = 1;
		if (!again)
			break;
		gprintf("rtlnet: an adapter left the bus while being set up; looking again\r\n");
	}
	return -1;
}

void RtlNet_Handoff(int usb_in_use)
{
	static RtlNetHandoff found;	/* (32-byte aligned: not on the stack) */
	RtlNetHandoff *h = (RtlNetHandoff *)RTLNET_HANDOFF_PPC;
	u32 first = 0, sum = 0, i;
	const u32 *code = (const u32 *)RTLNET_CODE_PPC;
	s32 r;

	/* Always written afresh: a handoff left by an earlier boot never counts. */
	memset(h, 0, sizeof(*h));
	DCFlushRange(h, sizeof(*h));

	if (rtlnet_code_bin_size >= 4)
		memcpy(&first, rtlnet_code_bin, 4);
	if (rtlnet_code_bin_size < 16 || rtlnet_code_bin_size > RTLNET_CODE_SIZE || first != RTLNET_CODE_MAGIC) {
		gprintf("rtlnet: no kernel network code in this build (%u bytes)\r\n", (unsigned)rtlnet_code_bin_size);
		return;
	}

	r = USB_OGC_Initialize();
	if (r < 0) {
		gprintf("rtlnet: USB would not start (%d)\r\n", (int)r);
		goto done;
	}
	if (detect(&found) < 0)
		goto done;

	memcpy((void *)RTLNET_CODE_PPC, rtlnet_code_bin, rtlnet_code_bin_size);
	DCFlushRange((void *)RTLNET_CODE_PPC, rtlnet_code_bin_size);
	for (i = 0; i < rtlnet_code_bin_size / 4; i++)
		sum += code[i];

	memcpy(h, &found, sizeof(*h));
	h->magic = 0;
	h->version = RTLNET_HANDOFF_VERSION;
	h->code_size = rtlnet_code_bin_size;
	h->code_sum = sum;
	DCFlushRange(h, sizeof(*h));
	h->magic = RTLNET_HANDOFF_MAGIC;	/* last: the kernel reads nothing else without it */
	DCFlushRange(h, sizeof(*h));
	gprintf("rtlnet: %s %04x:%04x handed to the kernel (device %08x)\r\n", h->note, h->vid, h->pid, (unsigned)h->device_id);

done:
	/* USB was only opened for this: close it as the drive's shutdown would. */
	if (!usb_in_use)
		USB_OGC_Deinitialize();
}
