/* tools/ranked_feasibility/rf_gzip.c
 * FEASIBILITY PROTOTYPE ONLY: see rf_gzip.h. No library call, so the same file builds for the
 * kernel's ARM (to measure it) and for a PC (to check its output against zlib).
 */
#include "rf_gzip.h"

#define MIN_MATCH 3
#define MAX_MATCH 258
#define LIT 0	/* offsets into freq/len/code */
#define DIST 288
#define CL (288 + 30)
#define FDIST 286	/* offsets into freq: its distance and code length counts */
#define FCL (286 + 30)

static const uint8_t cl_order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

static void flush_out(RfGz *z)
{
	if (z->nout && !z->error && z->sink(z->ctx, z->out, z->nout) < 0)
		z->error = -1;
	z->total_out += z->nout;
	z->nout = 0;
}

static void put_byte(RfGz *z, uint8_t b)
{
	z->out[z->nout++] = b;
	if (z->nout == RF_GZ_OUT)
		flush_out(z);
}

static void put_bits(RfGz *z, uint32_t value, uint32_t n)
{
	z->bits |= value << z->nbits;
	z->nbits += n;
	while (z->nbits >= 8) {
		put_byte(z, (uint8_t)z->bits);
		z->bits >>= 8;
		z->nbits -= 8;
	}
}

static void crc_update(RfGz *z, const uint8_t *p, uint32_t n)
{
	uint32_t c = z->crc;
	while (n--) {
		c ^= *p++;
		c = (c >> 4) ^ z->crc_nib[c & 15];
		c = (c >> 4) ^ z->crc_nib[c & 15];
	}
	z->crc = c;
}

void rf_gz_init(RfGz *z, RfGzSink sink, void *ctx)
{
	uint32_t i, j, b;
	uint8_t *p = (uint8_t *)z;
	for (i = 0; i < sizeof(*z); i++)
		p[i] = 0;
	z->sink = sink;
	z->ctx = ctx;
	for (i = 0; i < 16; i++) {
		uint32_t c = i;
		for (j = 0; j < 4; j++)
			c = c & 1 ? (c >> 1) ^ 0xEDB88320u : c >> 1;
		z->crc_nib[i] = c;
	}
	z->crc = 0xFFFFFFFFu;
	for (i = 0, b = 3; i < 28; i++) {
		z->len_extra[i] = (uint8_t)(i < 8 ? 0 : (i - 4) / 4);
		z->len_base[i] = (uint16_t)b;
		b += 1u << z->len_extra[i];
	}
	z->len_extra[28] = 0;
	z->len_base[28] = 258;
	for (i = 0, b = 1; i < 30; i++) {
		z->dist_extra[i] = (uint8_t)(i < 4 ? 0 : (i - 2) / 2);
		z->dist_base[i] = (uint16_t)b;
		b += 1u << z->dist_extra[i];
	}
	for (i = 0; i < 29; i++)
		for (j = z->len_base[i]; j < z->len_base[i] + (1u << z->len_extra[i]) && j <= 258; j++)
			z->len_code[j - 3] = (uint8_t)i;
	z->len_code[255] = 28;	/* (258 has its own code) */
	for (i = 0; i < 30; i++)
		for (j = z->dist_base[i]; j < z->dist_base[i] + (1u << z->dist_extra[i]); j++) {
			if (j <= 256)
				z->dist_code[j - 1] = (uint8_t)i;
			else
				z->dist_code[256 + ((j - 1) >> 7)] = (uint8_t)i;
		}
	/* the gzip header: deflate, no name, no time, unknown system */
	put_byte(z, 0x1F);
	put_byte(z, 0x8B);
	put_byte(z, 8);
	for (i = 0; i < 6; i++)
		put_byte(z, 0);
	put_byte(z, 255);
}

/* ---- Huffman codes --------------------------------------------------------------------------- */

/* Lengths of at most `maxlen` bits for the n symbols' frequencies (0: unused). Huffman's tree for
 * the depths; deeper than maxlen, the counts are evened out and the lengths handed out again, the
 * shortest to the most frequent. */
static void build_lengths(const uint16_t *freq, uint32_t n, uint32_t maxlen, uint8_t *len)
{
	uint32_t weight[2 * 288], count[16];
	uint16_t parent[2 * 288], sorted[288];
	uint32_t i, j, leaves = 0, nodes, alive, total;
	for (i = 0; i < n; i++) {
		len[i] = 0;
		if (freq[i])
			sorted[leaves++] = (uint16_t)i;
	}
	if (leaves == 0)
		return;
	if (leaves == 1) {	/* (a code needs two symbols) */
		len[sorted[0]] = 1;
		len[sorted[0] ? 0 : 1] = 1;
		return;
	}
	for (i = 0; i < leaves; i++)
		weight[i] = freq[sorted[i]];
	nodes = leaves;
	/* the two lightest live nodes, again and again (n is small: 286 at most) */
	for (i = 0; i < 2 * leaves; i++)
		parent[i] = 0xFFFF;
	for (alive = leaves; alive > 1; alive--) {
		uint32_t a = 0xFFFF, b = 0xFFFF;
		for (i = 0; i < nodes; i++) {
			if (parent[i] != 0xFFFF)
				continue;
			if (a == 0xFFFF || weight[i] < weight[a]) {
				b = a;
				a = i;
			} else if (b == 0xFFFF || weight[i] < weight[b])
				b = i;
		}
		weight[nodes] = weight[a] + weight[b];
		parent[a] = parent[b] = (uint16_t)nodes;
		nodes++;
	}
	for (i = 0; i < 16; i++)
		count[i] = 0;
	for (i = 0; i < leaves; i++) {
		uint32_t d = 0;
		for (j = i; parent[j] != 0xFFFF; j = parent[j])
			d++;
		count[d > maxlen ? maxlen : d]++;
	}
	total = 0;
	for (i = 1; i <= maxlen; i++)
		total += count[i] << (maxlen - i);
	while (total > (1u << maxlen)) {	/* (Kraft: one leaf at maxlen out, a shorter one split) */
		count[maxlen]--;
		for (i = maxlen - 1; i > 0; i--)
			if (count[i]) {
				count[i]--;
				count[i + 1] += 2;
				break;
			}
		total--;
	}
	/* the most frequent first, then the lengths from the shortest */
	for (i = 1; i < leaves; i++) {
		uint16_t s = sorted[i];
		for (j = i; j > 0 && freq[sorted[j - 1]] < freq[s]; j--)
			sorted[j] = sorted[j - 1];
		sorted[j] = s;
	}
	for (i = 1, j = 0; i <= maxlen; i++)
		while (count[i]--)
			len[sorted[j++]] = (uint8_t)i;
}

/* Canonical codes, bit-reversed (deflate sends a code's first bit first, from the low end here). */
static void build_codes(const uint8_t *len, uint32_t n, uint16_t *code)
{
	uint32_t count[16], next[16], i, c = 0;
	for (i = 0; i < 16; i++)
		count[i] = 0;
	for (i = 0; i < n; i++)
		count[len[i]]++;
	count[0] = 0;
	for (i = 1; i < 16; i++) {
		c = (c + count[i - 1]) << 1;
		next[i] = c;
	}
	for (i = 0; i < n; i++) {
		uint32_t l = len[i], v, r = 0, k;
		if (!l)
			continue;
		v = next[l]++;
		for (k = 0; k < l; k++)
			r |= ((v >> k) & 1) << (l - 1 - k);
		code[i] = (uint16_t)r;
	}
}

static void fixed_lengths(uint8_t *len)
{
	uint32_t i;
	for (i = 0; i < 288; i++)
		len[LIT + i] = (uint8_t)(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
	for (i = 0; i < 30; i++)
		len[DIST + i] = 5;
}

/* The code lengths' run-length form (RFC 1951 3.2.7) into rl (symbol | extra << 8), counted in
 * freq[FCL..]. */
static uint32_t lengths_rle(RfGz *z, const uint8_t *lens, uint32_t n, uint16_t *rl)
{
	uint32_t i = 0, m = 0;
	while (i < n) {
		uint32_t v = lens[i], run = 1;
		while (i + run < n && lens[i + run] == v)
			run++;
		if (v == 0 && run >= 3) {
			uint32_t r = run > 138 ? 138 : run;
			rl[m++] = r <= 10 ? (uint16_t)(17 | (r - 3) << 8) : (uint16_t)(18 | (r - 11) << 8);
			z->freq[FCL + (r <= 10 ? 17 : 18)]++;
			i += r;
		} else if (v != 0 && run >= 4) {
			uint32_t r = run - 1 > 6 ? 6 : run - 1;
			rl[m++] = (uint16_t)v;
			z->freq[FCL + v]++;
			rl[m++] = (uint16_t)(16 | (r - 3) << 8);
			z->freq[FCL + 16]++;
			i += 1 + r;
		} else {
			rl[m++] = (uint16_t)v;
			z->freq[FCL + v]++;
			i++;
		}
	}
	return m;
}

static void emit_block(RfGz *z, int last)
{
	uint8_t dyn[288 + 30];
	uint16_t rl[288 + 30];
	uint32_t i, nlit, ndist, nrl = 0, ncl, dyn_bits, fixed_bits, use_dyn;
	z->freq[LIT + 256] = 1;
	build_lengths(z->freq + LIT, 286, 15, z->len + LIT);
	z->len[LIT + 286] = z->len[LIT + 287] = 0;	/* (a fixed block before set them) */
	build_lengths(z->freq + FDIST, 30, 15, z->len + DIST);
	for (nlit = 286; nlit > 257 && !z->len[LIT + nlit - 1]; nlit--)
		;
	for (ndist = 30; ndist > 1 && !z->len[DIST + ndist - 1]; ndist--)
		;
	for (i = 0; i < nlit; i++)
		dyn[i] = z->len[LIT + i];
	for (i = 0; i < ndist; i++)
		dyn[nlit + i] = z->len[DIST + i];
#ifndef RF_GZ_FIXED_ONLY
	for (i = 0; i < 19; i++)
		z->freq[FCL + i] = 0;
	nrl = lengths_rle(z, dyn, nlit + ndist, rl);
	build_lengths(z->freq + FCL, 19, 7, z->len + CL);
	for (ncl = 19; ncl > 4 && !z->len[CL + cl_order[ncl - 1]]; ncl--)
		;
	dyn_bits = 14 + 3 * ncl;
	for (i = 0; i < nrl; i++) {
		uint32_t s = rl[i] & 0xFF;
		dyn_bits += z->len[CL + s] + (s == 16 ? 2 : s == 17 ? 3 : s == 18 ? 7 : 0);
	}
	for (i = 0; i < 286; i++)
		dyn_bits += (uint32_t)z->freq[LIT + i] * z->len[LIT + i];
	for (i = 0; i < 30; i++)
		dyn_bits += (uint32_t)z->freq[FDIST + i] * z->len[DIST + i];
#else
	(void)rl;
	(void)ncl;
	(void)nrl;
	(void)dyn;
	(void)cl_order;
	(void)lengths_rle;
	dyn_bits = 0xFFFFFFFFu;
#endif
	{
		uint8_t fl[288 + 30];
		fixed_lengths(fl);
		fixed_bits = 0;
		for (i = 0; i < 286; i++)
			fixed_bits += (uint32_t)z->freq[LIT + i] * fl[LIT + i];
		for (i = 0; i < 30; i++)
			fixed_bits += (uint32_t)z->freq[FDIST + i] * 5;
		use_dyn = dyn_bits < fixed_bits;
		if (!use_dyn)
			for (i = 0; i < 288 + 30; i++)
				z->len[i] = fl[i];
	}
	put_bits(z, (uint32_t)last | (use_dyn ? 2u : 1u) << 1, 3);
	build_codes(z->len + LIT, 288, z->code + LIT);
	build_codes(z->len + DIST, 30, z->code + DIST);
#ifndef RF_GZ_FIXED_ONLY
	if (use_dyn) {
		build_codes(z->len + CL, 19, z->code + CL);
		put_bits(z, nlit - 257, 5);
		put_bits(z, ndist - 1, 5);
		put_bits(z, ncl - 4, 4);
		for (i = 0; i < ncl; i++)
			put_bits(z, z->len[CL + cl_order[i]], 3);
		for (i = 0; i < nrl; i++) {
			uint32_t s = rl[i] & 0xFF, e = rl[i] >> 8;
			put_bits(z, z->code[CL + s], z->len[CL + s]);
			if (s == 16)
				put_bits(z, e, 2);
			else if (s == 17)
				put_bits(z, e, 3);
			else if (s == 18)
				put_bits(z, e, 7);
		}
	}
#endif
	for (i = 0; i < z->nsym; i++) {
		uint32_t lit = z->sym_lit[i], d = z->sym_dist[i];
		if (!d) {
			put_bits(z, z->code[LIT + lit], z->len[LIT + lit]);
		} else {
			uint32_t lc = z->len_code[lit - 3], dc = d <= 256 ? z->dist_code[d - 1] : z->dist_code[256 + ((d - 1) >> 7)];
			put_bits(z, z->code[LIT + 257 + lc], z->len[LIT + 257 + lc]);
			if (z->len_extra[lc])
				put_bits(z, lit - z->len_base[lc], z->len_extra[lc]);
			put_bits(z, z->code[DIST + dc], z->len[DIST + dc]);
			if (z->dist_extra[dc])
				put_bits(z, d - z->dist_base[dc], z->dist_extra[dc]);
		}
	}
	put_bits(z, z->code[LIT + 256], z->len[LIT + 256]);
	z->nsym = 0;
	for (i = 0; i < 286 + 30; i++)
		z->freq[i] = 0;
}

/* ---- LZ77 ------------------------------------------------------------------------------------ */

static uint32_t hash3(const uint8_t *p)
{
	return ((((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2]) * 2654435761u) >> (32 - RF_GZ_HBITS);
}

static void insert(RfGz *z, uint32_t p)
{
	uint32_t h = hash3(z->win + p);
	z->prev[p & (RF_GZ_W - 1)] = z->head[h];
	z->head[h] = (uint16_t)(p + 1);
}

static void add_symbol(RfGz *z, uint32_t lit, uint32_t dist)
{
	z->sym_lit[z->nsym] = (uint16_t)lit;
	z->sym_dist[z->nsym] = (uint16_t)dist;
	z->nsym++;
	if (!dist) {
		z->freq[LIT + lit]++;
	} else {
		z->freq[LIT + 257 + z->len_code[lit - 3]]++;
		z->freq[FDIST + (dist <= 256 ? z->dist_code[dist - 1] : z->dist_code[256 + ((dist - 1) >> 7)])]++;
	}
	if (z->nsym == RF_GZ_BLOCK)
		emit_block(z, 0);
}

/* Codes the input up to `stop` positions before its end. */
static void compress(RfGz *z, uint32_t keep)
{
	while (z->pos + keep < z->end) {
		uint32_t p = z->pos, avail = z->end - p, best = 0, best_dist = 0, chain = RF_GZ_CHAIN;
		uint32_t limit = p > RF_GZ_W - 1 ? p - (RF_GZ_W - 1) : 0, cand;
		if (avail >= MIN_MATCH) {
			uint32_t max = avail < MAX_MATCH ? avail : MAX_MATCH;
			cand = z->head[hash3(z->win + p)];
			while (cand && chain--) {
				uint32_t c = cand - 1, n = 0;
				if (c < limit || c >= p)
					break;
				if (best == max || z->win[c + best] == z->win[p + best]) {
					while (n < max && z->win[c + n] == z->win[p + n])
						n++;
					if (n > best) {
						best = n;
						best_dist = p - c;
						if (n == max)
							break;
					}
				}
				{
					uint32_t next = z->prev[c & (RF_GZ_W - 1)];
					if (next >= cand)
						break;	/* (overwritten: a newer position) */
					cand = next;
				}
			}
		}
		if (best >= MIN_MATCH) {
			uint32_t k;
			add_symbol(z, best, best_dist);
			for (k = 0; k < best; k++)
				if (p + k + MIN_MATCH <= z->end)
					insert(z, p + k);
			z->pos = p + best;
		} else {
			if (avail >= MIN_MATCH)
				insert(z, p);
			add_symbol(z, z->win[p], 0);
			z->pos = p + 1;
		}
	}
}

static void slide(RfGz *z)
{
	uint32_t i, n = z->end - RF_GZ_W;
	for (i = 0; i < n; i++)
		z->win[i] = z->win[i + RF_GZ_W];
	z->pos -= RF_GZ_W;
	z->end -= RF_GZ_W;
	for (i = 0; i < (1u << RF_GZ_HBITS); i++)
		z->head[i] = z->head[i] > RF_GZ_W ? (uint16_t)(z->head[i] - RF_GZ_W) : 0;
	for (i = 0; i < RF_GZ_W; i++)
		z->prev[i] = z->prev[i] > RF_GZ_W ? (uint16_t)(z->prev[i] - RF_GZ_W) : 0;
}

int rf_gz_write(RfGz *z, const uint8_t *data, uint32_t len)
{
	crc_update(z, data, len);
	z->isize += len;
	while (len && !z->error) {
		uint32_t room, take, i;
		if (z->end == 2 * RF_GZ_W)
			slide(z);
		room = 2 * RF_GZ_W - z->end;
		take = len < room ? len : room;
		for (i = 0; i < take; i++)
			z->win[z->end + i] = data[i];
		z->end += take;
		data += take;
		len -= take;
		compress(z, MAX_MATCH);	/* (a whole match's look ahead) */
	}
	return z->error;
}

int rf_gz_finish(RfGz *z)
{
	uint32_t i;
	compress(z, 0);
	emit_block(z, 1);
	if (z->nbits)
		put_bits(z, 0, 8 - z->nbits);
	z->crc ^= 0xFFFFFFFFu;
	for (i = 0; i < 4; i++)
		put_byte(z, (uint8_t)(z->crc >> (8 * i)));
	for (i = 0; i < 4; i++)
		put_byte(z, (uint8_t)(z->isize >> (8 * i)));
	flush_out(z);
	return z->error;
}
