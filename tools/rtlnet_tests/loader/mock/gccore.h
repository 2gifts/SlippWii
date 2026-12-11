#ifndef MOCK_GCCORE_H
#define MOCK_GCCORE_H
#include "gctypes.h"
#include "ogc/usb.h"
#include "ogc/lwp.h"
#include "ogc/mutex.h"
#include <unistd.h>
void DCFlushRange(void *p, u32 len);
#endif
