/* Offline timing tests (README.md): plays Melee's offline modes by itself, so the latency probe
 * (tools/latency_probe) has presses to time in real matches, not only on the main menu.
 *
 * Runs at the end of every PADRead (pad_hook.s), before the probe sees the pads. It goes to the
 * mode asked for, starts a match (characters and stage from a rotation), presses buttons on
 * port 1, ends the match after a while and starts the next. All state is at BOT, a fixed address
 * in Melee's unused tournament mode code (as Slippi Nintendont's own codes are).
 *
 * Addresses: Melee NTSC 1.02, names from the Melee decompilation.
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

typedef struct {
	/* set by run.py (a Gecko 04 code each) */
	u32 mode;		/* 0x00 the mode to test: 1 main menu, 2 VS, 0x1C training, 8 Slippi's number */
	u32 match_frames;	/* 0x04 how long a match lasts, from its first frame (not its loading) */
	u32 first;		/* 0x08 where in the rotation to start */
	u32 stall_every;	/* 0x0C match frames between stalls (0: none) */
	u32 stall_us;		/* 0x10 how long each keeps the game busy */
	u32 busy_us;		/* 0x14 extra work in every frame */
	/* state */
	u32 magic, scene, polls, rng, pressing;
	u32 matches;		/* 0x2C */
	u32 scene_loops;	/* 0x30 frames worked out in this scene */
	u32 main_pc, main_lr;	/* 0x34 where the interrupted thread was: for a game that hangs */
} Bot;
#define BOT ((volatile Bot *)0x80199000u)
#define MAGIC 0x54494D45u

#define SCENE (*(volatile u32 *)0x80479D30u)	/* mode << 24 | ... | state */
#define ChangeMode ((void (*)(int))0x801A42F8)	/* gm_ChangeGameModeAfterCurrentScene */
#define SetNextState ((void (*)(int))0x801A42A0)	/* gm_SetNextGameModeStateId */
#define EndScene ((void (*)(void))0x801A4B60)	/* gm_801A4B60 */
#define CSS_DATA 0x804807B0u	/* gmVsMelee_CssData: its VsModeData at + 8 */
#define TRAINING_CSS_DATA 0x8048E230u

static u8 pick(u32 packed_hi, u32 packed_lo, u32 i)
{
	i &= 7;
	return (u8)((i < 4 ? packed_hi : packed_lo) >> (24 - 8 * (i & 3)));
}

/* Who plays the next match, and where, into a VsModeData */
static void set_match(u8 *vs)
{
	volatile Bot *b = BOT;
	u32 n = b->first + b->matches, i;
	/* Fox, Marth, Falco, Sheik, Falcon, Peach, Ice Climbers, Jigglypuff */
	int a = pick(0x02091413, 0x000C0E0F, n), c = pick(0x02091413, 0x000C0E0F, n * 3 + 1);
	/* Final Destination, Battlefield, Yoshi's Story, Dream Land, Fountain, Stadium, FD, BF */
	int stage = pick(0x201F081C, 0x0203201F, n);
	u8 *p = vs + 8 + 0x60;
	*(u16 *)(vs + 8 + 0x0E) = (u16)stage;
	for (i = 0; i < 4; i++, p += 0x24) {
		/* (training makes its spare CPU players from the first: all of them need a fighter) */
		p[0] = i == 0 ? a : i == 1 || b->mode != 2 ? c : 0x21;
		p[1] = i == 0 ? 0 : i == 1 ? 1 : 3;	/* a person, a CPU player, nobody */
		p[3] = i == 1;				/* its costume: never the same as port 1's */
		p[0xF] = 5;				/* CPU level */
	}
}

/* gmVsMelee_EnterVs and training's (gm_801B1F70), before they read it */
void bot_match(u8 *vs)
{
	set_match(vs);
	BOT->matches++;
}

static u32 next(volatile Bot *b)
{
	u32 x = b->rng;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	b->rng = x;
	return x;
}

/* PADRead's end: status is PADStatus[4], 12 bytes each. Presses only: this can be an interrupt, in
 * the middle of a load. */
void bot_pad(u8 *status)
{
	volatile Bot *b = BOT;
	u32 mode = SCENE >> 24, state = SCENE & 0xFF, t = b->polls++, r, count;
	u32 context = *(volatile u32 *)0x800000D4u;	/* (OSContext: lr at + 0x84, srr0 at + 0x198) */
	if (context >= 0x80000000u && context < 0x81800000u) {
		b->main_pc = *(volatile u32 *)(context + 0x198);
		b->main_lr = *(volatile u32 *)(context + 0x84);
	}
	status[10] = 0;		/* a controller is in port 1, with a new answer */
	if (mode == 0x28 || mode == 0x29 || mode == 0x27) {	/* starting up: through its questions */
		if (t % 40 < 3)
			status[0] |= 0x01;	/* A */
		return;
	}
	if (mode != b->mode || b->scene_loops < 30)
		return;
	if (mode == 1 || mode == 8) {	/* the main menu, or mode 8's character select: up and down */
		if (t % 53 < 4)
			status[1] |= (t / 53) & 1 ? 0x08 : 0x04;
		return;
	}
	if (state != 2 || b->scene_loops >= b->match_frames)
		return;
	/* a match: a press of A, B, X or Y, held for 4 polls, 49 to 56 polls after the last one.
	 * `pressing`: the button << 8 | a count up to 56, from a number between 0 and 7 */
	if (!b->pressing) {
		r = next(b);
		b->pressing = (r & 7) | 0x100 << ((r >> 4) & 3);
	}
	r = b->pressing;
	count = r & 0xFF;
	if (count >= 8 && count < 12)
		status[0] |= (u8)(r >> 8);
	b->pressing = count >= 56 ? 0 : r + 1;
}

u32 tb(void);

/* Each frame the game works out (HSD_PerfSetStartTime, in its loop): leaves a scene when it is time
 * to, and takes the CPU's time when a test asks for it */
void bot_loop(void)
{
	volatile Bot *b = BOT;
	u32 scene = SCENE & 0xFF0000FF, mode = scene >> 24, state = scene & 0xFF, n, us, start;
	if (b->magic != MAGIC) {
		b->magic = MAGIC;
		b->rng = 0x9E3779B9u + b->first * 7919;
		b->scene = ~0u;
	}
	if (scene != b->scene) {
		b->scene = scene;
		b->scene_loops = 0;
	}
	n = ++b->scene_loops;
	if (mode == 0x28 || mode == 0x29 || mode == 0x27)
		return;
	if (mode != b->mode || (mode != 1 && mode != 8 && state != 0 && state != 2) ||
	    (mode != 1 && mode != 8 && state == 2 && n >= b->match_frames)) {
		/* somewhere else, a match's results, or its end: to the test's mode, from its start */
		if (n == 60 || (mode == b->mode && state == 2)) {
			ChangeMode((int)b->mode);
			EndScene();
		}
		return;
	}
	if (mode != 1 && mode != 8 && state == 0) {	/* the character select screen: straight on to the match */
		if (n == 60) {
			/* (so that Melee loads these fighters' sounds as it leaves) */
			set_match((u8 *)(mode == 2 ? CSS_DATA : TRAINING_CSS_DATA) + 8);
			SetNextState(2);
			EndScene();
		}
		return;
	}
	us = b->busy_us;
	if (b->stall_every && n % b->stall_every == 0)
		us += b->stall_us;
	start = tb();
	while (us && tb() - start < us * 40 + us / 2)	/* 40.5 a microsecond */
		;
}
