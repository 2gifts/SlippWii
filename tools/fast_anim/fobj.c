/* HSD_FObjInterpretAnim (0x8036B030, sysdolphin's fobj.c) with the same results in less time: a replayed
 * frame spends about a quarter of its time there (docs/FOUR_PLAYERS.md, "Where a replayed frame's time
 * goes"). An FObj is one animated value of a joint, texture or material: a stream of keys, read as its time
 * passes them. The game's code goes through a state machine for each key, keeps every step in memory and
 * reads it back at once, which stalls the CPU. Here a key is read in registers and the FObj written once.
 *
 * What must stay the same, to the bit (a PC runs the game's own code): the FObj's memory whenever other code
 * runs and at the end, the values given to the callback and their order. test/run.py compares both on the
 * game's own animations and on random ones. The value itself still comes from the game's code (FObjUpdateAnim).
 *
 * Position independent, no constants of its own: tools/pic_code.py. */
#pragma GCC optimize("fp-contract=off")	/* (each operation rounded, as the game's) */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char s8;
typedef short s16;

typedef struct FObj {
	struct FObj *next;
	const u8 *ad;		/* 0x04: the next byte of the keys */
	const u8 *ad_head;	/* 0x08 */
	u32 length;		/* 0x0C */
	u8 flags;		/* 0x10: the state (low 4 bits), and below */
	u8 op;			/* 0x11: the last key's kind */
	u8 op_intrp;		/* 0x12: the kind the value is made by now */
	u8 obj_type;		/* 0x13 */
	u8 frac_value;		/* 0x14: how the keys' values are stored */
	u8 frac_slope;		/* 0x15 */
	u16 nb_pack;		/* 0x16: keys left of this kind */
	s16 startframe;		/* 0x18 */
	u16 fterm;		/* 0x1A: frames from this key to the next */
	float time;		/* 0x1C */
	float p0, p1, d0, d1;	/* 0x20 */
} FObj;

#define F_NEW_TERM 0x20		/* fterm is new: the slope is to be worked out */
#define F_KEY_SET 0x40
#define F_KEY_DUE 0x80

#ifndef FRAME
#define FRAME 80
#endif

typedef void (*Update)(void *obj, u32 type, float *value);
#define FObjUpdateAnim ((void (*)(FObj *, void *, Update))0x8036AE70)	/* the game's */
#define ZERO (*(const float *)0x804DE4D0)
#define S32_BIAS (*(const double *)0x804DE4D8)	/* 2^52 + 2^31 */

/* A byte or an unsigned halfword as a float. The game sets these registers (GQR2 to 4) when it starts, and
 * to nothing else afterwards. */
static inline float from_u8(const u8 *p)
{
	float f;
	asm("psq_l %0,0(%1),1,2" : "=f"(f) : "b"(p), "m"(*p));
	return f;
}
static inline float from_s8(const u8 *p)
{
	float f;
	asm("psq_l %0,0(%1),1,4" : "=f"(f) : "b"(p), "m"(*p));
	return f;
}
static inline float from_u16(const u16 *p)
{
	float f;
	asm("psq_l %0,0(%1),1,3" : "=f"(f) : "b"(p), "m"(*p));
	return f;
}
static inline float from_int(int v)
{
	union { u32 w[2]; double d; } u;
	u.w[0] = 0x43300000;
	u.w[1] = (u32)v ^ 0x80000000u;
	return (float)(u.d - S32_BIAS);
}

/* 1 / (1 << n), as the game's division by the int gives it (1 << 31 is negative there). A key's value is a
 * whole number of 16 bits or less, so multiplying by it is exact, as the division is. */
static inline float unit(u32 frac)
{
	union { u32 w; float f; } u;
	u32 n = frac & 31;
	u.w = (127 - n) << 23 | (n == 31 ? 0x80000000u : 0);
	return u.f;
}

/* The FObj from the registers */
#define STORE(state) do { \
	f->ad = ad; f->op = op; f->op_intrp = op_intrp; f->nb_pack = nb; f->fterm = fterm; \
	f->p0 = p0; f->p1 = p1; f->d0 = d0; f->d1 = d1; f->time = time; \
	f->flags = (flags & 0xF0) | (state); \
} while (0)

/* The keys the FObj's time has come to, then its value. entry.s has put `time` in the FObj, which is not at its
 * end (state 0) nor before its start. */
void fobj_keys(FObj *f, void *obj, Update update, float time)
{
	const u8 *ad, *head;
	float term, p0, p1, d0, d1, scale, passed, zero, v, by;
	u32 state, flags, op, op_intrp, nb, fterm, length, frac, how, second, due = F_KEY_DUE;
	/* The frame is the game's, 168 bytes (test/run.py checks): a track with one key gives its callback a value
	 * nobody set, whatever FObjUpdateAnim's frame has there, and that must be what the game's code finds. */
	volatile u8 frame[FRAME];
	asm("" : : "m"(frame));

	flags = f->flags;
	state = flags & 15;
	passed = ZERO;
	term = from_u16(&f->fterm);
	if (state >= 4) {
		/* between two keys */
		if (state == 6)
			goto over;
		time -= term;	/* (the key is due: entry.s) */
		passed = term;
		state = 3;
	}
load:
	zero = ZERO;
	ad = f->ad;
	head = f->ad_head;
	length = f->length;
	op = f->op;
	op_intrp = f->op_intrp;
	nb = f->nb_pack;
	fterm = f->fterm;
	p0 = f->p0;
	p1 = f->p1;
	d0 = f->d0;
	d1 = f->d1;
	frac = f->frac_value;
	scale = unit(frac);

	for (;;) {
		if (state == 3) {
			/* how long until the next key */
			if (flags & due) {
				STORE(3);
				FObjUpdateAnim(f, obj, update);
				flags = f->flags;
				time = f->time;
				term = passed;	/* (any: read again below. Not kept, it needs no register saved) */
				due = 0;	/* (done, also if there was no callback to clear it) */
				goto load;	/* (sooner than keeping everything over the call) */
			}
			if ((u32)(ad - head) >= length)
				break;
			/* A run of keys of one byte each, held or in a line: an animation asked for at a frame starts
			 * at its first key and passes all those before that frame. */
			if (op - 1 <= 1 && frac >> 5 == 4) {
				const u8 *end = head + length;
				while (nb && end - ad >= 2 && ad[0] < 0x80) {
					term = from_u8(ad);
					flags |= F_NEW_TERM;
					fterm = *ad;
					p0 = p1;
					p1 = from_u8(ad + 1) * scale;
					ad += 2;
					nb--;
					op_intrp = op;
					d0 = d1;
					d1 = zero;
					if (!(term <= time))
						goto wait;
					time -= term;
					passed = term;
				}
				if (ad >= end)
					break;
			}
			fterm = *ad;
			if (fterm < 0x80) {
				term = from_u8(ad++);
			} else {
				u32 shift = 7, b;
				ad++;
				fterm &= 0x7F;
				do {
					b = *ad++;
					fterm |= (b & 0x7F) << shift;
					shift += 7;
				} while (b & 0x80);
				fterm &= 0xFFFF;
				term = from_int(fterm);
			}
			flags |= F_NEW_TERM;
			state = 2;
		}
		/* the next key (state 1: the first) */
		if ((u32)(ad - head) >= length)
			break;
		op_intrp = op;
		if (!nb) {
			u32 b = *ad++, shift = 3;
			op = b & 15;
			nb = ((b >> 4) & 7) + 1;
			while (b & 0x80) {
				b = *ad++;
				nb += (b & 0x7F) << shift;
				shift += 7;
			}
		}
		nb = (nb - 1) & 0xFFFF;
		if (op - 1 > 5) {	/* (no such kind: the game stops here) */
			STORE(state);
			return;
		}
		second = 0;
		how = frac;
		by = scale;
		if (op == 5) {
		slope:
			how = f->frac_slope;
			by = unit(how);
		}
		/* a value (parseFloat) */
		switch (how >> 5) {
		case 4:
			v = from_u8(ad++) * by;
			break;
		case 3:
			v = from_s8(ad++) * by;
			break;
		case 1:
		case 2: {
			int n = ad[1] << 8 | ad[0];
			if (how >> 5 == 1)
				n = (s16)n;
			v = from_int(n) * by;
			ad += 2;
			break;
		}
		default:
			v = zero;
			if (!how) {
				union { u32 w; float f; } u;
				asm("lwbrx %0,0,%1" : "=r"(u.w) : "r"(ad), "m"(*(const u32 *)ad));
				v = u.f;
				ad += 4;
			}
		}
		switch (op) {
		case 4:
			if (!second) {
				p0 = p1;
				p1 = v;
				second = 1;
				goto slope;
			}
			d0 = d1;
			d1 = v;
			break;
		case 5:
			d0 = d1;
			d1 = v;
			continue;
		case 6:
			if (flags & F_KEY_SET) {
				op_intrp = op;
				flags = (flags & ~F_KEY_SET) | F_KEY_DUE;
				due = F_KEY_DUE;
				p0 = p1;
			}
			p1 = v;
			flags |= F_KEY_SET;
			break;
		default:
			p0 = p1;
			p1 = v;
			if (op == 3 || op_intrp != 5) {
				d0 = d1;
				d1 = zero;
			}
		}
		if (state == 1) {
			state = 3;
			continue;
		}
		if (!(term <= time)) {
		wait:
			STORE(4);
			goto show;
		}
		time -= term;
		passed = term;
		state = 3;
	}
	STORE(state);
over:	/* past the last key */
	f->time = f->time + passed;
	if (f->flags & F_KEY_SET) {
		f->op_intrp = f->op;
		f->flags = (f->flags & ~F_KEY_SET) | F_KEY_DUE;
		f->p0 = f->p1;
	}
	FObjUpdateAnim(f, obj, update);
	return;
show:
	FObjUpdateAnim(f, obj, update);
	f->flags = (f->flags & 0xF0) | 5;
}
