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
s32 net_poll(struct pollsd *sds, s32 nsds, s32 timeout);
s32 net_fcntl(s32 s, u32 cmd, u32 flags);
s32 net_send(s32 s, const void *data, s32 size, u32 flags);
s32 net_recv(s32 s, void *mem, s32 len, u32 flags);
s32 net_get_status(void);
void net_deinit(void);
