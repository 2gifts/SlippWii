/* SlippWii: what the loader found out about the game's disc image, handed to the kernel.
 *
 * Slippi Dolphin sends the MD5 of the file it plays (lowercase hex, `isoHash`) with every Ranked
 * report and refuses to search with an image on its list of ones known to desync
 * (slippi-rust-extensions 934f373, game-reporter/src/iso_md5_hasher.rs). It hashes the file's
 * bytes as stored, whatever the format (a trimmed file, a CISO); when the file cannot be opened
 * or read its check fails, and it searches anyway and reports an empty isoHash (Ishiiruka
 * 07b2d287, SlippiMatchmaking.cpp startMatchmaking, rejects only result 2). Dolphin plays online
 * from no extracted game or Wii drive (Slippi's codes are installed only for an image booted as
 * NTSC Melee: ConfigManager.cpp AutoSetup, GeckoCode.cpp): the Wii treats those as that failed
 * check. The Wii's digest is computed by
 * the loader (disc_check.c), which reads files far faster than the kernel can while Melee runs:
 * once, at the first online boot with a file (a few minutes, skippable; or Game Info's "Verify
 * MD5"), with the SHA-1 the Slippi Launcher judges images by. Every boot looks the result up in a
 * cache bound to the file (slippwii.c) and leaves this block for the kernel (so_disc.c).
 *
 * The block sits in the loader's shared MEM2 page, in what was Triforce's settings area
 * (mem_map.txt): after slippi_settings (0x93003500, 36 bytes), apart from the test exit word
 * (0x930034E0), in cache lines of its own. The loader clears it on every start of Melee and
 * writes it before the kernel starts, so a block left in memory by an earlier boot is never read
 * as this one's; the kernel also checks it against the file it has itself opened.
 *
 * Layout (64 bytes, multibyte values big-endian, written and read byte by byte):
 *   0  "SWDH"
 *   4  version (3; 2 carried Ranked's replay storage on the card at 40-47, gone: its replays are
 *      in RAM now, so_ranked_replay.c)
 *   5  status (DISC_HANDOFF_*)
 *   6  format (DISC_FORMAT_*)
 *   7  flags (DISC_FLAG_*)
 *   8  u32 file size
 *   12 u32 the file's first cluster on its FAT volume
 *   16 u32 CRC-32 of the game path as the kernel gets it (NIN_CFG.GamePath, up to its NUL)
 *   20 u32 the game's drive (NIN_CFG.UseUSB)
 *   24 digest[16] (DISC_HANDOFF_OK and _KNOWN_DESYNC only; zeros otherwise): the MD5 of the
 *      whole file as stored, in every file format
 *   40 the Slippi Launcher's verdict on the image (DISC_VERDICT_*), for problem reports only
 *   41 zeros
 *   60 u32 CRC-32 of bytes 0-59
 */
#ifndef DISC_HANDOFF_H
#define DISC_HANDOFF_H

#define DISC_HANDOFF_PPC	0x93003580u
#define DISC_HANDOFF_ARM	0x13003580u
#define DISC_HANDOFF_SIZE	64
#define DISC_HANDOFF_VERSION	3

enum {
	DISC_HANDOFF_NONE = 0,		/* not written: no check this boot */
	DISC_HANDOFF_NOT_COMPUTED,	/* an image file, but no digest computed for it yet (Dolphin's
					 * check still running: it will not search) */
	DISC_HANDOFF_OK,		/* the digest of this file, not on Slippi's list */
	DISC_HANDOFF_KNOWN_DESYNC,	/* the digest of this file, on Slippi's list of images known to desync */
	DISC_HANDOFF_NO_FILE,		/* no image file to hash (an extracted game, the drive): treated
					 * as Dolphin's failed check, an empty isoHash */
	DISC_HANDOFF_WRONG_GAME,	/* not NTSC Melee 1.02 (GALE01, revision 2) */
	DISC_HANDOFF_UNREADABLE,	/* the image file could not be read or stat'ed: Dolphin's failed
					 * check too */
	DISC_HANDOFF_STATUS_COUNT
};

enum {
	DISC_FORMAT_UNKNOWN = 0,
	DISC_FORMAT_FILE,		/* a 1:1 image file (.iso/.gcm) */
	DISC_FORMAT_SHRUNKEN,		/* an image file of another size (trimmed) */
	DISC_FORMAT_CISO,		/* a CISO file */
	DISC_FORMAT_FST,		/* an extracted game folder: no file */
	DISC_FORMAT_DRIVE,		/* the Wii's disc drive: no file */
	DISC_FORMAT_MULTI,		/* one game of a multi-game image file (the whole file is hashed) */
	DISC_FORMAT_COUNT
};

enum {
	DISC_VERDICT_NONE = 0,		/* no digest */
	DISC_VERDICT_UNKNOWN,		/* not in the Launcher's table */
	DISC_VERDICT_VALID,
	DISC_VERDICT_INVALID,
	DISC_VERDICT_COUNT
};

#define DISC_FLAG_FILES_READY	0x01	/* Slippi's files on the game's drive were made for this release's
					 * manifest, and match its sizes, on this boot (slippwii.c) */

/* CRC-32 (zlib's), bit by bit: a handful of bytes, twice a boot. */
static inline unsigned int disc_handoff_crc32(unsigned int crc, const unsigned char *p, unsigned int n)
{
	unsigned int k;
	crc = ~crc;
	while (n--) {
		crc ^= *p++;
		for (k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

static inline unsigned int disc_handoff_get32(const unsigned char *p)
{
	return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) | ((unsigned int)p[2] << 8) | p[3];
}

static inline void disc_handoff_put32(unsigned char *p, unsigned int v)
{
	p[0] = (unsigned char)(v >> 24);
	p[1] = (unsigned char)(v >> 16);
	p[2] = (unsigned char)(v >> 8);
	p[3] = (unsigned char)v;
}

/* The CRC-32 of a game path as NIN_CFG holds it: up to its NUL, at most 255 bytes. */
static inline unsigned int disc_handoff_path_crc(const char *path)
{
	unsigned int n = 0;
	while (n < 255 && path[n])
		n++;
	return disc_handoff_crc32(0, (const unsigned char *)path, n);
}

#endif
