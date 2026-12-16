/* SlippWii Forwarder: starts apps/SlippWii/boot.dol from the SD card, or a USB drive.
 *
 * Priiloader's "Load/Install File" stores a copy of the .dol it installs and boots that copy at
 * every start: an updated SlippWii on the card would never run. So this small program is what
 * gets installed, and it loads SlippWii fresh from the card each time. It never needs
 * installing again when SlippWii updates.
 *
 * How it starts SlippWii: SlippWii's code goes where this program is running, so this
 * program can't copy it into place itself. It reads the .dol into MEM2 at DOL_ADDR, puts the
 * booter (forwarder/booter/, built into booter_bin) at BOOTER_ADDR with SlippWii's path as
 * its argv[0] at ARGS_ADDR, shuts the system down and jumps to the booter; the booter copies
 * the .dol's sections into place and starts it.
 *
 * argv[0] matters: SlippWii learns its folder from it ("sd:/apps/SlippWii/"), and Check for
 * Updates writes the new release to that device (Nintendont/loader/source/update.c).
 *
 * The IOS is not reloaded (libogc doesn't, and meta.xml asks the Homebrew Channel and
 * Priiloader not to), so SlippWii starts with the same IOS and AHB access as from the
 * Homebrew Channel.
 *
 * In the style of the forwarders by The Lemon Man, Dimok, FIX94, oggzee and jmlee337
 * (github.com/jmlee337/Nintendont-Forwarder-for-Priiloader). */
#include <gccore.h>
#include <fat.h>
#include <sdcard/wiisd_io.h>
#include <ogc/usbstorage.h>
#include <ogc/machine/processor.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define DOL_ADDR	((u8 *)0x92000000)
#define BOOTER_ADDR	((u8 *)0x93000000)	/* = the booter's link address (booter/link.ld) */
#define ARGS_ADDR	((u8 *)0x93200000)	/* = ARGS_ADDR in booter/booter.c */
#define DOL_MAX		(BOOTER_ADDR - DOL_ADDR)
#define APP_PATH	"/apps/SlippWii/boot.dol"

/* Priiloader's "magic word": its next start skips autoboot and goes to the Wii Menu
 * (MAGIC_WORD_PUNE in Priiloader's src/priiloader/source/main.cpp). */
#define PRIILOADER_MAGIC_ADDR	0x8132FFFB
#define PRIILOADER_MAGIC_PUNE	0x50756e65

extern const u8 booter_bin[], booter_bin_end[];
extern void __exception_closeall(void);

static void *xfb;
static GXRModeObj *rmode;

static void video_init(void)
{
	VIDEO_Init();
	rmode = VIDEO_GetPreferredMode(NULL);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(TRUE);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	if (rmode->viTVMode & VI_NON_INTERLACE)
		VIDEO_WaitVSync();
}

/* SlippWii isn't there, or is cut short: say so, then go to the Wii Menu (not back into
 * Priiloader's autoboot, which would start this again). */
static void fail(void)
{
	console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_ClearFrameBuffer(rmode, xfb, COLOR_BLACK);
	VIDEO_SetBlack(FALSE);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	printf("\n\n\n    SlippWii Forwarder\n\n"
	       "    SlippWii was not found in apps/SlippWii/boot.dol\n"
	       "    on the SD card or a USB drive, or the file is damaged.\n\n"
	       "    Going to the Wii Menu in 10 seconds.\n");
	sleep(10);
	*(vu32 *)PRIILOADER_MAGIC_ADDR = PRIILOADER_MAGIC_PUNE;
	DCFlushRange((void *)PRIILOADER_MAGIC_ADDR, 4);
	SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
}

/* Reads dev:APP_PATH into DOL_ADDR. Returns its size, or 0. */
static u32 load(const char *dev, const DISC_INTERFACE *io, char *path, size_t path_size)
{
	FILE *f;
	long size = 0;
	u32 got = 0;

	if (!fatMountSimple(dev, io))
		return 0;
	snprintf(path, path_size, "%s:%s", dev, APP_PATH);
	f = fopen(path, "rb");
	if (f) {
		if (fseek(f, 0, SEEK_END) == 0)
			size = ftell(f);
		rewind(f);
		/* (0x100: a .dol's header) */
		if (size > 0x100 && size <= DOL_MAX && fread(DOL_ADDR, 1, size, f) == (size_t)size)
			got = size;
		fclose(f);
	}
	fatUnmount(dev);
	/* (fatUnmount doesn't: in libogc 2.13 it only frees libdvm's wrapper of io) */
	io->shutdown();
	return got;
}

/* The .dol's sections all lie within the size bytes read, so the booter copies nothing from
 * past its end (a truncated file). */
static bool dol_fits(u32 size)
{
	const u32 *pos = (const u32 *)DOL_ADDR, *len = pos + 36;
	int i;

	for (i = 0; i < 18; i++)
		if (len[i] && (pos[i] > size || len[i] > size - pos[i]))
			return false;
	return true;
}

/* argv[0] = path, in libogc's form: the booter puts the struct at SlippWii's entry point + 8,
 * where libogc's startup looks for it, and the startup copies the command line out of MEM2. */
static void set_args(const char *path)
{
	struct __argv *args = (struct __argv *)ARGS_ADDR;
	char *line = (char *)(ARGS_ADDR + sizeof(*args));
	size_t len = strlen(path) + 1;

	memset(args, 0, sizeof(*args));
	memcpy(line, path, len);
	args->argvMagic = ARGV_MAGIC;
	args->commandLine = line;
	args->length = len;	/* one string with its NUL: argc 1 (libsysbase's build_argv) */
	args->argc = 1;
	DCFlushRange(ARGS_ADDR, sizeof(*args) + len);
}

int main(void)
{
	char path[64];
	u32 size, level;
	u32 booter_size = booter_bin_end - booter_bin;

	video_init();

	size = load("sd", &__io_wiisd, path, sizeof(path));
	if (!size || !dol_fits(size))
		size = load("usb", &__io_usbstorage, path, sizeof(path));
	if (!size || !dol_fits(size)) {
		fail();
		return 0;
	}
	DCFlushRange(DOL_ADDR, size);

	set_args(path);
	memcpy(BOOTER_ADDR, booter_bin, booter_size);
	DCFlushRange(BOOTER_ADDR, booter_size);
	ICInvalidateRange(BOOTER_ADDR, booter_size);

	SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
	_CPU_ISR_Disable(level);
	__exception_closeall();
	((void (*)(void))BOOTER_ADDR)();
	_CPU_ISR_Restore(level);
	return 0;
}
