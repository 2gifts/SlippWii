/* slippi_online/so_files.h
 * The files Slippi Dolphin serves to the game over EXI: its menu and m-ex
 * files (0xD1/0xD2, from Sys/GameFiles) and the online codeset (0xD3/0xD4,
 * for Slippi's bootloader). tools/slippi_online_build.py makes them from the
 * player's disc:
 *
 *   /slippwii/netplay.gct     the codeset, loaded into memory at start-up
 *   /slippwii/files/<name>    replacement game files, read on demand
 *
 * The game asks for a file's length (0xD1) on every file load and expects
 * the answer at once, so the names and sizes are listed at start-up; a
 * file's data is read from the drive when the game loads it (0xD2).
 */
#ifndef SO_FILES_H
#define SO_FILES_H

#include "global.h"

#define SO_FILES_DIR "/slippwii/files"
#define SO_GCT_PATH "/slippwii/netplay.gct"

/* Lists the replacement files and loads the codeset (onto the online heap).
 * Returns the number of files; the codeset is optional (see so_files_gct). */
int so_files_init(void);

/* The size of the replacement for game file `name`, or 0 when the disc's
 * file stands. */
u32 so_files_size(const char *name);
/* Reads the replacement for `name` into `out` (up to `len` bytes); returns
 * the bytes read. Blocking (see so_read_file). */
u32 so_files_read(const char *name, u8 *out, u32 len);

/* The codeset as a GCT (00D0C0DE 00D0C0DE, codes, FF000000 00000000), or 0
 * bytes when there is none. */
u32 so_files_gct(const u8 **gct);
/* Of its bytes, those of the optional codes that the loader's settings added */
u32 so_files_optional(void);

/* Keeps the most used menu files in RAM (so_platform_file_cache), for the
 * online mode only: the disc cache gives that memory up then (ISO.c). */
void so_files_preload(void);

/* Fills in, for a codeset loaded at `load_address`, the branch back at the
 * end of every C2 hook, exactly as Slippi's bootloader will write it
 * (Bootloader/main.asm, Callback_ProcessGeckoCode). The bootloader stores
 * that word through the data cache but only flushes the hooked site, so on
 * a console the CPU can fetch the placeholder (0) from memory instead and
 * crash; Dolphin hides this. With the word already in memory, both agree.
 * Returns the number of C2 codes linked, or < 0 for a malformed codeset. */
int so_gct_link(u8 *gct, u32 len, u32 load_address);

/* Removes the codes (04 and C2) that patch any of `addresses` from a GCT in
 * place; returns its new length. */
u32 so_gct_drop(u8 *gct, u32 len, const u32 *addresses, int count);

/* Puts `n` bytes of codes at the end of a GCT, before its terminator, in a
 * buffer of `max` bytes; returns its new length, or `len` (nothing changed)
 * when they do not fit or the GCT has no terminator. */
u32 so_gct_append(u8 *gct, u32 len, u32 max, const u8 *codes, u32 n);

/* Slippi's StartEngineLoop takes a frame's savestate if the frame has predicted
 * inputs and is past the finalized one. But a game behind the clock runs several
 * queued inputs on one look at the rollback flags (ODB_STABLE_ROLLBACK_IS_ACTIVE,
 * set before the loop), and a poll between two of them can find that frame F, not
 * yet run, was predicted wrong. It finalizes F. So F runs as if nothing had
 * happened, without a savestate (F is not past the finalized one), and the next
 * loop asks for F's savestate: "Load state requested for frame F but frame was not
 * found", and a frozen console. A PC is hardly ever behind; a Wii, rolling back
 * at a high ping, is: seen about once in 120 games.
 *
 * So the check becomes "not before the finalized frame". A frame at the finalized
 * one is only saved when later inputs are being predicted, which costs a few
 * pages' scan. Returns 1 when it has done it; 0 when it finds no one check like
 * that (another version of Slippi's codes). */
int so_gct_fix_capture_check(u8 *gct, u32 len);

/* Slippi's codes, run where Dolphin forgives a read of an unmapped address and a
 * console does not. Ranked's GameSetup scene (slippi-ssbm-c Scenes/Ranked/GameSetup.c,
 * minor_load) makes its text with Text_CreateText(0, 0) (0x803A6754) and never makes a
 * text canvas; every scene starts with none (preloadState: HSD_SisLib_803A6048). So
 * HSD_SisLib_803A5ACC's search of the canvases reads the empty list's entry, NULL:
 * `lhz r0, 10(r28)` at 0x803A5B24, a DSI on a Wii (J1213-029, run 20261213-162918-L2:
 * "CRASH: exception 2 at 803a5b24 ... data address 0000000a"). Dolphin reads it as 0
 * (its RAM's mirror at address 0 holds 0 there, as the disc header's bytes 8-15 are),
 * so the search ends at a canvas of zeros: font 0, a GObj of class 0 on GX link 0, which
 * the scene's camera draws.
 *
 * SO_GCT_CANVAS_FIX, one C2 code at 0x803A5B24, does what Dolphin does: at the end of the
 * list (r28 NULL) the entry reads as zeros. For font 0 (r31) with no more canvases to skip
 * (r4 0) the search stops there, on 16 bytes of zeros the code carries; otherwise it goes
 * on as Melee's own code goes on, to "unknow camera" and NULL, as on Dolphin. A list that
 * is not empty is searched as before. */
#define SO_GCT_CANVAS_FIX_SIZE 72

/* The same scene draws the players' rank icons (InitPlayerInfo) from SlippiCSS_gui.dat as the character
 * select screen loaded it, by that screen's table (its pointer at 0x80005614, the file's root at +4). Both
 * were freed with that scene. Game 1's setup follows it at once and finds them whole; from game 2 on a
 * game has been played on that heap. One that reaches so high leaves other bytes there, and InitPlayerInfo
 * stops on them (exception 2 at GameSetup.dat + 0x507C; J1228-023: after Pokemon Stadium, 1.9.0).
 *
 * SO_GCT_ICONS_FIX, one C2 code at 0x80016C44 (the end of lbArchive_LoadArchive), gives the scene its own:
 * when GameSetup_gui.dat has been loaded, SlippiCSS_gui.dat is loaded too, onto the scene's own heap, and
 * 0x80005614 points at a table in the code with that file's root. (GameSetup reads only that field. The
 * character select screen makes a table of its own each time.) */
#define SO_GCT_ICONS_FIX_SIZE 152

/* Both, one after the other, as they are added to the codeset */
#define SO_GCT_SETUP_FIX_SIZE (SO_GCT_CANVAS_FIX_SIZE + SO_GCT_ICONS_FIX_SIZE)
extern const unsigned char so_gct_setup_fix[SO_GCT_SETUP_FIX_SIZE];

/* Slippi's GameSetup.dat (3.7.0's, 29,359 bytes), read where Dolphin forgives a read of an
 * unmapped address and a console does not: CompleteGamePrep (slippi-ssbm-c Scenes/Ranked/
 * GameSetup.c) builds its stages[] from data->stage_strike_selectors[i]->icon->state.material
 * for i < 5, but only game 1 (STAGE_STRIKING) makes those selectors; from game 2 on they are
 * NULL and the read of NULL->icon (+0x20) is a DSI on a Wii (J1213-031, run 20261213-181810-L2,
 * game 2's setup: "CRASH: exception 2 at 80bf4184 ... data address 00000020", the file at
 * 0x80bedaa0: its offset 0x66E4, `lwz r9, 32(r9)`). Dolphin reads it as 0, then the material at
 * +0x14 of that as 0, and goes on: stages[] is used only by REMOVE_STAGE steps (game 1's), and
 * from game 2 on a CHOOSE_STAGE step sets the stage.
 *
 * SO_GS_FIX_* rewrites that loop in place (0x66B4-0x66FB, 18 words, none relocated by the file's
 * own tables): a NULL selector gives material 0, as Dolphin; a selector there is read as before.
 * The loop's pre-zeroing of stages[] goes (the loop writes all five). Applied by so_files_fix_loaded
 * to the bytes as the game loads them, only when those 72 bytes are exactly the original's. */
#define SO_GS_FIX_AT 0x66B4
#define SO_GS_FIX_SIZE 72
extern const unsigned char so_gs_fix_old[SO_GS_FIX_SIZE], so_gs_fix_new[SO_GS_FIX_SIZE];
/* Slippi's GameSetup_gui.dat (3.7.0's, linked from the disc: 1,046,369 bytes), drawn where Dolphin and a
 * console differ: five of its textures are mirrored in t (GX_MIRROR) on a height that is not a power of
 * two. A console wraps such a coordinate with a mask of the size less one (t & 39 for 40 rows), not
 * by the size, so rows are lost inside the picture itself: the stage striking screen's text strips
 * (400x40 and the 1000x40 ones its texture animation swaps in) came out as dotted bars, its timer's
 * arrows (36x36) as steps (capture of 12-16, run 20261216-194805; "t & 39" reproduces the picture).
 * Dolphin draws them by the size: legible. The texture coordinates stay inside the picture (Dolphin
 * shows it upright and whole), where clamping is mirroring, so SO_GUI_WRAP sets those five TObjs'
 * wrap_t to GX_CLAMP as the file loads, only when each is still GX_MIRROR on the image expected.
 * (Slippi's other files have no such texture: tools' scan of 12-16.) */
#define SO_GUI_WRAP_SIZE 1046369
/* A file the game has just loaded, `n` bytes of it at `buf`: fixed as above if it is one of those.
 * 1 when fixed, 0 when not that file, -1 when that file but not the bytes expected. */
int so_files_fix_loaded(const char *name, unsigned char *buf, unsigned int n);

#endif
