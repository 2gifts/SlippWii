#ifndef MOCK_SYSCALLS_H
#define MOCK_SYSCALLS_H
#include "global.h"
#include "ipc.h"
s32 IOS_Open(const char *path, u32 mode);
s32 IOS_Close(s32 fd);
s32 IOS_Ioctl(s32 fd, u32 request, void *in, u32 in_len, void *out, u32 out_len);
s32 IOS_Ioctlv(s32 fd, u32 request, u32 cnt_in, u32 cnt_io, ioctlv *vec);
s32 IOS_IoctlvAsync(s32 fd, u32 request, u32 cnt_in, u32 cnt_io, ioctlv *vec, s32 queue, struct ipcmessage *msg);
s32 mqueue_create(void *buf, u32 n);
s32 mqueue_recv(s32 q, struct ipcmessage **msg, u32 flags);
s32 mqueue_ack(struct ipcmessage *msg, s32 r);
void sync_before_read(void *p, int len);
void sync_after_write(void *p, int len);
void *heap_alloc_aligned(int heap, u32 size, u32 align);
void heap_free(int heap, void *p);
#endif
