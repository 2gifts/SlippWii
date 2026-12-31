/* slippi_online/so_files.c
 * Replacement game files and the codeset (see so_files.h).
 */
#define SO_FILE_ID "files"
#include "so_files.h"
#include "so_alloc.h"
#include "so_client.h"
#include "so_platform.h"
#include "so_util.h"
#include "string.h"

#define MAX_FILES 32
#define MAX_NAME 32	/* Melee's file names are short ("GameSetup_gui.dat") */
#define MAX_GCT 0x14000	/* the bootloader reads it in one DMA. (64 KB until 2026-11-23: Slippi's 57-59 KB, the optional
			 * codes up to 1.2, SlippWii's own online codes 5.6, and a test's autoplay 6.8) */
#define MAX_OPTIONAL 0x600	/* Slippi Dolphin's optional codes, all on, with the Screen setting's: 1160 bytes */

static u32 optional_bytes;

/* so_files.h, SO_GS_FIX_*: GameSetup.dat's CompleteGamePrep loop at 0x66B4, as the file has it and as it is
 * served (r24: &data, r25: stages - 4, r31: i, 0x80bf4084 in the crash's load: CSIcon_ConvertMatToStage) */
const unsigned char so_gs_fix_old[SO_GS_FIX_SIZE] = {
	0x39, 0x20, 0x00, 0x00, 0x7C, 0x7E, 0x1B, 0x78,	/* li r9, 0; mr r30, r3 */
	0x91, 0x21, 0x00, 0x08, 0x91, 0x21, 0x00, 0x0C,	/* stw r9, 8..24(r1): stages[] = {0} */
	0x91, 0x21, 0x00, 0x10, 0x91, 0x21, 0x00, 0x14,
	0x91, 0x21, 0x00, 0x18, 0x81, 0x38, 0x00, 0x00,	/* loop: lwz r9, 0(r24) */
	0x57, 0xEA, 0x10, 0x3A, 0x3B, 0xFF, 0x00, 0x01,	/* slwi r10, r31, 2; addi r31, r31, 1 */
	0x7D, 0x29, 0x52, 0x14, 0x81, 0x29, 0x00, 0x6C,	/* add r9, r9, r10; lwz r9, 0x6C(r9): the selector */
	0x81, 0x29, 0x00, 0x20, 0x80, 0x69, 0x00, 0x14,	/* lwz r9, 0x20(r9): its icon; lwz r3, 0x14(r9): material */
	0x4B, 0xFF, 0xFE, 0xF9, 0x2C, 0x1F, 0x00, 0x05,	/* bl ConvertMatToStage; cmpwi r31, 5 */
	0x94, 0x79, 0x00, 0x04, 0x40, 0x82, 0xFF, 0xD8,	/* stwu r3, 4(r25); bne loop */
};
const unsigned char so_gs_fix_new[SO_GS_FIX_SIZE] = {
	0x7C, 0x7E, 0x1B, 0x78, 0x81, 0x38, 0x00, 0x00,	/* mr r30, r3; loop: lwz r9, 0(r24) */
	0x57, 0xEA, 0x10, 0x3A, 0x3B, 0xFF, 0x00, 0x01,	/* slwi r10, r31, 2; addi r31, r31, 1 */
	0x7D, 0x29, 0x52, 0x14, 0x81, 0x29, 0x00, 0x6C,	/* add r9, r9, r10; lwz r9, 0x6C(r9): the selector */
	0x38, 0x60, 0x00, 0x00, 0x2C, 0x09, 0x00, 0x00,	/* li r3, 0 (Dolphin's read); cmpwi r9, 0 */
	0x41, 0x82, 0x00, 0x0C, 0x81, 0x29, 0x00, 0x20,	/* beq call; lwz r9, 0x20(r9) */
	0x80, 0x69, 0x00, 0x14, 0x4B, 0xFF, 0xFF, 0x05,	/* lwz r3, 0x14(r9); call: bl ConvertMatToStage */
	0x2C, 0x1F, 0x00, 0x05, 0x94, 0x79, 0x00, 0x04,	/* cmpwi r31, 5; stwu r3, 4(r25) */
	0x40, 0x82, 0xFF, 0xCC, 0x60, 0x00, 0x00, 0x00,	/* bne loop; nop */
	0x60, 0x00, 0x00, 0x00, 0x60, 0x00, 0x00, 0x00,
};

/* so_files.h, SO_GUI_WRAP: each TObj's scale.y to wrap_t (+0x20 to +0x3B: scale.y, scale.z, translate, wrap_s,
 * wrap_t), and, checked only, its image's offset, both in the data (the file's from 0x20). Scale 1, translate 0,
 * GX_MIRROR become scale.y -1, translate.y 1, GX_CLAMP: the t of 1 - t, inside the picture, which is what HSD's
 * matrix (t - 1 for a mirrored t: tobj.c MakeTextureMtx) and the mirror made of it. */
static const u8 gui_mirror[28] = {0x3F, 0x80, 0, 0, 0x3F, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 2};
static const u8 gui_clamp[28] = {0xBF, 0x80, 0, 0, 0x3F, 0x80, 0, 0, 0, 0, 0, 0, 0x3F, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0};
static const u8 gui_image[5][4] = {
	{0x00, 0x0b, 0x3b, 0x34}, {0x00, 0x0b, 0x72, 0xf0}, {0x00, 0x0b, 0x6c, 0x18}, {0x00, 0x0b, 0x6f, 0xb8},
	{0x00, 0x0b, 0x7a, 0x8c},
};
#define GUI_WRAP(tobj, i) {"GameSetup_gui.dat", SO_GUI_WRAP_SIZE, 0x20 + (tobj) + 0x20, 28, gui_mirror, gui_clamp}, \
	{"GameSetup_gui.dat", SO_GUI_WRAP_SIZE, 0x20 + (tobj) + 0x4C, 4, gui_image[i], gui_image[i]}

/* The fixes of so_files_fix_loaded: in the file `name`, `len` bytes at `at` that must be `old` become `fix` (a check
 * alone when the two are the same); the file `n` bytes long, or (n 0) long enough to hold them. Every one of a file
 * is checked before any is applied. */
static const struct {
	const char *name;
	u32 n, at, len;
	const u8 *old, *fix;
} fixes[] = {
	{"GameSetup.dat", 0, SO_GS_FIX_AT, SO_GS_FIX_SIZE, so_gs_fix_old, so_gs_fix_new},
	GUI_WRAP(0xb3ad8, 0), GUI_WRAP(0xb3f90, 1), GUI_WRAP(0xb6bbc, 2), GUI_WRAP(0xb6f5c, 3), GUI_WRAP(0xb78f0, 4),
};
#define N_FIXES (sizeof(fixes) / sizeof(fixes[0]))

int so_files_fix_loaded(const char *name, unsigned char *buf, unsigned int n)
{
	int pass, found = 0;
	u32 i;
	for (pass = 0; pass < 2; pass++)	/* (every fix of the file checked, then all applied) */
		for (i = 0; i < N_FIXES; i++) {
			if (strcmp(name, fixes[i].name))
				continue;
			found = 1;
			if (pass)
				memcpy(buf + fixes[i].at, fixes[i].fix, fixes[i].len);
			else if ((fixes[i].n ? n != fixes[i].n : n < fixes[i].at + fixes[i].len)
				 || memcmp(buf + fixes[i].at, fixes[i].old, fixes[i].len))
				return -1;
		}
	return found;
}

const unsigned char so_gct_setup_fix[SO_GCT_SETUP_FIX_SIZE] = {
/* so_files.h, SO_GCT_CANVAS_FIX: C2 at 0x803A5B24, in place of `lhz r0, 10(r28)` */
	0xC2, 0x3A, 0x5B, 0x24, 0x00, 0x00, 0x00, 0x08,
	0x28, 0x1C, 0x00, 0x00, 0x40, 0x82, 0x00, 0x34,	/* cmplwi r28, 0; bne load */
	0x38, 0x00, 0x00, 0x00, 0x2C, 0x1F, 0x00, 0x00,	/* li r0, 0 (Dolphin's read); cmpwi r31, 0 (font 0?) */
	0x40, 0x82, 0x00, 0x2C, 0x2C, 0x04, 0x00, 0x00,	/* bne back; cmpwi r4, 0 (this canvas the one?) */
	0x40, 0x82, 0x00, 0x24, 0x48, 0x00, 0x00, 0x15,	/* bne back; bl past */
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,	/* the canvas of zeros */
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x7F, 0x88, 0x02, 0xA6, 0x48, 0x00, 0x00, 0x08,	/* past: mflr r28 (the zeros); b back */
	0xA0, 0x1C, 0x00, 0x0A, 0x00, 0x00, 0x00, 0x00,	/* load: lhz r0, 10(r28); back: (the branch back) */
/* so_files.h, SO_GCT_ICONS_FIX: C2 at 0x80016C44, in place of `mr r3, r30` (r29: the name asked for, r30: the
 * archive, both restored after it) */
	0xC2, 0x01, 0x6C, 0x44, 0x00, 0x00, 0x00, 0x12,
	0x80, 0x7D, 0x00, 0x04, 0x80, 0x9D, 0x00, 0x08, 0x6C, 0x63, 0x53, 0x65, 0x6C, 0x84, 0x70, 0x5F,	/* lwz r3, 4(r29); lwz r4, 8(r29); xoris each: "Setu", "p_gu"? */
	0x28, 0x03, 0x74, 0x75, 0x40, 0x82, 0x00, 0x70, 0x28, 0x04, 0x67, 0x75, 0x40, 0x82, 0x00, 0x68,	/* cmplwi r3, "tu"; bne back; cmplwi r4, "gu"; bne back */
	0x48, 0x00, 0x00, 0x29,	/* bl past */
	0x53, 0x6C, 0x69, 0x70, 0x70, 0x69, 0x43, 0x53, 0x53, 0x5F, 0x67, 0x75, 0x69, 0x2E, 0x64, 0x61, 0x74, 0x00, 0x00, 0x00,	/* "SlippiCSS_gui.dat" */
	0x73, 0x6C, 0x70, 0x43, 0x53, 0x53, 0x00, 0x00,	/* "slpCSS" */
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,	/* the table: x0 none, x4 the file's root */
	0x7F, 0xA8, 0x02, 0xA6, 0x7F, 0xA3, 0xEB, 0x78,	/* past: mflr r29; mr r3, r29 */
	0x3D, 0x80, 0x80, 0x01, 0x61, 0x8C, 0x6B, 0xE0, 0x7D, 0x89, 0x03, 0xA6, 0x4E, 0x80, 0x04, 0x21,	/* lbArchive_LoadArchive (0x80016BE0) */
	0x38, 0x9D, 0x00, 0x14,	/* addi r4, r29, 20 */
	0x3D, 0x80, 0x80, 0x38, 0x61, 0x8C, 0x03, 0x58, 0x7D, 0x89, 0x03, 0xA6, 0x4E, 0x80, 0x04, 0x21,	/* HSD_ArchiveGetPublicAddress (0x80380358) */
	0x90, 0x7D, 0x00, 0x20, 0x38, 0x7D, 0x00, 0x1C, 0x3C, 0x80, 0x80, 0x00, 0x90, 0x64, 0x56, 0x14,	/* stw r3, 32(r29); the table to 0x80005614 */
	0x7F, 0xC3, 0xF3, 0x78, 0x60, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,	/* back: mr r3, r30; nop; (the branch back) */
};

u32 so_files_optional(void)
{
	return optional_bytes;
}
#define BOUNCE_SIZE 0x8000

#define ATTEMPTS 3	/* the SD card occasionally fails a request (seen on hardware) */

static struct {
	char name[MAX_NAME];
	u32 size;
	u8 overlay;	/* tests: in test_files_root's folder, not SO_FILES_DIR */
	void *handle;	/* open from start-up: no directory lookups while the game runs */
	const u8 *data;	/* kept in RAM (see preload), or NULL: read from the drive */
} files[MAX_FILES];
static int file_count;
static u8 *gct_data;
static u32 gct_len;
/* File reads land here first, then are copied to the game: Nintendont
 * never lets the drivers write into the game's memory (its disc reads copy
 * from a cache too). */
static u8 *bounce;

static int find(const char *name);

/* (ctx: not NULL for a file of a test's overlay folder, which takes the place of one of the same name) */
static void add_file(const char *name, u32 size, void *ctx)
{
	int at = ctx ? find(name) : -1;
	if (at < 0)
		at = file_count;
	if (at >= MAX_FILES || strlen(name) >= MAX_NAME || size == 0) {
		so_log("files: %s skipped", name);
		return;
	}
	strlcpy(files[at].name, name, MAX_NAME);
	files[at].size = size;
	files[at].overlay = ctx != NULL;
	files[at].handle = NULL;
	files[at].data = NULL;
	if (at == file_count)
		file_count++;
}

/* A GCT: the header, whole 8-byte lines, a terminator line at the end. */
static int gct_ok(const u8 *d, u32 len)
{
	return len >= 16 && len % 8 == 0 && so_get_u32(d) == 0x00D0C0DE && so_get_u32(d + 4) == 0x00D0C0DE &&
		(d[len - 8] & 0xF0) == 0xF0 && so_get_u32(d + len - 4) == 0;
}

static int find(const char *name);

/* Pokemon Stadium's transformations come from the disc and stay in RAM, as
 * Slippi Dolphin serves them (SlippiGameFileLoader): Slippi's
 * StadiumFileLoad loads them over EXI in the middle of a game. Answered
 * "from the disc", the game reads them from the disc synchronously
 * instead: about 150 ms on a console (9 polls). Melee's pad queue holds 5,
 * so inputs Slippi had already sent were dropped, and the opponent played
 * other ones: a desync at every transformation (seen on hardware). */
static const char *const disc_files[] = { "GrPs1.dat", "GrPs2.dat", "GrPs3.dat", "GrPs4.dat" };

/* Finds the disc_files in the disc's file table and reads them into the
 * cache; returns the bytes used. */
static u32 preload_disc_files(u8 *cache, u32 size)
{
	u8 header[0x40] __attribute__((aligned(32)));
	u8 *fst;
	u32 fst_offset, fst_size, count, i, used = 0;
	int kept = 0;
	if (so_disc_read(0x400, header, sizeof(header)) < 0)
		return 0;
	fst_offset = so_get_u32(header + 0x24);
	fst_size = so_get_u32(header + 0x28);
	if (fst_size < 12 || fst_size > 0x40000 || !(fst = (u8 *)so_malloc(fst_size))) {
		so_log("files: no disc file table (%u bytes)", (unsigned)fst_size);
		return 0;
	}
	if (so_disc_read(fst_offset, fst, fst_size) == 0 && (count = so_get_u32(fst + 8)) * 12 < fst_size) {
		const char *names = (const char *)fst + count * 12;
		for (i = 1; i < count; i++) {
			const u8 *e = fst + i * 12;
			u32 name = so_get_u32(e) & 0xFFFFFF, offset = so_get_u32(e + 4), len = so_get_u32(e + 8), n;
			if (e[0] != 0 || count * 12 + name >= fst_size)
				continue;	/* a directory */
			for (n = 0; n < sizeof(disc_files) / sizeof(disc_files[0]); n++) {
				if (strcmp(names + name, disc_files[n]) != 0)
					continue;
				if (file_count >= MAX_FILES || used + len > size || find(disc_files[n]) >= 0 ||
				    so_disc_read(offset, cache + used, len) < 0) {
					so_log("files: %s (%u bytes) not kept in RAM", disc_files[n], (unsigned)len);
					break;
				}
				strlcpy(files[file_count].name, disc_files[n], MAX_NAME);
				files[file_count].size = len;
				files[file_count].handle = NULL;
				files[file_count].data = cache + used;
				file_count++;
				used = (used + len + 31) & ~31u;
				kept++;
				so_log("files: %s from the disc kept in RAM (%u bytes)", disc_files[n], (unsigned)len);
			}
		}
	}
	so_free(fst);
	if (kept != 4)
		so_log("files: only %d of Stadium's 4 transformations kept in RAM", kept);
	return used;
}

/* The game loads a file over EXI in one transfer with its interrupts off,
 * so the audio loops its last buffer for as long as the transfer takes
 * (a buzz entering and leaving the online menus: 200-340 ms from the SD
 * card for MnExtAll.usd and MnMaAll.usd). The menu files are kept in RAM
 * instead, read once at start-up, most used first, while they fit; the
 * rest are read from the drive when loaded. */
void so_files_preload(void)
{
	static const char *const order[] = {
		"MnMaAll.usd", "MnExtAll.usd", "MnSlMap.usd", "slpCSS.dat", "SlippiCSS_gui.dat", "SdMenu.usd", "SlippiCSS.dat",
		"SdSlChr.usd", "MxScn.dat", "GameSetup.dat",
	};
	u32 size, used = 0, n;
	u8 *cache = (u8 *)so_platform_file_cache(&size);
	int count = 0;
	if (!cache || !bounce)
		return;
	used = preload_disc_files(cache, size);	/* first: they matter to the game itself */
	for (n = 0; n < sizeof(order) / sizeof(order[0]); n++) {
		int i = find(order[n]);
		u32 len;
		if (i < 0)
			continue;
		len = files[i].size;
		if (used + len > size)
			continue;
		if (so_file_read_at(files[i].handle, 0, cache + used, len, bounce, BOUNCE_SIZE) != (int)len) {
			so_log("files: %s could not be kept in RAM", files[i].name);
			continue;
		}
		files[i].data = cache + used;
		used = (used + len + 31) & ~31u;
		count++;
	}
	so_log("files: %d kept in RAM (%u KB)", count, (unsigned)(used / 1024));
}

int so_files_init(void)
{
	const char *root = so_client_config()->test_files_root;
	char over[sizeof(so_client_config()->test_files_root) + 16];
	int res;
	file_count = 0;
	so_list_dir(SO_FILES_DIR, add_file, NULL);
	if (root[0]) {
		int before = file_count, n;
		so_snprintf(over, sizeof(over), "%s/files", root);
		n = so_list_dir(over, add_file, (void *)1);
		so_log("files: TESTS: %d files of %s first (%d of them new names)", n, over, file_count - before);
	}
	if (!bounce)
		bounce = (u8 *)so_malloc(BOUNCE_SIZE);
	/* Open every file now. One that will not open is left out, so the game
	 * loads the disc's version rather than nothing. */
	{
		int i, kept = 0;
		for (i = 0; i < file_count; i++) {
			char path[sizeof(over) + MAX_NAME + 1];
			int attempt, error = 0;
			so_snprintf(path, sizeof(path), "%s/%s", files[i].overlay ? over : SO_FILES_DIR, files[i].name);
			for (attempt = 0; attempt < ATTEMPTS && !files[i].handle; attempt++)
				files[i].handle = so_file_open(path, &error);
			if (!files[i].handle) {
				so_log("files: %s will not open (FatFS %d); the disc's file stands", path, error);
				continue;
			}
			files[kept++] = files[i];
		}
		file_count = kept;
	}
	gct_data = (u8 *)so_malloc(MAX_GCT);
	res = -1;
	if (gct_data && root[0]) {
		so_snprintf(over, sizeof(over), "%s/netplay.gct", root);
		res = so_read_file(over, gct_data, MAX_GCT);
		so_log(res > 0 ? "files: TESTS: the codeset is %s" : "files: TESTS: no %s; the installed codeset", over);
	}
	if (gct_data && res <= 0)
		res = so_read_file(SO_GCT_PATH, gct_data, MAX_GCT);
	if (res > 0 && (u32)res < MAX_GCT && gct_ok(gct_data, (u32)res)) {
		/* "Normal Lag Reduction" is Dolphin-only: it copies frames to display
		 * buffer -1 (harmless where the copy never reaches RAM; on a console
		 * the GPU's write hangs the bus, which froze Melee's boot at its
		 * first frame). It changes no game logic, only frame pacing.
		 *
		 * "Polling Drift Fix + VB" stays: online play needs exactly one pad
		 * poll per engine frame. Without it a Stadium transformation once
		 * left the inputs the Wii sent 4 polls behind the ones it played
		 * (its replay against Dolphin's: a desync at frame 3761). */
		static const u32 dolphin_only[] = {
			0x803761EC, 0x80376238,	/* Normal Lag Reduction [Hannes Mann] */
		};
		u32 before = (u32)res;
		gct_len = so_gct_drop(gct_data, before, dolphin_only, sizeof(dolphin_only) / sizeof(dolphin_only[0]));
		if (gct_len != before)
			so_log("files: dropped Dolphin-only Normal Lag Reduction (%u bytes)", (unsigned)(before - gct_len));
		if (so_client_config()->test_lag_reduction) {
			/* tests (tools/latency_probe): an offline game's pad and frame timing with another
			 * of Slippi's lag reduction codes, as Slippi Nintendont offers them: 1 none (Melee's
			 * own), 2 the polling drift fix alone. Not for online play: its code needs the fix's
			 * one poll a frame, at the retrace (see above). */
			static const u32 pd_vb[] = {	/* Polling Drift Fix + VB [tauKhan] */
				0x801A4C24, 0x8001985C, 0x80019860, 0x80376200, 0x801A5018, 0x80218D68,
			};
			static const u8 pd[] = {	/* Polling Drift Fix (slippi-ssbm-asm Binary/LagReduction/PD.bin) */
				0xC2, 0x1A, 0x4D, 0xA0, 0x00, 0x00, 0x00, 0x03, 0x90, 0x1C, 0x00, 0x00, 0x3D, 0x80, 0x80, 0x01,
				0x61, 0x8C, 0x95, 0xFC, 0x7D, 0x89, 0x03, 0xA6, 0x4E, 0x80, 0x04, 0x21, 0x00, 0x00, 0x00, 0x00,
				0x04, 0x1A, 0x4D, 0xB4, 0x60, 0x00, 0x00, 0x00, 0x04, 0x01, 0x98, 0x60, 0x4B, 0xFF, 0xFD, 0x9D,
			};
			before = gct_len;
			gct_len = so_gct_drop(gct_data, before, pd_vb, sizeof(pd_vb) / sizeof(pd_vb[0]));
			if (so_client_config()->test_lag_reduction == 2 && gct_len + sizeof(pd) <= MAX_GCT) {
				/* (before the list's last 8 bytes, its end, which move up first) */
				memcpy(gct_data + gct_len - 8 + sizeof(pd), gct_data + gct_len - 8, 8);
				memcpy(gct_data + gct_len - 8, pd, sizeof(pd));
				gct_len += sizeof(pd);
			}
			so_log("files: TESTS: lag reduction %u (1 none, 2 the polling drift fix alone; %u bytes of PD+VB "
				"dropped): offline games only", (unsigned)so_client_config()->test_lag_reduction,
				(unsigned)(before + (so_client_config()->test_lag_reduction == 2 ? sizeof(pd) : 0) - gct_len));
		}
		if (so_client_config()->test_old_capture_check)
			so_log("files: tests: Slippi's capture check as it was");
		else if (!so_gct_fix_capture_check(gct_data, gct_len))
			so_log("files: Slippi's capture check not found: a late rollback can freeze this game");
		{
			/* Ranked's GameSetup: an empty canvas list, and the rank icons' freed file (so_files.h) */
			u32 with = so_gct_append(gct_data, gct_len, MAX_GCT, so_gct_setup_fix, SO_GCT_SETUP_FIX_SIZE);
			if (with == gct_len)
				so_log("files: no room in the codeset for GameSetup's fixes: Ranked's GameSetup will crash");
			gct_len = with;
		}
		{
			/* Slippi Dolphin's optional codes, as the loader's Slippi page has them, and its
			 * Screen setting's (so_optional_codes). Every mode of this boot runs this codeset,
			 * the offline ones too. They change what is drawn, not the game. */
			u8 *extra = (u8 *)so_malloc(MAX_OPTIONAL);
			u32 n = extra ? so_optional_codes(extra, MAX_OPTIONAL) : 0;
			if (n) {
				u32 with = so_gct_append(gct_data, gct_len, MAX_GCT, extra, n);
				so_log(with != gct_len ? "files: %u bytes of optional codes (the Slippi settings) added to the codeset" :
					"files: no room in the codeset for %u bytes of optional codes: left out", (unsigned)n);
				optional_bytes = with - gct_len;
				gct_len = with;
			}
			so_free(extra);
		}
		{
			/* SlippWii's own codes for the online games (so_online_codes): after the optional ones */
			u32 n, with;
			const u8 *own = so_online_codes(&n);
			if (n) {
				with = so_gct_append(gct_data, gct_len, MAX_GCT, own, n);
				if (with == gct_len)
					so_log("files: NO ROOM in the codeset for SlippWii's %u bytes of online codes", (unsigned)n);
				gct_len = with;
			}
		}
	} else {
		if (res >= 0)
			so_log("files: %s is not a usable codeset (%d bytes)", SO_GCT_PATH, res);
		so_free(gct_data);
		gct_data = NULL;
		gct_len = 0;
	}
	so_log("files: %d replacement files, codeset %u bytes", file_count, (unsigned)gct_len);
	return file_count;
}

static int find(const char *name)
{
	int i;
	for (i = 0; i < file_count; i++)
		if (strcmp(files[i].name, name) == 0)
			return i;
	return -1;
}

u32 so_files_size(const char *name)
{
	int i = find(name);
	return i < 0 ? 0 : files[i].size;
}

u32 so_files_read(const char *name, u8 *out, u32 len)
{
	int i = find(name), got = -1, attempt;
	u32 want;
	if (i < 0 || !bounce)
		return 0;
	want = len < files[i].size ? len : files[i].size;
	if (files[i].data) {
		memcpy(out, files[i].data, want);
		return want;
	}
	for (attempt = 0; attempt < ATTEMPTS; attempt++) {
		got = so_file_read_at(files[i].handle, 0, out, want, bounce, BOUNCE_SIZE);
		if (got == (int)want)
			break;
		so_log("files: %s: read %d of %u bytes (attempt %d)", files[i].name, got, (unsigned)want, attempt + 1);
	}
	return got < 0 ? 0 : (u32)got;
}

/* Copies toward the start of a buffer (dst <= src), as so_gct_drop needs;
 * the kernel's C library has no memmove. */
static void move_down(u8 *dst, const u8 *src, u32 n)
{
	while (n--)
		*dst++ = *src++;
}

/* The size of the Gecko code at `gct + off` (as the bootloader steps). */
static u32 code_size(const u8 *gct, u32 off)
{
	u32 word = so_get_u32(gct + off), value = so_get_u32(gct + off + 4), type = (word >> 24) & 0xFE;
	if (type == 0xC0 || type == 0xC2)
		return 8 + value * 8;
	if (type == 0x06)
		return 8 + ((value + 7) & ~7u);
	if (type == 0x08)
		return 16;
	return 8;
}

/* StartEngineLoop's CAPTURE_CHECK, as assembled. The offsets are ODB_'s: another
 * version of Slippi's codes simply does not match. */
static int is_capture_check(const u8 *code)
{
	return so_get_u32(code) == 0x887E038C &&	/* lbz r3, ODB_SAVESTATE_IS_PREDICTING(r30) */
		so_get_u32(code + 4) == 0x2C030000 &&	/* cmpwi r3, 0 */
		(so_get_u32(code + 8) & 0xFFFF0000) == 0x41820000 &&	/* beq CAPTURE_END */
		so_get_u32(code + 12) == 0x807E0AC9 &&	/* lwz r3, ODB_STABLE_FINALIZED_FRAME(r30) */
		so_get_u32(code + 16) == 0x7C1F1800 &&	/* cmpw r31, r3: the frame, the finalized one */
		(so_get_u32(code + 20) & 0xFFFF0000) == 0x40810000;	/* ble CAPTURE_END */
}

int so_gct_fix_capture_check(u8 *gct, u32 len)
{
	u32 at, found = 0;
	for (at = 8; at + 24 <= len; at += 4)
		if (is_capture_check(gct + at)) {
			if (found)
				return 0;
			found = at;
		}
	if (!found)
		return 0;
	so_put_u32(gct + found + 20, 0x41800000 | (so_get_u32(gct + found + 20) & 0xFFFF));	/* blt CAPTURE_END */
	return 1;
}

u32 so_gct_drop(u8 *gct, u32 len, const u32 *addresses, int count)
{
	u32 in = 8, out = 8;
	while (in + 8 <= len) {
		u32 word = so_get_u32(gct + in), size = code_size(gct, in), type = (word >> 24) & 0xFE;
		int i, drop = 0;
		if (size > len - in)
			break;
		if ((word & 0xF0FFFFFF) == 0xF0000000 && so_get_u32(gct + in + 4) == 0) {
			move_down(gct + out, gct + in, 8);	/* the terminator */
			return out + 8;
		}
		if (type == 0x04 || type == 0xC2)
			for (i = 0; i < count; i++)
				if ((word & 0x01FFFFFF) == (addresses[i] & 0x01FFFFFF))
					drop = 1;
		if (!drop) {
			move_down(gct + out, gct + in, size);
			out += size;
		}
		in += size;
	}
	return len;	/* malformed: leave it as it was */
}

u32 so_gct_append(u8 *gct, u32 len, u32 max, const u8 *codes, u32 n)
{
	u32 at = 8;
	while (at + 8 <= len) {
		u32 word = so_get_u32(gct + at), size = code_size(gct, at);
		if (size > len - at)
			break;
		if ((word & 0xF0FFFFFF) == 0xF0000000 && so_get_u32(gct + at + 4) == 0) {
			u8 end[8];
			if (at + n + 8 > max)
				break;
			memcpy(end, gct + at, 8);
			memcpy(gct + at, codes, n);
			memcpy(gct + at + n, end, 8);
			return at + n + 8;
		}
		at += size;
	}
	return len;
}

int so_gct_link(u8 *gct, u32 len, u32 load_address)
{
	u32 off = 8;	/* the bootloader processes the codes from buffer + 8 */
	int linked = 0;
	while (off + 8 <= len) {
		u32 word = so_get_u32(gct + off), value = so_get_u32(gct + off + 4), next = 8;
		u32 type = (word >> 24) & 0xFE;
		if (type == 0xC0 || type == 0xC2) {
			next = 8 + value * 8;
		} else if (type == 0x06) {
			next = 8 + ((value + 7) & ~7u);
		} else if (type == 0x08) {
			next = 16;
		} else if ((word & 0xF0FFFFFF) == 0xF0000000 && value == 0) {
			return linked;	/* the end of the list */
		}
		if (next > len - off)
			return -1;
		if (type == 0xC2 && value) {
			/* As the bootloader computes it: a branch from the last
			 * word of the code back to the instruction after the hook. */
			u32 code = load_address + off, target = 0x80000000u | (word & 0x01FFFFFF);
			u32 site = code + value * 8;
			u32 branch = (((target + 4 - site) & 0x03FFFFFC) | 0x48000000) - 4;
			so_put_u32(gct + off + value * 8 + 4, branch);
			linked++;
		}
		off += next;
	}
	return -1;	/* no terminator */
}

u32 so_files_gct(const u8 **gct)
{
	*gct = gct_data;
	return gct_len;
}
