/* The kernel's FatFS on a RAM disk (host_fat.h). Compiled with fat/ff_integer.h forced in (FatFS's embedded types). */
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "diskio.h"
#include "host_fat.h"

#define SS 512

static u8 *disk;
static u32 nsect, csize;
static int removed;
static u32 n_reads, n_writes;
static FATFS fs;

DSTATUS disk_initialize(BYTE pdrv) { return pdrv == 0 && disk && !removed ? 0 : STA_NOINIT; }
DSTATUS disk_status(BYTE pdrv) { return pdrv == 0 && disk && !removed ? 0 : STA_NODISK; }

DRESULT disk_read(BYTE pdrv, BYTE *buff, DWORD sector, UINT count)
{
	if (pdrv || removed || !disk || sector + count > nsect)
		return RES_ERROR;
	memcpy(buff, disk + (size_t)sector * SS, (size_t)count * SS);
	n_reads += count;
	return RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, DWORD sector, UINT count)
{
	if (pdrv || removed || !disk || sector + count > nsect)
		return RES_ERROR;
	memcpy(disk + (size_t)sector * SS, buff, (size_t)count * SS);
	n_writes += count;
	return RES_OK;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
	if (pdrv || removed)
		return RES_ERROR;
	if (cmd == GET_SECTOR_SIZE)
		*(WORD *)buff = SS;
	else if (cmd == GET_SECTOR_COUNT)
		*(DWORD *)buff = nsect;
	else if (cmd == GET_BLOCK_SIZE)
		*(DWORD *)buff = 1;
	return RES_OK;
}

DWORD get_fattime(void)
{
	return ((DWORD)(2026 - 1980) << 25) | (12u << 21) | (13u << 16);
}

/* common.c's: the game's drive, here always the SD card */
char *getMainDrivePath(const char *path)
{
	static char with[100];
	strcpy(with, "sd:");
	strncat(with, path, sizeof(with) - 4);
	return with;
}

static void le16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void le32(u8 *p, u32 v) { le16(p, v); le16(p + 2, v >> 16); }

static void wide(WCHAR *out, const char *s)
{
	const char *p = getMainDrivePath(s);
	while ((*out++ = (WCHAR)(u8)*p++) != 0)
		;
}

int host_fat_format(u32 sectors, u32 per_cluster)
{
	u32 rsv = 32, fatsz, clusters, i;
	u8 *b;
	WCHAR vol[8] = {'S', 'D', ':', 0};
	host_fat_unmount();
	free(disk);
	disk = (u8 *)calloc(sectors, SS);
	if (!disk)
		return -1;
	nsect = sectors;
	csize = per_cluster;
	removed = 0;
	clusters = (sectors - rsv) / per_cluster;
	fatsz = ((clusters + 2) * 4 + SS - 1) / SS;
	clusters = (sectors - rsv - 2 * fatsz) / per_cluster;
	b = disk;
	b[0] = 0xEB; b[1] = 0x58; b[2] = 0x90;
	memcpy(b + 3, "MSWIN4.1", 8);
	le16(b + 11, SS);
	b[13] = (u8)per_cluster;
	le16(b + 14, rsv);
	b[16] = 2;
	b[21] = 0xF8;
	le16(b + 24, 63);
	le16(b + 26, 255);
	le32(b + 32, sectors);
	le32(b + 36, fatsz);
	le32(b + 44, 2);	/* the root directory's cluster */
	le16(b + 48, 1);	/* FSINFO */
	le16(b + 50, 6);
	b[64] = 0x80;
	b[66] = 0x29;
	le32(b + 67, 0x12345678);
	memcpy(b + 71, "SLIPPWIITST", 11);
	memcpy(b + 82, "FAT32   ", 8);
	b[510] = 0x55; b[511] = 0xAA;
	b = disk + SS;	/* FSINFO: free count unknown (FatFS counts) */
	le32(b, 0x41615252);
	le32(b + 484, 0x61417272);
	le32(b + 488, 0xFFFFFFFF);
	le32(b + 492, 0xFFFFFFFF);
	b[510] = 0x55; b[511] = 0xAA;
	for (i = 0; i < 2; i++) {
		b = disk + (size_t)(rsv + i * fatsz) * SS;
		le32(b, 0x0FFFFFF8);
		le32(b + 4, 0x0FFFFFFF);
		le32(b + 8, 0x0FFFFFFF);	/* the root directory: one cluster */
	}
	(void)clusters;
	return f_mount(&fs, vol, 1) == FR_OK ? 0 : -1;
}

void host_fat_unmount(void)
{
	WCHAR vol[8] = {'S', 'D', ':', 0};
	if (disk)
		f_mount(NULL, vol, 0);
}

int host_fat_remount(void)
{
	WCHAR vol[8] = {'S', 'D', ':', 0};
	memset(&fs, 0, sizeof(fs));
	return f_mount(&fs, vol, 1) == FR_OK ? 0 : -1;
}

void host_fat_removed(int r)
{
	removed = r;
}

u32 host_fat_free_clusters(void)
{
	DWORD n = 0;
	FATFS *p;
	WCHAR vol[8] = {'S', 'D', ':', 0};
	fs.free_clst = 0xFFFFFFFF;	/* (counted again from the FAT, not FatFS's running count) */
	return f_getfree(vol, &n, &p) == FR_OK ? (u32)n : 0xFFFFFFFF;
}

u32 host_fat_cluster_bytes(void)
{
	return csize * SS;
}

long host_fat_size(const char *path)
{
	WCHAR w[100];
	FILINFO fi;
	wide(w, path);
	return f_stat(w, &fi) == FR_OK ? (long)fi.fsize : -1;
}

int host_fat_read(const char *path, u32 off, u8 *out, u32 n)
{
	WCHAR w[100];
	FIL f;
	UINT got = 0;
	int res;
	wide(w, path);
	if (f_open(&f, w, FA_READ | FA_OPEN_EXISTING) != FR_OK)
		return -1;
	res = f_lseek(&f, off) == FR_OK && f_read(&f, out, n, &got) == FR_OK && got == n ? 0 : -1;
	f_close(&f);
	return res;
}

void host_fat_io(u32 *reads, u32 *writes)
{
	*reads = n_reads;
	*writes = n_writes;
	n_reads = n_writes = 0;
}

int host_fat_make(const char *path, u32 size, u8 fill)
{
	static u8 buf[65536];
	WCHAR w[100];
	FIL f;
	UINT got;
	u32 n;
	int res = 0;
	wide(w, path);
	memset(buf, fill, sizeof(buf));
	if (f_open(&f, w, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
		return -1;
	while (size && !res) {
		n = size < sizeof(buf) ? size : sizeof(buf);
		res = f_write(&f, buf, n, &got) == FR_OK && got == n ? 0 : -1;
		size -= n;
	}
	return f_close(&f) == FR_OK ? res : -1;
}

int host_fat_delete(const char *path)
{
	WCHAR w[100];
	wide(w, path);
	return f_unlink(w) == FR_OK ? 0 : -1;
}

int host_fat_mkdir(const char *path)
{
	WCHAR w[100];
	wide(w, path);
	return f_mkdir(w) == FR_OK ? 0 : -1;
}
