/* slippi_online/so_gzip.h
 * A streaming DEFLATE encoder (RFC 1951) for the Ranked replay upload (docs/RANKED_ARCH.md §2,
 * "Storage contract for task 11"; task 11 of docs/RANKED_PLAN.md). Productionized from the
 * feasibility prototype tools/ranked_feasibility/rf_gzip.c (no third-party code): greedy LZ77 over a
 * 2 KB window (window/hash bits 11/11, 16-deep chains), each 4,096-symbol block Huffman coded with
 * its own codes or the fixed ones when those are shorter, CRC-32 by a nibble table.
 *
 * Bounded: all state is the one SoGz the caller gives (no allocation, no static table, no table in
 * the data region: rf_gzip's tables are made by so_gz_init). The Huffman builder's scratch is in the
 * SoGz too, so the deepest call needs well under 1 KB of stack (the worker's is 8 KB). One
 * so_gz_write's work is proportional to its input: the caller feeds pieces (4 KB) and can yield in
 * between. Output goes to `sink` SO_GZ_OUT bytes at a time (the replay slot's 4 KiB pieces), and the
 * last, shorter piece at so_gz_finish.
 *
 * The output is a raw DEFLATE stream (its last block final, padded to a byte), with no gzip header or
 * trailer: so_ranked_replay.c puts its own around it (a header and one stored block it can only write
 * once the game is over), from the CRC-32 and length of the input kept here (crc, isize).
 *
 * A failed sink latches: every later call returns its error and nothing more is sent.
 */
#ifndef SO_GZIP_H
#define SO_GZIP_H

#include "global.h"

#define SO_GZ_WBITS 11
#define SO_GZ_HBITS 11
#define SO_GZ_CHAIN 16	/* earlier positions tried for a match */
#define SO_GZ_BLOCK 4096	/* symbols in a block (< 65535: weights are kept in 16 bits) */
#define SO_GZ_W (1u << SO_GZ_WBITS)
#define SO_GZ_OUT 4096

typedef int (*SoGzSink)(void *ctx, const u8 *data, u32 len);	/* 0, or < 0: failed */

typedef struct {
	u8 win[2 * SO_GZ_W];	/* the window behind pos, and the input not yet coded */
	u16 head[1u << SO_GZ_HBITS];	/* (positions + 1: 0 is none) */
	u16 prev[SO_GZ_W];
	u32 pos, end;
	/* the block's symbols: a literal (dist 0) or a length with its distance */
	u16 sym_lit[SO_GZ_BLOCK];
	u16 sym_dist[SO_GZ_BLOCK];
	u32 nsym;
	u16 freq[286 + 30 + 19];	/* literals and lengths, distances, code lengths */
	u8 len[288 + 30 + 19];
	u16 code[288 + 30 + 19];
	/* the Huffman builder's scratch (kept off the stack) */
	u16 weight[2 * 288], parent[2 * 288], sorted[288];
	u8 dyn[288 + 30];
	u16 rl[288 + 30];
	/* tables made at init */
	u16 len_base[29], dist_base[30];
	u8 len_extra[29], dist_extra[30];
	u8 len_code[256], dist_code[512];
	/* output */
	u8 out[SO_GZ_OUT] __attribute__((aligned(32)));	/* (written to the card as it is: the SD driver's DMA wants 32-byte buffers, as rbuf) */
	u32 nout, bits, nbits;
	u32 crc, isize;
	u32 total_out;	/* bytes given to the sink (or that would have been) */
	SoGzSink sink;
	void *ctx;
	int error;
	int finished;
} SoGz;

void so_gz_init(SoGz *z, SoGzSink sink, void *ctx);
/* 0, or < 0: the sink failed (then every call fails). */
int so_gz_write(SoGz *z, const u8 *data, u32 len);
/* The last block, padded to a byte, then the last output. 0, or < 0. */
int so_gz_finish(SoGz *z);

/* CRC-32 (the gzip trailer's): crc starts at 0. Any thread (its table is read-only). */
u32 so_gz_crc32(u32 crc, const u8 *p, u32 n);
/* The CRC-32 of A then B from A's (crc1), B's (crc2) and B's length (zlib's crc32_combine). */
u32 so_gz_crc32_combine(u32 crc1, u32 crc2, u32 len2);

#endif
