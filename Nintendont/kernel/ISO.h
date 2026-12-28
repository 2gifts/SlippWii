/*
ISO.h for Nintendont (Kernel)

Copyright (C) 2014 FIX94

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation version 2.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/
#ifndef _CACHEISO_H_
#define _CACHEISO_H_

extern bool Datel;

bool ISOInit();
/* SlippWii (slippi_online/so_disc.c): the image file as opened: 0 when it is not open as a file
 * (Wii VC's disc); else its size and first cluster (the whole file, whatever its format). */
int ISOFileIdentity(u32 *size, u32 *cluster);
void ISOClose();
bool ISOReadInto(void *Buffer, u32 Length, u32 Offset);
void ISOSetupCache();
/* Slippi Online, Ranked: the cache's top lent for Ranked's replays and given back (ISO.c,
 * slippi_online/so_iso_cache.h); so_fs_lock held, outside play */
int ISOCacheLend(u32 *base, u32 *size, u32 *start, u32 *whole);
void ISOCacheReturn(void);
const u8 *ISORead(u32* Length, u32 Offset);
void ISOSeek(u32 Offset);

/* Slippi Online diagnostics: the drive's reads as runs of the disc
 * (consecutive reads merged), the newest ISO_EXTENTS kept */
typedef struct {
	u32 t_start, t_end, ticks;	/* HW timer */
	u32 offset, len, reads;
} IsoExtent;
#define ISO_EXTENTS 96
extern IsoExtent iso_ext[ISO_EXTENTS];
extern u32 iso_ext_n;

#endif
