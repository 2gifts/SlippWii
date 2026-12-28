/* FatFS (Nintendont/fatfs/ff.c, as the loader builds it) on a RAM disk, for host tests of the loader's
 * ranked_legacy.c (tests/test_legacy_ppc.c). FatFS's own types stay inside host_fat.c and ranked_legacy.c, which are
 * compiled with fat/ff_integer.h forced in (integer.h's embedded types, UTF-16 names); this interface has none. */
#ifndef HOST_FAT_H
#define HOST_FAT_H

#include "global.h"

/* A FAT32 volume of `sectors` 512-byte sectors, `per_cluster` sectors a cluster, mounted as "sd:"
 * (the game's drive: getMainDrivePath). 0, or < 0. */
int host_fat_format(u32 sectors, u32 per_cluster);
void host_fat_unmount(void);
/* The same volume mounted again (a new boot: FatFS's memory of it gone). 0, or < 0. */
int host_fat_remount(void);
/* The card taken out (every sector read and write fails) or put back. */
void host_fat_removed(int removed);
/* Clusters free (counted from the FAT itself). */
u32 host_fat_free_clusters(void);
u32 host_fat_cluster_bytes(void);
/* A file's size, or -1 when absent (an ASCII path on the volume, e.g. "/slippwii/ranked/spool00.bin"). */
long host_fat_size(const char *path);
/* Reads n bytes at off of a file through FatFS (opened and closed for it): 0, or < 0. */
int host_fat_read(const char *path, u32 off, u8 *out, u32 n);
/* Sectors read and written since the last call (the volume's work). */
void host_fat_io(u32 *reads, u32 *writes);

/* A file of `size` bytes of `fill` written through FatFS (made again if there): 0, or < 0. */
int host_fat_make(const char *path, u32 size, u8 fill);
int host_fat_delete(const char *path);
int host_fat_mkdir(const char *path);

#endif
