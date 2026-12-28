/* SlippWii: SHA-1 (FIPS 180-4), for the disc check (disc_check.h): the Slippi Launcher knows disc
 * images by the SHA-1 of the file (verify_iso.ts). Plain C, a piece at a time, so a PC test can
 * check it against Python's hashlib (tools/test_disc_check.py). */
#ifndef SHA1_H
#define SHA1_H

#include <stdint.h>

typedef struct {
	uint32_t h[5];
	uint32_t lo, hi;	/* the bytes so far (64 bits) */
	uint8_t block[64];
	uint32_t used;		/* bytes waiting in `block` */
} Sha1;

void sha1_init(Sha1 *s);
void sha1_append(Sha1 *s, const uint8_t *data, uint32_t len);
void sha1_finish(Sha1 *s, uint8_t digest[20]);

#endif
