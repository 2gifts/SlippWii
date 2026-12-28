/* slippi_online/so_gzip.c
 * The streaming gzip encoder (so_gzip.h), from tools/ranked_feasibility/rf_gzip.c with its
 * parameters fixed (11/11 bits, 4,096-symbol blocks), its Huffman scratch moved off the stack into
 * the SoGz, 16-bit tree weights (a block's frequencies sum to at most SO_GZ_BLOCK + 1), a latched
 * sink error that stops all output, and the CRC exported for the read-back check. It writes a raw
 * DEFLATE stream: the gzip framing around it is the caller's (so_ranked_replay.c). No
 * library call, so the same file builds for the kernel's ARM and for a PC (tests check its output
 * with zlib: tools/test_ranked_replay.py).
 */
#include "so_gzip.h"

#if SO_GZ_BLOCK >= 65535
#error "weights are kept in 16 bits"
#endif

#define MIN_MATCH 3
#define MAX_MATCH 258
#define LIT 0	/* offsets into freq/len/code */
#define DIST 288
#define CL (288 + 30)
#define FDIST 286	/* offsets into freq: its distance and code length counts */
#define FCL (286 + 30)

static const u8 cl_order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

static void flush_out(SoGz *z)
{
	if (z->nout && !z->error && z->sink(z->ctx, z->out, z->nout) < 0)
		z->error = -1;
	z->total_out += z->nout;
	z->nout = 0;
}

static void put_byte(SoGz *z, u8 b)
{
	z->out[z->nout++] = b;
	if (z->nout == SO_GZ_OUT)
		flush_out(z);
}

static void put_bits(SoGz *z, u32 value, u32 n)
{
	z->bits |= value << z->nbits;
	z->nbits += n;
	while (z->nbits >= 8) {
		put_byte(z, (u8)z->bits);
		z->bits >>= 8;
		z->nbits -= 8;
	}
}

/* CRC-32's table, a nibble at a time (0xEDB88320 shifted 4 bits: i's CRC). One, read-only, for every caller:
 * the capture's encoder and the worker's check of a game already captured (so_ranked_replay.c), which a
 * table in the SoGz would not do: so_gz_init clears it at each new game while the worker may be checking. */
static const u32 crc_nib[16] = {
	0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
	0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
};

u32 so_gz_crc32(u32 crc, const u8 *p, u32 n)
{
	u32 c = crc ^ 0xFFFFFFFFu;
	while (n--) {
		c ^= *p++;
		c = (c >> 4) ^ crc_nib[c & 15];
		c = (c >> 4) ^ crc_nib[c & 15];
	}
	return c ^ 0xFFFFFFFFu;
}

void so_gz_init(SoGz *z, SoGzSink sink, void *ctx)
{
	u32 i, j, b;
	u8 *p = (u8 *)z;
	for (i = 0; i < sizeof(*z); i++)
		p[i] = 0;
	z->sink = sink;
	z->ctx = ctx;
	for (i = 0, b = 3; i < 28; i++) {
		z->len_extra[i] = (u8)(i < 8 ? 0 : (i - 4) / 4);
		z->len_base[i] = (u16)b;
		b += 1u << z->len_extra[i];
	}
	z->len_extra[28] = 0;
	z->len_base[28] = 258;
	for (i = 0, b = 1; i < 30; i++) {
		z->dist_extra[i] = (u8)(i < 4 ? 0 : (i - 2) / 2);
		z->dist_base[i] = (u16)b;
		b += 1u << z->dist_extra[i];
	}
	for (i = 0; i < 29; i++)
		for (j = z->len_base[i]; j < z->len_base[i] + (1u << z->len_extra[i]) && j <= 258; j++)
			z->len_code[j - 3] = (u8)i;
	z->len_code[255] = 28;	/* (258 has its own code) */
	for (i = 0; i < 30; i++)
		for (j = z->dist_base[i]; j < z->dist_base[i] + (1u << z->dist_extra[i]); j++) {
			if (j <= 256)
				z->dist_code[j - 1] = (u8)i;
			else
				z->dist_code[256 + ((j - 1) >> 7)] = (u8)i;
		}
}

/* ---- Huffman codes --------------------------------------------------------------------------- */

/* Lengths of at most `maxlen` bits for the n symbols' frequencies (0: unused). Huffman's tree for
 * the depths; deeper than maxlen, the counts are evened out and the lengths handed out again, the
 * shortest to the most frequent. */
static void build_lengths(SoGz *z, const u16 *freq, u32 n, u32 maxlen, u8 *len)
{
	u16 *weight = z->weight, *parent = z->parent, *sorted = z->sorted;
	u32 count[16];
	u32 i, j, leaves = 0, nodes, alive, total;
	for (i = 0; i < n; i++) {
		len[i] = 0;
		if (freq[i])
			sorted[leaves++] = (u16)i;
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
		u32 a = 0xFFFF, b = 0xFFFF;
		for (i = 0; i < nodes; i++) {
			if (parent[i] != 0xFFFF)
				continue;
			if (a == 0xFFFF || weight[i] < weight[a]) {
				b = a;
				a = i;
			} else if (b == 0xFFFF || weight[i] < weight[b])
				b = i;
		}
		weight[nodes] = (u16)(weight[a] + weight[b]);
		parent[a] = parent[b] = (u16)nodes;
		nodes++;
	}
	for (i = 0; i < 16; i++)
		count[i] = 0;
	for (i = 0; i < leaves; i++) {
		u32 d = 0;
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
		u16 s = sorted[i];
		for (j = i; j > 0 && freq[sorted[j - 1]] < freq[s]; j--)
			sorted[j] = sorted[j - 1];
		sorted[j] = s;
	}
	for (i = 1, j = 0; i <= maxlen; i++)
		while (count[i]--)
			len[sorted[j++]] = (u8)i;
}

/* Canonical codes, bit-reversed (deflate sends a code's first bit first, from the low end here). */
static void build_codes(const u8 *len, u32 n, u16 *code)
{
	u32 count[16], next[16], i, c = 0;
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
		u32 l = len[i], v, r = 0, k;
		if (!l)
			continue;
		v = next[l]++;
		for (k = 0; k < l; k++)
			r |= ((v >> k) & 1) << (l - 1 - k);
		code[i] = (u16)r;
	}
}

/* The fixed code's literal/length lengths (RFC 1951 3.2.6); its distances are all 5 bits. */
static u32 fixed_len(u32 i)
{
	return i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
}

/* The code lengths' run-length form (RFC 1951 3.2.7) into rl (symbol | extra << 8), counted in
 * freq[FCL..]. */
static u32 lengths_rle(SoGz *z, const u8 *lens, u32 n, u16 *rl)
{
	u32 i = 0, m = 0;
	while (i < n) {
		u32 v = lens[i], run = 1;
		while (i + run < n && lens[i + run] == v)
			run++;
		if (v == 0 && run >= 3) {
			u32 r = run > 138 ? 138 : run;
			rl[m++] = r <= 10 ? (u16)(17 | (r - 3) << 8) : (u16)(18 | (r - 11) << 8);
			z->freq[FCL + (r <= 10 ? 17 : 18)]++;
			i += r;
		} else if (v != 0 && run >= 4) {
			u32 r = run - 1 > 6 ? 6 : run - 1;
			rl[m++] = (u16)v;
			z->freq[FCL + v]++;
			rl[m++] = (u16)(16 | (r - 3) << 8);
			z->freq[FCL + 16]++;
			i += 1 + r;
		} else {
			rl[m++] = (u16)v;
			z->freq[FCL + v]++;
			i++;
		}
	}
	return m;
}

static void emit_block(SoGz *z, int last)
{
	u8 *dyn = z->dyn;
	u16 *rl = z->rl;
	u32 i, nlit, ndist, nrl = 0, ncl, dyn_bits, fixed_bits, use_dyn;
	z->freq[LIT + 256] = 1;
	build_lengths(z, z->freq + LIT, 286, 15, z->len + LIT);
	z->len[LIT + 286] = z->len[LIT + 287] = 0;	/* (a fixed block before set them) */
	build_lengths(z, z->freq + FDIST, 30, 15, z->len + DIST);
	for (nlit = 286; nlit > 257 && !z->len[LIT + nlit - 1]; nlit--)
		;
	for (ndist = 30; ndist > 1 && !z->len[DIST + ndist - 1]; ndist--)
		;
	for (i = 0; i < nlit; i++)
		dyn[i] = z->len[LIT + i];
	for (i = 0; i < ndist; i++)
		dyn[nlit + i] = z->len[DIST + i];
	for (i = 0; i < 19; i++)
		z->freq[FCL + i] = 0;
	nrl = lengths_rle(z, dyn, nlit + ndist, rl);
	build_lengths(z, z->freq + FCL, 19, 7, z->len + CL);
	for (ncl = 19; ncl > 4 && !z->len[CL + cl_order[ncl - 1]]; ncl--)
		;
	dyn_bits = 14 + 3 * ncl;
	for (i = 0; i < nrl; i++) {
		u32 s = rl[i] & 0xFF;
		dyn_bits += z->len[CL + s] + (s == 16 ? 2 : s == 17 ? 3 : s == 18 ? 7 : 0);
	}
	for (i = 0; i < 286; i++)
		dyn_bits += (u32)z->freq[LIT + i] * z->len[LIT + i];
	for (i = 0; i < 30; i++)
		dyn_bits += (u32)z->freq[FDIST + i] * z->len[DIST + i];
	fixed_bits = 0;
	for (i = 0; i < 286; i++)
		fixed_bits += (u32)z->freq[LIT + i] * fixed_len(i);
	for (i = 0; i < 30; i++)
		fixed_bits += (u32)z->freq[FDIST + i] * 5;
	use_dyn = dyn_bits < fixed_bits;
	if (!use_dyn) {
		for (i = 0; i < 288; i++)
			z->len[LIT + i] = (u8)fixed_len(i);
		for (i = 0; i < 30; i++)
			z->len[DIST + i] = 5;
	}
	put_bits(z, (u32)last | (use_dyn ? 2u : 1u) << 1, 3);
	build_codes(z->len + LIT, 288, z->code + LIT);
	build_codes(z->len + DIST, 30, z->code + DIST);
	if (use_dyn) {
		build_codes(z->len + CL, 19, z->code + CL);
		put_bits(z, nlit - 257, 5);
		put_bits(z, ndist - 1, 5);
		put_bits(z, ncl - 4, 4);
		for (i = 0; i < ncl; i++)
			put_bits(z, z->len[CL + cl_order[i]], 3);
		for (i = 0; i < nrl; i++) {
			u32 s = rl[i] & 0xFF, e = rl[i] >> 8;
			put_bits(z, z->code[CL + s], z->len[CL + s]);
			if (s == 16)
				put_bits(z, e, 2);
			else if (s == 17)
				put_bits(z, e, 3);
			else if (s == 18)
				put_bits(z, e, 7);
		}
	}
	for (i = 0; i < z->nsym; i++) {
		u32 lit = z->sym_lit[i], d = z->sym_dist[i];
		if (!d) {
			put_bits(z, z->code[LIT + lit], z->len[LIT + lit]);
		} else {
			u32 lc = z->len_code[lit - 3], dc = d <= 256 ? z->dist_code[d - 1] : z->dist_code[256 + ((d - 1) >> 7)];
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

static u32 hash3(const u8 *p)
{
	return ((((u32)p[0] << 16) | ((u32)p[1] << 8) | p[2]) * 2654435761u) >> (32 - SO_GZ_HBITS);
}

static void insert(SoGz *z, u32 p)
{
	u32 h = hash3(z->win + p);
	z->prev[p & (SO_GZ_W - 1)] = z->head[h];
	z->head[h] = (u16)(p + 1);
}

static void add_symbol(SoGz *z, u32 lit, u32 dist)
{
	z->sym_lit[z->nsym] = (u16)lit;
	z->sym_dist[z->nsym] = (u16)dist;
	z->nsym++;
	if (!dist) {
		z->freq[LIT + lit]++;
	} else {
		z->freq[LIT + 257 + z->len_code[lit - 3]]++;
		z->freq[FDIST + (dist <= 256 ? z->dist_code[dist - 1] : z->dist_code[256 + ((dist - 1) >> 7)])]++;
	}
	if (z->nsym == SO_GZ_BLOCK)
		emit_block(z, 0);
}

/* Codes the input up to `stop` positions before its end. */
static void compress(SoGz *z, u32 keep)
{
	while (z->pos + keep < z->end) {
		u32 p = z->pos, avail = z->end - p, best = 0, best_dist = 0, chain = SO_GZ_CHAIN;
		u32 limit = p > SO_GZ_W - 1 ? p - (SO_GZ_W - 1) : 0, cand;
		if (avail >= MIN_MATCH) {
			u32 max = avail < MAX_MATCH ? avail : MAX_MATCH;
			cand = z->head[hash3(z->win + p)];
			while (cand && chain--) {
				u32 c = cand - 1, n = 0;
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
					u32 next = z->prev[c & (SO_GZ_W - 1)];
					if (next >= cand)
						break;	/* (overwritten: a newer position) */
					cand = next;
				}
			}
		}
		if (best >= MIN_MATCH) {
			u32 k;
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

static void slide(SoGz *z)
{
	u32 i, n = z->end - SO_GZ_W;
	for (i = 0; i < n; i++)
		z->win[i] = z->win[i + SO_GZ_W];
	z->pos -= SO_GZ_W;
	z->end -= SO_GZ_W;
	for (i = 0; i < (1u << SO_GZ_HBITS); i++)
		z->head[i] = z->head[i] > SO_GZ_W ? (u16)(z->head[i] - SO_GZ_W) : 0;
	for (i = 0; i < SO_GZ_W; i++)
		z->prev[i] = z->prev[i] > SO_GZ_W ? (u16)(z->prev[i] - SO_GZ_W) : 0;
}

int so_gz_write(SoGz *z, const u8 *data, u32 len)
{
	if (z->finished)
		z->error = -1;
	if (z->error)
		return z->error;
	z->crc = so_gz_crc32(z->crc, data, len);
	z->isize += len;
	while (len && !z->error) {
		u32 room, take, i;
		if (z->end == 2 * SO_GZ_W)
			slide(z);
		room = 2 * SO_GZ_W - z->end;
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

int so_gz_finish(SoGz *z)
{
	if (z->finished)
		z->error = -1;
	if (z->error)
		return z->error;
	z->finished = 1;
	compress(z, 0);
	emit_block(z, 1);
	if (z->nbits)
		put_bits(z, 0, 8 - z->nbits);
	flush_out(z);
	return z->error;
}

/* a * b modulo CRC-32's polynomial, both reflected (bit 31 is x^0) */
static u32 gf2_mul(u32 a, u32 b)
{
	u32 m, p = 0;
	for (m = 0x80000000u; m; m >>= 1) {
		if (a & m)
			p ^= b;
		b = b & 1 ? (b >> 1) ^ 0xEDB88320u : b >> 1;
	}
	return p;
}

u32 so_gz_crc32_combine(u32 crc1, u32 crc2, u32 len2)
{
	u32 p = 0x80000000u, x = 0x00800000u;	/* x^0; x^8 (a byte) */
	for (; len2; len2 >>= 1, x = gf2_mul(x, x))
		if (len2 & 1)
			p = gf2_mul(p, x);
	return gf2_mul(p, crc1) ^ crc2;
}
