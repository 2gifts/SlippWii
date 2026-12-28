/* A raw DEFLATE decoder for the host tests (inflate.h), in the manner of zlib's contrib/puff. */
#include "inflate.h"
#include "string.h"

typedef struct {
	const u8 *in;
	u32 inlen, incnt, bitbuf, bitcnt;
	u8 *out;
	u32 outcap, outcnt;
	int err;
} St;

typedef struct {
	short count[16];
	short symbol[288];
} Huff;

static u32 bits(St *s, u32 need)
{
	u32 v = s->bitbuf;
	while (s->bitcnt < need) {
		if (s->incnt == s->inlen) {
			s->err = 1;
			return 0;
		}
		v |= (u32)s->in[s->incnt++] << s->bitcnt;
		s->bitcnt += 8;
	}
	s->bitbuf = need < 32 ? v >> need : 0;
	s->bitcnt -= need;
	return need < 32 ? v & ((1u << need) - 1) : v;
}

static int put(St *s, u8 b)
{
	if (s->outcnt == s->outcap)
		return s->err = 1, -1;
	s->out[s->outcnt++] = b;
	return 0;
}

static int stored(St *s)
{
	u32 len;
	s->bitbuf = s->bitcnt = 0;
	if (s->incnt + 4 > s->inlen)
		return -1;
	len = s->in[s->incnt] | s->in[s->incnt + 1] << 8;
	if ((s->in[s->incnt + 2] | s->in[s->incnt + 3] << 8) != (~len & 0xFFFF))
		return -1;
	s->incnt += 4;
	if (s->incnt + len > s->inlen)
		return -1;
	while (len--)
		if (put(s, s->in[s->incnt++]) < 0)
			return -1;
	return 0;
}

static int decode(St *s, const Huff *h)
{
	int code = 0, first = 0, index = 0, len, count;
	for (len = 1; len < 16; len++) {
		code |= (int)bits(s, 1);
		if (s->err)
			return -1;
		count = h->count[len];
		if (code - count < first)
			return h->symbol[index + (code - first)];
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	return -1;
}

static int construct(Huff *h, const short *length, int n)
{
	short offs[16];
	int sym, len, left = 1;
	memset(h->count, 0, sizeof(h->count));
	for (sym = 0; sym < n; sym++)
		h->count[length[sym]]++;
	if (h->count[0] == n)
		return 0;
	for (len = 1; len < 16; len++) {
		left <<= 1;
		left -= h->count[len];
		if (left < 0)
			return -1;	/* over-subscribed */
	}
	offs[1] = 0;
	for (len = 1; len < 15; len++)
		offs[len + 1] = (short)(offs[len] + h->count[len]);
	for (sym = 0; sym < n; sym++)
		if (length[sym])
			h->symbol[offs[length[sym]]++] = (short)sym;
	return left;
}

static const short lbase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115,
	131, 163, 195, 227, 258};
static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const short dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537,
	2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const short dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13,
	13};

static int codes(St *s, const Huff *lc, const Huff *dc)
{
	int sym;
	u32 len, dist;
	for (;;) {
		sym = decode(s, lc);
		if (sym < 0)
			return -1;
		if (sym < 256) {
			if (put(s, (u8)sym) < 0)
				return -1;
		} else if (sym == 256) {
			return 0;
		} else {
			sym -= 257;
			if (sym >= 29)
				return -1;
			len = (u32)lbase[sym] + bits(s, (u32)lext[sym]);
			sym = decode(s, dc);
			if (sym < 0 || sym >= 30)
				return -1;
			dist = (u32)dbase[sym] + bits(s, (u32)dext[sym]);
			if (s->err || dist > s->outcnt)
				return -1;
			while (len--)
				if (put(s, s->out[s->outcnt - dist]) < 0)
					return -1;
		}
	}
}

static int fixed(St *s)
{
	static Huff lc, dc;
	short lengths[288];
	int i;
	for (i = 0; i < 144; i++)
		lengths[i] = 8;
	for (; i < 256; i++)
		lengths[i] = 9;
	for (; i < 280; i++)
		lengths[i] = 7;
	for (; i < 288; i++)
		lengths[i] = 8;
	construct(&lc, lengths, 288);
	for (i = 0; i < 30; i++)
		lengths[i] = 5;
	construct(&dc, lengths, 30);
	return codes(s, &lc, &dc);
}

static int dynamic(St *s)
{
	static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
	short lengths[320];
	Huff lc, dc;
	int nlen, ndist, ncode, index, sym, len, err;
	nlen = (int)bits(s, 5) + 257;
	ndist = (int)bits(s, 5) + 1;
	ncode = (int)bits(s, 4) + 4;
	if (s->err || nlen > 286 || ndist > 30)
		return -1;
	for (index = 0; index < ncode; index++)
		lengths[order[index]] = (short)bits(s, 3);
	for (; index < 19; index++)
		lengths[order[index]] = 0;
	if (construct(&lc, lengths, 19) != 0)
		return -1;
	index = 0;
	while (index < nlen + ndist) {
		sym = decode(s, &lc);
		if (sym < 0)
			return -1;
		if (sym < 16) {
			lengths[index++] = (short)sym;
		} else {
			len = 0;
			if (sym == 16) {
				if (!index)
					return -1;
				len = lengths[index - 1];
				sym = 3 + (int)bits(s, 2);
			} else if (sym == 17) {
				sym = 3 + (int)bits(s, 3);
			} else {
				sym = 11 + (int)bits(s, 7);
			}
			if (index + sym > nlen + ndist)
				return -1;
			while (sym--)
				lengths[index++] = (short)len;
		}
	}
	if (!lengths[256])
		return -1;
	err = construct(&lc, lengths, nlen);
	if (err < 0 || (err > 0 && nlen - lc.count[0] != 1))
		return -1;
	err = construct(&dc, lengths + nlen, ndist);
	if (err < 0 || (err > 0 && ndist - dc.count[0] != 1))
		return -1;
	return codes(s, &lc, &dc);
}

long test_inflate(const u8 *in, u32 inlen, u8 *out, u32 outcap, u32 *used)
{
	St s;
	u32 last, type;
	int r;
	memset(&s, 0, sizeof(s));
	s.in = in;
	s.inlen = inlen;
	s.out = out;
	s.outcap = outcap;
	do {
		last = bits(&s, 1);
		type = bits(&s, 2);
		if (s.err)
			return -1;
		r = type == 0 ? stored(&s) : type == 1 ? fixed(&s) : type == 2 ? dynamic(&s) : -1;
		if (r < 0 || s.err)
			return -1;
	} while (!last);
	*used = s.incnt;
	return (long)s.outcnt;
}
