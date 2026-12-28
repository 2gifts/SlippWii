/* tools/ranked_feasibility/rf_gzip.h
 * FEASIBILITY PROTOTYPE ONLY (docs/RANKED_FEASIBILITY.md, task 04). Not built into the kernel, not
 * wired into the online path. Written for this study (no third-party code), to measure what a
 * streaming gzip encoder costs on the Wii's ARM: its code size, its memory, and the size of what it
 * makes from real replays.
 *
 * A gzip stream (RFC 1952) of deflate blocks (RFC 1951): greedy LZ77 over a small window with hash
 * chains, each block coded with Huffman codes made for it, or the fixed codes when those are
 * shorter (or always, RF_GZ_FIXED_ONLY). Input goes in by pieces of any size; output goes to `sink`
 * RF_GZ_OUT bytes at a time. All memory is in one RfGz, given by the caller: no allocation, and no
 * table in the kernel's data region (the tables are made by rf_gz_init in the RfGz).
 */
#ifndef RF_GZIP_H
#define RF_GZIP_H

#include <stdint.h>

#ifndef RF_GZ_WBITS
#define RF_GZ_WBITS 12	/* the window: 4 KB (the replays' frames repeat every 0.3 to 1.4 KB) */
#endif
#ifndef RF_GZ_HBITS
#define RF_GZ_HBITS 12
#endif
#ifndef RF_GZ_CHAIN
#define RF_GZ_CHAIN 16	/* earlier positions tried for a match */
#endif
#ifndef RF_GZ_BLOCK
#define RF_GZ_BLOCK 8192	/* symbols in a block */
#endif
#if RF_GZ_WBITS > 14
#error "positions are kept in 16 bits: at most a 16 KB window"
#endif

#define RF_GZ_W (1u << RF_GZ_WBITS)
#define RF_GZ_OUT 1024

typedef int (*RfGzSink)(void *ctx, const uint8_t *data, uint32_t len);

typedef struct {
	uint8_t win[2 * RF_GZ_W];	/* the window behind pos, and the input not yet coded */
	uint16_t head[1u << RF_GZ_HBITS];	/* (positions + 1: 0 is none) */
	uint16_t prev[RF_GZ_W];
	uint32_t pos, end;
	/* the block's symbols: a literal (dist 0) or a length with its distance */
	uint16_t sym_lit[RF_GZ_BLOCK];
	uint16_t sym_dist[RF_GZ_BLOCK];
	uint32_t nsym;
	uint16_t freq[286 + 30 + 19];	/* literals and lengths, distances, code lengths */
	uint8_t len[288 + 30 + 19];
	uint16_t code[288 + 30 + 19];
	/* tables made at init */
	uint16_t len_base[29], dist_base[30];
	uint8_t len_extra[29], dist_extra[30];
	uint8_t len_code[256], dist_code[512];
	uint32_t crc_nib[16];
	/* output */
	uint8_t out[RF_GZ_OUT];
	uint32_t nout, bits, nbits;
	uint32_t crc, isize;
	uint32_t total_out;
	RfGzSink sink;
	void *ctx;
	int error;
} RfGz;

void rf_gz_init(RfGz *z, RfGzSink sink, void *ctx);
/* 0, or < 0: the sink failed (then every call fails). */
int rf_gz_write(RfGz *z, const uint8_t *data, uint32_t len);
int rf_gz_finish(RfGz *z);

#endif
