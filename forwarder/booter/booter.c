/* The booter: copies the .dol the forwarder read to DOL_ADDR into place, hands it its argv
 * and starts it. It runs from MEM2 (link.ld), with interrupts off, after the forwarder shut
 * the system down; nothing of libogc is linked in.
 *
 * After the app booter by Dimok and Segher Boessenkool (GPLv2), as in WiiFlow's
 * resources/app_booter, which the forwarders before this one shipped as a binary. */
#include <stdint.h>

#define DOL_ADDR	0x92000000
#define ARGS_ADDR	0x93200000	/* = ARGS_ADDR in source/main.c */
#define ARGV_MAGIC	0x5f617267	/* "_arg" */
#define MEM1_END	0x81800000

/* Each array: the 7 text sections, then the 11 data sections. */
struct dol_header {
	uint32_t pos[18], start[18], size[18];
	uint32_t bss_start, bss_size, entry;
};

/* (byte loops: built with -fno-tree-loop-distribute-patterns, so no call to a memcpy that
 * isn't linked) */
static void copy(uint8_t *dst, const uint8_t *src, uint32_t len)
{
	while (len--)
		*dst++ = *src++;
}

static void zero(uint8_t *dst, uint32_t len)
{
	while (len--)
		*dst++ = 0;
}

/* Written code reaches memory, and the instruction cache forgets what was there. */
static void sync(uint32_t p, uint32_t len)
{
	uint32_t a = p & ~0x1f, b = (p + len + 0x1f) & ~0x1f;

	for (; a < b; a += 32)
		__asm__ volatile("dcbst 0,%0 ; sync ; icbi 0,%0" : : "b"(a));
	__asm__ volatile("sync ; isync");
}

void booter_main(void)
{
	const struct dol_header *dol = (const struct dol_header *)DOL_ADDR;
	uint32_t i, bss_size;

	for (i = 0; i < 18; i++) {
		if (!dol->size[i] || dol->start[i] < 0x80000000)
			continue;
		copy((uint8_t *)dol->start[i], (const uint8_t *)DOL_ADDR + dol->pos[i], dol->size[i]);
		sync(dol->start[i], dol->size[i]);
	}
	if (dol->bss_start >= 0x80000000 && dol->bss_start < MEM1_END) {
		bss_size = dol->bss_size;
		if (dol->bss_start + bss_size > MEM1_END)
			bss_size = MEM1_END - dol->bss_start;
		zero((uint8_t *)dol->bss_start, bss_size);
		sync(dol->bss_start, bss_size);
	}
	if (*(const uint32_t *)ARGS_ADDR == ARGV_MAGIC) {
		/* struct __argv: 6 words */
		copy((uint8_t *)(dol->entry + 8), (const uint8_t *)ARGS_ADDR, 24);
		sync(dol->entry + 8, 24);
	}
	((void (*)(void))dol->entry)();
}
