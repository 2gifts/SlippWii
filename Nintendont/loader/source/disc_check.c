/* SlippWii: the disc image's digest, its cache and the kernel's block (disc_check.h). */
#include <stdio.h>
#include <string.h>

#include "disc_check.h"
#include "../../common/include/DiscHandoff.h"

int dc_header_is_melee_102(const uint8_t *h, uint32_t len)
{
	return len >= 0x20 && memcmp(h, "GALE01", 6) == 0 && h[6] == 0 && h[7] == 2 &&
	       disc_handoff_get32(h + 0x1C) == 0xC2339F3Du;
}

int dc_is_multi_game(const char *id6)
{
	/* (Moved from global.c.) Reference: https://gbatemp.net/threads/wit-wiimms-iso-tools-gamecube-disc-support.251630/#post-3088119
	 * GCOxDV(D5) or GCOxDV(D9), and older IDs. NOTE: GCOx52 is "Call of Duty: Finest Hour". */
	static const char multi_game_ids[3][8] = { "COBRAM", "GGCOSD", "RGCOSD" };
	unsigned i;
	if (!memcmp(id6, "GCO", 3) && id6[4] == 'D' && id6[5] == 'V')
		return 1;
	for (i = 0; i < 3; i++)
		if (!memcmp(id6, multi_game_ids[i], 6))
			return 1;
	return 0;
}

int dc_file_holds_melee_102(const uint8_t *h, uint32_t len)
{
	if (dc_header_is_melee_102(h, len))
		return 1;
	if (len >= 6 && dc_is_multi_game((const char *)h))
		return 1;
	/* A CISO (slippwii.c's disc_open): its map from byte 8, a stored block for each 1; the first
	 * block, the disc's header, is stored first when it is there at all. */
	return len >= DC_HEAD_READ && memcmp(h, "CISO", 4) == 0 && h[8] == 1 &&
	       dc_header_is_melee_102(h + 0x8000, 0x20);
}

/* Slippi's list, as slippi-rust-extensions 934f373 has it (game-reporter/src/iso_md5_hasher.rs,
 * KNOWN_DESYNC_ISOS): Slippi Dolphin warns and will not search with one of these.
 * tools/test_disc_check.py holds the same ten, copied from that file, and compares. */
static const char *const known_desync[] = {
	"23d6baef06bd65989585096915da20f2",
	"27a5668769a54cd3515af47b8d9982f3",
	"5805fa9f1407aedc8804d0472346fc5f",
	"9bb3e275e77bb1a160276f2330f93931",
	"8f4d23152be3138b40e7e75a8423da23",	/* Diet Melee 64 v1.0.2 */
	"80d765b45265c2d09b3b6dc211eb3364",	/* Diet Melee Classic v1.0.2 */
	"da02952aeb9c3b62c4375a3578b7ff61",	/* Diet Melee Crystal v1.0.2 */
	"2bf0de184f82313c5e8bb2681a17600a",	/* Diet Melee Crystal v1.0.3 */
	"1f01ed5d8dda6e3eb0402fc6e8f8f36a",	/* Diet Melee Classic v1.0.3 */
	"d19d367683fd9f94453bf4e588d26d7d",	/* Diet Melee 64 v1.0.3 */
};

/* The Slippi Launcher's table, as its commit 850475332d8b0c740e850bf414b132168137e9d5 has it
 * (src/main/verify_iso.ts, isoHashes): the SHA-1 of the whole file, its name and verdict.
 * tools/test_disc_check.py holds the same table, copied from that file, and compares. (The
 * Japanese 1.02 images never come here: SlippWii boots GALE01 only.) */
static const struct {
	const char *sha1, *name;
	int verdict;
} launcher_isos[] = {
	{ "d4e70c064cc714ba8400a849cf299dbd1aa326fc", "NTSC-U 1.02", DC_ISO_VALID },
	{ "6e83240872d47cd080a28dea7b8907140c44bef5", "NTSC-U 1.02 NKIT", DC_ISO_VALID },
	{ "3bf23f7c87caadfc983954eb8c6cf2823fa8713b", "NTSC-U 1.02 GCZ", DC_ISO_VALID },
	{ "2a2a5d42b0d4f8773e313c29ab0df095392f20d4", "NTSC-U 1.02 CISO", DC_ISO_VALID },
	{ "e63d50e63a0cdd357f867342d542e7cec0c3a7c7", "NTSC-U 1.02 Scrubbed #1", DC_ISO_VALID },
	{ "55109bc139b947c8b96b5fc913fbd91245104db8", "NTSC-U 1.02 Scrubbed #2", DC_ISO_VALID },
	{ "2ce0ccfc8c31eafe2ff354fe03ac2dd94c20b937", "NTSC-U 1.02 Scrubbed #3", DC_ISO_VALID },
	{ "49a04772e0a5d1974a4b1c8a7c0d1d71184f3978", "NTSC-U 1.02 Scrubbed #4", DC_ISO_VALID },
	{ "71255a30a47b4c6aabb90308d7a514d09d93a7b5", "NTSC-J 1.02", DC_ISO_VALID },
	{ "e9ab27b4f8fdfb72adae214f834e201d14944f50", "NTSC-J 1.02 GCZ", DC_ISO_VALID },
	{ "2f0bed5e1d92ebb187840c6e1a2f368ce35f6816", "20XX 3.02", DC_ISO_INVALID },
	{ "7f6926f2f35940f5f697eb449c9f3fbd3639dd45", "20XX 4.07++", DC_ISO_INVALID },
	{ "49fd53b0a5eb0da9215846cd653ccc4c3548ec69", "20XX 4.07++ UCF", DC_ISO_INVALID },
	{ "4521c1753b0c9d5c747264fce63e84b832bd80a1", "Training Mode v1.1", DC_ISO_INVALID },
	{ "c89cb9b694f0f26ee07a6ee0a3633ba579e5fa12", "NTSC-U 1.00 Scrubbed # 1", DC_ISO_INVALID },
	{ "5ab1553a941307bb949020fd582b68aabebecb30", "NTSC-U 1.00", DC_ISO_INVALID },
	{ "5ecab83cd72c0ff515d750280f92713f19fa46f1", "NTSC-U 1.01", DC_ISO_INVALID },
	{ "d0a925866379c546ceb739eeb780d011383cb07c", "PAL", DC_ISO_INVALID },
	{ "fe23c91b63b0731ef727c13253b6a8c6757432ac", "NTSC-J 1.00", DC_ISO_INVALID },
	{ "f7ff7664b231042f2c0802041736fb9396a94b83", "NTSC-J 1.01", DC_ISO_INVALID },
	{ "c7c0866fbe6d7ebf3b9c4236f4f32f4c8f65b578", "Taikenban (demo)", DC_ISO_INVALID },
};

static void hex_of(const uint8_t *d, int n, char *out)
{
	static const char digits[] = "0123456789abcdef";
	int i;
	for (i = 0; i < n; i++) {
		out[i * 2] = digits[d[i] >> 4];
		out[i * 2 + 1] = digits[d[i] & 15];
	}
	out[n * 2] = '\0';
}

int dc_launcher_verdict(const uint8_t sha1[20], const char **name)
{
	char hex[41];
	unsigned i;
	hex_of(sha1, 20, hex);
	for (i = 0; i < sizeof(launcher_isos) / sizeof(launcher_isos[0]); i++)
		if (strcmp(hex, launcher_isos[i].sha1) == 0) {
			*name = launcher_isos[i].name;
			return launcher_isos[i].verdict;
		}
	*name = NULL;
	return DC_ISO_UNKNOWN;
}

void dc_hex(const uint8_t d[16], char out[33])
{
	hex_of(d, 16, out);
}

static int nibble(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return -1;
}

/* n bytes from exactly 2n lowercase hex digits, then `end`: 0, else -1. */
static int unhex_n(const char *t, uint8_t *d, int n, char end)
{
	int i;
	for (i = 0; i < 2 * n; i++)
		if (nibble(t[i]) < 0)
			return -1;
	if (t[2 * n] != end)
		return -1;
	for (i = 0; i < n; i++)
		d[i] = (uint8_t)(nibble(t[i * 2]) << 4 | nibble(t[i * 2 + 1]));
	return 0;
}

int dc_unhex(const char *t, uint8_t d[16])
{
	return unhex_n(t, d, 16, '\0');
}

int dc_known_desync(const uint8_t digest[16])
{
	char hex[33];
	unsigned i;
	dc_hex(digest, hex);
	for (i = 0; i < sizeof(known_desync) / sizeof(known_desync[0]); i++)
		if (strcmp(hex, known_desync[i]) == 0)
			return 1;
	return 0;
}

/* ---- the digest --------------------------------------------------------------------------- */

void dc_hash_begin(DcHash *h, uint32_t size)
{
	memset(h, 0, sizeof(*h));
	md5_init(&h->md5);
	sha1_init(&h->sha);
	h->size = size;
	h->state = DC_MORE;
}

int dc_hash_step(DcHash *h, dc_read_fn read, void *ctx, uint8_t *buf, uint32_t room)
{
	uint32_t want, got = 0;
	if (h->state != DC_MORE)
		return h->state;
	want = h->size - h->done;
	if (want > room)
		want = room;
	if (want == 0) {
		/* Every byte the file had when it was opened: is that its end? (Slippi hashes the
		 * whole file; one that grew while being read is not the file that was measured.) */
		if (read(ctx, buf, 1, &got) < 0)
			return h->state = DC_READ_ERROR;
		if (got)
			return h->state = DC_LONG;
		md5_finish(&h->md5, h->digest);
		sha1_finish(&h->sha, h->sha1);
		return h->state = DC_DONE;
	}
	if (read(ctx, buf, want, &got) < 0 || got > want)
		return h->state = DC_READ_ERROR;
	if (got == 0)
		return h->state = DC_SHORT;
	md5_append(&h->md5, buf, (int)got);
	sha1_append(&h->sha, buf, got);
	h->done += got;
	return DC_MORE;
}

/* ---- the cache ---------------------------------------------------------------------------- */

/* A record, one field a line, the last the CRC-32 of every byte before it (the file
 * /slippwii/disc-check.txt on the image's drive, slippwii.c):
 *
 *   slippwii disc check 2
 *   dev=sd
 *   path=/games/melee.iso
 *   size=1459978240
 *   cluster=4242
 *   time=5a21 8c3e
 *   volume=1951226 64
 *   md5=0e63d4223b01d9aba596259dc155a174
 *   sha1=d4e70c064cc714ba8400a849cf299dbd1aa326fc
 *   verdict=valid NTSC-U 1.02
 *   check=1a2b3c4d
 *
 * (the verdict: "valid NAME", "invalid NAME" or "unknown", the Launcher's for that SHA-1, for
 * whoever reads the card.) A record is only believed if it is byte for byte what
 * dc_cache_format writes for the file as it is now, with the digests it holds: nothing else in
 * it is read, nothing can be left out or added. (It is a file on the card: anyone can write one.
 * It cannot be told apart from ours, as Slippi Dolphin's own cache cannot; it only keeps old
 * digests from being taken for a changed file's.) Version 1 (/slippwii/disc-md5.txt, the MD5
 * alone, test builds of 12-12 to 12-14) is not read: its file needs the whole reading again for
 * the SHA-1, and is left for those builds. */
#define CACHE_HEAD "slippwii disc check 2\n"

static int format_body(const DcIdentity *id, const uint8_t md5[16], const uint8_t sha1[20], char *out, uint32_t room)
{
	char md5_hex[33], sha1_hex[41];
	const char *name;
	int n, verdict = dc_launcher_verdict(sha1, &name);
	if (strchr(id->path, '\n') || strchr(id->dev, '\n'))
		return -1;
	hex_of(md5, 16, md5_hex);
	hex_of(sha1, 20, sha1_hex);
	n = snprintf(out, room, CACHE_HEAD "dev=%s\npath=%s\nsize=%lu\ncluster=%lu\ntime=%04x %04x\nvolume=%lu %lu\n"
		     "md5=%s\nsha1=%s\nverdict=%s%s\n",
		     id->dev, id->path, (unsigned long)id->size, (unsigned long)id->cluster, (unsigned)id->fdate,
		     (unsigned)id->ftime, (unsigned long)id->vol_clusters, (unsigned long)id->vol_csize, md5_hex, sha1_hex,
		     verdict == DC_ISO_VALID ? "valid " : verdict == DC_ISO_INVALID ? "invalid " : "unknown",
		     name ? name : "");
	return n < 0 || (uint32_t)n >= room ? -1 : n;
}

int dc_cache_format(const DcIdentity *id, const uint8_t md5[16], const uint8_t sha1[20], char *out, uint32_t room)
{
	int n, m;
	n = format_body(id, md5, sha1, out, room);
	if (n < 0)
		return -1;
	m = snprintf(out + n, room - n, "check=%08lx\n",
		     (unsigned long)disc_handoff_crc32(0, (const unsigned char *)out, (unsigned)n));
	return m < 0 || (uint32_t)(n + m) >= room ? -1 : n + m;
}

int dc_cache_lookup(const char *text, uint32_t len, const DcIdentity *now, uint8_t md5[16], uint8_t sha1[20])
{
	char expect[DC_CACHE_MAX];
	const char *check_line, *md5_line, *sha1_line;
	uint8_t found_md5[16], found_sha1[20];
	unsigned long check;
	char tail;
	int n;
	/* Sound: the head, a check line last that matches what is before it, an md5 and a sha1 line. */
	if (len < sizeof(CACHE_HEAD) - 1 || len >= DC_CACHE_MAX || memchr(text, '\0', len) ||
	    memcmp(text, CACHE_HEAD, sizeof(CACHE_HEAD) - 1) != 0)
		return DC_CACHE_CORRUPT;
	memcpy(expect, text, len);
	expect[len] = '\0';
	if (len < 16 || expect[len - 1] != '\n')
		return DC_CACHE_CORRUPT;
	expect[len - 1] = '\0';
	check_line = strrchr(expect, '\n');
	if (!check_line || strncmp(check_line + 1, "check=", 6) != 0 || strlen(check_line + 7) != 8 ||
	    sscanf(check_line + 7, "%8lx%c", &check, &tail) != 1 ||
	    check != disc_handoff_crc32(0, (const unsigned char *)text, (unsigned)(check_line + 1 - expect)))
		return DC_CACHE_CORRUPT;
	md5_line = strstr(expect, "\nmd5=");
	sha1_line = strstr(expect, "\nsha1=");
	if (!md5_line || !sha1_line || unhex_n(md5_line + 5, found_md5, 16, '\n') < 0 ||
	    unhex_n(sha1_line + 6, found_sha1, 20, '\n') < 0)
		return DC_CACHE_CORRUPT;
	/* Bound to this file as it is now? */
	n = dc_cache_format(now, found_md5, found_sha1, expect, sizeof(expect));
	if (n < 0 || (uint32_t)n != len || memcmp(expect, text, len) != 0)
		return DC_CACHE_STALE;
	memcpy(md5, found_md5, 16);
	memcpy(sha1, found_sha1, 20);
	return DC_CACHE_MATCH;
}

/* ---- the kernel's block ------------------------------------------------------------- */

int dc_status_for(const uint8_t digest[16])
{
	return dc_known_desync(digest) ? DISC_HANDOFF_KNOWN_DESYNC : DISC_HANDOFF_OK;
}

void dc_handoff_encode(uint8_t b[64], int status, int format, int flags, const DcIdentity *id,
		       const char *game_path, uint32_t use_usb, const uint8_t digest[16], const uint8_t sha1[20])
{
	memset(b, 0, DISC_HANDOFF_SIZE);
	memcpy(b, "SWDH", 4);
	b[4] = DISC_HANDOFF_VERSION;
	b[5] = (uint8_t)status;
	b[6] = (uint8_t)format;
	b[7] = (uint8_t)flags;
	if (id) {
		disc_handoff_put32(b + 8, id->size);
		disc_handoff_put32(b + 12, id->cluster);
	}
	disc_handoff_put32(b + 16, disc_handoff_path_crc(game_path));
	disc_handoff_put32(b + 20, use_usb);
	if (digest && (status == DISC_HANDOFF_OK || status == DISC_HANDOFF_KNOWN_DESYNC)) {
		memcpy(b + 24, digest, 16);
		if (sha1) {
			const char *name;
			int v = dc_launcher_verdict(sha1, &name);
			b[40] = v == DC_ISO_VALID ? DISC_VERDICT_VALID : v == DC_ISO_INVALID ? DISC_VERDICT_INVALID :
				DISC_VERDICT_UNKNOWN;
		}
	}
	disc_handoff_put32(b + 60, disc_handoff_crc32(0, b, 60));
}
