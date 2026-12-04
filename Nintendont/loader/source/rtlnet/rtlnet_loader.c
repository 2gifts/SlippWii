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
 *   Realtek RTL8152/8153/8153B  rtl815x_core.inc (built here without its
 *                               receive thread), kernel/rtlnet/drv_rtl815x.c
 *   ASIX AX88178A/179/179A      ax88179.c, kernel/rtlnet/drv_ax88179.c
 * A driver is one entry in drivers[]: its ID check, its set-up, and what the
 * handoff gets from it. */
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
 * for how long a list without any adapter we know is given to change. */
#define WAIT_MS         1000
#define WAIT_OTHERS_MS  300

static void log_line(const char *msg)
{
	gprintf("rtlnet: %s\r\n", msg);
}

/* ---- the drivers ------------------------------------------------------------------- */

typedef struct {
	const char *name;
	int (*match)(u16 vid, u16 pid);
	/* Opens and sets up the adapter; on success fills in the handoff's
	 * device fields (all but magic, version, code and note). 0, or -1. */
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
	h->driver = RTLNET_DRIVER_RTL815X;
	h->device_id = d.fd;
	h->vid = d.vid;
	h->pid = d.pid;
	h->ep_in = d.ep_in;
	h->ep_out = d.ep_out;
	h->ep_out_mps = d.ep_out_mps;
	h->chip = d.chip == RTL_CHIP_8152 ? RTLNET_CHIP_8152 : d.chip == RTL_CHIP_8153 ? RTLNET_CHIP_8153 : RTLNET_CHIP_8153B;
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
	h->driver = RTLNET_DRIVER_AX88179;
	h->device_id = d.fd;
	h->vid = d.vid;
	h->pid = d.pid;
	h->ep_in = d.ep_in;
	h->ep_out = d.ep_out;
	h->ep_out_mps = d.ep_out_mps;
	h->chip = d.chip == AX_CHIP_178A ? RTLNET_CHIP_AX88178A : d.chip == AX_CHIP_179A ? RTLNET_CHIP_AX88179A : RTLNET_CHIP_AX88179;
	h->chip_version = d.bcd_device;
	/* The biggest aggregate the kernel sets (26 KB at 100 Mbps, if_axge's
	 * axge_bulk_size) fits: the kernel's buffer is 32 KB. */
	h->rx_bufsz = 0x8000;
	memcpy(h->mac, d.mac, 6);
	h->full_speed = (u8)d.full_speed;
	snprintf(h->note, sizeof(h->note), "%s set up, %u register errors", ax_chip_name(), (unsigned)ax_ctrl_errors());
	return 0;
}

static const Driver drivers[] = {
	{ "Realtek RTL815x", rtl_match, rtl_setup, rtl_last_error },
	{ "ASIX AX88179",    ax_match,  ax_setup,  ax_last_error },
};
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

/* Finds the first adapter a driver knows and sets it up, filling in h's
 * device fields. 0, or -1 (nothing found, or every adapter found failed). */
static int detect(RtlNetHandoff *h)
{
	usb_device_entry list[32];
	u8 count = 0;
	u32 waited = 0;
	int i, known = 0;

	for (;;) {
		count = 0;
		if (USB_OGC_GetDeviceList(list, 32, 0, &count) < 0)
			count = 0;
		for (i = 0; i < count; i++)
			if (driver_for(list[i].vid, list[i].pid))
				known++;
		if (known)
			break;
		/* A list that has devices but none we know won't grow one: don't
		 * keep everyone else waiting for the full time. */
		if (waited >= WAIT_MS || (count > 0 && waited >= WAIT_OTHERS_MS)) {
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
		if (!d)
			continue;
		gprintf("rtlnet: %04x:%04x: the %s driver\r\n", list[i].vid, list[i].pid, d->name);
		memset(h, 0, sizeof(*h));
		if (d->setup(list[i].device_id, list[i].vid, list[i].pid, h) == 0)
			return 0;
		gprintf("rtlnet: %04x:%04x: %s\r\n", list[i].vid, list[i].pid, d->last_error());
	}
	memset(h, 0, sizeof(*h));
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
