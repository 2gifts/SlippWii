/* kernel/rtlnet/lwipopts.h
 * lwIP for the kernel's Realtek USB LAN path (common/include/RtlNet.h).
 *
 * Single-threaded lwIP (NO_SYS): every lwIP call is made with rtlk_lock held
 * (rtlk.c). IPv4, UDP, TCP, DHCP, DNS and ARP only: what Slippi Online,
 * Slippi Nintendont's console mirroring and its LAN broadcast use. */
#ifndef RTLNET_LWIPOPTS_H
#define RTLNET_LWIPOPTS_H

#include "../../common/include/RtlNet.h"

#define NO_SYS                      1
#define SYS_LIGHTWEIGHT_PROT        0
#define LWIP_SOCKET                 0
#define LWIP_NETCONN                0
#define LWIP_ALTCP                  0

#define LWIP_IPV4                   1
#define LWIP_IPV6                   0
#define LWIP_ARP                    1
#define LWIP_ETHERNET               1
#define LWIP_ICMP                   1
#define LWIP_RAW                    0
#define LWIP_UDP                    1
#define LWIP_TCP                    1
#define LWIP_DHCP                   1
#define LWIP_DNS                    1
#define LWIP_IGMP                   0
#define LWIP_AUTOIP                 0
#define LWIP_ACD                    0
#define LWIP_DHCP_DOES_ACD_CHECK    0
#define IP_REASSEMBLY               0
#define IP_FRAG                     0
#define LWIP_NETIF_HOSTNAME         1
#define LWIP_NETIF_STATUS_CALLBACK  0
#define LWIP_NETIF_LINK_CALLBACK    0
#define LWIP_STATS                  0
#ifndef RTLK_LWIP_ASSERTS	/* (the host tests turn lwIP's asserts on) */
#define LWIP_NOASSERT               1
#endif
#define LWIP_DEBUG                  0
#define DNS_MAX_SERVERS             2

/* Memory: lwIP's heap is RtlNet.h's region after the adapter's receive
 * buffer (rtlk.c puts that first); the pools come out of the heap too, so
 * nothing big sits in the 64 KB code region. */
#define RTLK_RX_BUFFER_SIZE         0x8000
/* The biggest bulk IN read. With 32 KB reads two gigabit adapters lost most
 * of what they received, while 16 KB reads (an RTL8152's) work: IOS's
 * /dev/usb/ven looks to not end a read over 16 KB at the device's short
 * packet, so the next transfer is lost with it (docs/USB_LAN.md). The
 * loader sets every chip's aggregates to fit 16 KB, the most the USB
 * storage code reads too. */
#define RTLK_RX_XFER_MAX            0x4000
#define MEM_ALIGNMENT               4
#define LWIP_RAM_HEAP_POINTER       ((void *)(RTLNET_HEAP_ARM + RTLK_RX_BUFFER_SIZE))
#define MEM_SIZE                    (RTLNET_HEAP_SIZE - RTLK_RX_BUFFER_SIZE - 0x400)
#define MEMP_MEM_MALLOC             1
#define MEMP_NUM_PBUF               32
#define PBUF_POOL_SIZE              48
#define MEMP_NUM_UDP_PCB            8
#define MEMP_NUM_TCP_PCB            8
#define MEMP_NUM_TCP_PCB_LISTEN     2
#define MEMP_NUM_TCP_SEG            64
#define MEMP_NUM_SYS_TIMEOUT        10

#define TCP_MSS                     1460
#define TCP_WND                     (8 * TCP_MSS)
#define TCP_SND_BUF                 (8 * TCP_MSS)
#define TCP_SND_QUEUELEN            32

/* The ARM926 can't load a word from an unaligned address: two bytes of
 * padding in front of each frame put the IP header on a 4-byte boundary,
 * and packed structures read field by field wherever that isn't enough. */
#define ETH_PAD_SIZE                2
#define LWIP_CHKSUM_ALGORITHM       2

#define LWIP_RAND()                 ((u32_t)rtlk_random())
unsigned int rtlk_random(void);

#endif
