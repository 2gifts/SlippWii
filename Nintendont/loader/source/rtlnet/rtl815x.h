/*
 * rtl815x - Realtek RTL8152 / RTL8153 / RTL8153B USB Ethernet driver for
 * Wii homebrew (libogc, IOS58 /dev/usb/ven).
 *
 * Chip programming is ported from FreeBSD's if_ure driver
 * (Copyright (c) 2015-2016 Kevin Lo, BSD-2-Clause). See rtl815x.c.
 *
 * Threading model:
 *   - rtl_open(), rtl_start(), rtl_link_poll(), rtl_tx_*() and rtl_stop()
 *     must all be called from the same thread (your main loop).
 *   - A background thread started by rtl_start() does the bulk-IN reads and
 *     fills a small frame queue. Drain it with rtl_rx_next()/rtl_rx_release().
 */
#ifndef RTL815X_H
#define RTL815X_H

#include <gctypes.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RTL_MAX_FRAME 1536 /* largest Ethernet frame we pass around (no CRC) */

typedef enum {
	RTL_CHIP_UNKNOWN = 0,
	RTL_CHIP_8152,
	RTL_CHIP_8153,
	RTL_CHIP_8153B,
	RTL_CHIP_8156,
	RTL_CHIP_8156B,
} rtl_chip_t;

typedef struct {
	u32 rx_transfers;   /* completed bulk-IN transfers               */
	u32 rx_frames;      /* frames queued for the stack                */
	u32 rx_dropped;     /* frames dropped because the queue was full  */
	u32 rx_errors;      /* malformed aggregates / USB read errors     */
	u32 tx_frames;      /* frames sent                                */
	u32 tx_errors;      /* USB write errors                           */
	u32 ctrl_errors;    /* failed register reads/writes               */
	s32 last_usb_error; /* last negative IOS/USB return code          */
} rtl_stats_t;

/* Finds the first supported adapter, opens it, identifies and initialises
 * the chip and reads its MAC address. Calls USB_Initialize() itself.
 * Waits up to wait_ms for the adapter to show up. Returns 0 on success. */
int rtl_open(u32 wait_ms);

/* For a caller that searches the USB devices itself (the SlippWii loader's
 * adapter detection): whether vid:pid is one of this driver's adapters, and
 * rtl_open() for a device already found (USB_Initialize() already called).
 * rtl_close() closes it again after a failure. */
int rtl_match(u16 vid, u16 pid);
int rtl_open_device(s32 device_id, u16 vid, u16 pid);
void rtl_close(void);
u32 rtl_ctrl_errors(void);

/* Enables RX/TX and starts autonegotiation (no RX thread). */
int rtl_configure(void);

/* rtl_configure(), then starts the RX thread. */
int rtl_start(void);

/* What another owner of the device (e.g. a kernel taking over after a
 * loader) needs to carry on using it. */
typedef struct {
	s32 fd;            /* IOS device id */
	u16 vid, pid;
	u8 ep_in, ep_out;
	u16 ep_out_mps;
	rtl_chip_t chip;
	u16 chip_version;
	u32 rx_bufsz;
	int full_speed;
	u8 mac[6];
} rtl_device_t;
void rtl_get_device(rtl_device_t *out);

/* Stops RX/TX on the chip and closes the device. */
void rtl_stop(void);

/* Text describing the last failure from rtl_open()/rtl_start(). */
const char *rtl_last_error(void);

rtl_chip_t rtl_chip(void);
const char *rtl_chip_name(void);
u16 rtl_chip_version(void);     /* raw PLA_TCR1 version bits      */
u16 rtl_usb_vid(void);
u16 rtl_usb_pid(void);
void rtl_get_mac(u8 mac[6]);

/* Reads the PHY status register. Returns 1 if the link is up, 0 if down,
 * negative on USB error. speed_mbps/full_duplex may be NULL. */
int rtl_link_poll(int *speed_mbps, int *full_duplex);

/* Transmit: write the frame (starting with the destination MAC) into the
 * buffer returned by rtl_tx_buffer(), then call rtl_tx_send() with its
 * length. Max length RTL_MAX_FRAME. Returns 0 on success. */
u8 *rtl_tx_buffer(void);
int rtl_tx_send(u16 len);

/* Receive: returns the length of the oldest queued frame and sets *data to
 * point at it, or returns 0 if the queue is empty. Call rtl_rx_release()
 * once you've copied it. */
int rtl_rx_next(const u8 **data);
void rtl_rx_release(void);

void rtl_get_stats(rtl_stats_t *out);

/* Optional: called with diagnostic text during init. Default prints nothing. */
typedef void (*rtl_log_fn)(const char *msg);
void rtl_set_log(rtl_log_fn fn);

#ifdef __cplusplus
}
#endif

#endif /* RTL815X_H */
