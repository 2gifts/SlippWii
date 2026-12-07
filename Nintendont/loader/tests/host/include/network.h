/* host test stand-in for libogc's network.h (tests/host/luckystats_main.c): what luckystats.c names.
 * Its connection is never used there: the uploads themselves are faked (ls_run). */
#include "loader_stubs.h"
struct pollsd {
	s32 socket;
	u32 events;
	u32 revents;
};
#define POLLIN 0x0001
#define POLLOUT 0x0004
#define PF_INET 2
#define SOCK_STREAM 1
#define SOL_SOCKET 0xffff
#define SO_SNDBUF 0x1001
#define SO_SNDLOWAT 0x1003
#define IPPROTO_TCP 6
typedef u32 socklen_t;
struct in_addr { u32 s_addr; };
struct sockaddr { u8 sa_len; u8 sa_family; char sa_data[14]; };
struct sockaddr_in { u8 sin_len; u8 sin_family; u16 sin_port; struct in_addr sin_addr; char sin_zero[8]; };
struct hostent { char *h_name; char **h_aliases; int h_addrtype; int h_length; char **h_addr_list; };
#ifndef htons
#define htons(x) ((u16)(((u16)(x) << 8) | ((u16)(x) >> 8)))
#endif
int inet_aton(const char *cp, struct in_addr *addr);
s32 net_socket(u32 domain, u32 type, u32 protocol);
s32 net_connect(s32 s, struct sockaddr *name, socklen_t namelen);
s32 net_close(s32 s);
struct hostent *net_gethostbyname(const char *addrString);
s32 net_poll(struct pollsd *sds, s32 nsds, s32 timeout);
s32 net_fcntl(s32 s, u32 cmd, u32 flags);
s32 net_setsockopt(s32 s, u32 level, u32 optname, const void *optval, socklen_t optlen);
s32 net_send(s32 s, const void *data, s32 size, u32 flags);
s32 net_recv(s32 s, void *mem, s32 len, u32 flags);
s32 net_get_status(void);
void net_deinit(void);
