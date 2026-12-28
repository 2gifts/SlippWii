/* FEASIBILITY ONLY: compresses a file with rf_gzip (PC build), for tools/ranked_feasibility/measure.py. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "rf_gzip.h"
static int sink(void *ctx, const uint8_t *d, uint32_t n) { return fwrite(d, 1, n, (FILE *)ctx) == n ? 0 : -1; }
int main(int argc, char **argv)
{
	FILE *in, *out;
	static uint8_t buf[4096];
	size_t n;
	clock_t t0;
	RfGz *z = malloc(sizeof(RfGz));
	if (argc < 3 || !(in = fopen(argv[1], "rb")) || !(out = fopen(argv[2], "wb")))
		return 2;
	t0 = clock();
	rf_gz_init(z, sink, out);
	while ((n = fread(buf, 1, sizeof(buf), in)) > 0)	/* (the replay writer's piece: 4 KB) */
		if (rf_gz_write(z, buf, (uint32_t)n) < 0)
			return 1;
	if (rf_gz_finish(z) < 0)
		return 1;
	fprintf(stderr, "%u %u %.3f %u\n", z->isize, z->total_out, (double)(clock() - t0) / CLOCKS_PER_SEC, (unsigned)sizeof(RfGz));
	fclose(out);
	return 0;
}
