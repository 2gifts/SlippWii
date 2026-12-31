/* SlippWii: getting Slippi Online ready before Melee starts (slippwii.h).
 *
 * The release is files to put on the SD card, nothing to build on a PC:
 *
 *   /slippwii/netplay.gct          Slippi's online code (as Slippi Dolphin runs it)
 *   /slippwii/files/<name>         Slippi's own menu files, shipped whole
 *   /slippwii/patches/<name>.diff  Slippi's patches for Melee's menu files
 *   /slippwii/patches/<name>.link  Slippi's files whose assets are links into the disc
 *                                  (from the version after 3.6.4: hsd_links.c)
 *   /slippwii/patches/manifest.txt what the files must be: kind, path, size, CRC-32
 *   /slippwii/user.json            the player's Slippi account (they copy it)
 *
 * Melee's own menu files can't be shipped, so on the first start this makes
 * them here, from the disc being started: each patch applied to its disc
 * file (vcdiff.c), checked against the manifest, and written to
 * /slippwii/files/ (then /slippwii/ready.txt, so later starts skip
 * it). The kernel reads the result from the game's drive (SD or USB): when
 * that isn't the drive SlippWii started from, the files and the account are
 * put there too. A missing account or a disc the patches don't fit is
 * explained on screen, with the choice to start Melee without online play.
 */
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "font.h"
#include "FPad.h"
#include "menu.h"
#include "dip.h"
#include "ff_utf8.h"
#include "diskio.h"
#include "vcdiff.h"
#include "hsd_links.h"
#include "slippwii.h"
#include "ranked_legacy.h"
#include "slippwii_edits.h"
#include "accounts.h"
#include "disc_check.h"
#include "../../common/include/DiscHandoff.h"

extern FATFS *devices[2];
extern u32 Shutdown;	/* menu.c */

char SlippWii_AccountLine[64];

static const char *src_dev, *dst_dev;	/* "sd"/"usb": SlippWii's own drive, the game's */

/* ---- the screen ---------------------------------------------------------- */

#define MAX_LINES 20

static struct {
	char text[64];
	u32 color;
} lines[MAX_LINES];
static int line_count;

static void screen_clear(void)
{
	line_count = 0;
}

static void say(u32 color, const char *fmt, ...)
{
	va_list ap;
	if (line_count == MAX_LINES)
		return;
	va_start(ap, fmt);
	vsnprintf(lines[line_count].text, sizeof(lines[line_count].text), fmt, ap);
	va_end(ap);
	lines[line_count].color = color;
	line_count++;
}

static void screen_draw(const char *btn_a, const char *btn_b)
{
	int i;
	PrintBuildInfo();
	PrintButtonActions(NULL, btn_a, btn_b, NULL);
	for (i = 0; i < line_count; i++)
		PrintFormat(DEFAULT_SIZE, lines[i].color, MENU_POS_X, MENU_POS_Y + 20 * (4 + i), "%s", lines[i].text);
	GRRLIB_Render();
	ClearScreen();
}

/* Shows the screen until A (1) or B (0) is pressed. */
static int screen_ask(const char *btn_a, const char *btn_b)
{
	int frames = 0;
	while (1) {
		VIDEO_WaitVSync();
		FPAD_Update();
		if (Shutdown)
			LoaderShutdown();
		if (frames++ % 30 == 0)
			screen_draw(btn_a, btn_b);
		if (frames > 30 && FPAD_OK(0))
			return 1;
		if (frames > 30 && btn_b && FPAD_Cancel(0))
			return 0;
	}
}

/* A: start Melee without online play (networking off for this start only),
 * B: back to the Homebrew Channel. */
static void ask_offline_or_exit(void)
{
	say(BLACK, "");
	say(BLACK, "A: start Melee without online play");
	say(BLACK, "B: go back (to fix it, then start SlippWii again)");
	if (screen_ask("Start offline", "Back")) {
		ncfg->Config &= ~NIN_CFG_NETWORK;
		SlippWii_AccountLine[0] = '\0';
		return;
	}
	screen_clear();
	say(BLACK, "Going back...");
	screen_draw(NULL, NULL);
	ExitToLoader(0);
}

/* ---- files ----------------------------------------------------------------- */

static void path_of(char *out, size_t size, const char *dev, const char *rel)
{
	snprintf(out, size, "%s:/slippwii/%s", dev, rel);
}

/* Tests (the launch argument "slippwii-files-root=/FOLDER", main.c): Slippi's files, their patches
 * and what is made of them are in FOLDER/slippwii of the card, not in /slippwii: another Slippi
 * version's, beside the player's own (the kernel's test_files_root is the same folder). The
 * account and the settings stay where they are. */
const char *SlippWiiFilesRoot = "";

static void files_path(char *out, size_t size, const char *dev, const char *rel)
{
	snprintf(out, size, "%s:%s/slippwii/%s", dev, SlippWiiFilesRoot, rel);
}

/* The file (malloc'd), or NULL. */
static u8 *load(const char *path, u32 *size)
{
	FIL f;
	UINT got = 0;
	u8 *buf;
	if (f_open_char(&f, path, FA_READ | FA_OPEN_EXISTING) != FR_OK)
		return NULL;
	*size = (u32)f_size(&f);
	buf = memalign(32, *size + 1);
	if (buf && (f_read(&f, buf, *size, &got) != FR_OK || got != *size)) {
		free(buf);
		buf = NULL;
	}
	f_close(&f);
	if (buf)
		buf[*size] = '\0';
	return buf;
}

static int save(const char *path, const void *buf, u32 size)
{
	FIL f;
	UINT wrote = 0;
	FRESULT res;
	if (f_open_char(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
		return -1;
	res = f_write(&f, buf, size, &wrote);
	f_close(&f);
	return res == FR_OK && wrote == size ? 0 : -1;
}

static long size_of(const char *path)
{
	FIL f;
	long size;
	if (f_open_char(&f, path, FA_READ | FA_OPEN_EXISTING) != FR_OK)
		return -1;
	size = (long)f_size(&f);
	f_close(&f);
	return size;
}

/* Copies SlippWii's file to the game's drive when that is another drive and
 * its copy is missing or different. 0, or -1. */
static int copy_to_game_drive(const char *rel)
{
	char from[128], to[128];
	u8 *a, *b;
	u32 an, bn;
	int same, res = 0;
	if (strcmp(src_dev, dst_dev) == 0)
		return 0;
	path_of(from, sizeof(from), src_dev, rel);
	path_of(to, sizeof(to), dst_dev, rel);
	a = load(from, &an);
	if (!a)
		return 0;	/* nothing to copy */
	b = load(to, &bn);
	same = b && an == bn && memcmp(a, b, an) == 0;
	if (!same)
		res = save(to, a, an);
	free(a);
	free(b);
	return res;
}

static void make_dirs(const char *dev)
{
	char path[96];
	snprintf(path, sizeof(path), "%s:/slippwii", dev);
	f_mkdir_char(path);
	snprintf(path, sizeof(path), "%s:/slippwii/files", dev);
	f_mkdir_char(path);
	if (SlippWiiFilesRoot[0]) {
		snprintf(path, sizeof(path), "%s:%s", dev, SlippWiiFilesRoot);
		f_mkdir_char(path);
		snprintf(path, sizeof(path), "%s:%s/slippwii", dev, SlippWiiFilesRoot);
		f_mkdir_char(path);
		snprintf(path, sizeof(path), "%s:%s/slippwii/files", dev, SlippWiiFilesRoot);
		f_mkdir_char(path);
	}
}

/* ---- the disc ---------------------------------------------------------------- */

enum { DISC_FILE, DISC_CISO, DISC_FST, DISC_DRIVE };
#define CISO_HEADER 0x8000

typedef struct {
	int kind;
	FIL f;
	u64 base;		/* multi-game discs: the game's offset */
	unsigned cmd;		/* DISC_DRIVE: the DI command */
	u32 block_size;		/* DISC_CISO */
	u32 *blocks;		/* DISC_CISO: stored index of each block, or ~0 */
	u32 block_count;
	u8 *fst;		/* the file table */
	u32 fst_size;
	char path[300];		/* the image, or the extracted game's folder */
} Disc;

static int disc_read(Disc *d, u64 offset, void *buf, u32 len)
{
	u8 *out = buf;
	UINT got;
	if (d->kind == DISC_DRIVE) {
		while (len) {
			u32 n = len < 0x100000 ? len : 0x100000;
			ReadRealDisc(out, d->base + offset, n, d->cmd);
			out += n;
			offset += n;
			len -= n;
		}
		return 0;
	}
	if (d->kind == DISC_FILE) {
		if (f_lseek(&d->f, d->base + offset) != FR_OK || f_read(&d->f, out, len, &got) != FR_OK || got != len)
			return -1;
		return 0;
	}
	/* CISO */
	while (len) {
		u32 index = (u32)(offset / d->block_size), within = (u32)(offset % d->block_size);
		u32 n = d->block_size - within;
		if (n > len)
			n = len;
		if (index >= d->block_count || d->blocks[index] == ~0u) {
			memset(out, 0, n);
		} else {
			u64 at = CISO_HEADER + (u64)d->blocks[index] * d->block_size + within;
			if (f_lseek(&d->f, at) != FR_OK || f_read(&d->f, out, n, &got) != FR_OK || got != n)
				return -1;
		}
		out += n;
		offset += n;
		len -= n;
	}
	return 0;
}

static void disc_close(Disc *d)
{
	if (d->kind == DISC_FILE || d->kind == DISC_CISO)
		f_close(&d->f);
	free(d->blocks);
	free(d->fst);
	d->blocks = NULL;
	d->fst = NULL;
}

/* Opens the chosen game; *id gets its 8-byte header. 0, or -1. */
static int disc_open(Disc *d, unsigned CurDICMD, u32 ISOShift, u8 id[8])
{
	u8 head[0x20] ALIGNED(32);
	memset(d, 0, sizeof(*d));
	d->base = (u64)ISOShift << 2;
	if (CurDICMD) {
		d->kind = DISC_DRIVE;
		d->cmd = CurDICMD;
	} else if (!IsSupportedFileExt(ncfg->GamePath)) {
		u32 n;
		u8 *boot;
		d->kind = DISC_FST;
		snprintf(d->path, sizeof(d->path), "%s:%s", GetRootDevice(), ncfg->GamePath);
		{
			char p[340];
			snprintf(p, sizeof(p), "%ssys/boot.bin", d->path);
			boot = load(p, &n);
		}
		if (!boot || n < 8) {
			free(boot);
			return -1;
		}
		memcpy(id, boot, 8);
		free(boot);
		return 0;
	} else {
		snprintf(d->path, sizeof(d->path), "%s:%s", GetRootDevice(), ncfg->GamePath);
		if (f_open_char(&d->f, d->path, FA_READ | FA_OPEN_EXISTING) != FR_OK)
			return -1;
		d->kind = DISC_FILE;
		{
			UINT got;
			if (f_read(&d->f, head, 8, &got) != FR_OK || got != 8)
				return -1;
		}
		if (memcmp(head, "CISO", 4) == 0) {
			u8 *map = malloc(CISO_HEADER);
			u32 i, used = 0;
			UINT got;
			if (!map || f_lseek(&d->f, 0) != FR_OK || f_read(&d->f, map, CISO_HEADER, &got) != FR_OK ||
			    got != CISO_HEADER) {
				free(map);
				return -1;
			}
			d->kind = DISC_CISO;
			d->base = 0;
			d->block_size = map[4] | (map[5] << 8) | (map[6] << 16) | ((u32)map[7] << 24);
			d->block_count = CISO_HEADER - 8;
			d->blocks = malloc(d->block_count * sizeof(u32));
			if (!d->blocks || d->block_size == 0) {
				free(map);
				return -1;
			}
			for (i = 0; i < d->block_count; i++)
				d->blocks[i] = map[8 + i] == 1 ? used++ : ~0u;
			free(map);
		}
	}
	if (disc_read(d, 0, head, 0x20) < 0)
		return -1;
	memcpy(id, head, 8);
	return 0;
}

static u32 be32(const u8 *p)
{
	return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

/* A file of the disc (malloc'd), or NULL. */
static u8 *disc_file(Disc *d, const char *name, u32 *size)
{
	u32 count, i;
	char *names;
	if (d->kind == DISC_FST) {
		char p[400];
		snprintf(p, sizeof(p), "%sfiles/%s", d->path, name);
		return load(p, size);
	}
	if (!d->fst) {
		u8 hdr[0x20] ALIGNED(32);
		u32 offset;
		if (disc_read(d, 0x420, hdr, 0x20) < 0)
			return NULL;
		offset = be32(hdr + 4);
		d->fst_size = be32(hdr + 8);
		if (d->fst_size < 12 || d->fst_size > 0x200000)
			return NULL;
		d->fst = memalign(32, d->fst_size + 1);
		if (!d->fst || disc_read(d, offset, d->fst, d->fst_size) < 0) {
			free(d->fst);
			d->fst = NULL;
			return NULL;
		}
		d->fst[d->fst_size] = '\0';
	}
	count = be32(d->fst + 8);
	if (count == 0 || count * 12 > d->fst_size)
		return NULL;
	names = (char *)d->fst + count * 12;
	for (i = 1; i < count; i++) {
		const u8 *e = d->fst + i * 12;
		u32 name_at = be32(e) & 0xFFFFFF, at = be32(e + 4), len = be32(e + 8);
		u8 *buf;
		if (e[0])
			continue;	/* a folder */
		if (count * 12 + name_at >= d->fst_size || strcmp(names + name_at, name) != 0)
			continue;
		*size = len;
		buf = memalign(32, ALIGN_FORWARD(len, 32) + 32);
		if (buf && disc_read(d, at, buf, len) < 0) {
			free(buf);
			buf = NULL;
		}
		return buf;
	}
	return NULL;
}

/* ---- the account ------------------------------------------------------------------ */

/* 1: a Slippi account (name, code filled in), 0: no file, -1: not one. */
static int read_account(const char *dev, char *name, char *code)
{
	char path[64];
	path_of(path, sizeof(path), dev, "user.json");
	return Accounts_ReadFile(path, name, code, NULL);
}

static void account_help(void)
{
	say(BLACK, "Online Play needs your Slippi login: the file user.json.");
	say(BLACK, "To add it: put this SD card in your computer, open it,");
	say(BLACK, "and double-click  Copy my Slippi account to SD.bat");
	say(BLACK, "(that computer must be logged in to Slippi Launcher).");
}

static void check_account(void)
{
	char name[24], code[16];
	int state = read_account(dst_dev, name, code);
	if (state != 1 && strcmp(src_dev, dst_dev) != 0) {
		state = read_account(src_dev, name, code);
		if (state == 1)
			copy_to_game_drive("user.json");
	} else if (state == 1) {
		copy_to_game_drive("user.json");	/* a newer one on SlippWii's drive */
		read_account(dst_dev, name, code);
	}
	if (state == 1) {
		snprintf(SlippWii_AccountLine, sizeof(SlippWii_AccountLine), "Slippi account: %s (%s)", name, code);
		return;
	}
	if (state == 0) {
		/* accounts saved on the card, nobody signed in: who is playing, when there is a choice (accounts.c) */
		int picked = Accounts_PickAtStart();
		if (picked > 0) {
			check_account();	/* (signed in now: the same as above) */
			return;
		}
		if (picked < 0) {
			screen_clear();
			say(BLACK, "No Slippi account is signed in.");
			if (picked == -2)
				say(BLACK, "To sign in: Slippi Settings > Slippi Account.");
			ask_offline_or_exit();
			return;
		}
	}
	screen_clear();
	if (state == 0) {
		say(MAROON, "SlippWii: no Slippi account on the SD card");
	} else {
		say(MAROON, "SlippWii: slippwii/user.json is not a Slippi account");
		say(BLACK, "(it may be damaged: copy it again).");
	}
	say(BLACK, "");
	account_help();
	ask_offline_or_exit();
}

/* ---- the menu files ---------------------------------------------------------------- */

enum { KIND_COPY, KIND_PATCH, KIND_LINK };

typedef struct {
	int kind;		/* copied; or made from the disc: a patch applied, or links resolved */
	char path[48];		/* in /slippwii/ */
	u32 size;
	u32 crc;
} Entry;

#define MAX_ENTRIES 40

static int parse_manifest(char *text, Entry *e, int max)
{
	int n = 0;
	char *line = strtok(text, "\r\n");
	for (; line; line = strtok(NULL, "\r\n")) {
		char kind[8], path[48];
		unsigned long size, crc;
		if (line[0] == '#' || line[0] == '\0')
			continue;
		if (n == max || sscanf(line, "%7s %47s %lu %lx", kind, path, &size, &crc) != 4)
			return -1;
		e[n].kind = strcmp(kind, "patch") == 0 ? KIND_PATCH : strcmp(kind, "link") == 0 ? KIND_LINK : KIND_COPY;
		strcpy(e[n].path, path);
		e[n].size = (u32)size;
		e[n].crc = (u32)crc;
		n++;
	}
	return n;
}

static const char *base_name(const char *path)
{
	const char *slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

/* The game's drive already has every file at its size, made for this manifest. */
static int ready(const Entry *e, int n, u32 stamp)
{
	char path[128];
	u32 size;
	char *text;
	int i, ok;
	files_path(path, sizeof(path), dst_dev, "ready.txt");
	text = (char *)load(path, &size);
	ok = text && strtoul(text, NULL, 16) == stamp;
	free(text);
	for (i = 0; ok && i < n; i++) {
		files_path(path, sizeof(path), dst_dev, e[i].path);
		ok = size_of(path) == (long)e[i].size;
	}
	return ok;
}

static void files_failed(const char *file, const char *why)
{
	screen_clear();
	say(MAROON, "SlippWii could not make Slippi's online menus:");
	say(MAROON, "  %s: %.40s", file, why);
	say(BLACK, "");
	say(BLACK, "SlippWii needs an unmodified NTSC 1.02 Melee disc image");
	say(BLACK, "(GALE01, revision 2): the same one Slippi uses. Also put");
	say(BLACK, "all of SlippWii's files on the SD card again (from its zip).");
	ask_offline_or_exit();
}

/* The disc, for hsd_links.c */
static u8 *link_load(void *ctx, const char *name, u32 *size)
{
	return disc_file((Disc *)ctx, name, size);
}

static void link_unload(void *ctx, u8 *data)
{
	(void)ctx;
	free(data);
}

/* 1 when every file is ready for this release's manifest (made now, or found at its size). */
static int prepare_files(unsigned int CurDICMD, u32 ISOShift)
{
	char path[128];
	u32 manifest_size, i;
	char *manifest;
	Entry e[MAX_ENTRIES];
	int n;
	u32 stamp;
	Disc disc;
	u8 id[8];
	int opened = 0;

	files_path(path, sizeof(path), src_dev, "patches/manifest.txt");
	manifest = (char *)load(path, &manifest_size);
	if (!manifest)
		return 0;	/* not the release layout (files made on a PC): use them as they are */
	stamp = (u32)vcdiff_crc32(0, (u8 *)manifest, manifest_size);
	n = parse_manifest(manifest, e, MAX_ENTRIES);
	free(manifest);
	if (n <= 0) {
		files_failed("manifest.txt", "damaged");
		return 0;
	}
	if (ready(e, n, stamp))
		return 1;

	make_dirs(dst_dev);
	for (i = 0; i < (u32)n; i++) {
		u8 *out = NULL;
		u32 out_size = 0;
		const char *name = base_name(e[i].path);
		const char *error = NULL;

		screen_clear();
		say(BLACK, "SlippWii: getting Slippi's online menus ready");
		say(BLACK, "from your disc (only the first time)...");
		say(BLACK, "");
		say(BLACK, "%2u/%d  %s", i + 1, n, name);
		screen_draw(NULL, NULL);

		if (e[i].kind != KIND_COPY && !opened) {
			if (disc_open(&disc, CurDICMD, ISOShift, id) < 0) {
				files_failed("the disc", "could not be read");
				return 0;
			}
			opened = 1;
		}
		if (e[i].kind == KIND_LINK) {
			/* One of Slippi's files whose assets are links into the disc's files: copied in from them. */
			HsdDisc links = { &disc, link_load, link_unload };
			u8 *linked;
			u32 linked_size;
			char rel[64];
			snprintf(rel, sizeof(rel), "patches/%s.link", name);
			files_path(path, sizeof(path), src_dev, rel);
			linked = load(path, &linked_size);
			if (!linked) {
				disc_close(&disc);
				files_failed(rel, "missing");
				return 0;
			}
			out = hsd_resolve(linked, linked_size, &links, &out_size, &error);
			free(linked);
		} else if (e[i].kind == KIND_PATCH) {
			u8 *delta, *source;
			u32 delta_size, source_size;
			long target;
			char rel[64];
			snprintf(rel, sizeof(rel), "patches/%s.diff", name);
			files_path(path, sizeof(path), src_dev, rel);
			delta = load(path, &delta_size);
			if (!delta) {
				disc_close(&disc);
				files_failed(rel, "missing");
				return 0;
			}
			source = disc_file(&disc, name, &source_size);
			target = source ? vcdiff_target_size(delta, delta_size, &error) : -1;
			if (!source)
				error = "not on the disc";
			else if (target != (long)e[i].size)
				error = target < 0 ? error : "the patch does not match the manifest";
			else if (!(out = memalign(32, (u32)target + 32)))
				error = "out of memory";
			else if (vcdiff_decode(source, source_size, delta, delta_size, out, (u32)target, &error) == 0)
				out_size = (u32)target;
			free(delta);
			free(source);
		} else {
			files_path(path, sizeof(path), src_dev, e[i].path);
			out = load(path, &out_size);
			if (!out)
				error = "missing (put SlippWii's files on the SD card again)";
		}
		if (!error && (out_size != e[i].size || vcdiff_crc32(0, out, out_size) != e[i].crc))
			error = e[i].kind != KIND_COPY ? "the result is wrong: not an unmodified NTSC 1.02 disc"
						       : "damaged (put SlippWii's files on the SD card again)";
		if (!error) {
			files_path(path, sizeof(path), dst_dev, e[i].path);
			if (e[i].kind == KIND_COPY && strcmp(src_dev, dst_dev) == 0)
				;	/* already there */
			else if (save(path, out, out_size) < 0)
				error = "could not be written to the SD card (is it full or locked?)";
		}
		free(out);
		if (error) {
			if (opened)
				disc_close(&disc);
			files_failed(name, error);
			return 0;
		}
	}
	if (opened)
		disc_close(&disc);
	{
		char text[16];
		snprintf(text, sizeof(text), "%08lx\n", (unsigned long)stamp);
		files_path(path, sizeof(path), dst_dev, "ready.txt");
		save(path, text, strlen(text));
	}
	FlushDevices();
	return 1;
}

/* ---- SlippWii's own changes to Slippi's menu files ---------------------------------------- */

/* The Online Play menu's "Exit": its name and the lines under the menu, put into the files
 * made above (slippwii_edits.h; tools/menu_edits.py says what and why). A place is changed
 * only while it holds exactly Slippi's bytes, so this does its work once after the files are
 * made, nothing on later starts, and nothing to a file that is not Slippi's. Without it the
 * option would still leave, under Slippi's name for it ("Log-out"). */
static void apply_edits(void)
{
	unsigned i;
	int changed = 0;
	for (i = 0; i < SLIPPWII_EDIT_COUNT; i++) {
		const SlippWiiEdit *e = &slippwii_edits[i];
		char rel[64], path[128];
		FIL f;
		UINT n = 0;
		u8 *buf;
		snprintf(rel, sizeof(rel), "files/%s", e->file);
		files_path(path, sizeof(path), dst_dev, rel);
		if (f_open_char(&f, path, FA_READ | FA_WRITE | FA_OPEN_EXISTING) != FR_OK)
			continue;
		buf = memalign(32, e->size);
		if (buf && (u32)f_size(&f) >= e->offset + e->size
		    && f_lseek(&f, e->offset) == FR_OK
		    && f_read(&f, buf, e->size, &n) == FR_OK && n == e->size
		    && (u32)vcdiff_crc32(0, buf, e->size) == e->old_crc
		    && f_lseek(&f, e->offset) == FR_OK
		    && f_write(&f, e->data, e->size, &n) == FR_OK && n == e->size)
			changed++;
		free(buf);
		f_close(&f);
	}
	if (changed)
		FlushDevices();
}

/* ---- the disc image's check, as vanilla Slippi's (disc_check.c) ---------------------------- */

/* The record of the check, on the drive of the image it is of (disc_check.c). */
#define DISC_CHECK_CACHE "disc-check.txt"

/* The identity of the file at dev:path (open as `f`): 0, or -1. */
static int identity_of(const char *dev, const char *path, FIL *f, DcIdentity *id)
{
	char full[300];
	FILINFO info;
	FATFS *fs = devices[strcmp(dev, "usb") == 0 ? DEV_USB : DEV_SD];
	memset(id, 0, sizeof(*id));
	if (!fs || strlen(dev) >= sizeof(id->dev) || strlen(path) >= sizeof(id->path))
		return -1;
	snprintf(full, sizeof(full), "%s:%s", dev, path);
	if (f_stat_char(full, &info) != FR_OK || (u32)info.fsize != (u32)f_size(f))
		return -1;
	strcpy(id->dev, dev);
	strcpy(id->path, path);
	id->size = (u32)f_size(f);
	id->cluster = (u32)f->obj.sclust;
	id->fdate = info.fdate;
	id->ftime = info.ftime;
	id->vol_clusters = (u32)fs->n_fatent;
	id->vol_csize = (u32)fs->csize;
	return 0;
}

int SlippWii_DiscIdentity(const char *full_path, FIL *f, DcIdentity *id)
{
	const char *colon = strchr(full_path, ':');
	char dev[8];
	if (!colon || colon - full_path >= (int)sizeof(dev)) {
		memset(id, 0, sizeof(*id));
		return -1;
	}
	memcpy(dev, full_path, colon - full_path);
	dev[colon - full_path] = '\0';
	return identity_of(dev, colon + 1, f, id);
}

void SlippWii_RememberDisc(const char *full_path, const DcIdentity *before, const u8 md5[16], const u8 sha1[20])
{
	FIL f;
	u8 *head;
	UINT got = 0;
	DcIdentity now;
	char path[64], record[DC_CACHE_MAX];
	int ok, n;
	if (!(head = memalign(32, DC_HEAD_READ)))
		return;
	if (f_open_char(&f, full_path, FA_READ | FA_OPEN_EXISTING) != FR_OK) {
		free(head);
		return;
	}
	/* Only NTSC Melee 1.02 (any file format: its digests are of the file as stored, as Slippi
	 * Dolphin's and the Launcher's), and the file measured: not one changed since it was opened. */
	ok = f_read(&f, head, DC_HEAD_READ, &got) == FR_OK && dc_file_holds_melee_102(head, got) &&
	     SlippWii_DiscIdentity(full_path, &f, &now) == 0 && memcmp(&now, before, sizeof(now)) == 0;
	f_close(&f);
	free(head);
	if (!ok || (n = dc_cache_format(&now, md5, sha1, record, sizeof(record))) < 0)
		return;
	snprintf(path, sizeof(path), "%s:/slippwii", now.dev);
	f_mkdir_char(path);
	path_of(path, sizeof(path), now.dev, DISC_CHECK_CACHE);
	save(path, record, (u32)n);
	FlushDevices();
}

/* The digests cached for this file, if they are still this file's: 1, else 0. */
static int cached_digests(const DcIdentity *id, u8 md5[16], u8 sha1[20])
{
	char path[64];
	u32 size;
	u8 *text;
	int res;
	path_of(path, sizeof(path), id->dev, DISC_CHECK_CACHE);
	text = load(path, &size);
	if (!text)
		return 0;
	res = dc_cache_lookup((const char *)text, size, id, md5, sha1);
	free(text);
	return res == DC_CACHE_MATCH;
}

/* What the image Melee starts from is: DISC_HANDOFF_NOT_COMPUTED, with the file's identity, for
 * an image file of NTSC Melee 1.02 in any format (its digests to be looked up or read); else
 * the kernel's status for it. Reads only the header. `format`: DISC_FORMAT_*.
 *
 * As Slippi Dolphin: an image file of any format has the digests of its bytes as stored. With no
 * file to hash (an extracted game, the drive: no Dolphin equivalent online) it is treated as
 * Dolphin's failed check, which searches anyway and reports an empty isoHash (DiscHandoff.h). */
static int image_file(unsigned int CurDICMD, u32 ISOShift, DcIdentity *id, int *format)
{
	u8 head[0x20] ALIGNED(32), id8[8];
	int status = DISC_HANDOFF_NO_FILE;
	Disc d;
	*format = DISC_FORMAT_UNKNOWN;
	if (disc_open(&d, CurDICMD, ISOShift, id8) < 0)
		return DISC_HANDOFF_UNREADABLE;
	*format = d.kind == DISC_DRIVE ? DISC_FORMAT_DRIVE : d.kind == DISC_FST ? DISC_FORMAT_FST :
		  d.kind == DISC_CISO ? DISC_FORMAT_CISO : ISOShift ? DISC_FORMAT_MULTI :
		  (u32)f_size(&d.f) != DC_FULL_SIZE ? DISC_FORMAT_SHRUNKEN : DISC_FORMAT_FILE;
	if (*format == DISC_FORMAT_DRIVE || *format == DISC_FORMAT_FST)
		;	/* no file to hash */
	else if (disc_read(&d, 0, head, sizeof(head)) < 0)
		status = DISC_HANDOFF_UNREADABLE;
	else if (!dc_header_is_melee_102(head, sizeof(head)))
		status = DISC_HANDOFF_WRONG_GAME;
	else if (identity_of(dst_dev, ncfg->GamePath, &d.f, id) < 0)
		status = DISC_HANDOFF_UNREADABLE;
	else
		status = DISC_HANDOFF_NOT_COMPUTED;
	disc_close(&d);
	return status;
}

/* Tests (slippwii.h, SlippWiiHashDiscTest): the check below runs unattended (a test Wii's card,
 * nobody there to press a button). Nothing leaves the loader: J1213-029/-030's exit to the
 * Homebrew Channel after the hash did not come home on every Wii, and lane 4 was unheard on the
 * boot after it. */
int SlippWiiHashDiscTest;

#define SCAN_PIECE (1024 * 1024)

/* The screen for about `frames` refreshes, no button needed. */
static void screen_show(int frames)
{
	int i;
	for (i = 0; i < frames; i++) {
		VIDEO_WaitVSync();
		if (Shutdown)
			LoaderShutdown();
		if (i % 30 == 0)
			screen_draw(NULL, NULL);
	}
}

static int read_file(void *ctx, uint8_t *buf, uint32_t want, uint32_t *got)
{
	UINT n = 0;
	FRESULT res = f_read((FIL *)ctx, buf, want, &n);
	*got = n;
	return res == FR_OK ? 0 : -1;
}

/* Reads the whole image file once, on screen, for its MD5 and SHA-1 (`h`), and keeps them:
 * 1, or 0 when skipped (B) or not read to its end. The pad is read after every piece (as Game
 * Info's reading does), the screen redrawn four times a second; neither waits for the refresh,
 * which slows the reading (ShowGameInfo.c, 315 s -> 356 s). */
static int disc_scan(const DcIdentity *id, DcHash *h)
{
	char full[300], bar[31];
	FIL f;
	u8 *buf = memalign(32, SCAN_PIECE);
	u64 start = 0, drawn = 0, now, ms;
	u32 left, filled;
	int res = DC_READ_ERROR, skipped = 0;
	snprintf(full, sizeof(full), "%s:%s", id->dev, id->path);
	if (buf && f_open_char(&f, full, FA_READ | FA_OPEN_EXISTING) == FR_OK) {
		dc_hash_begin(h, id->size);
		start = gettime();
		while ((res = dc_hash_step(h, read_file, &f, buf, SCAN_PIECE)) == DC_MORE) {
			if (Shutdown)
				LoaderShutdown();
			if (!SlippWiiHashDiscTest) {
				FPAD_Update();
				if (FPAD_Cancel(0)) {
					skipped = 1;
					break;
				}
			}
			now = gettime();
			if (drawn && ticks_to_millisecs(diff_ticks(drawn, now)) < 250)
				continue;
			drawn = now;
			ms = ticks_to_millisecs(diff_ticks(start, now));
			filled = (u32)((u64)h->done * 30 / h->size);
			memset(bar, '#', filled);
			memset(bar + filled, '.', 30 - filled);
			bar[30] = '\0';
			screen_clear();
			say(BLACK, "Checking your Melee disc image (one time only)");
			say(BLACK, "");
			say(BLACK, "[%s]  %u of %u MiB", bar, (unsigned)(h->done >> 20), (unsigned)(h->size >> 20));
			if (h->done >= (8u << 20) && ms >= 2000) {
				left = (u32)(ms * (h->size - h->done) / h->done / 1000);
				say(BLACK, "About %u:%02u left", (unsigned)(left / 60), (unsigned)(left % 60));
			} else {
				say(BLACK, "Estimating the time left...");
			}
			if (SlippWiiHashDiscTest) {
				screen_draw(NULL, NULL);
				continue;
			}
			say(BLACK, "");
			say(BLACK, "B: skip (Ranked needs this check)");
			screen_draw(NULL, "Skip");
		}
		f_close(&f);
	}
	free(buf);
	if (res == DC_DONE) {
		SlippWii_RememberDisc(full, id, h->digest, h->sha1);
		return 1;
	}
	if (!skipped) {
		screen_clear();
		say(MAROON, "Your disc image could not be read to its end.");
		say(BLACK, "Ranked needs this check: it runs again next time.");
		screen_show(180);
	}
	return 0;
}

/* The game's image file checked as vanilla Slippi checks it (disc_check.h): read whole once, at
 * the first online boot with it (B skips: Ranked then refuses, the other modes play as before),
 * then the Slippi Launcher's verdict said once (Launcher src/renderer/pages/quick_start/steps/
 * iso_selection_step/iso_selection_step.messages.ts, its words split for the screen). An image
 * the Launcher says will not work is said on every boot, from the cache, with the choice the
 * wrong revision gets. A file whose check is cached is not read again. */
static void disc_check_first(unsigned int CurDICMD, u32 ISOShift)
{
	DcIdentity id;
	DcHash h;
	const char *name;
	int format, verdict;
	if (image_file(CurDICMD, ISOShift, &id, &format) != DISC_HANDOFF_NOT_COMPUTED)
		return;
	if (cached_digests(&id, h.digest, h.sha1)) {
		if (dc_launcher_verdict(h.sha1, &name) != DC_ISO_INVALID)
			return;
	} else {
		if (!disc_scan(&id, &h))
			return;
		verdict = dc_launcher_verdict(h.sha1, &name);
		screen_clear();
		if (verdict == DC_ISO_VALID) {
			say(BLACK, "Slippi recognizes this image: %s", name);
			screen_show(150);
			return;
		}
		if (verdict == DC_ISO_UNKNOWN) {
			say(MAROON, "Unknown ISO: your ISO is unsupported. Using it may cause");
			say(MAROON, "issues and no support will be given.");
			if (SlippWiiHashDiscTest) {
				screen_show(150);
				return;
			}
			say(BLACK, "");
			say(BLACK, "A: continue");
			screen_ask("Continue", NULL);
			return;
		}
	}
	screen_clear();
	say(MAROON, "This image (%s) will not work", name);
	say(MAROON, "with Slippi Online. Please provide an NTSC 1.02 ISO.");
	ask_offline_or_exit();
}

/* Tells the kernel what the image Melee starts from is (DiscHandoff.h): never reads the whole
 * image (disc_check_first did, or was skipped), only its header and the cache. */
static void disc_check_boot(unsigned int CurDICMD, u32 ISOShift, int files_ready)
{
	u8 block[DISC_HANDOFF_SIZE], md5[16], sha1[20];
	int format, status;
	DcIdentity id;
	memset(md5, 0, sizeof(md5));
	status = image_file(CurDICMD, ISOShift, &id, &format);
	if (status == DISC_HANDOFF_NOT_COMPUTED && cached_digests(&id, md5, sha1))
		status = dc_status_for(md5);
	dc_handoff_encode(block, status, format, files_ready ? DISC_FLAG_FILES_READY : 0,
			  status == DISC_HANDOFF_NOT_COMPUTED || status == DISC_HANDOFF_OK ||
			  status == DISC_HANDOFF_KNOWN_DESYNC ? &id : NULL, ncfg->GamePath, ncfg->UseUSB, md5);
	SlippWii_PublishDiscHandoff(block);
	ranked_legacy_clean(dst_dev);	/* (Ranked's replays are in RAM now: its test builds' files on the card go) */
}

/* ---- the entry ------------------------------------------------------------------------ */

void SlippWii_Prepare(unsigned int CurDICMD, u32 ISOShift)
{
	u8 id[8], none[DISC_HANDOFF_SIZE];
	Disc disc;
	int files_ready = 0;
	SlippWii_AccountLine[0] = '\0';
	/* No word about the disc until it is checked below: not even one an earlier boot left. */
	memset(none, 0, sizeof(none));
	SlippWii_PublishDiscHandoff(none);
	src_dev = devices[DEV_SD] ? "sd" : "usb";
	dst_dev = GetRootDevice();

	if (disc_open(&disc, CurDICMD, ISOShift, id) < 0)
		return;	/* the loader reports unreadable discs itself */
	disc_close(&disc);
	if (memcmp(id, "GALE01", 6) != 0)
		return;	/* not NTSC Melee */
	if (id[7] != 2) {
		screen_clear();
		say(MAROON, "SlippWii: this Melee is revision 1.0%d, not 1.02", id[7]);
		say(BLACK, "");
		say(BLACK, "Slippi Online needs NTSC 1.02 Melee (GALE01, revision 2),");
		say(BLACK, "the same disc image Slippi uses on a PC.");
		ask_offline_or_exit();
		return;
	}
	if (!(ncfg->Config & NIN_CFG_NETWORK))
		return;

	/* The game's drive gets SlippWii's online code and settings. */
	if (strcmp(src_dev, dst_dev) != 0) {
		make_dirs(dst_dev);
		copy_to_game_drive("netplay.gct");
		copy_to_game_drive("config.ini");
	}
	check_account();	/* first: without one there's no online play to get ready */
	if (ncfg->Config & NIN_CFG_NETWORK)
		disc_check_first(CurDICMD, ISOShift);	/* (before Slippi's files: an image Slippi refuses is said first) */
	if (ncfg->Config & NIN_CFG_NETWORK) {
		files_ready = prepare_files(CurDICMD, ISOShift);
		apply_edits();
	}
	if (ncfg->Config & NIN_CFG_NETWORK)
		disc_check_boot(CurDICMD, ISOShift, files_ready);
	FlushDevices();
}

/* ---- Melee's memory card ----------------------------------------------------- */

/* (ASCII paths) */
static int move_file(const char *from, const char *to)
{
	WCHAR a[64], b[64];
	int i;
	for (i = 0; i < 63 && from[i]; i++)
		a[i] = (u8)from[i];
	a[i] = 0;
	for (i = 0; i < 63 && to[i]; i++)
		b[i] = (u8)to[i];
	b[i] = 0;
	return f_rename(a, b) == FR_OK ? 0 : -1;
}

/* The card is held in memory that the rollback engine and Ranked's replays also need, so only the
 * smallest will do; and the kernel turns the Wii off at a size no card has. */
void SlippWii_CheckCard(const char *path)
{
	char aside[64];
	const char *name, *aside_name;
	int i;
	long size = size_of(path);
	if (size < 0 || size == MEM_CARD_SIZE(0))
		return;

	/* the first free name: an older one set aside is never written over */
	snprintf(aside, sizeof(aside), "%s.bak", path);
	for (i = 2; i < 100 && size_of(aside) >= 0; i++)
		snprintf(aside, sizeof(aside), "%s.bak%d", path, i);
	name = strchr(path, '/') + 1;
	aside_name = strchr(aside, '/') + 1;

	screen_clear();
	say(MAROON, "This memory card file was not made by SlippWii:");
	say(MAROON, "  %s (%ld KB)", name, size / 1024);
	say(BLACK, "");
	say(BLACK, "It may be a copy of Nintendont's. SlippWii needs a card of");
	say(BLACK, "%d blocks (%d KB): online play uses the rest of the memory.", MEM_CARD_BLOCKS(0), MEM_CARD_SIZE(0) / 1024);
	say(BLACK, "");
	say(BLACK, "Starting Melee moves it to");
	say(BLACK, "  %s", aside_name);
	say(BLACK, "and makes a new, empty card. Nothing is deleted.");
	say(BLACK, "");
	say(BLACK, "A: move it and start Melee");
	say(BLACK, "B: go back (nothing is changed)");
	if (!screen_ask("Move, start", "Back")) {
		screen_clear();
		say(BLACK, "Going back...");
		screen_draw(NULL, NULL);
		ExitToLoader(0);
	}
	if (move_file(path, aside) < 0) {
		screen_clear();
		say(MAROON, "The memory card file could not be moved:");
		say(MAROON, "  %s", name);
		say(BLACK, "");
		say(BLACK, "Move it off the drive on a computer, or turn");
		say(BLACK, "Memcard Emulation off, then start Melee again.");
		screen_ask("Back", NULL);
		ExitToLoader(0);
	}
	FlushDevices();
}
