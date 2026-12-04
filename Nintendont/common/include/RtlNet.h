/* common/include/RtlNet.h
 * Realtek USB LAN support (RTL8152 / RTL8153 / RTL8153B adapters).
 *
 * IOS's own network stack only drives ASIX adapters. For a Realtek one:
 *   1. The loader (loader/source/rtlnet/) finds the adapter after the IOS
 *      reload, programs the chip, copies the kernel's network code (lwIP and
 *      the adapter's runtime, kernel/rtlnet/) to RTLNET_CODE_ADDR and fills
 *      in the handoff below.
 *   2. The kernel (kernel/net.c) sees the handoff, starts lwIP on the adapter
 *      and answers the IOS socket requests (/dev/net/ip/top) the rest of the
 *      kernel makes, so nothing above net.c, so_socket.c and so_tcp.c knows
 *      the difference.
 * Without a Realtek adapter the loader writes an empty handoff and the kernel
 * behaves exactly as before.
 */
#ifndef __RTLNET_H__
#define __RTLNET_H__

/* The handoff block: written by the loader (PPC address), read by the kernel
 * (ARM address). 0x932C3000 is unused (mem_map.txt: 0x932C2000 holds the HID
 * device list, 0x932C1000 the USB drive's details). */
#define RTLNET_HANDOFF_PPC	0x932C3000
#define RTLNET_HANDOFF_ARM	0x132C3000
#define RTLNET_HANDOFF_MAGIC	0x52544C4E	/* 'RTLN' */
#define RTLNET_HANDOFF_VERSION	1

/* The kernel's network code, a separate blob (kernel.ld's .rtlnet region):
 * the 64 KB between the disc cache's top (0x12B70000, ISO.c) and the Triforce
 * DIMM region that DIinit() clears (0x12B80000). Nothing else uses it. */
#define RTLNET_CODE_PPC		0x92B70000
#define RTLNET_CODE_ARM		0x12B70000
#define RTLNET_CODE_SIZE	0x10000
#define RTLNET_CODE_MAGIC	0x524E4554	/* 'RNET', the blob's first word */

/* lwIP's heap: the top 256 KB of the replay ring buffer (SlippiMemory.c makes
 * the ring that much smaller, only when a Realtek adapter is in use). Zeroed
 * by DIinit() at boot, so lwIP starts after it (main.c). */
#define RTLNET_HEAP_ARM		0x12DC0000
#define RTLNET_HEAP_SIZE	0x40000

/* The fake descriptor of /dev/net/ip/top the kernel uses while the Realtek
 * adapter carries the network (IOS's own descriptors are small numbers). */
#define RTLNET_TOP_FD		0x5254

/* The chip families, as the loader found them */
#define RTLNET_CHIP_8152	1
#define RTLNET_CHIP_8153	2
#define RTLNET_CHIP_8153B	3

typedef struct {
	unsigned int magic;		/* RTLNET_HANDOFF_MAGIC: an adapter is ready */
	unsigned int version;		/* RTLNET_HANDOFF_VERSION */
	int device_id;			/* IOS's /dev/usb/ven id of the adapter */
	unsigned short vid, pid;
	unsigned char ep_in, ep_out;	/* bulk endpoints */
	unsigned short ep_out_mps;	/* bulk OUT max packet size */
	unsigned int chip;		/* RTLNET_CHIP_* */
	unsigned short chip_version;	/* PLA_TCR1 version bits (0x4c10, 0x5c20, ...) */
	unsigned short rx_bufsz;	/* bytes per bulk IN read (the chip's aggregate) */
	unsigned char mac[6];
	unsigned char full_speed;	/* 1: USB 1.1 */
	unsigned char pad;
	unsigned int code_size;		/* bytes copied to RTLNET_CODE_PPC */
	unsigned int code_sum;		/* their sum of words, checked by the kernel */
	char note[64];			/* what the loader saw (for the kernel's log) */
} __attribute__((aligned(32))) RtlNetHandoff;

#endif
