/* A raw DEFLATE decoder (RFC 1951) for the host tests only: every slot's stream and every PUT body
 * decoded exactly (Python's zlib checks real games: tools/test_ranked_replay.py). */
#ifndef TEST_INFLATE_H
#define TEST_INFLATE_H

#include "global.h"

/* Decodes the stream at `in` to its final block: the bytes out (at most outcap), or -1 (bad data, too
 * short, too long). *used: the input it took, in whole bytes (the last one padded). */
long test_inflate(const u8 *in, u32 inlen, u8 *out, u32 outcap, u32 *used);

#endif
