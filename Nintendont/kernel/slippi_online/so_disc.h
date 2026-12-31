/* slippi_online/so_disc.h
 * What Ranked needs before a search, that the kernel can check without the network: the disc
 * image's digest, as the loader found it (DiscHandoff.h), and Slippi's files and codes.
 *
 * Slippi Dolphin sends the MD5 of the file it boots with every Ranked report (`isoHash`): the
 * file's bytes as stored, whatever the format (slippi-rust-extensions 934f373,
 * game-reporter/src/iso_md5_hasher.rs). Its matchmaking (Ishiiruka 07b2d287,
 * SlippiMatchmaking.cpp startMatchmaking) waits up to 5.5 s for the check, refuses an image on
 * Slippi's list of ones known to desync (result 2) and searches after a failed check (result 3),
 * whose reports carry an empty isoHash. The Wii does the same: an image file has its digest once
 * the loader has read it, at the first online boot with it (disc_check.h; a check the player
 * skipped is Dolphin's check still running: Ranked refuses it with a reason the player can act
 * on, the other modes search, see so_disc_search_refusal); an extracted game or the drive has no
 * file to hash, and is treated as Dolphin's failed check (Dolphin has no such case online).
 * Nothing here reads the image: no cost to any boot.
 *
 * Nothing calls so_ranked_prereq yet: Ranked admission will (docs/RANKED_PLAN.md, task 16).
 */
#ifndef SO_DISC_H
#define SO_DISC_H

#include "global.h"
#include "../../common/include/DiscHandoff.h"

/* The boot as the kernel itself sees it: the block must be about this file. */
typedef struct {
	const char *game_path;	/* NIN_CFG.GamePath */
	u32 use_usb;		/* NIN_CFG.UseUSB */
	int iso_open;		/* ISO.c has the image open as a file (not Wii VC, not the drive) */
	u32 iso_size;		/* its size (the whole file: a CISO's, a multi-game image's) */
	u32 iso_cluster;	/* its first cluster */
} SoDiscBoot;

enum {
	SO_DISC_INVALID = -1,	/* no block from this loader, or a damaged one */
	SO_DISC_STALE = -2,	/* a block about another file than the one the kernel opened */
	/* otherwise the block's DISC_HANDOFF_* status */
};

typedef struct {
	int status;		/* DISC_HANDOFF_*, or SO_DISC_INVALID / SO_DISC_STALE */
	int format;		/* DISC_FORMAT_* */
	int flags;		/* DISC_FLAG_* */
	int verdict;		/* DISC_VERDICT_*: the same two only */
	u8 digest[16];		/* DISC_HANDOFF_OK and _KNOWN_DESYNC only */
} SoDisc;

/* Reads a block against the boot. Returns out->status. */
int so_disc_check(const u8 block[DISC_HANDOFF_SIZE], const SoDiscBoot *boot, SoDisc *out);

/* For the log (never the digest): the check's status and the file's format, and whether Ranked's reports carry
 * the image's MD5 as isoHash (so_rkj_assign: DISC_HANDOFF_OK only) or an empty one. */
void so_disc_say(const SoDisc *disc, char *out, int size);

/* For a problem report's head: what the image is, by the Slippi Launcher's list, and the first 8 hex
 * digits of its MD5 (the same modified image in two reports can be told by them). */
void so_disc_report(const SoDisc *disc, char *out, int size);

/* The same of this boot's, read now and not kept: a log may start before ISO.c has the image open, and
 * so_disc_current would then hold SO_DISC_STALE, which Ranked refuses. */
void so_disc_report_now(char *out, int size);

/* The digest as Slippi sends it (32 lowercase hex digits), or "" when there is none. */
void so_disc_hex(const SoDisc *disc, char out[33]);

/* The loader's block and the boot as the kernel sees it (so_platform.c; the tests' own in
 * tests/host_platform.c). */
void so_platform_disc_handoff(u8 block[DISC_HANDOFF_SIZE], SoDiscBoot *boot);

/* This boot's, read once (so_platform_disc_handoff) and kept: call it only once ISO.c has
 * opened the image (ISOInit), or it is kept as SO_DISC_STALE for the rest of the boot. */
const SoDisc *so_disc_current(void);

/* Slippi Dolphin's refusal to search with an image on Slippi's list of ones known to desync, in
 * its fixed-rules modes only (Ishiiruka 07b2d287, SlippiMatchmaking.cpp: IsFixedRulesMode, lines
 * 85-89, Unranked, Ranked and Party; startMatchmaking, lines 278-300): its words, or NULL (Direct
 * and Teams search with any image). `mode`: SO_MODE_* (so_mm.h). */
const char *so_disc_search_refusal(const SoDisc *disc, int mode);

/* ---- Ranked's prerequisites ------------------------------------------------------------ */

/* The files Ranked's scenes load, which must be Slippi's, made for this release: the set's
 * stage striking and counterpicks (GameSetup), and the character select screen with the
 * players' ranks (SlippiCSS). tools/test_disc_check.py checks them against the pinned files
 * of tools/slippi_files.py. */
extern const char *const so_ranked_files[];
extern const int so_ranked_file_count;

typedef struct {
	const SoDisc *disc;
	u32 (*file_size)(const char *name);	/* so_files_size */
	int test_files;		/* a test folder's files over the installed ones (test_files_root) */
	u32 codeset_len;	/* so_files_gct */
	int rollback;		/* the config's rollback on, */
	int scratch_free;	/* and the engine's scratch its own (so_ppc_scratch_free) */
} SoRankedPrereq;

enum {
	SO_PREREQ_OK = 0,
	SO_PREREQ_DISC_NO_CHECK,	/* no block, a damaged one, or another file's */
	SO_PREREQ_DISC_WRONG_GAME,
	SO_PREREQ_DISC_NOT_VERIFIED,	/* the digest has not been computed for this file */
	SO_PREREQ_DISC_KNOWN_DESYNC,
	SO_PREREQ_FILES_NOT_READY,	/* Slippi's files not made for this release on this boot */
	SO_PREREQ_FILE_MISSING,
	SO_PREREQ_TEST_FILES,
	SO_PREREQ_NO_CODESET,
	SO_PREREQ_NO_ROLLBACK,
	SO_PREREQ_COUNT
};

/* The first prerequisite that fails, in the order above, or SO_PREREQ_OK. */
int so_ranked_prereq(const SoRankedPrereq *in);
/* A short reason for the player (at most 64 characters). */
const char *so_ranked_prereq_text(int reason);

#endif
