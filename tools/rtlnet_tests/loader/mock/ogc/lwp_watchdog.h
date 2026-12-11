#include "../gctypes.h"
#include <time.h>
static inline u64 gettime(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (u64)t.tv_sec*1000 + t.tv_nsec/1000000; }
#define ticks_to_millisecs(t) (t)
