/* kernel/rtlnet/rtlk.h
 * The kernel's path for USB LAN adapters IOS can't drive (common/include/
 * RtlNet.h): the adapter's runtime (drv_*.c, rtlk_drv.h), lwIP, and IOS's
 * socket requests answered on them.
 *
 * Everything in kernel/rtlnet/ is linked into the separate .rtlnet region
 * (kernel.ld) that the loader copies to RTLNET_CODE_ARM. The kernel only
 * calls into it after rtlnet_present() (net.c) has checked the loader's
 * handoff and the copied code, so a boot without such an adapter never
 * runs a byte of it. */
#ifndef RTLK_H
#define RTLK_H

#include "global.h"
#include "ipc.h"

/* Starts the adapter and lwIP (DHCP). Call once, after DIinit() has cleared
 * the heap's region and after so_platform_init(). Returns 0, or < 0. */
int rtlk_start(void);

/* 1 once rtlk_start() has succeeded */
int rtlk_running(void);

/* IOS_Ioctl / IOS_Ioctlv on /dev/net/ip/top, answered with lwIP. */
s32 rtlk_ioctl(u32 cmd, void *in, u32 in_len, void *out, u32 out_len);
s32 rtlk_ioctlv(u32 cmd, u32 in_cnt, u32 io_cnt, ioctlv *vec);

/* The link as the PHY reports it: 1 up, 0 down */
int rtlk_link_up(void);

/* ---- inside kernel/rtlnet ---------------------------------------------- */
/* The lwIP lock: every lwIP call is made holding it. */
void rtlk_lock(void);
void rtlk_unlock(void);
/* Wakes socket waiters after lwIP delivered something (rtlk_sock.c). */
struct netif;
struct netif *rtlk_netif(void);
int rtlk_sock_init(void);

#endif
