/* loader/source/rtlnet/rtlnet_loader.c
 * Realtek USB LAN adapters (RTL8152 / RTL8153 / RTL8153B), the loader's part
 * (common/include/RtlNet.h has the whole picture).
 *
 * After the IOS reload, before the devices are closed and the kernel starts:
 * find such an adapter on /dev/usb/ven, program the chip (the rtlnet driver,
 * rtl815x_core.inc, built here without its receive thread), copy the kernel's
 * network code for it (kernel/rtlnet, built into data/rtlnet_code.bin) to
 * RTLNET_CODE_PPC, and leave the kernel what it needs to carry on: the
 * adapter's device id, endpoints and MAC address. With no such adapter the
 * handoff stays empty and the kernel uses IOS's network stack as always. */
#include <gccore.h>
#include <string.h>
#include <stdio.h>

#include "exi.h"
#include "usb_ogc.h"
#include "../../../common/include/RtlNet.h"
#include "rtlnet_code_bin.h"
#include "rtlnet_loader.h"

/* The driver talks to USB with libogc's names; the loader has its own copy
 * of libogc's USB code (usb.c), with these. */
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

static void log_line(const char *msg)
{
	gprintf("rtlnet: %s\r\n", msg);
}

void RtlNet_Handoff(int usb_in_use)
{
	RtlNetHandoff *h = (RtlNetHandoff *)RTLNET_HANDOFF_PPC;
	rtl_device_t d;
	u32 first = 0, sum = 0, i;
	const u32 *code = (const u32 *)RTLNET_CODE_PPC;

	/* Always written afresh: a handoff left by an earlier boot never counts. */
	memset(h, 0, sizeof(*h));
	DCFlushRange(h, sizeof(*h));

	if (rtlnet_code_bin_size >= 4)
		memcpy(&first, rtlnet_code_bin, 4);
	if (rtlnet_code_bin_size < 16 || rtlnet_code_bin_size > RTLNET_CODE_SIZE || first != RTLNET_CODE_MAGIC) {
		gprintf("rtlnet: no kernel network code in this build (%u bytes)\r\n", (unsigned)rtlnet_code_bin_size);
		return;
	}

	rtl_set_log(log_line);
	if (rtl_open(1000) < 0) {
		gprintf("rtlnet: %s\r\n", rtl_last_error());
		goto done;
	}
	if (rtl_configure() < 0) {
		gprintf("rtlnet: %s\r\n", rtl_last_error());
		goto done;
	}
	rtl_get_device(&d);

	memcpy((void *)RTLNET_CODE_PPC, rtlnet_code_bin, rtlnet_code_bin_size);
	DCFlushRange((void *)RTLNET_CODE_PPC, rtlnet_code_bin_size);
	for (i = 0; i < rtlnet_code_bin_size / 4; i++)
		sum += code[i];

	h->version = RTLNET_HANDOFF_VERSION;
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
	h->code_size = rtlnet_code_bin_size;
	h->code_sum = sum;
	snprintf(h->note, sizeof(h->note), "%s set up, %u register errors", rtl_chip_name(),
	         (unsigned)s_stats.ctrl_errors);
	h->magic = RTLNET_HANDOFF_MAGIC;	/* last: the kernel reads nothing else without it */
	DCFlushRange(h, sizeof(*h));
	gprintf("rtlnet: %s %04x:%04x handed to the kernel (device %08x)\r\n", rtl_chip_name(), d.vid, d.pid, (unsigned)d.fd);

done:
	/* USB was only opened for this: close it as the drive's shutdown would. */
	if (!usb_in_use)
		USB_OGC_Deinitialize();
}
