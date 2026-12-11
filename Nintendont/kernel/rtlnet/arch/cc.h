/* lwIP platform glue for the Nintendont kernel (Starlet: ARM926, big-endian,
 * no C library beyond kernel/string.c). */
#ifndef RTLNET_ARCH_CC_H
#define RTLNET_ARCH_CC_H

#include <stddef.h>

typedef unsigned char      u8_t;
typedef signed char        s8_t;
typedef unsigned short     u16_t;
typedef signed short       s16_t;
typedef unsigned int       u32_t;
typedef signed int         s32_t;
typedef unsigned long long u64_t;
typedef signed long long   s64_t;
typedef unsigned int       mem_ptr_t;
#define LWIP_NO_STDINT_H   1
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_LIMITS_H   1
#define LWIP_NO_CTYPE_H    1
#define LWIP_NO_UNISTD_H   1
#define X8_F  "02x"
#define U16_F "u"
#define S16_F "d"
#define X16_F "x"
#define U32_F "u"
#define S32_F "d"
#define X32_F "x"
#define SZT_F "u"
#define INT_MAX 0x7fffffff
#define SSIZE_MAX INT_MAX

#define BYTE_ORDER BIG_ENDIAN

#define PACK_STRUCT_STRUCT __attribute__((packed))

#define LWIP_PLATFORM_DIAG(x)   do { } while (0)
#ifdef RTLK_LWIP_ASSERTS	/* host tests only */
void rtlk_assert_failed(const char *what, const char *file, int line);
#define LWIP_PLATFORM_ASSERT(x) rtlk_assert_failed(x, __FILE__, __LINE__)
#else
#define LWIP_PLATFORM_ASSERT(x) do { } while (0)
#endif

/* kernel/string.c's memcpy returns the end of the destination, not its
 * start: lwIP never uses the value (tools/check_kernel_memcpy.py checks). */
#include "../../string.h"
/* lwIP's memmove (def.c) is its own, in this code's blob: a function named
 * memmove here would be the whole kernel's (the linker takes it over libc's),
 * and BearSSL's TLS and so_suggest.c would call into a blob that is only in
 * memory when an adapter is. */
void *rtlk_memmove(void *dst, const void *src, size_t n);
#define memmove rtlk_memmove
typedef int ssize_t;

#endif
