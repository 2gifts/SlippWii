/* SlippWii: starts the app on the card in place of this one (restart.h), so that an installed update
 * runs without a trip through the Homebrew Channel (update.c).
 *
 * The same way the SlippWii Forwarder does it (forwarder/source/main.c), with the same booter
 * (forwarder/booter/, built into booter_bin): the .dol is read into MEM2, and once this app is shut
 * down the booter copies it into place, over this app, and starts it.
 *
 * What differs from the forwarder is what is running. This app has already reloaded IOS58 with its
 * patches and has the Nintendont kernel inside it. The kernel is told to stop, as ExitToLoader does,
 * and then only waits for the next IOS reload. The new app does that reload itself, early in its
 * main(), as at every start: until then it runs on this app's IOS58, which allows the same hardware
 * access (patched: Patches.c). */
#include <gccore.h>
#include <network.h>
#include <ogc/machine/processor.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "global.h"
#include "ff_utf8.h"
#include "restart.h"
#include "update.h"
#include "booter_bin.h"

/* MEM2, as the booter has it (forwarder/booter/). The .dol ends below the kernel, whose code still
 * runs (its wait) until the new app reloads IOS. The booter and its stack end at 0x93004200, over
 * what the loader and the kernel share: written only when the kernel has stopped. */
#define DOL_ADDR	((u8 *)0x92000000)
#define DOL_END		((u8 *)0x92F00000)	/* the kernel (main.c) */
#define BOOTER_ADDR	((u8 *)0x93000000)	/* = booter/link.ld */
#define ARGS_ADDR	((u8 *)0x93200000)	/* = ARGS_ADDR in booter/booter.c */
#define DOL_HEADER	0x100

/* 0x80003100-0x8000313F: the sizes of MEM1 and MEM2, and which of MEM2 is the app's and which is
 * for IOS requests. libogc's startup takes them from here. RAMInit (global.c) clears them, for the
 * game; a title's launch would set them again, but nothing is launched here. (0x80003140, the
 * IOS's version, is left as it is.) */
#define LOWMEM_ADDR	((void *)0x80003100)
#define LOWMEM_SIZE	0x40

extern void __exception_closeall(void);

static u8 lowmem[LOWMEM_SIZE];
static char dol_path[64];
static u32 dol_size;

void Restart_SaveLowMem(void)
{
	memcpy(lowmem, LOWMEM_ADDR, LOWMEM_SIZE);
}

/* Every section lies within the file: 18 offsets, 18 addresses, 18 sizes. */
static bool dol_whole(u32 size)
{
	const u32 *pos = (const u32 *)DOL_ADDR, *len = pos + 36;
	int i;
	for (i = 0; i < 18; i++)
		if (len[i] && (pos[i] > size || len[i] > size - pos[i]))
			return false;
	return true;
}

bool Restart_Load(const char *path)
{
	FIL f;
	UINT got = 0;
	u32 size;
	FRESULT res;

	dol_size = 0;
	if (strlen(path) >= sizeof(dol_path) || f_open_char(&f, path, FA_READ | FA_OPEN_EXISTING) != FR_OK)
		return false;
	size = f_size(&f);
	if (size <= DOL_HEADER || size > (u32)(DOL_END - DOL_ADDR)) {
		f_close(&f);
		return false;
	}
	res = f_read(&f, DOL_ADDR, size, &got);
	f_close(&f);
	if (res != FR_OK || got != size || !dol_whole(size))
		return false;
	strcpy(dol_path, path);
	dol_size = size;
	return true;
}

/* argv[0], in the form libogc's startup looks for (the booter puts it at the entry point + 8). */
static void set_args(void)
{
	struct __argv *args = (struct __argv *)ARGS_ADDR;
	char *line = (char *)(ARGS_ADDR + sizeof(*args));
	size_t len = strlen(dol_path) + 1;

	memset(args, 0, sizeof(*args));
	memcpy(line, dol_path, len);
	args->argvMagic = ARGV_MAGIC;
	args->commandLine = line;
	args->length = len;
	args->argc = 1;
	DCFlushRange(ARGS_ADDR, sizeof(*args) + len);
}

void Restart_Start(void)
{
	u32 level;

	SlippWii_NetworkSettle(0);	/* (not left half started: update.h) */
	net_deinit();
	StopLoader();	/* the screen, the drives and the kernel */

	DCFlushRange(DOL_ADDR, dol_size);
	set_args();
	memcpy(BOOTER_ADDR, booter_bin, booter_bin_size);
	DCFlushRange(BOOTER_ADDR, booter_bin_size);
	ICInvalidateRange(BOOTER_ADDR, booter_bin_size);

	SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
	_CPU_ISR_Disable(level);
	(void)level;
	__exception_closeall();
	memcpy(LOWMEM_ADDR, lowmem, LOWMEM_SIZE);
	DCFlushRange(LOWMEM_ADDR, LOWMEM_SIZE);
	((void (*)(void))BOOTER_ADDR)();
	while (1)
		;
}
