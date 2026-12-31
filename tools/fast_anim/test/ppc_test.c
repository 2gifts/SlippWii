/* Runs the game's HSD_FObjInterpretAnim and tools/fast_anim's in a small PowerPC interpreter, on the same
 * FObjs, and compares after every call: the FObj, the callback's arguments, and the FObj as each callback
 * saw it. test/run.py builds it and gives it: the game's memory, the new code, its address, tracks. */
#define RAM 0x1800000u
#define STOP 0x81700004u
#include "../../ppc/interp.h"

#define OLD 0x8036B030u
#define CALLBACK 0x81700000u
#define OBJ 0x81100000u		/* the FObj */
#define DATA 0x81200000u	/* its keys */
#define STACK 0x81300000u
static u8 stacks[2][0x400];	/* each version's own, kept from call to call */
typedef struct { u32 type, value, sum, kind; } Call;
static Call calls[64];
static int ncalls;
static u32 sum_of(u32 a) { u32 h = 2166136261u; for (int i = 0; i < 0x30; i++) h = (h ^ mem[off(a + i, 1)]) * 16777619u; return h; }

static int outside(u32 pc)
{
	if (pc != CALLBACK) return 0;
	if (ncalls < 64) calls[ncalls] = (Call){r[4], rd(r[5], 4), sum_of(OBJ), rd(OBJ + 18, 1)};
	ncalls++;
	if (r[3] != 0x81234560) { printf("callback: wrong object\n"); exit(2); }
	clobber();
	return 1;
}

static void run(u32 pc, u32 rate)
{
	ncalls = 0;
	r[1] = STACK; r[3] = OBJ; r[4] = 0x81234560; r[5] = CALLBACK; r[2] = 0x804DF9E0; r[13] = 0x804DB6A0;
	single(1, bf(rate));
	interp(pc);
}

static u32 seed = 1;
static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }

int main(int argc, char **argv)
{
	u32 new = strtoul(argv[3], 0, 16), n, k, tracks = 0, bad = 0, garbage = 0;
	u64 total = 0, done = 0, was = 0, now = 0, values = 0;
	int fuzz = atoi(argv[5]), runs = fuzz / 10;	/* the first are long runs of held keys, asked for at a frame */
	u64 part[3][3] = {{0}};
	for (n = 0; n < 0x400; n++) stacks[0][n] = stacks[1][n] = n * 37 + (n >> 3);
	FILE *f;
	mem = calloc(1, RAM);
	f = fopen(argv[1], "rb"); fread(mem, 1, 0x1000000, f); fclose(f);
	f = fopen(argv[2], "rb"); fread(mem + off(new, 0x4000), 1, 0x4000, f); fclose(f);
	f = fopen(argv[4], "rb");
	static u8 keys[0x20000];
	for (;; tracks++) {
		u8 h[12]; u32 len, frames, fv, fs; static const float rates[] = {1, 1, 1, 1, 0.5f, 1.5f, 0.75f, 2, 3.37f, 0, 0.1f, 7};
		if (tracks < (u32)fuzz) {	/* keys at random */
			static const u8 fr[] = {0, 0x20, 0x40, 0x60, 0x80};
			len = 1 + rnd() % 60; frames = 40 + rnd() % 60;
			fv = fr[rnd() % 5]; fs = fr[rnd() % 5];
			if (fv) fv |= rnd() % 32;
			if (fs) fs |= rnd() % 32;
			if (rnd() % 50 == 0) fv = rnd() & 0xFF;
			for (n = 0; n < sizeof keys; n++) keys[n] = 0;
			if (tracks < (u32)runs) {
				u32 c = 2 + rnd() % 120;
				fv = 0x80 | (rnd() & 1 ? 0 : rnd() % 8); frames = c + 3; n = 0;
				keys[n++] = (1 + rnd() % 2) | ((c - 1) & 7) << 4 | (c > 8 ? 0x80 : 0);
				if (c > 8) keys[n++] = (c - 1) >> 3;
				while (c--) { keys[n++] = rnd(); keys[n++] = rnd() % 20 ? 1 : rnd() % 9; }
				len = n;
			} else
			for (n = 0; n < len;) {	/* packs of keys, laid out as the game reads them */
				u32 op = 1 + rnd() % 6, c = 1 + rnd() % (rnd() % 8 ? 8 : 40);
				if (rnd() % 200 == 0) op = rnd() & 15;
				keys[n++] = op | ((c - 1) & 7) << 4 | (c > 8 ? 0x80 : 0);
				if (c > 8) keys[n++] = (c - 1) >> 3;
				while (c--) {
					for (int part = 0; part < 2; part++) {
						u32 q = part ? fs : fv;
						int size = !q ? 4 : q >> 5 == 1 || q >> 5 == 2 ? 2 : q >> 5 == 3 || q >> 5 == 4 ? 1 : 0;
						if (part ? op != 4 && op != 5 : op == 5) continue;
						if (size == 4) { u32 v = fb((float)((s32)rnd() % 100000) / 777.0f); for (int j = 0; j < 4; j++) keys[n++] = v >> (8 * j); }
						else while (size--) keys[n++] = rnd();
					}
					if (op != 5) { u32 w = rnd() % 6 ? rnd() % 5 : rnd() % 300; if (w > 127) { keys[n++] = w & 127 | 128; keys[n++] = w >> 7; } else keys[n++] = w; }
				}
			}
			if (rnd() % 4) len = n;
			h[8] = 0;
		} else {
			if (fread(h, 1, 12, f) != 12) break;
			len = h[0] << 24 | h[1] << 16 | h[2] << 8 | h[3]; frames = h[4] << 8 | h[5]; fv = h[6]; fs = h[7];
			memset(keys, 0, 64 + (len < 0x1FF00 ? len : 0));
			if (len > 0x1FF00 || fread(keys, 1, len, f) != len) { printf("bad track file\n"); return 2; }
		}
		memcpy(mem + off(DATA, len), keys, len + 64);
		u8 a[0x30], z[0x30]; float start = rnd() % 4 ? 0 : -(float)(rnd() % 4);
		memset(a, 0, 0x30);
		{ u8 *s = mem + off(OBJ, 0x30); memset(s, 0, 0x30); wr(OBJ, rnd() & 1 ? OBJ + 0x100 : 0, 4); wr(OBJ + 4, DATA, 4); wr(OBJ + 8, DATA, 4);
		  wr(OBJ + 12, len, 4); wr(OBJ + 16, 1, 1); wr(OBJ + 19, 5, 1); wr(OBJ + 20, fv, 1); wr(OBJ + 21, fs, 1); wr(OBJ + 28, fb(start), 4); memcpy(a, s, 0x30); }
		for (k = 0; k < frames + 6; k++) {
			u32 rate = fb(k ? tracks & 3 ? 1.0f : rates[rnd() % 12] : tracks & 4 ? 0 : (float)(rnd() % (frames + 1)));
			Call c1[64]; int n1; u8 r1[0x30]; int p = tracks < (u32)runs ? 0 : tracks < (u32)fuzz ? 1 : 2;
			for (int pass = 0; pass < 2; pass++) {
				memcpy(mem + off(OBJ, 0x30), a, 0x30);
				for (n = 14; n < 32; n++) { r[n] = 0xCAFE0000u + n; fp[n] = ps1[n] = n + 0.5; }
				memcpy(mem + off(STACK - 0x400, 0x400), stacks[pass], 0x400);
				count = 0;
				run(pass ? new : OLD, rate);
				for (n = 14; n < 32; n++) if (r[n] != 0xCAFE0000u + n || fp[n] != n + 0.5) { printf("register %u not kept (pass %d)\n", n, pass); return 1; }
				if (r[1] != STACK) { printf("stack\n"); return 1; }
				memcpy(stacks[pass], mem + off(STACK - 0x400, 0x400), 0x400);
				part[p][pass] += count; part[p][2] += pass;
				if (!pass) { was += count; memcpy(c1, calls, sizeof c1); n1 = ncalls; memcpy(r1, mem + off(OBJ, 0x30), 0x30); }
				else now += count;
			}
			memcpy(z, mem + off(OBJ, 0x30), 0x30);
			total++;
			values += n1;
			for (int j = 0; j < n1 && j < 64; j++) garbage += !c1[j].kind || c1[j].kind > 6;
			if (n1 != ncalls || memcmp(c1, calls, (n1 < 64 ? n1 : 64) * sizeof(Call)) || memcmp(r1, z, 0x30)) {
				if (bad++ < 5) {
					printf("DIFFERENT: track %u%s call %u, rate %08x, fracs %02x %02x, length %u, callbacks %d/%d\n  before", tracks, tracks < (u32)fuzz ? " (random)" : "", k, rate, fv, fs, len, n1, ncalls);
					for (n = 0; n < 0x30; n++) printf("%s%02x", n % 4 ? "" : " ", a[n]);
					printf("\n  game  "); for (n = 0; n < 0x30; n++) printf("%s%02x", n % 4 ? "" : " ", r1[n]);
					printf("\n  new   "); for (n = 0; n < 0x30; n++) printf("%s%02x", n % 4 ? "" : " ", z[n]);
					printf("\n  keys  "); for (n = 0; n < 24; n++) printf(" %02x", keys[n]);
					printf("\n");
					for (int j = 0; j < 2 && j < n1; j++) printf("  callback %u %08x %08x / %u %08x %08x\n", c1[j].type, c1[j].value, c1[j].sum, calls[j].type, calls[j].value, calls[j].sum);
				}
				break;
			}
			memcpy(a, z, 0x30);
			if (!p) {	/* asked for again, as HSD_FObjReqAnim does */
				memcpy(mem + off(OBJ, 0x30), a, 0x30);
				wr(OBJ + 4, DATA, 4); wr(OBJ + 16, 1, 1); wr(OBJ + 17, 0, 2); wr(OBJ + 22, 0, 2); wr(OBJ + 26, 0, 2);
				wr(OBJ + 28, fb((float)(rnd() % frames)), 4); for (n = 32; n < 48; n += 4) wr(OBJ + n, 0, 4);
				memcpy(a, mem + off(OBJ, 0x30), 0x30);
			}
			if ((a[16] & 15) == 0) break;
		}
		done = tracks;
	}
	(void)done;
	printf("%s: %u tracks (%d random), %llu calls, %llu values compared, %u different; %u of a kind the game sets no value for\n"
	       "instructions a call: the game %.0f, new %.0f\n", bad ? "FAILED" : "ok", tracks, fuzz,
	       (unsigned long long)total, (unsigned long long)values, bad, garbage, (double)was / total, (double)now / total);
	for (n = 0; n < 3; n++) if (part[n][2])
		printf("  %s: the game %.0f, new %.0f\n", n ? n == 1 ? "random keys" : "the fighters' tracks" : "long runs of keys", (double)part[n][0] / part[n][2], (double)part[n][1] / part[n][2]);
	return bad != 0;
}
