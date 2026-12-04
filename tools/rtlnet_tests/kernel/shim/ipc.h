#ifndef MOCK_IPC_H
#define MOCK_IPC_H
#include "global.h"
typedef struct iovec_k { void *data; u32 len; } ioctlv;
struct ipcmessage { u32 command; u32 result; u32 fd; };
#define IPC_EINVAL -4
#define IPC_ENOMEM -22
#define IPC_OK 0
#define IPC_MAXPATH_LEN 64
#endif
