#ifndef MOCK_LWP_H
#define MOCK_LWP_H
#include "../gctypes.h"
typedef u32 lwp_t;
#define LWP_THREAD_NULL 0xffffffff
s32 LWP_CreateThread(lwp_t *t,void* (*entry)(void *),void *arg,void *stackbase,u32 stack_size,u8 prio);
#endif
