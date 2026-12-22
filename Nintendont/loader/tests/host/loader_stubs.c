/* See loader_stubs.h. main() runs SlippWii_Prepare once and prints what
 * it left: the config's networking bit and the account line. (Built with
 * SW_NO_MAIN, the stand-ins only: tests/host/accounts_main.c has its own.) */
#include <dirent.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#endif

#include "loader_stubs.h"
#include "slippwii.h"

static NIN_CFG cfg;
NIN_CFG *ncfg = &cfg;
FATFS *devices[2];
#ifndef SW_NO_MAIN
static FATFS present;
#endif
u32 Shutdown;
static const char *answers;
static int last_y = -1;

static void real_path(char *out, size_t size, const char *path)
{
	const char *root = NULL;
	if (strncmp(path, "sd:", 3) == 0) {
		root = getenv("SW_SD");
		path += 3;
	} else if (strncmp(path, "usb:", 4) == 0) {
		root = getenv("SW_USB");
		path += 4;
	}
	snprintf(out, size, "%s%s", root ? root : "", path);
}

FRESULT f_open_char(FIL *fp, const char *path, BYTE mode)
{
	char p[1024];
	const char *fail = getenv("SW_OPEN_FAILS");	/* a drive error on the paths that hold this */
	if (fail && strstr(path, fail))
		return FR_DISK_ERR;
	real_path(p, sizeof(p), path);
	fp->fp = fopen(p, !(mode & FA_WRITE) ? "rb" : (mode & FA_CREATE_ALWAYS) ? "wb" : "r+b");
	if (!fp->fp)
		return FR_NO_FILE;
	fseek(fp->fp, 0, SEEK_END);
	fp->size = (u64)ftell(fp->fp);
	fseek(fp->fp, 0, SEEK_SET);
	fp->obj.sclust = getenv("SW_SCLUST") ? (DWORD)strtoul(getenv("SW_SCLUST"), NULL, 0) : 7;
	return FR_OK;
}

FRESULT f_stat_char(const char *path, FILINFO *info)
{
	char p[1024];
	struct stat st;
	time_t t;
	struct tm *tm;
	real_path(p, sizeof(p), path);
	memset(info, 0, sizeof(*info));
	if (stat(p, &st) != 0)
		return FR_NO_FILE;
	t = st.st_mtime;
	tm = gmtime(&t);
	info->fsize = (DWORD)st.st_size;
	info->fdate = (uint16_t)(((tm->tm_year - 80) << 9) | ((tm->tm_mon + 1) << 5) | tm->tm_mday);
	info->ftime = (uint16_t)((tm->tm_hour << 11) | (tm->tm_min << 5) | (tm->tm_sec / 2));
	return FR_OK;
}

FRESULT f_read(FIL *fp, void *buf, UINT n, UINT *got)
{
	*got = (UINT)fread(buf, 1, n, fp->fp);
	return FR_OK;
}

FRESULT f_write(FIL *fp, const void *buf, UINT n, UINT *wrote)
{
	*wrote = (UINT)fwrite(buf, 1, n, fp->fp);
	return *wrote == n ? FR_OK : FR_DISK_ERR;
}

FRESULT f_lseek(FIL *fp, u64 offset)
{
	return fseek(fp->fp, (long)offset, SEEK_SET) == 0 ? FR_OK : FR_DISK_ERR;
}

FRESULT f_close(FIL *fp)
{
	fclose(fp->fp);
	return FR_OK;
}

FRESULT f_mkdir_char(const char *path)
{
	char p[1024];
	real_path(p, sizeof(p), path);
#ifdef _WIN32
	_mkdir(p);
#else
	mkdir(p, 0777);
#endif
	return FR_OK;
}

FRESULT f_opendir_char(DIR *dp, const char *path)
{
	char p[1024];
	real_path(p, sizeof(p), path);
	dp->dir = opendir(p);
	snprintf(dp->path, sizeof(dp->path), "%s", p);
	return dp->dir ? FR_OK : FR_NO_FILE;
}

/* (sorted by nothing, as FAT's own order isn't: tests mustn't count on one) */
FRESULT f_readdir(DIR *dp, FILINFO *info)
{
	struct dirent *e;
	size_t i;
	do
		e = readdir(dp->dir);
	while (e && (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")));
	memset(info, 0, sizeof(*info));
	if (!e)
		return FR_OK;
	for (i = 0; i + 1 < 256 && e->d_name[i]; i++)
		info->fname[i] = (unsigned char)e->d_name[i];
	{
		char full[1300];
		struct stat st;
		snprintf(full, sizeof(full), "%s/%s", dp->path, e->d_name);
		info->fattrib = stat(full, &st) == 0 && S_ISDIR(st.st_mode) ? AM_DIR : 0;
	}
	return FR_OK;
}

FRESULT f_closedir(DIR *dp)
{
	closedir(dp->dir);
	return FR_OK;
}

static void narrow(const WCHAR *w, char *out, size_t size)
{
	size_t i;
	for (i = 0; i + 1 < size && w[i]; i++)
		out[i] = (char)w[i];
	out[i] = '\0';
}

FRESULT f_unlink(const WCHAR *path)
{
	char a[1024], p[1024];
	narrow(path, a, sizeof(a));
	real_path(p, sizeof(p), a);
	return remove(p) == 0 ? FR_OK : FR_NO_FILE;
}

/* As FatFs: no replacing a file that is there. */
FRESULT f_rename(const WCHAR *from, const WCHAR *to)
{
	char a[1024], b[1024], pa[1024], pb[1024];
	struct stat st;
	narrow(from, a, sizeof(a));
	narrow(to, b, sizeof(b));
	real_path(pa, sizeof(pa), a);
	real_path(pb, sizeof(pb), b);
	if (stat(pa, &st) != 0)
		return FR_NO_FILE;
	if (stat(pb, &st) == 0 || getenv("SW_RENAME_FAILS"))
		return FR_DISK_ERR;
	return rename(pa, pb) == 0 ? FR_OK : FR_DISK_ERR;
}

FRESULT f_getfree(const WCHAR *path, DWORD *clusters, FATFS **fs)
{
	static FATFS drive[2];
	int usb = path[0] == 'u';
	const char *free_kb = getenv(usb ? "SW_USB_FREE_KB" : "SW_SD_FREE_KB");
	const char *size_kb = getenv(usb ? "SW_USB_KB" : "SW_SD_KB");
	drive[usb].csize = 2;	/* (1 KB clusters, of 512-byte sectors) */
	drive[usb].n_fatent = (DWORD)(size_kb ? strtoul(size_kb, NULL, 10) : 2048 * 1024) + 2;
	*clusters = (DWORD)(free_kb ? strtoul(free_kb, NULL, 10) : 1024 * 1024);
	*fs = &drive[usb];
	return FR_OK;
}

const char *GetRootDevice(void)
{
	return getenv("SW_GAME_DEV");
}

int IsSupportedFileExt(const char *path)
{
	size_t n = strlen(path);
	return (n > 4 && (!strcmp(path + n - 4, ".iso") || !strcmp(path + n - 4, ".gcm"))) ||
	       (n > 5 && !strcmp(path + n - 5, ".ciso"));
}

void ReadRealDisc(u8 *buf, u64 offset, u32 len, u32 cmd)
{
	FILE *f = fopen(getenv("SW_DRIVE"), "rb");
	(void)cmd;
	memset(buf, 0, len);
	if (f) {
		fseek(f, (long)offset, SEEK_SET);
		if (fread(buf, 1, len, f) != len)
			;
		fclose(f);
	}
}

void PrintFormat(u8 size, u32 color, int x, int y, const char *fmt, ...)
{
	va_list ap;
	(void)size;
	(void)x;
	if (y <= last_y)
		printf("--\n");
	last_y = y;
	printf("SCREEN%s ", color == MAROON ? "!" : color == GREEN ? "+" : " ");
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	printf("\n");
}

void PrintBuildInfo(void) {}
void PrintButtonActions(const char *home, const char *a, const char *b, const char *x)
{
	(void)home;
	(void)x;
	if (a || b)
		printf("BUTTONS A=%s B=%s\n", a ? a : "-", b ? b : "-");
}
void GRRLIB_Render(void) { last_y = -1; }
void ClearScreen(void) {}
void VIDEO_WaitVSync(void) {}
void FPAD_Update(void) {}

/* The next scripted answer: 'A' or 'B'; none left is a test error, and so is one no screen takes. */
static int frames, untaken;
static int pressed(char want)
{
	if (++frames < 40)
		return 0;
	if (!answers)
		answers = getenv("SW_ANSWERS");
	if (!answers || !*answers) {
		printf("ERROR: a question with no answer left\n");
		exit(4);
	}
	if (*answers != want) {
		if (++untaken > 100000) {
			printf("ERROR: the answer %c is never taken\n", *answers);
			exit(4);
		}
		return 0;
	}
	untaken = 0;
	printf("PRESS %c\n", want);
	answers++;
	frames = 0;
	return 1;
}
int FPAD_OK(int lock) { (void)lock; return pressed('A'); }
int FPAD_Cancel(int lock) { (void)lock; return pressed('B'); }
int FPAD_X(int lock) { (void)lock; return pressed('X'); }
int FPAD_Y(int lock) { (void)lock; return pressed('Y'); }
int FPAD_Up(int lock) { (void)lock; return pressed('U'); }
int FPAD_Down(int lock) { (void)lock; return pressed('D'); }
void LoaderShutdown(void) { exit(5); }
void ExitToLoader(int ret)
{
	printf("EXIT %d\n", ret);
	exit(3);
}
void FlushDevices(void) {}

void SlippWii_PublishDiscHandoff(const u8 *block)
{
	int i;
	printf("HANDOFF ");
	for (i = 0; i < 64; i++)
		printf("%02x", block[i]);
	printf("\n");
}

#ifndef SW_REAL_LUCKYSTATS	/* (tests/host/luckystats_main.c builds the real one) */
/* luckystats.c: says when an account change would send what is waiting, with whose key. */
#include "accounts.h"
void LuckyStats_AccountChange(void)
{
	const char *file = Accounts_SignedInFile();
	printf("LUCKYSTATS change from %s\n", file ? file : "-");
}
#endif

#ifndef SW_NO_MAIN
int main(int argc, char **argv)
{
	unsigned cmd = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 0) : 0;
	strncpy(cfg.GamePath, argc > 1 ? argv[1] : "", sizeof(cfg.GamePath) - 1);
	memcpy(&cfg.GameID, "GALE", 4);
	cfg.Config = NIN_CFG_NETWORK;
	cfg.UseUSB = getenv("SW_GAME_DEV") && strcmp(getenv("SW_GAME_DEV"), "usb") == 0;
	present.csize = 64;	/* (the volume, for the disc check's cache: $SW_VOL_CLUSTERS) */
	present.n_fatent = getenv("SW_VOL_CLUSTERS") ? (DWORD)strtoul(getenv("SW_VOL_CLUSTERS"), NULL, 0) : 1000000;
	answers = getenv("SW_ANSWERS");
	SlippWiiHashDiscTest = getenv("SW_TEST") != NULL;	/* (the disc check unattended, slippwii.h) */
	if (getenv("SW_SD"))
		devices[DEV_SD] = &present;
	if (getenv("SW_USB"))
		devices[DEV_USB] = &present;
	SlippWii_Prepare(cmd, 0);
	printf("RESULT network=%d account=%s\n", (cfg.Config & NIN_CFG_NETWORK) ? 1 : 0, SlippWii_AccountLine);
	return 0;
}
#endif

#ifndef SW_REAL_LUCKYSTATS	/* (tests/host/luckystats_main.c has its own) */
/* libogc's clock (include/ogc/lwp_watchdog.h): milliseconds, each read 100 ms on, so the disc
 * check's screen (slippwii.c) is redrawn, and the pad read, every few pieces it reads. */
#include <ogc/lwp_watchdog.h>
s64 gettime(void)
{
	static s64 now;
	return now += 100;
}
#endif

/* Ranked's old replay files deleted (ranked_legacy.c: FatFS's own calls, tested on FatFS by the kernel's host
 * tests, tests/test_legacy_ppc.c): nothing on a card here */
int ranked_legacy_clean(const char *drive)
{
	(void)drive;
	return 0;
}
