/* sinf and cosf: the game's and tools/fast_trig's in a PowerPC interpreter, the same bits for the same angle?
 * trig_test MEMORY CODE AT PART PARTS COUNT: every angle of COUNT that is PART's. */
#define RAM 0x1800000u
#define STOP 0x81700004u
#include "../../ppc/interp.h"
#define SINF 0x803263D4u
#define COSF 0x80326240u
#define STACK 0x81300000u
static int outside(u32 pc) { (void)pc; return 0; }
static u32 call(u32 pc, u32 x)
{
	for (int n = 0; n < 32; n++) r[n] = 0xCAFE0000u + n;
	for (int n = 0; n < 32; n++) fp[n] = ps1[n] = n + 0.5;
	r[1] = STACK; r[2] = 0x804DF9E0; r[13] = 0x804DB6A0;
	single(1, bf(x));
	interp(pc);
	for (int n = 13; n < 32; n++)
		if (n != 13 && (r[n] != 0xCAFE0000u + n || fp[n] != n + 0.5)) { printf("register %d not kept\n", n); exit(1); }
	if (r[1] != STACK) { printf("stack\n"); exit(1); }
	return fb((float)fp[1]);
}
int main(int argc, char **argv)
{
	u32 at = strtoul(argv[3], 0, 16), part = atoi(argv[4]), parts = atoi(argv[5]);
	u64 count = strtoull(argv[6], 0, 0), i, n = 0;
	u32 seed = 1 + part * 7919;
	u8 *game, *ours;
	FILE *f;
	mem = calloc(1, RAM);
	f = fopen(argv[1], "rb"); fread(mem, 1, 0x1000000, f); fclose(f);
	f = fopen(argv[2], "rb"); fread(mem + off(at, 0x1000), 1, 0x1000, f); fclose(f);
	/* __four_over_pi_m1 is 0 on the disc: the game's own code sets it as it boots. With zeros there, this test
	 * once passed a trig.s that read the wrong one of them. */
	r[1] = STACK; r[2] = 0x804DF9E0; r[13] = 0x804DB6A0;
	interp(0x80326578u);	/* __sinit_trigf_c */
	for (int k = 0; k < 4; k++)
		if (!rd(0x80400778u + 4 * k, 4) || (k && rd(0x80400778u + 4 * k, 4) == rd(0x80400774u + 4 * k, 4))) { printf("the table is not set\n"); return 1; }
	game = mem; ours = malloc(RAM); memcpy(ours, mem, RAM); mem = ours;
	wr(SINF, 0x38A00000u, 4); wr(SINF + 4, 0x48000000u | ((at - SINF - 4) & 0x3FFFFFC), 4);
	wr(COSF, 0x38A00001u, 4); wr(COSF + 4, 0x48000000u | ((SINF + 4 - COSF - 4) & 0x3FFFFFC), 4);
	for (i = part; i < count; i += parts) {
		u32 x, a, b;
		seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
		if (i % 4 == 0) x = seed;				/* any bits */
		else if (i % 4 == 1) x = fb((float)((s32)seed / 2147483648.0 * 7));	/* a joint's angle */
		else if (i % 4 == 2) x = fb((float)((s32)seed / 2147483648.0 * 0.8));
		else x = fb((float)(((s32)(seed >> 8) % 65) * 0.78539816339744830962)) + (seed & 63) - 32;	/* by an eighth of a turn */
		if (i < 64) x = (u32[]){0, 0x80000000u, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFC00000u, 1, 0x80000001u}[i / parts & 7];
		for (int k = 0; k < 2; k++) {
			mem = game;
			a = call(k ? COSF : SINF, x);
			mem = ours;
			b = call(k ? COSF : SINF, x);
			if (a != b && !((a & 0x7FFFFFFFu) > 0x7F800000u && (b & 0x7FFFFFFFu) > 0x7F800000u)) {
				printf("DIFFERENT: %s of %08x (%g): the game %08x, new %08x\n", k ? "cosf" : "sinf", x, bf(x), a, b);
				return 1;
			}
			n++;
		}
	}
	printf("ok %llu\n", (unsigned long long)n);
	return 0;
}
