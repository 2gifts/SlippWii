/* SlippWii: getting Slippi Online ready before Melee starts (slippwii.c). */
#ifndef SLIPPWII_H
#define SLIPPWII_H

#include <gctypes.h>
#include "ff_utf8.h"
#include "disc_check.h"

/* For NTSC 1.02 Melee, after the game is chosen (main.c): checks the Slippi
 * account (SD:/slippwii/user.json), makes Slippi's online menu files from
 * the disc on the first start (SD:/slippwii/patches/ -> files/), and puts
 * the online files on the game's drive, all on screen. Returns when the game
 * may start; on a problem it explains it and goes back to the Homebrew
 * Channel, or lets the player start Melee without online play. */
void SlippWii_Prepare(unsigned int CurDICMD, u32 ISOShift);

/* Melee's memory card file (main.c, before it is opened or made): one that is not 59 blocks was not
 * made by SlippWii (Nintendont's, renamed, or a damaged one). Says so, and moves it to NAME.bak if the
 * player goes on, or goes back to the Homebrew Channel. */
void SlippWii_CheckCard(const char *path);

/* Tests: a folder of the card ("/name") whose slippwii/ holds Slippi's files and patches in the
 * place of /slippwii's (slippwii.c); "" otherwise. */
extern const char *SlippWiiFilesRoot;

/* The disc image's check (disc_check.h): the identity of the file at "sd:/path" or "usb:/path",
 * open as `f`: 0, or -1. */
int SlippWii_DiscIdentity(const char *full_path, FIL *f, DcIdentity *id);
/* Keeps the digests of a whole reading (the boot's check, or Game Info's "Verify MD5",
 * ShowGameInfo.c) for later boots, if the file is NTSC Melee 1.02, whole, and still the file it
 * was when opened (`before`). */
void SlippWii_RememberDisc(const char *full_path, const DcIdentity *before, const u8 md5[16], const u8 sha1[20]);
/* Tests (the launch argument "slippwii-hash-disc-then-boot", main.c): 1 when the boot's check of
 * the disc image runs unattended (no B to skip it, no A after an unknown image's notice); a
 * release boot never passes it. */
extern int SlippWiiHashDiscTest;
/* Puts the block for the kernel in its place (DiscHandoff.h; global.c). */
void SlippWii_PublishDiscHandoff(const u8 *block);

/* The account line for the boot screen ("" if none). */
extern char SlippWii_AccountLine[64];

#endif
