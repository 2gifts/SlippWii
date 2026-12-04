/* loader/source/rtlnet/ax88179.h
 * ASIX AX88178A / AX88179 / AX88179A USB gigabit Ethernet, and the AX88772D/E
 * (100 Mbps, the AX88179A's design): the loader's part (finding the chip's
 * endpoints, powering it up, programming the MAC and the PHY). The runtime
 * is kernel/rtlnet/drv_ax88179.c. */
#ifndef AX88179_H
#define AX88179_H

#include <gctypes.h>

#define AX_CHIP_178A	1
#define AX_CHIP_179	2
#define AX_CHIP_179A	3
#define AX_CHIP_772D	4	/* AX88772D/E: the AX88179A family's native mode */

typedef struct {
	s32 fd;			/* IOS device id */
	u16 vid, pid;
	u8 ep_in, ep_out;
	u16 ep_out_mps;
	int chip;		/* AX_CHIP_* */
	u16 bcd_device;
	int full_speed;
	u8 mac[6];
} ax_device_t;

/* Whether vid:pid is an adapter this driver knows. */
int ax_match(u16 vid, u16 pid);

/* Opens a device the caller found (USB already initialised), finds its
 * endpoints, powers the chip up and reads its MAC address. 0, or -1 with
 * ax_last_error() saying why (the device is closed again then). */
int ax_open_device(s32 device_id, u16 vid, u16 pid);

/* Programs the MAC (address, RX filter, medium), the RX aggregation, and
 * starts the PHY's autonegotiation. 0, or -1. */
int ax_configure(void);

void ax_get_device(ax_device_t *out);
void ax_close(void);
const char *ax_last_error(void);
const char *ax_chip_name(void);
u32 ax_ctrl_errors(void);

typedef void (*ax_log_fn)(const char *msg);
void ax_set_log(ax_log_fn fn);

#endif
