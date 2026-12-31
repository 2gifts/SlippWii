/* SlippWii: the disc image Melee boots from, checked as vanilla Slippi checks it: the MD5 of the
 * file's bytes as stored, as Slippi Dolphin computes it for Ranked and its list of images known to
 * desync (lowercase hex, whatever the file's format: slippi-rust-extensions 934f373,
 * game-reporter/src/iso_md5_hasher.rs), and the SHA-1 the Slippi Launcher judges an image by
 * (verify_iso.ts), both from one reading of the file; with the cache that spares the minutes of
 * reading on later boots, and the block handed to the kernel (DiscHandoff.h).
 *
 * Pure: no FatFS, no screen. The file is read through a callback, so a PC test can give it
 * read errors and short files (tools/test_disc_check.py). slippwii.c binds it to the card and
 * reads the whole file once, at the first online boot with it; ShowGameInfo.c's "Verify MD5"
 * runs the same reading when the player asks.
 */
#ifndef DISC_CHECK_H
#define DISC_CHECK_H

#include <stdint.h>
#include "md5.h"
#include "sha1.h"

/* The size of a 1:1 GameCube disc image (menu.c's GIFLAG_FORMAT_FULL); another plain image is
 * trimmed. Both are hashed as they are. */
#define DC_FULL_SIZE 1459978240u

/* 1 when the first 0x20 bytes are NTSC Melee 1.02's: GALE01, disc 0, revision 2, the GameCube
 * disc magic. */
int dc_header_is_melee_102(const uint8_t *header, uint32_t len);

/* 1 when an ID6 is a known multi-game disc's (global.c's IsMultiGameDisc). */
int dc_is_multi_game(const char *id6);

/* How much of a file's start dc_file_holds_melee_102 reads: a CISO's map and the first block's
 * header. */
#define DC_HEAD_READ (0x8000 + 0x20)
/* 1 when a file whose first `len` bytes are `head` is NTSC Melee 1.02 as a plain image (1:1 or
 * trimmed) or a CISO, or is a multi-game image (which games it holds is not read). Only such a
 * file's digest is kept: the cache holds one, Melee's. */
int dc_file_holds_melee_102(const uint8_t *head, uint32_t len);

/* 1 when the digest is on Slippi's list of images known to desync (KNOWN_DESYNC_ISOS). */
int dc_known_desync(const uint8_t digest[16]);

/* The Slippi Launcher's verdict on an image, by its SHA-1 (verify_iso.ts; the table is in
 * disc_check.c). */
enum {
	DC_ISO_UNKNOWN = 0,	/* not in its table: "Unknown ISO", usable at the player's risk */
	DC_ISO_VALID,		/* "NTSC-U 1.02", "NTSC-U 1.02 CISO", ... */
	DC_ISO_INVALID		/* "20XX 4.07++", "Training Mode v1.1", ...: "will not work with Slippi Online" */
};
/* The verdict, and its name in the table (NULL for DC_ISO_UNKNOWN). */
int dc_launcher_verdict(const uint8_t sha1[20], const char **name);

void dc_hex(const uint8_t digest[16], char out[33]);
/* Exactly 32 lowercase hex digits: 0, else -1. */
int dc_unhex(const char *text, uint8_t digest[16]);

/* ---- the digest, a piece at a time ---------------------------------------------------- */

/* Reads up to `want` bytes at the current position: 0 (with *got, 0 at the end), or < 0. */
typedef int (*dc_read_fn)(void *ctx, uint8_t *buf, uint32_t want, uint32_t *got);

enum {
	DC_MORE = 1,		/* call dc_hash_step again */
	DC_DONE = 0,		/* exactly `size` bytes, then the end: the digest is in DcHash.digest */
	DC_READ_ERROR = -1,	/* the read failed */
	DC_SHORT = -2,		/* the file ended before `size` bytes */
	DC_LONG = -3		/* the file has more than `size` bytes */
};

typedef struct {
	md5_state_t md5;
	Sha1 sha;
	uint32_t size;		/* the size the file had when it was opened */
	uint32_t done;
	int state;		/* DC_MORE until it ends, then the result */
	uint8_t digest[16];	/* the MD5 */
	uint8_t sha1[20];
} DcHash;

void dc_hash_begin(DcHash *h, uint32_t size);
/* Reads and hashes up to `room` bytes into `buf`. Once it has returned anything but DC_MORE it
 * returns that again, and only DC_DONE leaves the digests. */
int dc_hash_step(DcHash *h, dc_read_fn read, void *ctx, uint8_t *buf, uint32_t room);

/* ---- the cache ---------------------------------------------------------------------------- */

/* What a digest is bound to: the file and the volume it is on. A file copied over it, changed
 * in place, moved, or a card swapped changes one of these; a digest is only reused while all
 * of them are the same. (The volume's serial number is not read: FatFS is built without it.
 * Two cards formatted alike with the same file at the same place in the same second would
 * share a cache entry; their files would then have the same bytes or a different time.) */
typedef struct {
	char dev[4];		/* "sd" or "usb" */
	char path[256];		/* on that drive, as NIN_CFG.GamePath: "/games/melee.iso" */
	uint32_t size;
	uint32_t cluster;	/* its first cluster */
	uint16_t fdate, ftime;	/* its FAT modification time */
	uint32_t vol_clusters;	/* the volume's FAT entries and cluster size (sectors) */
	uint32_t vol_csize;
} DcIdentity;

#define DC_CACHE_MAX 768	/* a record's largest size */

/* The record for the digests of `id`'s file (text, see disc_check.c): its length, or -1. */
int dc_cache_format(const DcIdentity *id, const uint8_t md5[16], const uint8_t sha1[20], char *out, uint32_t room);

enum {
	DC_CACHE_MATCH = 0,	/* the digest is this file's */
	DC_CACHE_STALE,		/* a sound record, of another file or of this one before it changed */
	DC_CACHE_CORRUPT	/* not a record this code wrote, or damaged */
};
/* Looks `now` up in a record. Only DC_CACHE_MATCH fills `md5` and `sha1`. */
int dc_cache_lookup(const char *text, uint32_t len, const DcIdentity *now, uint8_t md5[16], uint8_t sha1[20]);

/* ---- the kernel's block ------------------------------------------------------------- */

/* DISC_HANDOFF_OK or _KNOWN_DESYNC, for a computed digest. */
int dc_status_for(const uint8_t digest[16]);

/* Fills the block (DiscHandoff.h). The digests (sha1: for the Launcher's verdict, NULL: none) are used for _OK and _KNOWN_DESYNC only, the
 * identity (NULL: zeros) for the size and cluster. */
void dc_handoff_encode(uint8_t block[64], int status, int format, int flags, const DcIdentity *id,
		       const char *game_path, uint32_t use_usb, const uint8_t digest[16], const uint8_t sha1[20]);

#endif
