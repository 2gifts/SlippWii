/* common/include/RtlNet.h
 * USB LAN adapters that IOS can't drive (the name is from the first driver,
 * Realtek's): Realtek RTL8152 / RTL8153 / RTL8153B / RTL8156(B) (and the
 * CoreChips SR9900, an RTL8152 workalike), ASIX AX88178A / AX88179 /
 * AX88179A/B and AX88772D/E.
 *
 * IOS's own network stack only drives the ASIX AX88772. For one of these:
 *   1. The loader (loader/source/rtlnet/) finds the adapter after the IOS
 *      reload, picks the driver whose USB IDs it has, programs the chip,
 *      copies the kernel's network code (lwIP and every driver's runtime,
 *      kernel/rtlnet/) to RTLNET_CODE_PPC and fills in the handoff below.
 *   2. The kernel (kernel/net.c) sees the handoff, starts lwIP on the adapter
 *      and answers the IOS socket requests (/dev/net/ip/top) the rest of the
 *      kernel makes, so nothing above net.c, so_socket.c and so_tcp.c knows
 *      the difference. The handoff's driver says which runtime to use.
 * Without such an adapter the loader writes an empty handoff and the kernel
 * behaves exactly as before (an AX88772 stays IOS's).
 */
#ifndef __RTLNET_H__
#define __RTLNET_H__

/* The handoff block: written by the loader (PPC address), read by the kernel
 * (ARM address). 0x932C3000 is unused (mem_map.txt: 0x932C2000 holds the HID
 * device list, 0x932C1000 the USB drive's details). */
#define RTLNET_HANDOFF_PPC	0x932C3000
#define RTLNET_HANDOFF_ARM	0x132C3000
#define RTLNET_HANDOFF_MAGIC	0x52544C4E	/* 'RTLN' */
#define RTLNET_HANDOFF_VERSION	2	/* 2: the driver field */

/* The kernel's network code, a separate blob (kernel.ld's .rtlnet region):
 * the 64 KB between the disc cache's top (0x12B70000, ISO.c) and the Triforce
 * DIMM region that DIinit() clears (0x12B80000). Nothing else uses it. */
#define RTLNET_CODE_PPC		0x92B70000
#define RTLNET_CODE_ARM		0x12B70000
#define RTLNET_CODE_SIZE	0x10000
#define RTLNET_CODE_MAGIC	0x524E4554	/* 'RNET', the blob's first word */

/* lwIP's heap: the top 256 KB of the replay ring buffer (SlippiMemory.c makes
 * the ring that much smaller, only when such an adapter is in use). Zeroed
 * by DIinit() at boot, so lwIP starts after it (main.c). */
#define RTLNET_HEAP_ARM		0x12DC0000
#define RTLNET_HEAP_SIZE	0x40000

/* The fake descriptor of /dev/net/ip/top the kernel uses while the
 * adapter carries the network (IOS's own descriptors are small numbers). */
#define RTLNET_TOP_FD		0x5254

/* The drivers: which runtime in kernel/rtlnet carries the adapter */
#define RTLNET_DRIVER_RTL815X	1	/* Realtek (FreeBSD's if_ure) */
#define RTLNET_DRIVER_AX88179	2	/* ASIX gigabit (FreeBSD's if_axge) */
#define RTLNET_DRIVER_RTL8156	3	/* Realtek 2.5G: RTL815X's framing, its own link */
#define RTLNET_DRIVER_AX88179A	4	/* ASIX AX88179A family, native mode (AX88772D/E) */
#define RTLNET_DRIVER_LAST	RTLNET_DRIVER_AX88179A

/* The chip, as the loader identified it (for the log) */
#define RTLNET_CHIP_8152	1
#define RTLNET_CHIP_8153	2
#define RTLNET_CHIP_8153B	3
#define RTLNET_CHIP_8156	4
#define RTLNET_CHIP_8156B	5
#define RTLNET_CHIP_AX88178A	0x21
#define RTLNET_CHIP_AX88179	0x22
#define RTLNET_CHIP_AX88179A	0x23
#define RTLNET_CHIP_AX88772D	0x24

typedef struct {
	unsigned int magic;		/* RTLNET_HANDOFF_MAGIC: an adapter is ready */
	unsigned int version;		/* RTLNET_HANDOFF_VERSION */
	int device_id;			/* IOS's /dev/usb/ven id of the adapter */
	unsigned short vid, pid;
	unsigned char ep_in, ep_out;	/* bulk endpoints */
	unsigned short ep_out_mps;	/* bulk OUT max packet size */
	unsigned int chip;		/* RTLNET_CHIP_* */
	unsigned short chip_version;	/* Realtek: PLA_TCR1's version bits; ASIX: bcdDevice */
	unsigned short rx_bufsz;	/* bytes per bulk IN read (the chip's aggregate) */
	unsigned char mac[6];
	unsigned char full_speed;	/* 1: USB 1.1 */
	unsigned char driver;		/* RTLNET_DRIVER_* */
	unsigned int code_size;		/* bytes copied to RTLNET_CODE_PPC */
	unsigned int code_sum;		/* their sum of words, checked by the kernel */
	char note[64];			/* what the loader saw (for the kernel's log) */
} __attribute__((aligned(32))) RtlNetHandoff;

#endif
