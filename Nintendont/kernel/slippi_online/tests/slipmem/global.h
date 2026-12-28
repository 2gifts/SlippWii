/* Host stand-ins for the kernel headers SlippiMemory.c includes (tests/test_slipmem.c only: the
 * file is compiled from a copy beside these, so its quoted includes find them). */
#ifndef __GLOBAL_H__
#define __GLOBAL_H__
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
#define ALIGNED(x) __attribute__((aligned(x)))
#endif
