/*
MemCard.c for Nintendont (Kernel)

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
#include <string.h>
#include "global.h"
#include "exi.h"
#include "FPad.h"
#include "ff_utf8.h"
#include "menu.h"
#include "font.h"

void MemCardPath(const char *path, WCHAR *out, size_t count);	// (MemCardRestore.c)
extern u32 Shutdown;	// (menu.c)

// Memory card header.
typedef struct __attribute__ ((packed)) _card_header
{
	u8 reserved1[12];
	u64 formatTime;		// Format time. (OSTime value; 1 tick == 1/40,500,000 sec)
	u32 sramBias;		// SRAM bias at time of format.
	u32 sramLang;		// SRAM language.
	u32 reserved2;

	u16 device_id;		// 0 if formatted in slot A; 1 if formatted in slot B
	u16 size;		// size of card, in Mbits
	u16 encoding;		// 0 == cp1252; 1 == Shift-JIS

	u8 reserved3[0x1D6];	// Should be 0xFF.
	u16 chksum1;		// Checksum.
	u16 chksum2;		// Inverted checksum.
} card_header;


/* Same Method as SRAM Checksum in Kernel */
static void doChecksum(const u16 *buffer, u32 size, u16 *c1, u16 *c2)
{
	*c1 = 0; *c2 = 0;
	u32 i;
	for (i = size/sizeof(u16); i > 0; i--, buffer++)
	{
		*c1 += *buffer;
		*c2 += *buffer ^ 0xFFFF;
	}
	if (*c1 == 0xFFFF) *c1 = 0;
	if (*c2 == 0xFFFF) *c2 = 0;
}

/**
 * Show memory card formatting progress.
 * @param written Bytes written.
 * @param total Total bytes to write.
 */
static void showProgress(unsigned int written, unsigned int total)
{
	ClearScreen();
	PrintBuildInfo();

	char buf[128];
	int len, x;

	// First line.
	len = snprintf(buf, sizeof(buf),
		"Initializing virtual %u-block memory card...",
		MEM_CARD_BLOCKS(ncfg->MemCardBlocks));
	x = (640 - (len*10)) / 2;
	PrintFormat(DEFAULT_SIZE, BLACK, x, 232-20, "%s", buf);

	// Second line.
	len = snprintf(buf, sizeof(buf),
		"%u of %u KiB written",
		written / 1024, total / 1024);
	x = (640 - (len*10)) / 2;
	PrintFormat(DEFAULT_SIZE, BLACK, x, 232+20, "%s", buf);

	// Render the text.
	GRRLIB_Render();
	ClearScreen();
}

/**
 * Create a blank memory card image.
 * SlippWii: it is written as NAME.new and renamed when complete. The kernel shuts the Wii down on
 * a card of the wrong size, so a full drive or a power cut must not leave a partial NAME.raw.
 * @param MemCard Memory card filename.
 * @param BI2region bi2.bin region code.
 * @return True on success; false on error.
 */
bool GenerateMemCard(const char *MemCard, u32 BI2region)
{
	char part[64];
	WCHAR w_part[64], w_card[64];
	const size_t n = MemCard ? strlen(MemCard) : 0;
	if (n < 4 || n >= sizeof(part))
		return false;
	memcpy(part, MemCard, n + 1);
	memcpy(&part[n - 3], "new", 3);
	MemCardPath(part, w_part, 64);
	MemCardPath(MemCard, w_card, 64);

	FIL f;
	if (f_open_char(&f, part, FA_WRITE|FA_CREATE_ALWAYS) != FR_OK)
		return false;

	// Get memory to format. (8 block window)
	u8 *MemcardBase = memalign(32, 0x10000);
	// Fill Header and Dir Memory with 0xFF.
	memset(MemcardBase, 0xFF, 0x6000);
	// Fill the Block table with 0x00.
	memset(&MemcardBase[0x6000], 0x00, 0x4000);
	// Clear the initial data area.
	memset(&MemcardBase[0xA000], 0x00, 0x6000);

	// Header block.
	card_header *header = (card_header*)MemcardBase;
	//Normally this area contains a checksum which is built via SRAM and formatting time, you can
	//skip that though because if the formatting time is 0 the resulting checksum is also 0 ;)
	memset(header->reserved1, 0, sizeof(header->reserved1));
	header->formatTime = 0;		// TODO: Actually set this?
	//From SRAM as defined in PatchCodes.h
	header->sramBias = 0x17CA2A85;
	//Use current language for SRAM language
	header->sramLang = ncfg->Language;
	//Assuming slot A.
	header->device_id = 0;
	//Memory Card size in MBits total
	header->size = MEM_CARD_SIZE(ncfg->MemCardBlocks) >> 17;

	// Region-specific data.
	switch (BI2region)
	{
		case BI2_REGION_JAPAN:
		case BI2_REGION_SOUTH_KOREA:
			// JPN games.
			header->reserved2 = 2;	// "File mode"?
			header->encoding = 1;	// Encoding. (Shift-JIS)
			break;

		case BI2_REGION_USA:
		case BI2_REGION_PAL:
		default:
			// USA/PAL games.
			header->reserved2 = 0;	// "File mode"?
			header->encoding = 0;	// Encoding. (cp1252)
			break;
	}

	//Generate Header Checksum
	doChecksum((u16*)header, 0x1FC, &header->chksum1, &header->chksum2);

	//Set Dir Update Counters
	*((u16*)&MemcardBase[0x3FFA]) = 0;
	*((u16*)&MemcardBase[0x5FFA]) = 1;
	//Generate Dir Checksums
	doChecksum((u16*)&MemcardBase[0x2000], 0x1FFC, (u16*)&MemcardBase[0x3FFC], (u16*)&MemcardBase[0x3FFE]);
	doChecksum((u16*)&MemcardBase[0x4000], 0x1FFC, (u16*)&MemcardBase[0x5FFC], (u16*)&MemcardBase[0x5FFE]);

	//Set Block Update Counters
	*((u16*)&MemcardBase[0x6004]) = 0;
	*((u16*)&MemcardBase[0x8004]) = 1;
	//Set Free Blocks
	*((u16*)&MemcardBase[0x6006]) = MEM_CARD_BLOCKS(ncfg->MemCardBlocks);
	*((u16*)&MemcardBase[0x8006]) = MEM_CARD_BLOCKS(ncfg->MemCardBlocks);
	//Set last allocated Block
	*((u16*)&MemcardBase[0x6008]) = 4;
	*((u16*)&MemcardBase[0x8008]) = 4;
	//Generate Block Checksums
	doChecksum((u16*)&MemcardBase[0x6004], 0x1FFC, (u16*)&MemcardBase[0x6000], (u16*)&MemcardBase[0x6002]);
	doChecksum((u16*)&MemcardBase[0x8004], 0x1FFC, (u16*)&MemcardBase[0x8000], (u16*)&MemcardBase[0x8002]);

	const u32 total_size = MEM_CARD_SIZE(ncfg->MemCardBlocks);

	// Reserve space in the memory card file. (It may fail with room left, in
	// pieces: the writes below tell whether the card fits.)
	f_expand(&f, total_size, 1);

	// Write the header (5 blocks) and initial data area
	// (3 blocks) to the file.
	UINT wrote;
	showProgress(0, total_size);
	bool ok = f_write(&f, MemcardBase, 0x10000, &wrote) == FR_OK && wrote == 0x10000;

	// Write the remaining blocks.
	u32 i;
	for (i = 0x10000; ok && i < total_size; i += 0x10000)
	{
		showProgress(i, total_size);
		ok = f_write(&f, MemcardBase, 0x10000, &wrote) == FR_OK && wrote == 0x10000;
	}

	if (f_close(&f) != FR_OK)
		ok = false;
	free(MemcardBase);
	if (ok)
		ok = f_rename(w_part, w_card) == FR_OK;
	if (!ok)
	{
		f_unlink(w_part);
		FlushDevices();
		gprintf("Memory Card File could not be written\r\n");
		return false;
	}
	showProgress(total_size, total_size);
	gprintf("Memory Card File created!\r\n");

	// Flush the devices to make sure everything is written.
	FlushDevices();
	return true;
}

/* The size of a file, 0 if it is not there. */
static u64 fileSize(const char *path)
{
	FIL f;
	if (f_open_char(&f, path, FA_READ|FA_OPEN_EXISTING) != FR_OK)
		return 0;
	const u64 size = f_size(&f);
	f_close(&f);
	return size;
}

/**
 * SlippWii: tell the player if the drive has no room to save the memory card, and wait for A.
 * The kernel saves the whole card beside the old one, and deletes NAME.bak if it needs the room
 * (kernel/GCNCard.c, GCNCard_SaveStep). With too little even so, no save is kept, and Melee
 * can't tell.
 * @param MemCard Memory card filename (NAME.raw).
 */
void CheckMemCardSpace(const char *MemCard)
{
	char bak[64];
	WCHAR drive[8];
	DWORD clusters;
	FATFS *fs;
	const size_t n = strlen(MemCard);
	const char *colon = strchr(MemCard, ':');
	if (n < 4 || n >= sizeof(bak) || !colon || colon - MemCard > 5)
		return;
	memcpy(bak, MemCard, n + 1);
	memcpy(&bak[n - 3], "bak", 3);
	MemCardPath(MemCard, drive, colon - MemCard + 2);	// "sd:"
	if (f_getfree(drive, &clusters, &fs) != FR_OK)
		return;

#if _MAX_SS != _MIN_SS
	const u64 cluster = (u64)fs->csize * fs->ssize;
#else
	const u64 cluster = (u64)fs->csize * 512;
#endif
	const u64 need = fileSize(MemCard);
	if (clusters * cluster + fileSize(bak) >= need)
		return;

	int frames = 0;
	while (1)
	{
		VIDEO_WaitVSync();
		FPAD_Update();
		if (Shutdown)
			LoaderShutdown();
		if (frames++ % 30 == 0)
		{
			PrintBuildInfo();
			PrintButtonActions(NULL, "Continue", NULL, NULL);
			PrintFormat(DEFAULT_SIZE, MAROON, MENU_POS_X, MENU_POS_Y + 20*6,
				"The %s is full: Melee can't save.", MemCard[0] == 'u' ? "USB drive" : "SD card");
			PrintFormat(DEFAULT_SIZE, BLACK, MENU_POS_X, MENU_POS_Y + 20*8,
				"Your records and options from this session will be lost.");
			PrintFormat(DEFAULT_SIZE, BLACK, MENU_POS_X, MENU_POS_Y + 20*9,
				"The memory card needs %u KB free to save.", (unsigned)(need / 1024));
			GRRLIB_Render();
			ClearScreen();
		}
		if (frames > 30 && FPAD_OK(0))
			return;
	}
}
