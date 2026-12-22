// Nintendont (kernel): GameCube Memory Card functions.
// Used by EXI.c.

#include "GCNCard.h"
#include "Config.h"
#include "debug.h"
#include "ff_utf8.h"
#include "slippi_online/so_platform.h"

// Triforce variables.
extern vu32 TRIGame;

// Memory Card context.
static u8 *const GCNCard_base = (u8*)(0x11000000);

typedef struct _GCNCard_ctx {
	char filename[0x20];    // Memory Card filename.
	u8 *base;               // Base address.
	u32 size;               // Size, in bytes.
	u32 code;               // Memory card "code".

	// BlockOffLow starts from 0xA000; does not include "system" blocks.
	// For system blocks, check 'changed_system'.
	bool changed;		// True if the card has been modified at all.
				// (NOTE: Reset after calling GCNCard_CheckChanges().)
	bool changed_system;	// True if the system area (first 5 blocks)
				// has been modified. These blocks are NOT
				// included in BlockOffLow / BlockOffHigh.

	// NOTE: BlockOff is in bytes, not blocks.
	u32 BlockOff;           // Current offset.
	u32 BlockOffLow;        // Low address of last modification.
	u32 BlockOffHigh;       // High address of last modification.
	u32 CARDWriteCount;     // Write count. (TODO: Is this used anywhere?)

	// SlippWii: the card's save to the SD card (GCNCard_SaveStep). It writes
	// the whole card, so BlockOffLow/High and changed_system are not used.
	bool dirty;		// Changed since the save in progress (or the last) began.
	bool saving;		// A save is in progress: save_fd is NAME.tmp, open.
	bool made_room;		// It deleted NAME.bak for room (once a save, so it always ends).
	u32 save_off;		// Its next offset to write.
	FIL save_fd;
} GCNCard_ctx;
#ifdef GCNCARD_ENABLE_SLOT_B
static GCNCard_ctx memCard[2] __attribute__((aligned(32)));
#else /* !GCNCARD_ENABLE_SLOT_B */
static GCNCard_ctx memCard[1] __attribute__((aligned(32)));
#endif /* GCNCARD_ENABLE_SLOT_B */

#define ARRAY_SIZE(x) (sizeof(x) / sizeof(x[0]))

static void GCNCard_InitCtx(GCNCard_ctx *ctx)
{
	memset(ctx, 0, sizeof(*ctx));
	ctx->BlockOffLow = 0xFFFFFFFF;
}

/**
 * Is a memory card enabled?
 * @param slot Slot number. (0 == Slot A, 1 == Slot B)
 * @return 0 if disabled; 1 if enabled.
 */
inline u32 GCNCard_IsEnabled(int slot)
{
	if (slot < 0 || slot >= ARRAY_SIZE(memCard))
		return 0;

	// Card is enabled if it's larger than 0 bytes.
	return (memCard[slot].size > 0);
}

/**
 * Load a memory card from disk.
 * @param slot Slot number. (0 == Slot A, 1 == Slot B)
 * NOTE: Slot B is not valid on Triforce.
 * @return 0 on success; non-zero on error.
 */
int GCNCard_Load(int slot)
{
	switch (slot)
	{
		case 0:
			// Slot A
			break;
#ifdef GCNCARD_ENABLE_SLOT_B
		case 1:
			// Slot B (not valid on Triforce)
			if (TRIGame != 0)
				return -1;
			break;
#endif /* GCNCARD_ENABLE_SLOT_B */
		default:
			// Invalid slot.
			return -2;
	}

	// Get the Game ID.
	const u32 GameID = ConfigGetGameID();

	// Set up the Memory Card context.
	GCNCard_ctx *const ctx = &memCard[slot];
	GCNCard_InitCtx(ctx);
	memcpy(ctx->filename, "/saves/", 7);
	char *fname_ptr = &ctx->filename[7];
	if (ConfigGetConfig(NIN_CFG_MC_MULTI))
	{
		// "Multi" mode enabled. (one card for all saves, per region)
		memcpy(fname_ptr, "ninmem", 6);
		fname_ptr += 6;

		if (BI2region == BI2_REGION_JAPAN ||
		    BI2region == BI2_REGION_SOUTH_KOREA)
		{
			// JPN game. Append a 'j'.
			*fname_ptr++ = 'j';
		}

#ifdef GCNCARD_ENABLE_SLOT_B
		if (slot)
		{
			// Slot B. Append a 'b'.
			*fname_ptr++ = 'b';
		}
#endif /* GCNCARD_ENABLE_SLOT_B */

		// Append the file extension. (with NULL terminator)
		memcpy(fname_ptr, ".raw", 5);
	}
	else
	{
		// Single mode. One card per game.
		memcpy(fname_ptr, &GameID, 4);
		fname_ptr += 4;

#ifdef GCNCARD_ENABLE_SLOT_B
		if (slot)
		{
			// Slot B. Append "_B".
			*(fname_ptr+0) = '_';
			*(fname_ptr+1) = 'B';
			fname_ptr += 2;
		}
#endif /* GCNCARD_ENABLE_SLOT_B */

		// Append the file extension. (with NULL terminator)
		memcpy(fname_ptr, ".raw", 5);
	}

	sync_after_write(ctx->filename, sizeof(ctx->filename));

	dbgprintf("EXI: Trying to open %s\r\n", ctx->filename);
	FIL fd;
	int ret = f_open_main_drive(&fd, ctx->filename, FA_READ|FA_OPEN_EXISTING);
	if (ret != FR_OK || fd.obj.objsize == 0)
	{
#ifdef DEBUG_EXI
		dbgprintf("EXI: Slot %c: Failed to open %s: %u\r\n", (slot+'A'), ctx->filename, ret );
#endif
#ifdef GCNCARD_ENABLE_SLOT_B
		if (slot == 0)
		{
			// Slot A failure is fatal.
			Shutdown();
		}

		// Slot B failure will simply disable Slot B.
		dbgprintf("EXI: Slot %c has been disabled.\r\n", (slot+'A'));
		return -3;
#else /* !GCNCARD_ENABLE_SLOT_B */
		// Slot A failure is fatal.
		Shutdown();
#endif /* GCNCARD_ENABLE_SLOT_B */
	}

#ifdef DEBUG_EXI
	dbgprintf("EXI: Loading memory card for Slot %c...", (slot+'A'));
#endif

	// Check if the card filesize is valid.
	u32 FindBlocks = 0;
	for (FindBlocks = 0; FindBlocks <= MEM_CARD_MAX; FindBlocks++)
	{
		if (MEM_CARD_SIZE(FindBlocks) == fd.obj.objsize)
			break;
	}
	if (FindBlocks > MEM_CARD_MAX)
	{
		dbgprintf("EXI: Slot %c unexpected size %s: %u\r\n",
				(slot+'A'), ctx->filename, fd.obj.objsize);
#ifdef GCNCARD_ENABLE_SLOT_B
		if (slot == 0)
		{
			// Slot A failure is fatal.
			Shutdown();
		}

		// Slot B failure will simply disable Slot B.
		dbgprintf("EXI: Slot %c has been disabled.\r\n", (slot+'A'));
		f_close(&fd);
		return -4;
#else /* !GCNCARD_ENABLE_SLOT_B */
		// Slot A failure is fatal.
		Shutdown();
#endif /* GCNCARD_ENABLE_SLOT_B */
	}

#if GCNCARD_ENABLE_SLOT_B
	if (slot == 0)
	{
		// Slot A starts at GCNCard_base.
		ctx->base = GCNCard_base;
		// Set the memory card size for Slot A only.
		ConfigSetMemcardBlocks(FindBlocks);
	}
	else
	{
		// Slot B starts immediately after Slot A.
		// Make sure both cards fit within 16 MB.
		if (memCard[0].size + fd.obj.objsize > (16*1024*1024))
		{
			// Not enough memory for both cards.
			// Disable Slot B.
			dbgprintf("EXI: Slot A is %u MB; not enough space for Slot %c, which is %u MB.\r\n",
					"EXI: Slot %c has been disabled.\r\n",
					memCard[0].size / 1024 / 1024, (slot+'A'),
					fd.obj.objsize / 1024 / 1024, (slot+'A'));
			f_close(&fd);
			return -4;
		}
		ctx->base = memCard[0].base + memCard[0].size;
	}
#else /* !GCNCARD_ENABLE_SLOT_B */
	// Slot A starts at GCNCard_base.
	ctx->base = GCNCard_base;
	// Set the memory card size for Slot A only.
	ConfigSetMemcardBlocks(FindBlocks);
#endif /* GCNCARD_ENABLE_SLOT_B */

	// Size and "code".
	ctx->size = fd.obj.objsize;
	ctx->code = MEM_CARD_CODE(FindBlocks);

	// Read the memory card contents into RAM.
	UINT read = 0;
	f_lseek(&fd, 0);
	ret = f_read(&fd, ctx->base, ctx->size, &read);
	f_close(&fd);
	if (ret != FR_OK || read != ctx->size)
	{
		// SlippWii: a save writes the whole card (GCNCard_SaveStep), so a card
		// read in part would replace the good one on the drive. Fatal, as above.
		dbgprintf("EXI: Slot %c: Failed to read %s: %u\r\n", (slot+'A'), ctx->filename, ret);
		ctx->size = 0;	// (not enabled)
		if (slot == 0)
			Shutdown();
		return -5;
	}

	// Reset the low/high offsets to indicate that everything was just loaded.
	ctx->BlockOffLow = 0xFFFFFFFF;
	ctx->BlockOffHigh = 0x00000000;

#ifdef DEBUG_EXI
	dbgprintf("EXI: Loaded Slot %c memory card size %u\r\n", (slot+'A'), ctx->size);
#endif

	// Synchronize the memory card data.
	sync_after_write(ctx->base, ctx->size);

#ifdef GCNCARD_ENABLE_SLOT_B
	if (slot == 1)
	{
		// Slot B card image loaded successfully.
		ncfg->Config |= NIN_CFG_MC_SLOTB;
	}
#endif /* GCNCARD_ENABLE_SLOT_B */

	return 0;
}

/**
* Get the total size of the loaded memory cards.
* @return Total size, in bytes.
*/
u32 GCNCard_GetTotalSize(void)
{
#ifdef GCNCARD_ENABLE_SLOT_B
	return (memCard[0].size + memCard[1].size);
#else /* !GCNCARD_ENABLE_SLOT_B */
	return memCard[0].size;
#endif /* GCNCARD_ENABLE_SLOT_B */
}

/**
* Check if the memory cards have changed.
* @return True if either memory card has changed; false if not.
*/
bool GCNCard_CheckChanges(void)
{
	int slot;
	bool ret = false;
	for (slot = 0; slot < ARRAY_SIZE(memCard); slot++)
	{
		// CHeck if the memory card is dirty in general.
		if (memCard[slot].changed)
		{
			memCard[slot].changed = false;
			ret = true;
		}
	}
	return ret;
}

/**
* Save the memory card(s).
*/
/* SlippWii: the card's save to the SD card. Write then replace: the whole card is written to
 * NAME.tmp beside it, and only a complete copy takes the card's place: the old card becomes
 * NAME.bak, then NAME.tmp becomes the card. A save cut short (a power cut, a crash) leaves the last
 * complete card: NAME.raw, or NAME.bak if the cut came between the two renames, which the loader
 * puts back (RestoreMemCard, loader/source/MemCardRestore.c). Nintendont wrote over the card in
 * place, so a cut could leave it half old and half new.
 *
 * On a full drive NAME.bak makes room for NAME.tmp: the card itself is still there. NAME.bak is
 * never deleted while NAME.raw is missing: it is the only complete card then.
 *
 * One step writes one card block: the kernel's main loop serves the disc between steps (a save in
 * one go held up the disc reads that stream Melee's music, which stalled at the scene change after
 * each save), and main.c takes no step during a match (the main loop also answers the game's EXI
 * calls, the Slippi device's among them). */
#define GCNCARD_SAVE_STEP 0x2000
#define GCNCARD_PATH_MAX 48

extern char *getMainDrivePath(const char *path);	// (common.c)

/* The card's path on the main drive, for FatFS, with ".raw" replaced by ext if one is given. */
static void GCNCard_Path(const GCNCard_ctx *ctx, const char *ext, WCHAR *out)
{
	char name[sizeof(ctx->filename)];
	u32 n = strlen(ctx->filename);
	memcpy(name, ctx->filename, n + 1);
	if (ext && n >= 3)
		memcpy(&name[n - 3], ext, 3);
	const char *path = getMainDrivePath(name);
	u32 i;
	for (i = 0; i + 1 < GCNCARD_PATH_MAX && path[i]; i++)
		out[i] = (u8)path[i];
	out[i] = 0;
}

/* If NAME.raw is missing (a save's second rename failed), make NAME.bak the card again.
 * FR_OK if NAME.raw is there now, or if there is no card at all to lose. (FatFS lock held.) */
static FRESULT GCNCard_PutBack(const GCNCard_ctx *ctx)
{
	WCHAR raw[GCNCARD_PATH_MAX], bak[GCNCARD_PATH_MAX];
	GCNCard_Path(ctx, NULL, raw);
	GCNCard_Path(ctx, "bak", bak);
	FRESULT res = f_stat(raw, NULL);
	if (res == FR_NO_FILE)
	{
		res = f_rename(bak, raw);
		if (res == FR_NO_FILE)
			res = FR_OK;
	}
	return res;
}

/* Give up the save in progress and remove its NAME.tmp; the card is saved again at its next
 * change. (FatFS lock held.) */
static void GCNCard_AbortSave(GCNCard_ctx *ctx)
{
	WCHAR tmp[GCNCARD_PATH_MAX];
	f_close(&ctx->save_fd);
	GCNCard_Path(ctx, "tmp", tmp);
	f_unlink(tmp);
	ctx->saving = false;
	ctx->dirty = true;
}

/**
 * Save one step (at most GCNCARD_SAVE_STEP bytes) of the memory cards' save.
 * @return True if the save goes on; false if everything is saved (or the save failed).
 */
bool GCNCard_SaveStep(void)
{
	if (TRIGame)
	{
		// Triforce doesn't use the standard EXI CARD interface.
		return false;
	}

	int slot;
	for (slot = 0; slot < ARRAY_SIZE(memCard); slot++)
	{
		if (!GCNCard_IsEnabled(slot))
			continue;
		GCNCard_ctx *const ctx = &memCard[slot];
		if (!ctx->saving && !ctx->dirty)
			continue;

		WCHAR tmp[GCNCARD_PATH_MAX];
		so_fs_lock();	// Slippi Online: FatFS is shared with the kernel's report and log writer
		GCNCard_Path(ctx, "tmp", tmp);	// (getMainDrivePath's buffer is shared too)
		if (!ctx->saving)
		{
			// (NAME.tmp stays if the card can't be put back: it tells the loader to do it)
			int ret = GCNCard_PutBack(ctx);
			if (ret == FR_OK)
				ret = f_open(&ctx->save_fd, tmp, FA_WRITE|FA_CREATE_ALWAYS);
			if (ret != FR_OK)
			{
				so_fs_unlock();
				dbgprintf("EXI: Unable to save memory card %s: %u\r\n", ctx->filename, ret);
				return false;	// (tried again at the next change)
			}
			ctx->saving = true;
			ctx->made_room = false;
			ctx->dirty = true;
		}
		if (ctx->dirty)
		{
			// A new save, or the game changed the card during this one: from the top.
			ctx->dirty = false;
			ctx->save_off = 0;
			if (f_lseek(&ctx->save_fd, 0) != FR_OK)
			{
				GCNCard_AbortSave(ctx);
				so_fs_unlock();
				return false;
			}
		}

		u32 len = ctx->size - ctx->save_off;
		if (len > GCNCARD_SAVE_STEP)
			len = GCNCARD_SAVE_STEP;
		UINT wrote = 0;
		sync_before_read(&ctx->base[ctx->save_off], len);
		FRESULT res = f_write(&ctx->save_fd, &ctx->base[ctx->save_off], len, &wrote);
		if (res != FR_OK || wrote != len)
		{
			if (res == FR_OK && !ctx->made_room)
			{
				// The drive is full: NAME.bak makes room, and the save starts again.
				WCHAR bak[GCNCARD_PATH_MAX];
				GCNCard_Path(ctx, "bak", bak);
				if (f_unlink(bak) == FR_OK)
				{
					ctx->made_room = true;
					ctx->dirty = true;
					so_fs_unlock();
					return true;
				}
			}
			GCNCard_AbortSave(ctx);
			so_fs_unlock();
			dbgprintf("EXI: Unable to write memory card %s\r\n", ctx->filename);
			return false;
		}
		ctx->save_off += len;
		if (ctx->save_off < ctx->size)
		{
			so_fs_unlock();
			return true;
		}

		// The copy is complete: it takes the card's place, and the old card is NAME.bak.
		WCHAR raw[GCNCARD_PATH_MAX], bak[GCNCARD_PATH_MAX];
		GCNCard_Path(ctx, NULL, raw);
		GCNCard_Path(ctx, "bak", bak);
		ctx->saving = false;
		res = f_close(&ctx->save_fd);
		if (res == FR_OK)
		{
			f_unlink(bak);
			f_rename(raw, bak);	// (no NAME.raw to rename is fine)
			res = f_rename(tmp, raw);
			if (res != FR_OK)
				GCNCard_PutBack(ctx);	// (if this fails too, the next save or the loader does it)
		}
		so_fs_unlock();
		if (res != FR_OK)
		{
			dbgprintf("EXI: Unable to replace memory card %s: %u\r\n", ctx->filename, res);
			ctx->dirty = true;	// (saved again at the next change)
		}
		return false;
	}
	return false;
}

/**
 * Save the memory cards now, whole (at exit).
 */
void GCNCard_Save(void)
{
	while (GCNCard_SaveStep())
		;
}

/** Functions used by EXIDeviceMemoryCard(). **/

void GCNCard_ClearWriteCount(int slot)
{
	if (!GCNCard_IsEnabled(slot))
		return;

	memCard[slot].CARDWriteCount = 0;
}

/**
 * Set the current block offset.
 * @param slot Slot number.
 * @param data Block offset from the EXI command.
 */
void GCNCard_SetBlockOffset(int slot, u32 data)
{
	if (!GCNCard_IsEnabled(slot))
		return;

	u32 BlockOff = ((data>>16)&0xFF)  << 17;
	BlockOff    |= ((data>> 8)&0xFF)  << 9;
	BlockOff    |= ((data&0xFF)  &3)  << 7;
	memCard[slot].BlockOff = BlockOff;
}

/**
 * Write data to the card using the current block offset.
 * @param slot Slot number.
 * @param data Data to write.
 * @param length Length of data to write, in bytes.
 */
void GCNCard_Write(int slot, const void *data, u32 length)
{
	if (!GCNCard_IsEnabled(slot))
		return;
	GCNCard_ctx *const ctx = &memCard[slot];
	ctx->changed = true;
	ctx->dirty = true;	// SlippWii: saved by GCNCard_SaveStep

	// Is this update entirely within the "system area"?
	if (ctx->BlockOff < 0xA000 && ctx->BlockOff + length < 0xA000)
	{
		// This update is entirely within the "system area".
		// Only set the flag; don't set block offsets.
		ctx->changed_system = true;
	}
	else
	{
		// Update the block offsets for saving.
		if (ctx->BlockOff < ctx->BlockOffLow)
			ctx->BlockOffLow = ctx->BlockOff;
		if (ctx->BlockOff + length > ctx->BlockOffHigh)
			ctx->BlockOffHigh = ctx->BlockOff + length;
		ctx->changed = true;

		if (ctx->BlockOff < 0xA000)
		{
			// System area as well as general area.
			ctx->changed_system = true;
		}
		if (ctx->BlockOffLow < 0xA000)
		{
			// BlockOffLow shouldn't be less than 0xA000.
			// Otherwise, we end up with double writing.
			// (Not a problem; just wastes time.)
			ctx->BlockOffLow = 0xA000;
			ctx->changed_system = true;
		}
	}

	// FIXME: Verify that this doesn't go out of bounds.
	sync_before_read((void*)data, length);
	memcpy(&ctx->base[ctx->BlockOff], data, length);
	sync_after_write(&ctx->base[ctx->BlockOff], length);
}

/**
 * Read data from the card using the current block offset.
 * @param slot Slot number.
 * @param data Buffer for the read data.
 * @param length Length of data to read, in bytes.
 */
void GCNCard_Read(int slot, void *data, u32 length)
{
	if (!GCNCard_IsEnabled(slot))
		return;
	GCNCard_ctx *const ctx = &memCard[slot];

	// FIXME: Verify that this doesn't go out of bounds.
	sync_before_read(&ctx->base[ctx->BlockOff], length);
	memcpy(data, &ctx->base[ctx->BlockOff], length);
	sync_after_write(data, length);
}

/**
 * Get the card's "code" value.
 * @param slot Slot number.
 * @param Card's "code" value.
 */
u32 GCNCard_GetCode(int slot)
{
	if (!GCNCard_IsEnabled(slot))
		return 0;
	return memCard[slot].code;
}

/**
 * Set the current block offset. (ERASE mode; uses sector values only.)
 * @param slot Slot number.
 * @param Data Block offset (sector values) from the EXI command.
 */
void GCNCard_SetBlockOffset_Erase(int slot, u32 data)
{
	if (!GCNCard_IsEnabled(slot))
		return;

	u32 BlockOff = (((u32)data>>16)&0xFF)  << 17;
	BlockOff    |= (((u32)data>> 8)&0xFF)  << 9;
	memCard[slot].BlockOff = BlockOff;
}

#ifdef DEBUG_EXI
/**
 * Get the current block offset. (decoded value, for debugging purposes)
 * @param slot Slot number.
 * @return Block offset, decoded.
 */
u32 GCNCard_GetBlockOffset(int slot)
{
	if (!GCNCard_IsEnabled(slot))
		return 0;
	return memCard[slot].BlockOff;
}
#endif
