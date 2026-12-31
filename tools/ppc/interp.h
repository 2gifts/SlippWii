/* A small PowerPC interpreter for the tests that run the game's own code on a PC (tools/fast_anim/test,
 * tools/quiet_icons/test): the instructions that code has, no more. It stops at an unknown one.
 * Before including it: RAM (bytes, at 0x80000000), STOP (the address that ends a call); after: a function
 * `static int outside(u32 pc)`, 1 when it stood in for the code at pc (as a function that returns). */
#ifndef PPC_INTERP_H
#define PPC_INTERP_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32; typedef int64_t s64;
#ifndef WROTE
#define WROTE(o, n)
#endif
static u8 *mem;
static u32 r[32], cr, lr, ctr, ca;
static double fp[32], ps1[32];
static u64 count;
static int outside(u32 pc);

static u32 off(u32 a, u32 n)
{
	u32 o = a - 0x80000000u;
	if (o + n > RAM) { printf("bad address %08x\n", a); exit(2); }
	return o;
}
static u32 rd(u32 a, int n) { u32 o = off(a, n), v = 0; while (n--) v = v << 8 | mem[o++]; return v; }
static void wr(u32 a, u32 v, int n) { u32 o = off(a, n); WROTE(o, n); while (n--) mem[o++] = (u8)(v >> (8 * n)); }
static float bf(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static u32 fb(float f) { u32 v; memcpy(&v, &f, 4); return v; }
static u32 mask(int b, int e) { u32 m = 0xFFFFFFFFu >> b, n = 0xFFFFFFFFu << (31 - e); return b <= e ? m & n : m | n; }
static u32 rotl(u32 v, int s) { return s ? v << s | v >> (32 - s) : v; }
static u32 carry(u32 a, u32 b, u32 c) { u64 v = (u64)a + b + c; ca = (u32)(v >> 32); return (u32)v; }
static void setcr(int f, int lt, int gt, int eq, int so) { cr = (cr & ~(0xFu << (28 - 4 * f))) | (u32)(lt << 3 | gt << 2 | eq << 1 | so) << (28 - 4 * f); }
static void cmps(int f, s32 a, s32 b) { setcr(f, a < b, a > b, a == b, 0); }
static void cmpu(int f, u32 a, u32 b) { setcr(f, a < b, a > b, a == b, 0); }
static void single(int d, double v) { fp[d] = ps1[d] = (float)v; }
/* the exact sum rounded once: every operand here is a single */
static float madd(double a, double c, double b) { return fmaf((float)a, (float)c, (float)b); }

/* what a function may change, changed */
static void clobber(void)
{
	u32 i;
	for (i = 3; i < 13; i++) r[i] = 0xDEAD0000u + i;
	r[0] = 0xDEAD0000u;
	for (i = 0; i < 14; i++) fp[i] = ps1[i] = 12345.0 + i;
	cr = (cr & 0x00FFF000u) | 0x50000005u;
	ctr = 0xDEAD0001u;
}

static void interp(u32 pc)
{
	u32 ran = 0;
	lr = STOP;
	for (;;) {
		u32 i, op, d, a, b, xo, ea, npc = pc + 4; s32 simm;
		if (pc == STOP) break;
		if (outside(pc)) { pc = lr & ~3u; continue; }
		if (++ran > 2000000) { printf("does not end\n"); exit(2); }
		i = rd(pc, 4); op = i >> 26; d = i >> 21 & 31; a = i >> 16 & 31; b = i >> 11 & 31; simm = (int16_t)i;
		ea = (a ? r[a] : 0) + simm;
		switch (op) {
		case 7: r[d] = r[a] * simm; break;
		case 8: r[d] = carry(~r[a], simm, 1); break;
		case 12: r[d] = carry(r[a], simm, 0); break;
		case 10: cmpu(d >> 2, r[a], i & 0xFFFF); break;
		case 11: cmps(d >> 2, r[a], simm); break;
		case 13: r[d] = carry(r[a], simm, 0); cmps(0, r[d], 0); break;
		case 14: r[d] = ea; break;
		case 15: r[d] = (a ? r[a] : 0) + ((u32)simm << 16); break;
		case 24: r[a] = r[d] | (i & 0xFFFF); break;
		case 25: r[a] = r[d] | (i & 0xFFFF) << 16; break;
		case 26: r[a] = r[d] ^ (i & 0xFFFF); break;
		case 27: r[a] = r[d] ^ (i & 0xFFFF) << 16; break;
		case 28: r[a] = r[d] & (i & 0xFFFF); cmps(0, r[a], 0); break;
		case 29: r[a] = r[d] & (i & 0xFFFF) << 16; cmps(0, r[a], 0); break;
		case 20: case 21: case 23: {
			u32 m = mask(i >> 6 & 31, i >> 1 & 31), v = rotl(r[d], op == 23 ? r[b] & 31 : b);
			r[a] = op == 20 ? (r[a] & ~m) | (v & m) : v & m;
			if (i & 1) cmps(0, r[a], 0);
			break; }
		case 16: case 19: {
			u32 bo = d, bi = a, go;
			if (op == 19 && (i >> 1 & 0x3FF) != 16 && (i >> 1 & 0x3FF) != 528) {
				u32 x = cr >> (31 - a) & 1, y = cr >> (31 - b) & 1, v;
				switch (i >> 1 & 0x3FF) {
				case 449: v = x | y; break;
				case 193: v = x ^ y; break;
				case 33: v = !(x | y); break;
				case 257: v = x & y; break;
				case 129: v = x & !y; break;
				case 289: v = x == y; break;
				case 417: v = x | !y; break;
				case 0: cr = (cr & ~(0xFu << (28 - (d & ~3u)))) | (cr >> (28 - (a & ~3u)) & 0xF) << (28 - (d & ~3u)); goto next;
				default: goto bad;
				}
				cr = (cr & ~(1u << (31 - d))) | v << (31 - d);
				break;
			}
			if (!(bo & 4)) ctr--;
			go = ((bo & 4) || ((ctr != 0) ^ (bo >> 1 & 1))) && ((bo & 16) || (cr >> (31 - bi) & 1) == (bo >> 3 & 1));
			ea = op == 16 ? pc + (s32)(int16_t)(i & 0xFFFC) : (i >> 1 & 0x3FF) == 16 ? lr & ~3u : ctr & ~3u;
			if (i & 1) lr = pc + 4;
			if (go) npc = ea;
			break; }
		case 18: ea = pc + ((s32)((i & 0x3FFFFFC) << 6) >> 6); if (i & 1) lr = pc + 4; npc = ea; break;
		case 32: r[d] = rd(ea, 4); break;
		case 33: r[d] = rd(ea, 4); r[a] = ea; break;
		case 34: r[d] = rd(ea, 1); break;
		case 35: r[d] = rd(ea, 1); r[a] = ea; break;
		case 36: wr(ea, r[d], 4); break;
		case 37: wr(ea, r[d], 4); r[a] = ea; break;
		case 38: wr(ea, r[d], 1); break;
		case 39: wr(ea, r[d], 1); r[a] = ea; break;
		case 40: r[d] = rd(ea, 2); break;
		case 41: r[d] = rd(ea, 2); r[a] = ea; break;
		case 42: r[d] = (s32)(int16_t)rd(ea, 2); break;
		case 44: wr(ea, r[d], 2); break;
		case 45: wr(ea, r[d], 2); r[a] = ea; break;
		case 46: for (; d < 32; d++, ea += 4) r[d] = rd(ea, 4); break;
		case 47: for (; d < 32; d++, ea += 4) wr(ea, r[d], 4); break;
		case 48: single(d, bf(rd(ea, 4))); break;
		case 49: single(d, bf(rd(ea, 4))); r[a] = ea; break;
		case 50: { u64 v = (u64)rd(ea, 4) << 32 | rd(ea + 4, 4); memcpy(&fp[d], &v, 8); break; }
		case 52: wr(ea, fb((float)fp[d]), 4); break;
		case 53: wr(ea, fb((float)fp[d]), 4); r[a] = ea; break;
		case 54: { u64 v; memcpy(&v, &fp[d], 8); wr(ea, (u32)(v >> 32), 4); wr(ea + 4, (u32)v, 4); break; }
		case 56: case 57: {	/* psq_l, psq_lu, as the game sets GQR0 and GQR2 to 4 */
			int q = i >> 12 & 7, n = q == 0 ? 4 : q == 3 ? 2 : 1; ea = (a ? r[a] : 0) + ((s32)(i << 20) >> 20);
			double v[2] = {1, 1};
			for (int k = 0; k < (i >> 15 & 1 ? 1 : 2); k++) {
				u32 w = rd(ea + k * n, n);
				if (q == 0) v[k] = bf(w);
				else if (q == 2 || q == 3) v[k] = w;
				else if (q == 4) v[k] = (int8_t)w;
				else goto bad;
			}
			fp[d] = v[0]; ps1[d] = v[1];
			if (op == 57) r[a] = ea;
			break; }
		case 60: case 61:	/* psq_st, psq_stu, floats */
			if (i >> 12 & 7) goto bad;
			ea = (a ? r[a] : 0) + ((s32)(i << 20) >> 20);
			wr(ea, fb((float)fp[d]), 4);
			if (!(i >> 15 & 1)) wr(ea + 4, fb((float)ps1[d]), 4);
			if (op == 61) r[a] = ea;
			break;
		case 4: {	/* ps_merge */
			double x = fp[a], y = ps1[a], z = fp[b], w = ps1[b];
			switch (i >> 1 & 0x3FF) {
			case 528: fp[d] = x; ps1[d] = z; break;
			case 560: fp[d] = x; ps1[d] = w; break;
			case 592: fp[d] = y; ps1[d] = z; break;
			case 624: fp[d] = y; ps1[d] = w; break;
			default: goto bad;
			}
			break; }
		case 31:
			xo = i >> 1 & 0x3FF;
			ea = (a ? r[a] : 0) + r[b];
			switch (xo) {
			case 0: cmps(d >> 2, r[a], r[b]); goto next;
			case 32: cmpu(d >> 2, r[a], r[b]); goto next;
			case 40: r[d] = r[b] - r[a]; goto record_d;
			case 266: r[d] = r[a] + r[b]; goto record_d;
			case 104: r[d] = -r[a]; goto record_d;
			case 235: r[d] = r[a] * r[b]; goto record_d;
			case 444: r[a] = r[d] | r[b]; break;
			case 28: r[a] = r[d] & r[b]; break;
			case 60: r[a] = r[d] & ~r[b]; break;
			case 124: r[a] = ~(r[d] | r[b]); break;
			case 316: r[a] = r[d] ^ r[b]; break;
			case 24: r[a] = r[b] & 32 ? 0 : r[d] << (r[b] & 31); break;
			case 536: r[a] = r[b] & 32 ? 0 : r[d] >> (r[b] & 31); break;
			case 824: ca = (s32)r[d] < 0 && (r[d] & ((1u << b) - 1)); r[a] = (s32)r[d] >> b; break;
			case 8: r[d] = carry(~r[a], r[b], 1); goto record_d;
			case 10: r[d] = carry(r[a], r[b], 0); goto record_d;
			case 138: r[d] = carry(r[a], r[b], ca); goto record_d;
			case 136: r[d] = carry(~r[a], r[b], ca); goto record_d;
			case 202: r[d] = carry(r[a], 0, ca); goto record_d;
			case 200: r[d] = carry(~r[a], 0, ca); goto record_d;
			case 234: r[d] = carry(r[a], ~0u, ca); goto record_d;
			case 232: r[d] = carry(~r[a], ~0u, ca); goto record_d;
			case 954: r[a] = (s32)(int8_t)r[d]; break;
			case 922: r[a] = (s32)(int16_t)r[d]; break;
			case 26: { u32 v = r[d], n = 0; while (n < 32 && !(v >> (31 - n) & 1)) n++; r[a] = n; break; }
			case 278: goto next;	/* dcbt */
			case 151: wr(ea, r[d], 4); goto next;
			case 215: wr(ea, r[d], 1); goto next;
			case 407: wr(ea, r[d], 2); goto next;
			case 663: wr(ea, fb((float)fp[d]), 4); goto next;
			case 343: r[d] = (s32)(int16_t)rd(ea, 2); goto next;
			case 83: r[d] = 0x8000; goto next;	/* mfmsr: interrupts are on; mtmsr: they do not matter here */
			case 146: goto next;
			case 75: r[d] = (u32)((s64)(s32)r[a] * (s32)r[b] >> 32); goto record_d;
			case 11: r[d] = (u32)((u64)r[a] * r[b] >> 32); goto record_d;
			case 491: r[d] = r[b] ? (s32)r[a] / (s32)r[b] : 0; goto record_d;
			case 459: r[d] = r[b] ? r[a] / r[b] : 0; goto record_d;
			case 412: r[a] = r[d] | ~r[b]; break;
			case 476: r[a] = ~(r[d] & r[b]); break;
			case 284: r[a] = ~(r[d] ^ r[b]); break;
			case 23: r[d] = rd(ea, 4); goto next;
			case 87: r[d] = rd(ea, 1); goto next;
			case 279: r[d] = rd(ea, 2); goto next;
			case 790: { u32 v = rd(ea, 2); r[d] = (v & 0xFF) << 8 | v >> 8; goto next; }
			case 534: { u32 v = rd(ea, 4); r[d] = v << 24 | (v & 0xFF00) << 8 | (v >> 8 & 0xFF00) | v >> 24; goto next; }
			case 535: single(d, bf(rd(ea, 4))); goto next;
			case 339: r[d] = (a | b << 5) == 8 ? lr : ctr; goto next;
			case 467: if ((a | b << 5) == 8) lr = r[d]; else ctr = r[d]; goto next;
			case 19: r[d] = cr; goto next;
			case 144: { u32 m = 0; for (int k = 0; k < 8; k++) if (i >> (12 + k) & 1) m |= 0xFu << (4 * k); cr = (cr & ~m) | (r[d] & m); goto next; }
			default: goto bad;
			}
			if (i & 1) cmps(0, r[a], 0);
			break;
		record_d:
			if (i & 1) cmps(0, r[d], 0);
			break;
		case 59: {
			u32 c = i >> 6 & 31;
			switch (i >> 1 & 31) {
			case 18: single(d, (float)fp[a] / (float)fp[b]); break;
			case 20: single(d, fp[a] - fp[b]); break;
			case 21: single(d, fp[a] + fp[b]); break;
			case 25: single(d, (float)fp[a] * (float)fp[c]); break;
			case 28: single(d, madd(fp[a], fp[c], -fp[b])); break;
			case 29: single(d, madd(fp[a], fp[c], fp[b])); break;
			case 30: single(d, -madd(fp[a], fp[c], -fp[b])); break;
			case 31: single(d, -madd(fp[a], fp[c], fp[b])); break;
			default: goto bad;
			}
			break; }
		case 63:
			switch (i >> 1 & 0x3FF) {
			case 0: case 32: setcr(d >> 2, fp[a] < fp[b], fp[a] > fp[b], fp[a] == fp[b], fp[a] != fp[a] || fp[b] != fp[b]); break;
			case 12: single(d, fp[b]); break;
			case 40: fp[d] = -fp[b]; break;
			case 72: fp[d] = fp[b]; break;
			case 264: fp[d] = fabs(fp[b]); break;
			case 15: {	/* fctiwz */
				double x = fp[b];
				u64 v = 0xFFF8000000000000ull | (u32)(!(x > -2147483648.0) ? 0x80000000u : x >= 2147483647.0 ? 0x7FFFFFFF : (s32)x);
				memcpy(&fp[d], &v, 8); break; }
			case 18: fp[d] = fp[a] / fp[b]; break;
			case 20: fp[d] = fp[a] - fp[b]; break;
			case 21: fp[d] = fp[a] + fp[b]; break;
			default: goto bad;
			}
			break;
		default:
		bad:
			printf("instruction %08x at %08x\n", i, pc);
			exit(2);
		}
	next:
		pc = npc;
	}
	count += ran;
}
#endif
