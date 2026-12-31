/* so_disc.c: the loader's block about the disc, read against the boot, and Ranked's
 * prerequisites. The blocks are built here byte by byte, as DiscHandoff.h lays them out (the
 * loader's encoder is tested against the same layout by tools/test_disc_check.py). */
#include <string.h>
#include "so_config.h"
#include "so_disc.h"
#include "so_mm.h"
#include "test.h"

void test_disc(void);

static const char *const path = "/games/melee.iso";
static const u8 digest[16] = { 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef, 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef };
static const u8 desync[16] = { 0x8f, 0x4d, 0x23, 0x15, 0x2b, 0xe3, 0x13, 0x8b, 0x40, 0xe7, 0xe7, 0x5a, 0x84, 0x23, 0xda, 0x23 };

static void block(u8 b[64], int status, int format, int flags, u32 size, u32 cluster, const char *p, u32 usb, const u8 *d)
{
	memset(b, 0, 64);
	memcpy(b, "SWDH", 4);
	b[4] = 3;
	b[5] = (u8)status;
	b[6] = (u8)format;
	b[7] = (u8)flags;
	disc_handoff_put32(b + 8, size);
	disc_handoff_put32(b + 12, cluster);
	disc_handoff_put32(b + 16, disc_handoff_path_crc(p));
	disc_handoff_put32(b + 20, usb);
	if (d)
		memcpy(b + 24, d, 16);
	disc_handoff_put32(b + 60, disc_handoff_crc32(0, b, 60));
}

static void reseal(u8 b[64])
{
	disc_handoff_put32(b + 60, disc_handoff_crc32(0, b, 60));
}

static SoDiscBoot the_boot(void)
{
	SoDiscBoot boot;
	memset(&boot, 0, sizeof(boot));
	boot.game_path = path;
	boot.use_usb = 0;
	boot.iso_open = 1;
	boot.iso_size = 1459978240u;
	boot.iso_cluster = 4242;
	return boot;
}

static void test_crc(void)
{
	/* zlib's CRC-32: the check value of "123456789" */
	CHECK_INT(disc_handoff_crc32(0, (const u8 *)"123456789", 9), 0xCBF43926u);
	CHECK_INT(disc_handoff_path_crc(""), 0);
}

static void test_read(void)
{
	u8 b[64];
	SoDiscBoot boot = the_boot(), other;
	SoDisc d;
	char hex[33];
	int i;

	block(b, DISC_HANDOFF_OK, DISC_FORMAT_FILE, DISC_FLAG_FILES_READY, 1459978240u, 4242, path, 0, digest);
	CHECK_INT(so_disc_check(b, &boot, &d), DISC_HANDOFF_OK);
	CHECK(memcmp(d.digest, digest, 16) == 0 && d.flags == DISC_FLAG_FILES_READY && d.format == DISC_FORMAT_FILE);
	so_disc_hex(&d, hex);
	CHECK_STR(hex, "0123456789abcdef0123456789abcdef");

	block(b, DISC_HANDOFF_KNOWN_DESYNC, DISC_FORMAT_FILE, 0, 1459978240u, 4242, path, 0, desync);
	CHECK_INT(so_disc_check(b, &boot, &d), DISC_HANDOFF_KNOWN_DESYNC);
	so_disc_hex(&d, hex);
	CHECK_STR(hex, "8f4d23152be3138b40e7e75a8423da23");

	/* no digest unless computed */
	block(b, DISC_HANDOFF_NOT_COMPUTED, DISC_FORMAT_FILE, 0, 1459978240u, 4242, path, 0, NULL);
	CHECK_INT(so_disc_check(b, &boot, &d), DISC_HANDOFF_NOT_COMPUTED);
	so_disc_hex(&d, hex);
	CHECK_STR(hex, "");
	block(b, DISC_HANDOFF_NOT_COMPUTED, DISC_FORMAT_FILE, 0, 1459978240u, 4242, path, 0, digest);
	CHECK_INT(so_disc_check(b, &boot, &d), DISC_HANDOFF_NOT_COMPUTED);
	CHECK(d.digest[0] == 0);

	/* Every image file has a digest, as Slippi Dolphin hashes the file it boots as stored: a
	 * trimmed file, a CISO and a multi-game file too, bound to the file the kernel opened */
	other = boot;
	other.iso_size = 1459978240u - (64u << 20);
	block(b, DISC_HANDOFF_OK, DISC_FORMAT_SHRUNKEN, 0, other.iso_size, 4242, path, 0, digest);
	CHECK_INT(so_disc_check(b, &other, &d), DISC_HANDOFF_OK);
	CHECK(memcmp(d.digest, digest, 16) == 0 && d.format == DISC_FORMAT_SHRUNKEN);
	other = boot;
	other.iso_size = 812345344u;
	block(b, DISC_HANDOFF_KNOWN_DESYNC, DISC_FORMAT_CISO, 0, other.iso_size, 4242, path, 0, desync);
	CHECK_INT(so_disc_check(b, &other, &d), DISC_HANDOFF_KNOWN_DESYNC);
	so_disc_hex(&d, hex);
	CHECK_STR(hex, "8f4d23152be3138b40e7e75a8423da23");
	block(b, DISC_HANDOFF_NOT_COMPUTED, DISC_FORMAT_MULTI, 0, 1459978240u, 4242, path, 0, NULL);
	CHECK_INT(so_disc_check(b, &boot, &d), DISC_HANDOFF_NOT_COMPUTED);
	CHECK_INT(d.format, DISC_FORMAT_MULTI);

	/* No file to hash (an extracted game, the drive), or one that could not be read: no digest,
	 * whatever the kernel opened (treated as Dolphin's failed check: an empty isoHash) */
	block(b, DISC_HANDOFF_NO_FILE, DISC_FORMAT_FST, 0, 0, 0, "/games/GALE01/", 0, NULL);
	other = boot;
	other.game_path = "/games/GALE01/";
	other.iso_open = 0;
	CHECK_INT(so_disc_check(b, &other, &d), DISC_HANDOFF_NO_FILE);
	CHECK_INT(d.format, DISC_FORMAT_FST);
	so_disc_hex(&d, hex);
	CHECK_STR(hex, "");
	block(b, DISC_HANDOFF_NO_FILE, DISC_FORMAT_DRIVE, 0, 0, 0, "di", 0, digest);
	other.game_path = "di";
	CHECK_INT(so_disc_check(b, &other, &d), DISC_HANDOFF_NO_FILE);
	CHECK(d.digest[0] == 0);
	so_disc_hex(&d, hex);
	CHECK_STR(hex, "");
	block(b, DISC_HANDOFF_UNREADABLE, DISC_FORMAT_UNKNOWN, 0, 0, 0, path, 0, NULL);
	CHECK_INT(so_disc_check(b, &boot, &d), DISC_HANDOFF_UNREADABLE);
	so_disc_hex(&d, hex);
	CHECK_STR(hex, "");
	block(b, DISC_HANDOFF_WRONG_GAME, DISC_FORMAT_FILE, 0, 0, 0, path, 0, NULL);
	CHECK_INT(so_disc_check(b, &boot, &d), DISC_HANDOFF_WRONG_GAME);

	/* not this boot's file */
	block(b, DISC_HANDOFF_OK, DISC_FORMAT_FILE, 0, 1459978240u, 4242, path, 0, digest);
#define STALE_IF(change) do { other = boot; change; memset(&d, 0x55, sizeof(d)); \
		CHECK_INT(so_disc_check(b, &other, &d), SO_DISC_STALE); CHECK(d.digest[0] == 0); } while (0)
	STALE_IF(other.game_path = "/games/melee2.iso");
	STALE_IF(other.game_path = "/games/Melee.iso");
	STALE_IF(other.use_usb = 1);
	STALE_IF(other.iso_size = 1459978240u - 32768);
	STALE_IF(other.iso_cluster = 4243);
	STALE_IF(other.iso_open = 0);
	/* a digest, or "not computed", for what has no file to hash */
	block(b, DISC_HANDOFF_OK, DISC_FORMAT_FST, 0, 1459978240u, 4242, path, 0, digest);
	CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_STALE);
	block(b, DISC_HANDOFF_NOT_COMPUTED, DISC_FORMAT_DRIVE, 0, 1459978240u, 4242, path, 0, NULL);
	CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_STALE);

	/* not a block: nothing written, junk, damaged, another version, out of range */
	memset(b, 0, 64);
	CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_INVALID);
	for (i = 0; i < 64; i++)
		b[i] = (u8)(i * 37 + 11);
	CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_INVALID);
	for (i = 0; i < 64; i++) {
		block(b, DISC_HANDOFF_OK, DISC_FORMAT_FILE, 0, 1459978240u, 4242, path, 0, digest);
		b[i] ^= 0x10;
		CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_INVALID);
	}
	block(b, DISC_HANDOFF_OK, DISC_FORMAT_FILE, 0, 1459978240u, 4242, path, 0, digest);
	b[4] = 2;	/* (the version with Ranked's storage on the card, and the one before it) */
	reseal(b);
	CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_INVALID);
	b[4] = 1;
	reseal(b);
	CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_INVALID);
	block(b, DISC_HANDOFF_STATUS_COUNT, DISC_FORMAT_FILE, 0, 1459978240u, 4242, path, 0, NULL);
	CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_INVALID);
	block(b, DISC_HANDOFF_NONE, DISC_FORMAT_FILE, 0, 1459978240u, 4242, path, 0, NULL);
	CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_INVALID);
	block(b, DISC_HANDOFF_OK, DISC_FORMAT_COUNT, 0, 1459978240u, 4242, path, 0, digest);
	CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_INVALID);
	block(b, DISC_HANDOFF_OK, DISC_FORMAT_FILE, 0, 1459978240u, 4242, path, 0, digest);
	b[50] = 1;
	reseal(b);
	CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_INVALID);
}

/* ---- the prerequisites ---------------------------------------------------------- */

static const char *missing;

static u32 sizes(const char *name)
{
	return missing && strcmp(name, missing) == 0 ? 0 : 1000;
}

static SoRankedPrereq ready(const SoDisc *disc)
{
	SoRankedPrereq p;
	memset(&p, 0, sizeof(p));
	p.disc = disc;
	p.file_size = sizes;
	p.codeset_len = 0x9000;
	p.rollback = 1;
	p.scratch_free = 1;
	return p;
}

static void test_prereq(void)
{
	SoDisc d;
	SoRankedPrereq p;
	int i;
	memset(&d, 0, sizeof(d));
	d.status = DISC_HANDOFF_OK;
	d.format = DISC_FORMAT_FILE;
	d.flags = DISC_FLAG_FILES_READY;
	memcpy(d.digest, digest, 16);
	p = ready(&d);
	missing = NULL;
	CHECK_INT(so_ranked_prereq(&p), SO_PREREQ_OK);

	/* the disc, first */
#define DISC_IS(st, reason) do { SoDisc e = d; e.status = (st); p = ready(&e); CHECK_INT(so_ranked_prereq(&p), reason); } while (0)
	DISC_IS(DISC_HANDOFF_KNOWN_DESYNC, SO_PREREQ_DISC_KNOWN_DESYNC);
	DISC_IS(DISC_HANDOFF_NOT_COMPUTED, SO_PREREQ_DISC_NOT_VERIFIED);
	DISC_IS(DISC_HANDOFF_WRONG_GAME, SO_PREREQ_DISC_WRONG_GAME);
	/* a file that could not be read: allowed with no digest, as Slippi Dolphin searches after its
	 * check fails (result 3) and reports an empty isoHash; no file to hash is treated the same */
	DISC_IS(DISC_HANDOFF_NO_FILE, SO_PREREQ_OK);
	DISC_IS(DISC_HANDOFF_UNREADABLE, SO_PREREQ_OK);
	DISC_IS(DISC_HANDOFF_NONE, SO_PREREQ_DISC_NO_CHECK);
	DISC_IS(SO_DISC_INVALID, SO_PREREQ_DISC_NO_CHECK);
	DISC_IS(SO_DISC_STALE, SO_PREREQ_DISC_NO_CHECK);
	DISC_IS(99, SO_PREREQ_DISC_NO_CHECK);
	p = ready(NULL);
	CHECK_INT(so_ranked_prereq(&p), SO_PREREQ_DISC_NO_CHECK);

	/* then Slippi's files and codes, then rollback */
	p = ready(&d);
	d.flags = 0;
	CHECK_INT(so_ranked_prereq(&p), SO_PREREQ_FILES_NOT_READY);
	d.flags = DISC_FLAG_FILES_READY;
	for (i = 0; i < so_ranked_file_count; i++) {
		missing = so_ranked_files[i];
		CHECK_INT(so_ranked_prereq(&p), SO_PREREQ_FILE_MISSING);
	}
	missing = NULL;
	p.file_size = NULL;
	CHECK_INT(so_ranked_prereq(&p), SO_PREREQ_FILE_MISSING);
	p = ready(&d);
	p.test_files = 1;
	CHECK_INT(so_ranked_prereq(&p), SO_PREREQ_TEST_FILES);
	p = ready(&d);
	p.codeset_len = 0;
	CHECK_INT(so_ranked_prereq(&p), SO_PREREQ_NO_CODESET);
	p = ready(&d);
	p.scratch_free = 0;
	CHECK_INT(so_ranked_prereq(&p), SO_PREREQ_NO_ROLLBACK);
	p = ready(&d);
	p.rollback = 0;
	CHECK_INT(so_ranked_prereq(&p), SO_PREREQ_NO_ROLLBACK);

	/* every reason has a short text */
	for (i = 0; i < SO_PREREQ_COUNT; i++)
		CHECK(strlen(so_ranked_prereq_text(i)) > 0 && strlen(so_ranked_prereq_text(i)) <= 64);
	CHECK_STR(so_ranked_prereq_text(SO_PREREQ_COUNT), "Not ready");
	CHECK_STR(so_ranked_prereq_text(-1), "Not ready");
	CHECK_STR(so_ranked_prereq_text(SO_PREREQ_DISC_KNOWN_DESYNC), "Cannot queue for this mode with a modded ISO known to desync");

	/* Slippi Dolphin's refusal of an image known to desync: its fixed-rules modes only */
	{
		SoDisc e = d;
		e.status = DISC_HANDOFF_KNOWN_DESYNC;
		CHECK_STR(so_disc_search_refusal(&e, SO_MODE_UNRANKED), "Cannot queue for this mode with a modded ISO known to desync");
		CHECK(so_disc_search_refusal(&e, SO_MODE_RANKED) != NULL && so_disc_search_refusal(&e, SO_MODE_PARTY) != NULL);
		CHECK(so_disc_search_refusal(&e, SO_MODE_DIRECT) == NULL && so_disc_search_refusal(&e, SO_MODE_TEAMS) == NULL);
		for (i = 0; i < 4; i++) {
			static const int others[] = { DISC_HANDOFF_OK, DISC_HANDOFF_NOT_COMPUTED, DISC_HANDOFF_NO_FILE, SO_DISC_INVALID };
			e.status = others[i];
			CHECK(so_disc_search_refusal(&e, SO_MODE_UNRANKED) == NULL);	/* (a skipped check: the other modes search) */
		}
		CHECK(so_disc_search_refusal(NULL, SO_MODE_UNRANKED) == NULL);
	}
#if SO_SLIPPI_NEXT
	CHECK_STR(so_ranked_files[so_ranked_file_count - 1], "SlippiCSS_gui.dat");
#endif
}

/* A block as the loader's encoder writes it (loader/tests/host/disc_check_main.c checks it makes
 * exactly these bytes): status OK, a 1:1 file, files ready, 4242, /games/melee.iso, the SD card. */
static void test_golden(void)
{
	static const char hex[] = "5357444803020101570580000000109233154814000000000123456789abcdef0123456789abcdef00000000000000000000000000000000000000007fa747e7";
	u8 b[64];
	SoDiscBoot boot = the_boot();
	SoDisc d;
	char digest_hex[33];
	int i;
	for (i = 0; i < 64; i++) {
		unsigned v;
		sscanf(hex + i * 2, "%2x", &v);
		b[i] = (u8)v;
	}
	CHECK_INT(so_disc_check(b, &boot, &d), DISC_HANDOFF_OK);
	CHECK_INT(d.flags, DISC_FLAG_FILES_READY);
	so_disc_hex(&d, digest_hex);
	CHECK_STR(digest_hex, "0123456789abcdef0123456789abcdef");
}

/* host_platform.c's block and boot, read once */
extern u8 host_disc_block[DISC_HANDOFF_SIZE];
extern SoDiscBoot host_disc_boot;

static void test_current(void)
{
	const SoDisc *d;
	block(host_disc_block, DISC_HANDOFF_OK, DISC_FORMAT_FILE, DISC_FLAG_FILES_READY, 1459978240u, 4242, path, 0, digest);
	host_disc_boot = the_boot();
	d = so_disc_current();
	CHECK_INT(d->status, DISC_HANDOFF_OK);
	memset(host_disc_block, 0, sizeof(host_disc_block));
	CHECK(so_disc_current() == d && d->status == DISC_HANDOFF_OK);	/* kept */
}

/* The admission's line (so_disc_say): the status, the format, whether isoHash carries the MD5; never the digest */
static void test_say(void)
{
	SoDisc d;
	char out[96];
	memset(&d, 0, sizeof(d));
	d.status = DISC_HANDOFF_OK;
	d.format = DISC_FORMAT_FILE;
	memset(d.digest, 0xAB, sizeof(d.digest));
	so_disc_say(&d, out, sizeof(out));
	CHECK_STR(out, "checked, an image file; isoHash the image's MD5");
	CHECK(!strstr(out, "abab") && !strstr(out, "ABAB"));
	d.status = DISC_HANDOFF_NO_FILE;
	d.format = DISC_FORMAT_FST;
	so_disc_say(&d, out, sizeof(out));
	CHECK_STR(out, "no image file, an extracted game; isoHash empty");
	d.status = DISC_HANDOFF_UNREADABLE;
	d.format = DISC_FORMAT_CISO;
	so_disc_say(&d, out, sizeof(out));
	CHECK_STR(out, "unreadable, a CISO file; isoHash empty");
	d.status = SO_DISC_STALE;
	so_disc_say(&d, out, sizeof(out));
	CHECK_STR(out, "another file's check, a CISO file; isoHash empty");
	d.status = SO_DISC_INVALID;
	d.format = 99;
	so_disc_say(&d, out, sizeof(out));
	CHECK_STR(out, "no check (a damaged block), unknown; isoHash empty");
	so_disc_say(NULL, out, sizeof(out));
	CHECK_STR(out, "no check (a damaged block), unknown; isoHash empty");
	/* (a report's: the Launcher's verdict, from the block, and the digest's first digits only) */
	{
		u8 b[64];
		SoDiscBoot boot = the_boot();
		char said[128];
		so_disc_report(&d, said, sizeof(said));
		CHECK_STR(said, "no check (a damaged block), unknown");
		block(b, DISC_HANDOFF_OK, DISC_FORMAT_FILE, 0, 1459978240u, 4242, path, 0, digest);
		b[40] = DISC_VERDICT_UNKNOWN;
		reseal(b);
		CHECK_INT(so_disc_check(b, &boot, &d), DISC_HANDOFF_OK);
		so_disc_report(&d, said, sizeof(said));
		CHECK(strstr(said, "checked, an image file, not on the Slippi Launcher's list (modified, damaged or trimmed); MD5 ") == said);
		CHECK_INT(strlen(strstr(said, "MD5 ")), 12);
		b[40] = DISC_VERDICT_VALID;
		reseal(b);
		CHECK_INT(so_disc_check(b, &boot, &d), DISC_HANDOFF_OK);
		so_disc_report(&d, said, sizeof(said));
		CHECK(strstr(said, "a known good NTSC 1.02; MD5 ") != NULL);
		b[40] = DISC_VERDICT_COUNT;
		reseal(b);
		CHECK_INT(so_disc_check(b, &boot, &d), SO_DISC_INVALID);
	}
}

void test_disc(void)
{
	RUN(test_crc);
	RUN(test_read);
	RUN(test_golden);
	RUN(test_prereq);
	RUN(test_say);
	RUN(test_current);
}
