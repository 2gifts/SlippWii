#ifndef MOCK_MUTEX_H
#define MOCK_MUTEX_H
#include "../gctypes.h"
typedef u32 mutex_t;
#define LWP_MUTEX_NULL 0xffffffff
s32 LWP_MutexInit(mutex_t *m,bool rec); s32 LWP_MutexLock(mutex_t m); s32 LWP_MutexUnlock(mutex_t m);
#endif
