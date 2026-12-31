/* The disc check (disc_check.c and its part of slippwii.c) on a PC: tools/test_disc_check.py.
 *
 *   selftest                       the pure parts' own checks
 *   desync HEX                     1 if HEX is on Slippi's list, 0 if not, -1 if not a digest
 *   verdict SHA1                   the Launcher's verdict on a SHA-1 (40 hex digits) and its name
 *   md5 FILE SIZE [ROOM [FAIL_AT [LIAR]]]
 *                                  the digests of FILE (MD5, then SHA-1), read ROOM bytes at a time
 *                                  as if it had SIZE bytes; FAIL_AT: the read reaching that offset
 *                                  fails; LIAR: a read says it gave more than it was asked for.
 *                                  Prints the result.
 *   remember DEV:PATH [SCLUST]     Game Info's "Verify MD5" (ShowGameInfo.c): the identity at open,
 *                                  the whole file hashed, then SlippWii_RememberDisc; SCLUST: the
 *                                  file seems to move between the two.
 *   boot GAMEPATH [CMD [SHIFT]]    SlippWii_Prepare, as main.c calls it (prints HANDOFF); $SW_TEST:
 *                                  with the test argument (SlippWiiHashDiscTest)
 *
 * The card is $SW_SD (and $SW_USB), the game's drive $SW_GAME_DEV, as loader_stubs.h says.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "loader_stubs.h"
#include "slippwii.h"
#include "disc_check.h"
#include "../../../common/include/DiscHandoff.h"

extern FATFS *devices[2];	/* (loader_stubs.c, with ncfg) */
static FATFS volume;

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---- a file in memory, with faults ---------------------------------------------------- */

typedef struct {
	const uint8_t *data;
	uint32_t len, pos;
	uint32_t fail_at;	/* ~0: never */
	int liar;
} Mem;

static int mem_read(void *ctx, uint8_t *buf, uint32_t want, uint32_t *got)
{
	Mem *m = ctx;
	uint32_t n = m->len - m->pos < want ? m->len - m->pos : want;
	*got = 0;
	if (m->fail_at != ~0u && m->pos + (n ? n : 1) > m->fail_at)	/* (a read at the end too) */
		return -1;
	memcpy(buf, m->data + m->pos, n);
	m->pos += n;
	*got = n + (m->liar && n ? 1 : 0);
	return 0;
}

static int hash_mem(const uint8_t *data, uint32_t len, uint32_t size, uint32_t room, uint32_t fail_at, int liar, DcHash *h)
{
	Mem m = { data, len, 0, fail_at, liar };
	uint8_t *buf = malloc(room + 1);
	int res;
	dc_hash_begin(h, size);
	while ((res = dc_hash_step(h, mem_read, &m, buf, room)) == DC_MORE)
		;
	free(buf);
	return res;
}

static DcIdentity sample_id(void)
{
	DcIdentity id;
	memset(&id, 0, sizeof(id));
	strcpy(id.dev, "sd");
	strcpy(id.path, "/games/melee.iso");
	id.size = DC_FULL_SIZE;
	id.cluster = 4242;
	id.fdate = 0x5a21;
	id.ftime = 0x8c3e;
	id.vol_clusters = 1951226;
	id.vol_csize = 64;
	return id;
}

static void selftest(void)
{
	uint8_t h[0x20], d[16], got[16], s1[20], got1[20];
	char hex[33], rec[DC_CACHE_MAX], bad[DC_CACHE_MAX];
	DcIdentity id = sample_id(), other;
	DcHash hash;
	uint8_t data[300], block[64];
	int n, i;

	/* the header */
	memset(h, 0, sizeof(h));
	memcpy(h, "GALE01", 6);
	h[7] = 2;
	h[0x1C] = 0xC2; h[0x1D] = 0x33; h[0x1E] = 0x9F; h[0x1F] = 0x3D;
	CHECK(dc_header_is_melee_102(h, 0x20));
	CHECK(!dc_header_is_melee_102(h, 0x1F));
	h[7] = 1; CHECK(!dc_header_is_melee_102(h, 0x20)); h[7] = 2;
	h[6] = 1; CHECK(!dc_header_is_melee_102(h, 0x20)); h[6] = 0;
	h[3] = 'J'; CHECK(!dc_header_is_melee_102(h, 0x20)); h[3] = 'E';
	h[0x1F] = 0; CHECK(!dc_header_is_melee_102(h, 0x20)); h[0x1F] = 0x3D;
	CHECK(dc_header_is_melee_102(h, 0x20));

	/* the file Game Info hashed: Melee 1.02 as a plain image, a CISO (its first block present),
	 * or a multi-game file (which games it holds is not read) */
	{
		static uint8_t f[DC_HEAD_READ];
		memset(f, 0, sizeof(f));
		memcpy(f, h, 0x20);
		CHECK(dc_file_holds_melee_102(f, 0x20));
		CHECK(!dc_file_holds_melee_102(f, 0x1F));
		memset(f, 0, sizeof(f));
		memcpy(f, "CISO", 4);
		f[6] = 0x20;	/* 2 MiB blocks, little-endian */
		f[8] = 1;
		memcpy(f + 0x8000, h, 0x20);
		CHECK(dc_file_holds_melee_102(f, DC_HEAD_READ));
		CHECK(!dc_file_holds_melee_102(f, DC_HEAD_READ - 1));
		f[8] = 0;	/* no first block: what is stored first is another block */
		CHECK(!dc_file_holds_melee_102(f, DC_HEAD_READ));
		f[8] = 1;
		f[0x8007] = 1;	/* revision 1 */
		CHECK(!dc_file_holds_melee_102(f, DC_HEAD_READ));
		memset(f, 0, sizeof(f));
		memcpy(f, "COBRAM", 6);
		CHECK(dc_file_holds_melee_102(f, 6) && dc_is_multi_game((const char *)f));
		memcpy(f, "GCOPDV", 6);
		CHECK(dc_is_multi_game((const char *)f));
		memcpy(f, "GCO5DV", 6);
		CHECK(dc_is_multi_game((const char *)f));
		memcpy(f, "GCOPDX", 6);
		CHECK(!dc_is_multi_game((const char *)f) && !dc_file_holds_melee_102(f, 6));
		memcpy(f, "GALE01", 6);
		CHECK(!dc_is_multi_game((const char *)f));
	}

	/* hex */
	CHECK(dc_unhex("0123456789abcdef0123456789abcdef", d) == 0 && d[0] == 0x01 && d[15] == 0xef);
	dc_hex(d, hex);
	CHECK(strcmp(hex, "0123456789abcdef0123456789abcdef") == 0);
	CHECK(dc_unhex("0123456789ABCDEF0123456789abcdef", d) < 0);
	CHECK(dc_unhex("0123456789abcdef0123456789abcde", d) < 0);
	CHECK(dc_unhex("0123456789abcdef0123456789abcdef0", d) < 0);
	CHECK(dc_unhex("0123456789abcdef0123456789abcdeg", d) < 0);

	/* the digest: a piece at a time, then stays where it ended */
	for (i = 0; i < (int)sizeof(data); i++)
		data[i] = (uint8_t)(i * 7 + 3);
	CHECK(hash_mem(data, 300, 300, 64, ~0u, 0, &hash) == DC_DONE && hash.done == 300);
	memcpy(got, hash.digest, 16);
	CHECK(hash_mem(data, 300, 300, 1, ~0u, 0, &hash) == DC_DONE && memcmp(got, hash.digest, 16) == 0);
	CHECK(hash_mem(data, 300, 300, 299, ~0u, 0, &hash) == DC_DONE && memcmp(got, hash.digest, 16) == 0);
	CHECK(hash_mem(data, 300, 301, 64, ~0u, 0, &hash) == DC_SHORT);
	CHECK(hash_mem(data, 300, 299, 64, ~0u, 0, &hash) == DC_LONG);
	CHECK(hash_mem(data, 300, 300, 64, 0, 0, &hash) == DC_READ_ERROR);
	CHECK(hash_mem(data, 300, 300, 64, 299, 0, &hash) == DC_READ_ERROR);
	CHECK(hash_mem(data, 300, 300, 64, 300, 0, &hash) == DC_READ_ERROR);	/* (the probe for the end) */
	CHECK(hash_mem(data, 300, 300, 64, ~0u, 1, &hash) == DC_READ_ERROR);
	{
		Mem m = { data, 300, 0, ~0u, 0 };
		uint8_t buf[64];
		dc_hash_begin(&hash, 300);
		CHECK(dc_hash_step(&hash, mem_read, &m, buf, 64) == DC_MORE);
		m.fail_at = 0;
		CHECK(dc_hash_step(&hash, mem_read, &m, buf, 64) == DC_READ_ERROR);
		m.fail_at = ~0u;
		CHECK(dc_hash_step(&hash, mem_read, &m, buf, 64) == DC_READ_ERROR);	/* sticks */
		for (i = 0; i < 16; i++)
			CHECK(hash.digest[i] == 0);
	}

	/* SHA-1: FIPS 180's examples, and the bit count's carry */
	{
		static const struct { const char *text, *hex; } v[] = {
			{ "", "da39a3ee5e6b4b0d3255bfef95601890afd80709" },
			{ "abc", "a9993e364706816aba3e25717850c26c9cd0d89d" },
			{ "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
			  "84983e441c3bd26ebaae4aa1f95129e5e54670f1" },
		};
		Sha1 sh;
		char out[41];
		for (i = 0; i < 3; i++) {
			sha1_init(&sh);
			sha1_append(&sh, (const uint8_t *)v[i].text, (uint32_t)strlen(v[i].text));
			sha1_finish(&sh, s1);
			for (n = 0; n < 20; n++)
				snprintf(out + n * 2, 3, "%02x", s1[n]);
			CHECK(strcmp(out, v[i].hex) == 0);
		}
		sha1_init(&sh);
		sh.lo = 0xFFFFFFC0u;	/* 2^32 - 64 bytes so far: the next block carries into `hi` */
		sha1_append(&sh, (const uint8_t *)v[1].text, 3);
		sha1_append(&sh, s1, 64);
		CHECK(sh.hi == 1 && sh.lo == 3);
	}

	/* the Launcher's table */
	{
		const char *name = "x";
		uint8_t k[20];
		static const uint8_t valid[20] = { 0xd4, 0xe7, 0x0c, 0x06, 0x4c, 0xc7, 0x14, 0xba, 0x84, 0x00,
						   0xa8, 0x49, 0xcf, 0x29, 0x9d, 0xbd, 0x1a, 0xa3, 0x26, 0xfc };
		CHECK(dc_launcher_verdict(valid, &name) == DC_ISO_VALID && strcmp(name, "NTSC-U 1.02") == 0);
		memcpy(k, valid, 20);
		k[19] ^= 1;
		CHECK(dc_launcher_verdict(k, &name) == DC_ISO_UNKNOWN && name == NULL);
	}

	/* the cache: a record matches its file as it was, and nothing else */
	dc_unhex("0123456789abcdef0123456789abcdef", d);
	for (i = 0; i < 20; i++)
		s1[i] = (uint8_t)(0x10 + i);
	n = dc_cache_format(&id, d, s1, rec, sizeof(rec));
	CHECK(n > 0);
	memset(got, 0, 16);
	CHECK(dc_cache_lookup(rec, (uint32_t)n, &id, got, got1) == DC_CACHE_MATCH && memcmp(got, d, 16) == 0 &&
	      memcmp(got1, s1, 20) == 0);
#define STALE_IF(field_change) do { other = id; field_change; memset(got, 0xAA, 16); \
		CHECK(dc_cache_lookup(rec, (uint32_t)n, &other, got, got1) == DC_CACHE_STALE && got[0] == 0xAA); } while (0)
	STALE_IF(other.size--);
	STALE_IF(other.cluster++);
	STALE_IF(other.fdate++);
	STALE_IF(other.ftime++);
	STALE_IF(other.vol_clusters++);
	STALE_IF(other.vol_csize = 32);
	STALE_IF(strcpy(other.dev, "usb"));
	STALE_IF(strcpy(other.path, "/games/Melee.iso"));
	STALE_IF(strcpy(other.path, "/games/melee.iso2"));
	/* damaged: any byte changed, cut short, a line added, an empty or binary file */
	for (i = 0; i < n; i++) {
		memcpy(bad, rec, n);
		bad[i] ^= 0x01;
		CHECK(dc_cache_lookup(bad, (uint32_t)n, &id, got, got1) != DC_CACHE_MATCH);
	}
	for (i = 0; i < n; i++)
		CHECK(dc_cache_lookup(rec, (uint32_t)i, &id, got, got1) == DC_CACHE_CORRUPT);
	memcpy(bad, rec, n);
	memcpy(bad + n, "x=1\n", 4);
	CHECK(dc_cache_lookup(bad, (uint32_t)n + 4, &id, got, got1) == DC_CACHE_CORRUPT);
	memcpy(bad, rec, n);
	bad[5] = '\0';
	CHECK(dc_cache_lookup(bad, (uint32_t)n, &id, got, got1) == DC_CACHE_CORRUPT);
	CHECK(dc_cache_lookup("", 0, &id, got, got1) == DC_CACHE_CORRUPT);
	/* a path the record cannot hold */
	other = id;
	strcpy(other.path, "/games/a\nb.iso");
	CHECK(dc_cache_format(&other, d, s1, rec, sizeof(rec)) < 0);
	CHECK(dc_cache_format(&id, d, s1, rec, 40) < 0);
	/* the longest path fits */
	other = id;
	memset(other.path, 'p', 255);
	other.path[0] = '/';
	other.path[255] = '\0';
	n = dc_cache_format(&other, d, s1, rec, sizeof(rec));
	CHECK(n > 0 && dc_cache_lookup(rec, (uint32_t)n, &other, got, got1) == DC_CACHE_MATCH);

	/* the kernel's block */
	dc_unhex("8f4d23152be3138b40e7e75a8423da23", d);
	CHECK(dc_known_desync(d) && dc_status_for(d) == DISC_HANDOFF_KNOWN_DESYNC);
	d[15] ^= 1;
	CHECK(!dc_known_desync(d) && dc_status_for(d) == DISC_HANDOFF_OK);
	dc_handoff_encode(block, DISC_HANDOFF_NOT_COMPUTED, DISC_FORMAT_FILE, 0, &id, "/games/melee.iso", 0, d, NULL);
	CHECK(memcmp(block, "SWDH", 4) == 0 && block[4] == 3 && block[5] == DISC_HANDOFF_NOT_COMPUTED);
	for (i = 24; i < 60; i++)
		CHECK(block[i] == 0);	/* no digest unless one was computed */
	CHECK(disc_handoff_get32(block + 60) == disc_handoff_crc32(0, block, 60));
	CHECK(disc_handoff_get32(block + 8) == DC_FULL_SIZE && disc_handoff_get32(block + 12) == 4242);
	dc_handoff_encode(block, DISC_HANDOFF_OK, DISC_FORMAT_FILE, DISC_FLAG_FILES_READY, &id, "/games/melee.iso", 1, d, NULL);
	CHECK(block[40] == DISC_VERDICT_NONE);
	CHECK(memcmp(block + 24, d, 16) == 0 && block[7] == DISC_FLAG_FILES_READY && disc_handoff_get32(block + 20) == 1);
	dc_handoff_encode(block, DISC_HANDOFF_OK, DISC_FORMAT_CISO, 0, &id, "/games/melee.ciso", 0, d, NULL);
	CHECK(memcmp(block + 24, d, 16) == 0 && block[6] == DISC_FORMAT_CISO);	/* a CISO's own digest */
	dc_handoff_encode(block, DISC_HANDOFF_NO_FILE, DISC_FORMAT_FST, 0, NULL, "/games/GALE01/", 0, d, NULL);
	for (i = 8; i < 16; i++)
		CHECK(block[i] == 0);
	for (i = 24; i < 60; i++)
		CHECK(block[i] == 0);	/* no file, no digest */
	/* the same bytes as the kernel's test reads (tests/test_disc.c, test_golden) */
	{
		static const char golden[] = "5357444803020101570580000000109233154814000000000123456789abcdef0123456789abcdef00000000000000000000000000000000000000007fa747e7";
		char out[129];
		dc_unhex("0123456789abcdef0123456789abcdef", d);
		dc_handoff_encode(block, DISC_HANDOFF_OK, DISC_FORMAT_FILE, DISC_FLAG_FILES_READY, &id, "/games/melee.iso", 0, d, NULL);
		for (i = 0; i < 64; i++)
			snprintf(out + i * 2, 3, "%02x", block[i]);
		CHECK(strcmp(out, golden) == 0);
	}

	printf("selftest: %d checks, %d failed\n", checks, failures);
}

/* ---- the file on the PC's disk -------------------------------------------------- */

static int file_read(void *ctx, uint8_t *buf, uint32_t want, uint32_t *got)
{
	FIL *f = ctx;
	UINT n = 0;
	FRESULT r = f_read(f, buf, want, &n);
	*got = n;
	return r == FR_OK && !ferror(f->fp) ? 0 : -1;
}

typedef struct {
	FIL *f;
	uint32_t pos, fail_at;
	int liar;
} Faulty;

static int faulty_read(void *ctx, uint8_t *buf, uint32_t want, uint32_t *got)
{
	Faulty *x = ctx;
	if (x->fail_at != ~0u && x->pos + want > x->fail_at) {
		*got = 0;
		return -1;
	}
	if (file_read(x->f, buf, want, got) < 0)
		return -1;
	x->pos += *got;
	if (x->liar && *got)
		(*got)++;
	return 0;
}

static const char *result_name(int r)
{
	return r == DC_DONE ? "done" : r == DC_READ_ERROR ? "read-error" : r == DC_SHORT ? "short" : r == DC_LONG ? "long" : "?";
}

static int md5_file(int argc, char **argv)
{
	FIL f;
	DcHash h;
	char hex[33], sha[41];
	uint32_t room = argc > 4 ? (uint32_t)strtoul(argv[4], NULL, 0) : 1024 * 1024;
	Faulty x;
	uint8_t *buf = malloc(room);
	int res;
	if (argc < 4 || !buf || f_open_char(&f, argv[2], FA_READ | FA_OPEN_EXISTING) != FR_OK)
		return 2;
	x.f = &f;
	x.pos = 0;
	x.fail_at = argc > 5 ? (uint32_t)strtoul(argv[5], NULL, 0) : ~0u;
	x.liar = argc > 6 && atoi(argv[6]);
	dc_hash_begin(&h, (uint32_t)strtoul(argv[3], NULL, 0));
	while ((res = dc_hash_step(&h, faulty_read, &x, buf, room)) == DC_MORE)
		;
	f_close(&f);
	free(buf);
	if (res == DC_DONE) {
		dc_hex(h.digest, hex);
		for (res = 0; res < 20; res++)
			snprintf(sha + res * 2, 3, "%02x", h.sha1[res]);
		printf("MD5 done %s %s %lu\n", hex, sha, (unsigned long)h.done);
	} else {
		printf("MD5 %s\n", result_name(res));
	}
	return 0;
}

/* As ShowGameInfo.c does it: the identity at open, a megabyte at a time, remember. */
static int remember(int argc, char **argv)
{
	FIL f;
	DcIdentity id;
	DcHash h;
	int id_ok, res;
	uint8_t *buf = malloc(1024 * 1024);
	if (f_open_char(&f, argv[2], FA_READ | FA_OPEN_EXISTING) != FR_OK)
		return 2;
	id_ok = SlippWii_DiscIdentity(argv[2], &f, &id) == 0;
	dc_hash_begin(&h, (uint32_t)f_size(&f));
	while ((res = dc_hash_step(&h, file_read, &f, buf, 1024 * 1024)) == DC_MORE)
		;
	f_close(&f);
	free(buf);
	printf("REMEMBER %s identity=%d\n", result_name(res), id_ok);
	if (argc > 3) {
		static char env[32];
		snprintf(env, sizeof(env), "SW_SCLUST=%s", argv[3]);
		putenv(env);
	}
	if (res == DC_DONE && id_ok)
		SlippWii_RememberDisc(argv[2], &id, h.digest, h.sha1);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "selftest")) {
		selftest();
		return failures ? 1 : 0;
	}
	if (argc > 2 && !strcmp(argv[1], "desync")) {
		uint8_t d[16];
		printf("%d\n", dc_unhex(argv[2], d) < 0 ? -1 : dc_known_desync(d));
		return 0;
	}
	if (argc > 2 && !strcmp(argv[1], "verdict")) {
		uint8_t k[20];
		const char *name;
		int i, v;
		for (i = 0; i < 20 && sscanf(argv[2] + i * 2, "%2hhx", &k[i]) == 1; i++)
			;
		if (i < 20 || strlen(argv[2]) != 40)
			return 2;
		v = dc_launcher_verdict(k, &name);
		printf("%s %s\n", v == DC_ISO_VALID ? "valid" : v == DC_ISO_INVALID ? "invalid" : "unknown", name ? name : "-");
		return 0;
	}
	volume.csize = 64;
	volume.n_fatent = getenv("SW_VOL_CLUSTERS") ? (DWORD)strtoul(getenv("SW_VOL_CLUSTERS"), NULL, 0) : 1000000;
	if (getenv("SW_SD"))
		devices[DEV_SD] = &volume;
	if (getenv("SW_USB"))
		devices[DEV_USB] = &volume;
	if (argc > 3 && !strcmp(argv[1], "md5"))
		return md5_file(argc, argv);
	if (argc > 2 && !strcmp(argv[1], "remember"))
		return remember(argc, argv);
	if (argc > 2 && !strcmp(argv[1], "boot")) {
		unsigned cmd = argc > 3 ? (unsigned)strtoul(argv[3], NULL, 0) : 0;
		u32 shift = argc > 4 ? (u32)strtoul(argv[4], NULL, 0) : 0;
		strncpy(ncfg->GamePath, argv[2], sizeof(ncfg->GamePath) - 1);
		memcpy(&ncfg->GameID, "GALE", 4);
		ncfg->Config = NIN_CFG_NETWORK;
		ncfg->UseUSB = getenv("SW_GAME_DEV") && !strcmp(getenv("SW_GAME_DEV"), "usb");
		SlippWiiHashDiscTest = getenv("SW_TEST") != NULL;
		SlippWii_Prepare(cmd, shift);
		printf("RESULT network=%d\n", (ncfg->Config & NIN_CFG_NETWORK) ? 1 : 0);
		return 0;
	}
	fprintf(stderr, "usage: see disc_check_main.c\n");
	return 2;
}
