/* host test stand-in for libogc's clock (tests/host/luckystats_main.c): milliseconds, each read 2 s on,
 * so a message on screen (6 s) is over in a few reads, without a button. */
#include <time.h>	/* (libogc's gccore.h brings it) */
#include "loader_stubs.h"
typedef int64_t s64;
s64 gettime(void);
#define diff_ticks(a, b) ((b) - (a))
#define ticks_to_millisecs(t) (t)
#define ticks_to_secs(t) ((t) / 1000)
