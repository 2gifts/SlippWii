/* kernel/rtlnet/rtlk_drv.h
 * What differs between the adapters the kernel drives (rtlk.c does the
 * rest: the receive and timer threads, lwIP, the sockets). One RtlkDriver
 * per chip family; the loader's handoff names which (RtlNetHandoff.driver). */
#ifndef RTLK_DRV_H
#define RTLK_DRV_H

#include "global.h"

/* The send header both chip families put before a frame */
#define RTLK_TX_HDR_LEN 8

typedef struct {
	const char *name;
	/* The link: 1 up (speed in Mbps and duplex filled in), 0 down, < 0 a
	 * USB error. Called every half second from the timer thread, outside
	 * the lwIP lock; a driver that must program the chip for the link's
	 * speed does it here, when the link comes up. */
	int (*link)(int *speed, int *fdx);
	/* One bulk-IN transfer: hand each frame in it to rtlk_rx_frame().
	 * Called on the receive thread, holding the lwIP lock. */
	void (*rx)(const u8 *buf, int len);
	/* buf holds a frame of len bytes after RTLK_TX_HDR_LEN free bytes, and
	 * has room for 16 more after it. Fills in the header, pads the frame as
	 * the chip needs (mps: the bulk OUT endpoint's packet size, never 0),
	 * and returns how many bytes of buf to send. */
	u32 (*tx_header)(u8 *buf, u32 len, u32 mps);
} RtlkDriver;

extern const RtlkDriver rtlk_drv_rtl815x;	/* drv_rtl815x.c */
extern const RtlkDriver rtlk_drv_rtl8156;	/* drv_rtl815x.c */
extern const RtlkDriver rtlk_drv_ax88179;	/* drv_ax88179.c */
extern const RtlkDriver rtlk_drv_ax88179a;	/* drv_ax88179.c */

/* ---- for the drivers (rtlk.c) -------------------------------------------- */
/* A received Ethernet frame (no CRC), to lwIP. */
void rtlk_rx_frame(const u8 *frame, u32 len);
/* A transfer the driver couldn't read all of. */
void rtlk_rx_error(void);
/* A vendor control request to the adapter (bmRequestType 0xC0 when in, 0x40
 * when out), through a 32-byte aligned buffer; len at most 32. Returns < 0
 * on a USB error (counted for the log), else >= 0. */
s32 rtlk_ctrl(int in, u8 request, u16 value, u16 index, u16 len, void *data);
/* For a header whose length field may count padding: when the transfer
 * (RTLK_TX_HDR_LEN + len) would be a whole number of packets, which would
 * need a zero-length packet to end it, 4 zero bytes are added after the
 * frame. Returns the new len. */
u32 rtlk_tx_pad_zlp(u8 *buf, u32 len, u32 mps);

static inline u32 rtlk_get_le32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }
static inline u16 rtlk_get_le16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static inline void rtlk_put_le32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static inline void rtlk_put_le16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }

#endif
