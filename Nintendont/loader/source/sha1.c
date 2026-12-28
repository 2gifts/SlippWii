/* SlippWii: SHA-1 (sha1.h), from FIPS 180-4's description. */
#include <string.h>

#include "sha1.h"

#define ROL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

static void compress(uint32_t h[5], const uint8_t *p)
{
	uint32_t w[16], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f, k, t;
	int i;
	for (i = 0; i < 16; i++)
		w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
	for (i = 0; i < 80; i++) {
		if (i >= 16)
			w[i & 15] = ROL(w[(i + 13) & 15] ^ w[(i + 8) & 15] ^ w[(i + 2) & 15] ^ w[i & 15], 1);
		if (i < 20) {
			f = (b & c) | (~b & d);
			k = 0x5A827999u;
		} else if (i < 40) {
			f = b ^ c ^ d;
			k = 0x6ED9EBA1u;
		} else if (i < 60) {
			f = (b & c) | (b & d) | (c & d);
			k = 0x8F1BBCDCu;
		} else {
			f = b ^ c ^ d;
			k = 0xCA62C1D6u;
		}
		t = ROL(a, 5) + f + e + k + w[i & 15];
		e = d;
		d = c;
		c = ROL(b, 30);
		b = a;
		a = t;
	}
	h[0] += a;
	h[1] += b;
	h[2] += c;
	h[3] += d;
	h[4] += e;
}

void sha1_init(Sha1 *s)
{
	static const uint32_t start[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
	memset(s, 0, sizeof(*s));
	memcpy(s->h, start, sizeof(start));
}

void sha1_append(Sha1 *s, const uint8_t *data, uint32_t len)
{
	if (s->lo + len < s->lo)
		s->hi++;
	s->lo += len;
	if (s->used) {
		uint32_t n = 64 - s->used < len ? 64 - s->used : len;
		memcpy(s->block + s->used, data, n);
		s->used += n;
		data += n;
		len -= n;
		if (s->used < 64)
			return;
		compress(s->h, s->block);
		s->used = 0;
	}
	for (; len >= 64; data += 64, len -= 64)
		compress(s->h, data);
	memcpy(s->block, data, len);
	s->used = len;
}

void sha1_finish(Sha1 *s, uint8_t digest[20])
{
	uint32_t hi = s->hi << 3 | s->lo >> 29, lo = s->lo << 3;
	int i;
	s->block[s->used++] = 0x80;
	if (s->used > 56) {
		memset(s->block + s->used, 0, 64 - s->used);
		compress(s->h, s->block);
		s->used = 0;
	}
	memset(s->block + s->used, 0, 56 - s->used);
	for (i = 0; i < 4; i++) {
		s->block[56 + i] = (uint8_t)(hi >> (24 - 8 * i));
		s->block[60 + i] = (uint8_t)(lo >> (24 - 8 * i));
	}
	compress(s->h, s->block);
	for (i = 0; i < 20; i++)
		digest[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}
