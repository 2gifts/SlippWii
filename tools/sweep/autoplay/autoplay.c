/* Autoplay for the automated Slippi Online sweep (see glue.s): plays one
 * controller port through Slippi's online menus and games, the same way on
 * a Wii and in Dolphin, following a plan of rounds (character, stage).
 *
 * Built position independent (build_autoplay.py checks): no globals, no
 * constant data, no jump tables; floats come from the Bot struct. Addresses
 * are Melee NTSC 1.02 and Slippi's online code (slippi-ssbm-asm):
 *   0x80479D30 scene controller (major << 24 ... minor)
 *   0x804A04F0 menu flow: current menu (u8), hovered option (u16 at +2)
 *   0x804D6CF0 the port in control of the CSS (r13 - 0x49B0)
 *   0x804A0BC0 CSS cursors (pointer per port; x at +0x0C, y at +0x10)
 *   0x803F0B24 CSS icons (0x1C each; bounds l, r, u, d at +0x0C..+0x18)
 *   0x804D6CAE SSS: the hovered stage icon
 *   0x804D6643 Slippi: name entry mode (r13 - 0x505D; 1 = connect code)
 *
 * Built with -DAP_RANKED (build_autoplay.py, a plan whose "mode" is "ranked"; test builds only): the
 * Ranked bot. It chooses Ranked on the Online Play menu, plays the set's GameSetup scene (strikes,
 * bans, the stage pick, character and colour) with the buttons a player uses, and plays each game to
 * the end its plan names: a win, a loss by real stock losses, or a tie on the timer. What only Direct,
 * Teams and the test modes use is left out of it, for room in the boot codes.
 */
typedef unsigned char u8;
typedef signed char s8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

typedef struct {
	u16 button;
	s8 sx, sy, cx, cy;
	u8 l, r, aa, ab;
	s8 err;
	u8 pad;
} Pad;

#define MAGIC 0x4155544Fu	/* 'AUTO' */
#define PLAN_MAX 64
#if !defined(AP_RANKED) && !defined(AP_SMALL)
#define AP_FULL	/* the bots that grab, that shield and that play as a hand on a controller: not in the build for size, which has no room, nor in Ranked's */
#endif

typedef struct {
	/* filled in by build_autoplay.py */
	u32 magic;		/* 0x00 */
	u8 port;		/* 0x04 the controller port to play */
	u8 plan_len;		/* 0x05 */
	u8 lras_s;		/* 0x06 seconds before quitting a game with L+R+A+Start (0: never) */
	u8 seed;		/* 0x07 */
	float one;		/* 0x08 1.0 */
	float half;		/* 0x0C 0.5 */
	u8 plan[PLAN_MAX][2];	/* 0x10 per round: CSS icon, SSS icon (0xFF: any) */
	/* state, 0x90 on */
	u32 polls;		/* 0x90 */
	u32 scene;		/* 0x94 */
	u32 scene_polls;	/* 0x98 */
	u32 rng;		/* 0x9C */
	u8 round;		/* 0xA0 games started */
	u8 step;		/* 0xA1 */
	u8 hold;		/* 0xA2 */
	u8 installed;		/* 0xA3 */
	u16 buttons;		/* 0xA4 the current in-game action */
	s8 sx, sy, cx, cy;	/* 0xA6 */
	u8 tl, tr;		/* 0xAA */
	u16 scan_t;		/* 0xAC */
	u16 entry_polls;	/* 0xAE polls since the name entry opened */
	u32 last;		/* 0xB0 the last action (diagnostics) */
	u32 cursor;		/* 0xB4 the stage select cursor's JObj (0 until found) */
	/* filled in by build_autoplay.py; bit n: the game of round n + 1 */
	u8 timer_s;		/* 0xB8 the timer jumps to this many seconds, in the rounds of timer_rounds */
	u8 timer_rounds;	/* 0xB9 */
	u8 idle_rounds;		/* 0xBA no inputs in a game: nobody is KO'd, it runs to the timer */
	u8 over_limit[2];	/* 0xBB per port: over the ledge grab limit, near the end of these rounds */
	u8 no_text_fix_rounds;	/* 0xBD tools/text_args/ taken out of Melee, to show what it prevents */
	u8 person;		/* 0xBE the stick moves as a person's does (next_frame) */
	u8 mode;		/* 0xBF the Online Play option to choose: 3 Teams, 4 Party (0: Direct, 2) */
	s32 played;		/* 0xC0 the game's frames in_game has made inputs for */
	s8 jx, jy;		/* 0xC4 the stick's unsteadiness this frame */
	u8 team;		/* 0xC6 (build_autoplay.py) Teams: the team to pick with Slippi's button: 0 red, 1 blue, 2 green */
	u8 grabby;		/* 0xC7 (build_autoplay.py) the bot grabs: goes to its opponent, grabs, pummels, throws, mashes */
#ifdef AP_RANKED
	u8 ranked;		/* 0xC8 (build_autoplay.py) the Online Play option is Ranked (0): an explicit choice, as mode 0 is Direct */
	u8 gs_step;		/* 0xC9 GameSetup: the step the next three are for (0xFF: none yet) */
	u8 gs_mask;		/* 0xCA GameSetup: the selectors this bot chose in it (bit 7: colour changed) */
	u8 gs_moves;		/* 0xCB GameSetup: the selector moves in it */
	u8 outcome[16];		/* 0xCC (build_autoplay.py) 2 bits a game, game n at bits 2(n % 4) of byte n / 4:
				 * 0 the random bot, 1 win, 2 lose (its stocks lost), 3 tie (on the timer, timer_s) */
	u8 dwell[16];		/* 0xDC (build_autoplay.py) 2 bits a game, as outcome: its GameSetup's steps taken at
				 * once (0), or each after a player's pause (game_setup): 1 a later game's, 2 the
				 * first game's strikes */
	u32 gs_at;		/* 0xEC GameSetup: the scene's poll this bot's current step came at */
	u8 ledge[16];		/* 0xF0 (build_autoplay.py) 2 bits a game, as outcome: over the ledge grab limit near the
				 * timer's end, bit 0 this bot's player, bit 1 its opponent (ledge_over; a tie's game) */
#else
	u8 shieldy;		/* 0xC8 (build_autoplay.py) one bot shields and smash-DIs out of its shield's hitlag, the other attacks it */
	u8 hands_off;		/* 0xC9 (build_autoplay.py) in a game the controller in the port plays, not the bot, until the bot quits it */
	u8 clock;		/* 0xCA (build_autoplay.py) presses on the clock (clock_press) */
	u8 clock_n;		/* 0xCB the number of the press on the clock being made or next */
	u32 clock_at;		/* 0xCC the time base when that press begins (0: not chosen yet this scene) */
	u32 clock_len;		/* 0xD0 how long it is held, in the time base's ticks */
	u32 clock_rng;		/* 0xD4 its own random numbers, so the bot's game inputs stay as without it */
	u8 hand;		/* 0xD8 (build_autoplay.py) the plan is played on the clock, as a hand on a controller does (hand_pad) */
	u8 hand_polls;		/* 0xD9 (build_autoplay.py) and the controller asked this many times a refresh, on a Wii */
	u32 hand_t0;		/* 0xDC the time base when step 60 of the plan could begin (0: not yet this game) */
	u32 hand_n;		/* 0xE0 steps made */
	struct { u32 at, w[2]; } hands[8];	/* 0xE4 the newest: when each begins, its pad's first 8 bytes */
#endif
} Bot;
/* build_autoplay.py writes these offsets, and glue.s's bot_data holds this much */
#ifdef AP_RANKED
typedef char bot_layout_check[(__builtin_offsetof(Bot, ranked) == 0xC8 && __builtin_offsetof(Bot, outcome) == 0xCC
                               && __builtin_offsetof(Bot, dwell) == 0xDC && __builtin_offsetof(Bot, ledge) == 0xF0
                               && sizeof(Bot) <= 0x100) ? 1 : -1];
#else
typedef char bot_layout_check[(__builtin_offsetof(Bot, shieldy) == 0xC8 && __builtin_offsetof(Bot, clock) == 0xCA
                               && __builtin_offsetof(Bot, hand) == 0xD8 && __builtin_offsetof(Bot, hand_polls) == 0xD9
                               && sizeof(Bot) <= 0x200) ? 1 : -1];
#endif

#define B_LEFT 0x0001
#define B_RIGHT 0x0002
#define B_DOWN 0x0004
#define B_UP 0x0008
#define B_Z 0x0010
#define B_R 0x0020
#define B_L 0x0040
#define B_A 0x0100
#define B_B 0x0200
#define B_X 0x0400
#define B_Y 0x0800
#define B_START 0x1000

#define PADREAD 0x8034DA00u

void flush_code(u32 address, u32 bytes);

static u32 rd32(u32 a) { return *(volatile u32 *)a; }
static u8 rd8(u32 a) { return *(volatile u8 *)a; }
#ifndef AP_RANKED
static u16 rd16(u32 a) { return *(volatile u16 *)a; }
#endif
static float rdf(u32 a) { return *(volatile float *)a; }

static int valid_ptr(u32 p)
{
	return p >= 0x80000000u && p < 0x81800000u;
}

/* The input latency probe (tools/latency_probe), when the build has it: it follows the bot's
 * presses as a controller's, from this reading on. Found through the branch the code handler
 * put at its hook; lat_pad(status) is its second instruction. */
#define PROBE_HOOK 0x803762A8u
static void tell_probe(Pad *status)
{
	u32 insn = rd32(PROBE_HOOK), disp = insn & 0x03FFFFFCu;
	if (insn >> 26 != 18 || (insn & 3))
		return;
	if (disp & 0x02000000u)
		disp |= 0xFC000000u;
	((void (*)(Pad *))(PROBE_HOOK + disp + 4))(status);
}

void autoplay_install(Bot *b, u32 wrapper, u32 tramp)
{
	volatile u32 *pad = (volatile u32 *)PADREAD;
	u32 want = 0x48000000u | ((wrapper - PADREAD) & 0x03FFFFFCu);
	u32 *t = (u32 *)tramp;
	if (b->magic != MAGIC || *pad == want)
		return;
	t[0] = *pad;	/* PADRead's first instruction: position independent in both */
	t[1] = 0x48000000u | ((PADREAD + 4 - (tramp + 4)) & 0x03FFFFFCu);
	flush_code(tramp, 8);
	*pad = want;
	flush_code(PADREAD, 4);
	b->installed++;
}

#ifndef AP_RANKED
static u32 time_base(void)
{
	u32 t;
	__asm__ volatile ("mftb %0" : "=r"(t));
	return t;
}
#endif

/* Presses on the clock (run_sweep.py --clock-presses). A person presses at an instant the console
 * doesn't choose: when the game is held up (an input wait, a stall), the press waits for the next
 * read, or ends before any read returns it. The bot's own presses follow the game's frames and so
 * never meet a stall. These follow the time base: d-pad left (which Melee's games and main menu
 * ignore), held 20 to 100 ms (longer than the 16.7 ms between two fresh controller answers, so a
 * steady console reads each one), the next one 2.5 to 3.3 s after its start. The probe
 * (tools/latency_probe) follows one press at a time and is blind after one the game never plays
 * for 90 refreshes and then 40 reads (online one a frame): about 2.2 s, and with a 150 ms stall and
 * the press's own age 2.4 s. So every press comes when the probe is free for it, and one it never
 * reports is one the game lost, not one the probe missed. While held, every read returns
 * the press's age then and its number in the six analog values, inside Melee's dead zones, the way
 * the test controller does (tools/latency/tadpole), so the probe and analyze.py read them unchanged.
 * A press that no read returned leaves its number missing among those reported; one that a read
 * returned and no frame played is one of the probe's timeouts. */
#define TB_MS 60750u		/* the time base's ticks in a millisecond (bus 243 MHz / 4) */
#define TB_16US 972u
#ifndef AP_RANKED
static void clock_press(Bot *b, Pad *o)
{
	u32 now = time_base(), age, a, x, n0, n1, n2, n3, k;
	if (!b->clock_at) {
		b->clock_rng = 0x2545F491u ^ b->seed ^ now;
		b->clock_at = (now + TB_MS * 1000) | 1;
		b->clock_len = TB_MS * 50;
	}
	age = now - b->clock_at;
	if ((s32)age < 0)
		return;
	if (age >= b->clock_len) {
		/* that press is over (returned by a read or not): the next one */
		x = b->clock_rng;
		x ^= x << 13;
		x ^= x >> 17;
		x ^= x << 5;
		b->clock_rng = x;
		b->clock_n++;
		b->clock_at += TB_MS * (2500 + x % 800);
		if ((s32)(now - b->clock_at) >= 0)	/* (no reads for that long: from now) */
			b->clock_at = now + TB_MS * (2500 + x % 800);
		b->clock_len = TB_MS * (20 + (x >> 16) % 81);
		return;
	}
	o->button |= B_LEFT;
	a = age / TB_16US;
	n0 = (a >> 12) & 15;
	n1 = (a >> 8) & 15;
	n2 = (a >> 4) & 15;
	n3 = a & 15;
	k = b->clock_n & 15;
	o->sx = (s8)(n0 - 8);
	o->sy = (s8)(n1 - 8);
	o->cx = (s8)(n2 - 8);
	o->cy = (s8)(n3 - 8);
	o->l = (u8)(16 + k);
	o->r = (u8)(1 + ((n0 + n1 + n2 + n3 + k) & 15));
}
#endif

static u32 next_rand(Bot *b)
{
	u32 x = b->rng ? b->rng : 0x9E3779B9u ^ b->seed;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	b->rng = x;
	return x;
}

/* A button press `period` polls apart, held 2 polls (menus react to the edge). */
static int pulse(Bot *b, u32 period, u32 phase)
{
	return (b->scene_polls + period - phase) % period < 2;
}

static void main_menu(Bot *b, Pad *o)
{
#ifndef AP_RANKED
	if (b->seed == 0xEC) {
		/* test mode (tools/latency_probe): stay on the main menu, the d-pad up and down by
		 * turns, each held 6 polls: presses for the probe to follow, outside any game. With
		 * presses on the clock, those instead: offline's own figures for them */
		u32 t = b->scene_polls % 82;
		if (b->clock) {
			if (b->scene_polls > 240)
				clock_press(b, o);
			return;
		}
		if (b->scene_polls > 240 && t < 6)
			o->button = B_UP;
		else if (b->scene_polls > 240 && t >= 41 && t < 47)
			o->button = B_DOWN;
		return;
	}
	if (b->seed == 0xED && rd8(0x804A04F0) == 8)
		return;	/* test mode (tools/ppc/online_menu.s): stay on the Online Play menu */
	if ((b->seed == 0xEB || b->seed == 0xEA) && rd8(0x804A04F0) == 8) {
		/* test mode (tools/ppc/online_menu.s, exit.s; run_sweep.py --menu-exit): on the Online
		 * Play menu, the stick down until the cursor is on Exit; A (Slippi's "Are you sure?"
		 * opens, on No); B (it closes); A again, the stick left (Yes), A: the Wii goes back to
		 * the Homebrew Channel by itself. Seconds apart, so a recording shows each step.
		 * Seed 0xEA (--menu-exit update): down to Update (shown when Slippi's server has named
		 * a newer version) and A, which leaves the same way, with no box. */
		u32 t = b->scan_t++;
		u32 want = b->seed == 0xEA ? 7 : 6;
		if (b->step == 0) {
			if (t < 240)
				return;	/* the menu as it opens */
			if (rd16(0x804A04F2) == want) {
				b->step = 1;
				b->scan_t = 0;
			} else if (t % 40 < 4) {
				o->sy = -100;
			}
			return;
		}
		if (t >= 240 && t < 244)
			o->button = B_A;
		else if (want == 7)
			;	/* Update: that A was all */
		else if (t >= 420 && t < 424)
			o->button = B_B;
		else if (t >= 540 && t < 544)
			o->button = B_A;
		else if (t >= 700 && t < 704)
			o->sx = -100;
		else if (t >= 880 && t < 884)
			o->button = B_A;
		return;
	}
#endif
	if (rd8(0x804A04F0) == 8) {	/* Slippi's Online Play submenu */
		if (b->scene_polls % 30 == 0)	/* Ranked (option 0) by its own flag; else Direct, unless the plan names another */
#ifdef AP_RANKED
			*(volatile u16 *)0x804A04F2 = b->ranked ? 0 : b->mode ? b->mode : 2;
#else
			*(volatile u16 *)0x804A04F2 = b->mode ? b->mode : 2;
#endif
		if (pulse(b, 30, 15))
			o->button = B_A;
	} else if (pulse(b, 40, 20)) {
		o->button = B_A;
	}
}

#ifndef AP_RANKED
static void name_entry(Bot *b, Pad *o)
{
	/* R: fetch a suggestion from the direct-code history; Z: take it (the
	 * selector moves to Confirm); A: confirm. Timed from the entry's
	 * opening, not the scene's: an A before the suggestion would type an "A"
	 * on the keyboard, and no code then matches. */
	u32 t = b->entry_polls++ % 120;
	if (t >= 30 && t < 32)
		o->button = B_R;
	else if (t >= 60 && t < 62)
		o->button = B_Z;
	else if (t >= 90 && t < 92)
		o->button = B_A;
}

/* The team Slippi's team button stands at: 1 red, 2 blue, 3 green, as the button keeps it in its own
 * code (InitTeamToggleButton.asm, the C2 at 0x802652F4: a branch, a blrl, the byte) so that it
 * stays for the session; 0: no such code here. */
static u32 team_now(void)
{
	u32 ins = rd32(0x802652F4), at, v;
	if (ins >> 26 != 18)
		return 0;
	at = 0x802652F4u + (u32)(((s32)(ins << 6) >> 6) & ~3);
	if (!valid_ptr(at) || rd32(at + 4) != 0x4E800021u)
		return 0;
	v = rd8(at + 8);
	return v >= 1 && v <= 3 ? v : 0;
}
#endif

static void css(Bot *b, Pad *o)
{
#ifndef AP_RANKED
	if (b->seed == 0xEE) {
		/* test mode (tools/css_delay/): A once a second on the CSS,
		 * nothing else (the test puts the hand on the delay buttons) */
		if (pulse(b, 60, 30))
			o->button = B_A;
		return;
	}
#endif
	if (b->plan_len && b->round >= b->plan_len)
		return;	/* the plan is played: wait here (a sweep ends on the menus) */
	u8 icon = b->plan_len ? b->plan[b->round % b->plan_len][0] : 0;
	u32 port = rd8(0x804D6CF0) & 3;
	u32 cursor = rd32(0x804A0BC0 + (rd8(0x804D6CF5) <= 1 ? 0 : port) * 4);	/* (one hand in a one-player CSS) */
	/* (and one door, the first, whichever port the controller is in: a bot in port 2 read its own
	 * port's door, saw nothing picked there, and put its character down and picked it again for good) */
	u32 door = rd8(0x804D6CF5) <= 1 ? 0 : port;
	if (b->scene_polls < 40)
		return;
#if defined(AP_STAGE_DPAD) && !defined(AP_RANKED)
	/* (tools/css_delay/, the place its buttons have in every mode but Direct and Ranked: the hand on the plus
	 * before the first game, on the minus before the second, one A) */
	if (b->round < 2 && b->scene_polls < 160 && valid_ptr(cursor)) {
		*(volatile u32 *)(cursor + 0x0C) = b->round ? 0xC174CCCDu : 0xC11B3333u;	/* -15.3, -9.7 */
		*(volatile u32 *)(cursor + 0x10) = 0xC129999Au;	/* -10.6 */
		if (b->scene_polls >= 100 && b->scene_polls < 102)
			o->button = B_A;
		return;
	}
#endif
#ifndef AP_RANKED
	if (b->team && b->step == 0 && valid_ptr(cursor) && team_now() && team_now() != (u32)b->team + 1) {
		/* Slippi's team button (its InitTeamToggleButton.asm: the hand within x -23.5..-17.5,
		 * y -5..-2.5, and A pressed that frame, is the next team: red, blue, green), pressed
		 * until the button itself says the team. (Not a count of presses: on a Wii the polls
		 * go on while the CSS loads, and presses counted by them were made before the screen
		 * was there: its bot stayed red in every lobby of 2026-11-14, seen on the capture.)
		 * All players on one team is the other case: the teams are then drawn. As bit
		 * patterns: this code has no constants of its own. */
		u32 t = b->scene_polls % 30;
		*(volatile u32 *)(cursor + 0x0C) = 0xC1A40000u;	/* -20.5 */
		*(volatile u32 *)(cursor + 0x10) = 0xC0700000u;	/* -3.75 */
		if (t >= 10 && t < 12)
			o->button = B_A;
		return;
	}
#endif
	if (b->step == 0 && valid_ptr(cursor)) {
		u32 e = 0x803F0B24u + icon * 0x1C;
		float x = (rdf(e + 0x0C) + rdf(e + 0x10)) * b->half;
		float y = (rdf(e + 0x14) + rdf(e + 0x18)) * b->half;
		*(volatile float *)(cursor + 0x0C) = x;
		*(volatile float *)(cursor + 0x10) = y;
		b->step = 1;
		b->hold = 0;
		return;
	}
	if (b->step == 1) {
		/* A character already picked (r13 - 0x49A9) must be put down (B)
		 * before another can be (A); B with none picked would leave. */
		u8 picked = rd8(0x803F0DFC + door * 0x24 + 0x0E);
		if (b->hold == 0 && rd8(0x804D6CF7) && picked != icon)
			b->hold = 100;
		if (b->hold >= 100 && b->hold < 102)
			o->button = B_B;
		else if (b->hold == 112 && valid_ptr(cursor))
			b->step = 0;	/* place the cursor again, then A */
		else if (b->hold < 2)
			o->button = B_A;
		if (++b->hold > 30 && b->hold < 100)
			b->step = 2;
		return;
	}
	if (b->step == 2) {
		/* Lock in only once the planned character is the one picked
		 * (door sel_icon at 0x803F0DFC + 0x24 * port + 0x0E); else again. */
		u8 picked = rd8(0x803F0DFC + door * 0x24 + 0x0E);
		b->last = (u32)picked << 24 | (u32)icon << 16 | port << 8 | b->round;
		/* (the door shows a hovered character too: without the picked flag, an A that
		 * missed left the bot pressing START on the CSS for good: 3 sweeps, 2026-11-08) */
		if (picked != icon || !rd8(0x804D6CF7)) {
			b->step = 0;
			b->scene_polls = 20;	/* back to placing the cursor soon */
			return;
		}
#ifdef AP_RANKED
		/* A set's end brings the CSS back while Slippi Dolphin still holds its netplay port: a
		 * search started in the first seconds fails to create its client and the CSS waits on
		 * "Press Z to clear error" (PC against PC, 2026-12-13). So the first START waits 6 s,
		 * and Z clears an error, only while the CSS shows one: the matchmaking state of Slippi's
		 * CSS data (CSSDT_BUF_ADDR's table, its MSRB first; MSRB_CONNECTION_STATE 5, error). Z also
		 * ends a search under way or a match just made: a Z every 30 s whatever the state dropped
		 * matches it came on (runs 20261215-194906-L2, J1214-001's s61). */
		if (b->scene_polls < 360)
			return;
		{
			u32 cssdt = rd32(0x80005614), msrb = valid_ptr(cssdt) ? rd32(cssdt) : 0;
			if (valid_ptr(msrb) && rd8(msrb) == 5) {
				if (pulse(b, 45, 20))
					o->button = B_Z;
				return;
			}
		}
#endif
		if (pulse(b, 45, 0))
			o->button = B_START;
	}
}

#ifndef AP_RANKED
/* The stage select cursor's JObj: the owner of the process running its
 * think function (fn_8025A310), found in Melee's process lists
 * (HSD_GObj_GObjProcHead at 0x804D7840; proc: next +4, gobj +0x10,
 * function +0x14; gobj: JObj +0x28). */
static u32 find_sss_cursor(void)
{
	u32 heads = rd32(0x804D7840), i;
	if (!valid_ptr(heads))
		return 0;
	for (i = 0; i < 32; i++) {
		u32 p = rd32(heads + i * 4), n;
		for (n = 0; valid_ptr(p) && n < 256; n++) {
			if (rd32(p + 0x14) == 0x8025A310u) {
				u32 g = rd32(p + 0x10);
				return valid_ptr(g) ? rd32(g + 0x28) : 0;
			}
			p = rd32(p + 4);
		}
	}
	return 0;
}

static void sss(Bot *b, Pad *o)
{
	/* stage icons: 0x803F06D0, 0x1C each, JObj first; 30 icons */
	u8 target = b->plan_len ? b->plan[b->round % b->plan_len][1] : 24;
	u8 hovered = rd8(0x804D6CAE), frozen = target & 0x40;	/* (0x40: Z on it first, Slippi's frozen Stadium) */
	u32 icon;
	target &= 0x3F;
	if (target >= 30)
		target = 24;	/* Battlefield */
	if (b->scene_polls < 90)
		return;	/* the icons slide in first: placing the cursor during it misses */
	if (hovered == target) {
		/* settled on it (several polls running): A; Z once before it for a frozen Stadium (its
		 * cycle then starts again past the Z: a second would unfreeze it) */
		if (++b->hold == 4 && frozen)
			o->button = B_Z;
		if (b->hold > 8 && b->hold < 11)
			o->button = B_A;
		if (b->hold > 40)
			b->hold = frozen ? 5 : 0;
		return;
	}
	b->hold = 0;
	if (!valid_ptr(b->cursor))
		b->cursor = find_sss_cursor();
	icon = rd32(0x803F06D0 + target * 0x1C);
	if (valid_ptr(b->cursor) && valid_ptr(icon) && b->scene_polls % 10 == 0) {
		/* the cursor's translation, to the icon's world position (JObj
		 * matrix translation at +0x50, +0x60); Melee's hit test does the rest */
		*(volatile float *)(b->cursor + 0x38) = rdf(icon + 0x50);
		*(volatile float *)(b->cursor + 0x3C) = rdf(icon + 0x60);
	}
}
#endif

/* A game's timer (0x8046B6C8, u32 seconds; 0x8046B6CC, u16 frames of the second):
 * both sides change it in the same second of the game, so they stay in step. */
static void short_timer(Bot *b, u32 on)
{
	if (b->timer_s && on && rd32(0x8046B6C8) == 479) {
		u32 frames = *(volatile u16 *)0x8046B6CC;
		if (frames >= 15 && frames <= 45)
			*(volatile u32 *)0x8046B6C8 = b->timer_s;
	}
}

#ifndef AP_RANKED
/* The ledge grab count a player's stats keep (PlayerBlock_GetCliffhangerStat):
 * Slippi's limit is 45, and a game on the timer is lost over it. */
static void ledge_grabs(Bot *b, u32 bit)
{
	int port;
	if (rd32(0x8046B6C8) > 4)
		return;
	for (port = 0; port < 2; port++)
		if (b->over_limit[port] & bit)
			*(volatile u32 *)(0x80453710u + (u32)port * 0xE90u) = 50;
}

static void no_text_fix(Bot *b, u32 bit)
{
	volatile u32 *entry = (volatile u32 *)0x803A6B98u;	/* Text_InitializeSubtext */
	if ((b->no_text_fix_rounds & bit) && *entry != 0x7C0802A6u) {
		*entry = 0x7C0802A6u;	/* mflr r0, the C2 code's replaced instruction */
		flush_code(0x803A6B98u, 4);
	}
}
#endif

/* The inputs for one more frame of a game */
static void next_frame(Bot *b)
{
	u32 r;
	if (b->hold) {
		b->hold--;
		if (b->hold == 0) {	/* one neutral frame between actions: buttons press again */
			b->buttons = 0;
			b->sx = b->sy = b->cx = b->cy = 0;
			b->tl = b->tr = 0;
		}
		return;
	}
	r = next_rand(b);
	b->buttons = 0;
	b->sx = b->sy = b->cx = b->cy = 0;
	b->tl = b->tr = 0;
	if ((r & 3) != 0) {
		/* a stick direction: one of 8, full or partway */
		u32 dir = (r >> 2) & 7, mag = (r & 0x20) ? 127 : 80;
		s8 m = (s8)mag, d = (s8)(mag * 7 / 10);
		s8 xs[8], ys[8];
		xs[0] = m; ys[0] = 0;
		xs[1] = d; ys[1] = d;
		xs[2] = 0; ys[2] = m;
		xs[3] = (s8)-d; ys[3] = d;
		xs[4] = (s8)-m; ys[4] = 0;
		xs[5] = (s8)-d; ys[5] = (s8)-d;
		xs[6] = 0; ys[6] = (s8)-m;
		xs[7] = d; ys[7] = (s8)-d;
		b->sx = xs[dir];
		b->sy = ys[dir];
	}
	switch ((r >> 8) & 15) {
	case 5: case 6: b->buttons = B_A; break;
	case 7: case 8: b->buttons = B_B; break;
	case 9: b->buttons = B_X; break;
	case 10: b->buttons = B_Y; break;
	case 11: b->buttons = B_Z; break;
	case 12: b->buttons = B_L; b->tl = 255; break;
	case 13: b->buttons = B_R; b->tr = 255; break;
	case 14: b->tl = 80; break;	/* light shield */
	case 15: b->cx = (r & 0x10000) ? 127 : -127; break;	/* smash attack */
	default: break;	/* only the stick */
	}
	b->hold = (u8)(2 + ((r >> 20) % 14));
	b->last = r;
}

#if defined(AP_RANKED) || defined(AP_FULL)
/* A player's fighter data (Melee 1.02: the static player block's entity at +0xB0, its user data at
 * +0x2C; in the fighter, the action state at +0x10, the position at +0xB0/+0xB4), or 0 */
static u32 fighter_of(u32 port)
{
	u32 g = rd32(0x80453080u + port * 0xE90u + 0xB0u), d;
	if (!valid_ptr(g))
		return 0;
	d = rd32(g + 0x2C);
	return valid_ptr(d) ? d : 0;
}

#ifdef AP_RANKED
/* A game's end as the plan names it (Bot.outcome) */
#define OUT_WIN 1
#define OUT_LOSE 2
#define OUT_TIE 3

/* The fighter this console plays (the online data's local player index, else the bot's port), or 0 */
static u32 my_fighter(Bot *b)
{
	u32 odb = rd32(0x804DB6A0 - 0x49E4), mine = valid_ptr(odb) ? rd8(odb) : b->port;
	return mine < 4 ? fighter_of(mine) : 0;
}

/* Bot.ledge: Ranked's ledge grab limit (45; a game on the timer is lost by the sole player over it:
 * SinglesDetermineWinner) for a tie's game, idle to its timer: the cliffhanger stat (PlayerBlock_GetCliffhangerStat,
 * 0x80453710 + port * 0xE90) of this bot's player, its opponent's or both set to 50 in its last 4 s. Set, not earned:
 * nobody grabs a ledge. Written at each poll from then on; both sides' bots write the same port. Slippi Dolphin
 * reads no controller while it runs frames again (SkipNewInputFetchOnRollback): a side that rolls back every frame
 * (the `person` stick's wiggle mispredicted) loads a state from before each write and never keeps one (the
 * stand-in, 137058 rollbacks in 141337 frames: run 20261216-234114 reported ties). So from 8 s left both bots'
 * sticks stay still (returned nonzero: `calm`): predicted right, no rollback, and the write from 4 s left stays. */
static u32 ledge_over(Bot *b, u32 g)
{
	u32 who = g < PLAN_MAX ? (b->ledge[g >> 2] >> ((g & 3) * 2)) & 3 : 0;
	u32 odb, mine, t;
	if (!who)
		return 0;
	odb = rd32(0x804DB6A0 - 0x49E4), mine = valid_ptr(odb) ? rd8(odb) : b->port, t = rd32(0x8046B6C8);
	if (mine <= 1 && t <= 4) {
		if (who & 1)
			*(volatile u32 *)(0x80453710u + mine * 0xE90u) = 50;
		if (who & 2)
			*(volatile u32 *)(0x80453710u + (1 - mine) * 0xE90u) = 50;
	}
	return t <= 8;
}

/* OUT_LOSE: its stocks lost as a player loses them, off the stage's side: on the ground, the stick to
 * the nearer side and jumps (a fresh X every other frame: a walk would stop at the edge); in the air
 * the stick to that side, and below the stage's floor a fast fall (the stick down every other frame,
 * so it is a fresh flick). Facing out, it never catches the ledge. No pause, no L+R+A+Start. */
static void lose_stocks(Bot *b, Pad *o, s32 f)
{
	u32 me = my_fighter(b);
	s32 x, y;
	if (!me)
		return;
	x = (s32)rdf(me + 0xB0);
	y = (s32)rdf(me + 0xB4);
	o->sx = x >= 0 ? 127 : -127;
	if (rd32(me + 0xE0) == 0) {	/* (the fighter's ground or air state: 0 on the ground) */
		if (f & 1)
			o->button = B_X;
	} else if (y < -20 && (f & 1)) {
		o->sy = -127;
	}
}

/* OUT_WIN: the random bot's inputs, less what could take it off the stage: no jump (X, Y, the stick
 * up), no special (B), a walk at most (a walk stops at the edge, a dash does not), and back toward the
 * middle once 25 units out (Dream Land's wind). Its opponent only runs off, so nothing knocks it out. */
static void stay_on(Bot *b, Pad *o)
{
	u32 me = my_fighter(b);
	s32 most = b->lras_s ? 44 : 50;	/* (--ranked-play-s: the specials that stand still as well, on no side: under 48) */
	o->button &= B_A | B_Z | B_L | B_R | (b->lras_s ? B_B : 0);
	if (o->sy > 0)
		o->sy = 0;
	if (o->sx > most)
		o->sx = (s8)most;
	if (o->sx < -most)
		o->sx = (s8)-most;
	if (me) {
		s32 x = (s32)rdf(me + 0xB0);
		if (x > 25)
			o->sx = (s8)-most;
		else if (x < -25)
			o->sx = (s8)most;
	}
}
#endif

#ifdef AP_FULL
/* grabby: grabs, and what follows one, again and again. A grab is where rollbacks are thickest in a
 * real game (the one held mashes: a new input every frame, every prediction wrong) and where the
 * plain bot hardly ever is (it presses Z once in 16 actions, wherever it stands). A field report:
 * a freeze and a lost game "both times in a grab", 2026-11-18. Action states: 0xD4-0xDE catching
 * (0xD8 CatchWait holds), 0xDF-0xE8 being caught.
 *
 * With `shieldy`, hits on a shield with the shield's SDI instead, again and again. Every desync since
 * early rollback went on (2026-11-23 to 25) was a frame of shield SDI in hitlag: the stick smashed in
 * the frame of a hit on a shield, a step the Wii's game did not take (docs/FINDINGS.md, b105). The
 * plain bot does that by chance, about once in 70 games. In one game one bot shields 14 frames in 40
 * near its opponent and, while its shield is hit (0xB5, GuardSetOff), smashes the stick away and back every other frame;
 * the other walks up and jabs. They swap each game, so the Wii's own player and its opponent both
 * take the hits. */
static void grabby(Bot *b, s32 f, Pad *o)
{
	u32 odb = rd32(0x804DB6A0 - 0x49E4), mine = valid_ptr(odb) ? rd8(odb) : b->port, port, me, op = 0, act, r;
	s32 mx, my, ox, oy, dx;
	if (mine > 3 || !(me = fighter_of(mine)))
		return;
	for (port = 0; port < 4 && !op; port++)
		if (port != mine)
			op = fighter_of(port);
	if (!op)
		return;
	act = rd32(me + 0x10);
	mx = (s32)rdf(me + 0xB0);
	my = (s32)rdf(me + 0xB4);
	ox = (s32)rdf(op + 0xB0);
	oy = (s32)rdf(op + 0xB4);
	dx = ox - mx;
	r = next_rand(b);
	if (act != 0xD8 && act != 0xD9)
		b->hold = 0;	/* (the frames this bot has held its grab) */
	if (act >= 0xDF && act <= 0xE8) {
		/* held: mash, the stick and a button changing every frame */
		o->sx = (f & 1) ? 127 : -127;
		o->sy = (f & 2) ? 60 : -60;
		o->button = (r & 1) ? B_A : (r & 2) ? B_B : 0;
	} else if (act == 0xD8 || act == 0xD9) {
		/* holding: a few pummels, then a throw one way or another */
		if (b->hold < 255)
			b->hold++;
		if (b->hold < 4 + (b->seed & 7)) {	/* (a throw before the mash gets out) */
			if (f % 8 < 2)
				o->button = B_A;
		} else {
			u32 way = (b->rng >> 24) & 3;
			o->sx = way == 0 ? 127 : way == 1 ? -127 : 0;
			o->sy = way == 2 ? 127 : way == 3 ? -127 : 0;
		}
	} else if (my < -8) {
		/* off the stage, below it: jump, then up and B */
		o->sx = mx > 0 ? -127 : 127;
		if (f % 20 < 2)
			o->button = B_X;
		else if (f % 20 > 10) {
			o->sy = 127;
			o->button = B_B;
		}
	} else if (b->shieldy && ((mine ^ b->round) & 1)) {
		if (act == 0xB5) {
			o->button = B_L;
			o->l = 255;
			if (f & 1)
				o->sx = dx > 0 ? -127 : 127;
		} else if (act >= 0xCD && act <= 0xD3) {
			o->sx = (f & 1) ? 127 : -127;	/* (the shield broke: mash out of the dizzy) */
		} else if (dx < 30 && dx > -30 && f % 40 < 20) {
			o->button = B_L;	/* (in short spells: a shield held most of the time breaks, b106's first try) */
			o->l = 255;
		} else if (dx > 30 || dx < -30) {
			o->sx = dx > 0 ? 80 : -80;	/* (back to the attacker when the hits have pushed it away) */
		}
	} else if (b->shieldy && dx < 16 && dx > -16 && oy - my < 12 && my - oy < 12) {
		if (f % 40 == 36) {	/* a forward smash, landing in the shield's spell: a jab's hitlag (3 or 4 frames) is over
					 * before the SDI's stick gets through the delay (b107's check, 11 steps in 3 games) */
			o->sx = dx > 0 ? 127 : -127;
			o->button = B_A;
		}
	} else if (dx < 14 && dx > -14 && oy - my < 12 && my - oy < 12) {
		/* in reach: grab (Z pressed afresh), now and then a jab or a shield */
		u32 k = (u32)f % 12;
		if (k < 1)
			o->button = (r & 7) == 0 ? B_A : B_Z;
		else if (k > 8 && (r & 3) == 0) {
			o->button = B_R;
			o->r = 255;
		}
	} else {
		o->sx = dx > 0 ? 127 : -127;	/* (to the opponent; a jump if it is above) */
		if (oy - my > 20 && f % 30 < 2)
			o->button = B_X;
	}
}
#endif

#endif

static s8 stick_plus(s8 stick, s8 by)
{
	s32 v = (s32)stick + by;
	return (s8)(v > 120 ? 120 : v < -120 ? -120 : v);
}

#ifdef AP_FULL
static void hand_pad(Bot *b, Pad *o);
#endif

/* By the frame the inputs are for, Slippi's (ODB_FRAME), not by the polls: consoles
 * poll differently (a Wii's rollbacks put polls off and add some, so counted
 * in polls its inputs changed 20% more often than a PC's). The same plan so
 * plays the same inputs on either: a fair comparison, for games of the same length. */
static void in_game(Bot *b, Pad *o)
{
	u32 odb = rd32(0x804DB6A0 - 0x49E4);
	s32 f = valid_ptr(odb) ? (s32)rd32(odb + 3) : (s32)b->scene_polls;
	/* (before the online data holds this game's frame it can hold anything: a number far past the
	 * polls would leave `played` there, and the bot on one input for the whole game. On a PC a
	 * rollback puts the bot's own memory back too, and its count of polls loses that rollback's
	 * frames: held to the polls alone, the PC's bot fell behind its plan and pressed 25 to 50% less
	 * the more the PC rolled back, until 2026-12-26. Once in a game, a frame is held to the last one.
	 * The Wii's rollbacks leave the bot alone: not in the build for size, which has no room.) */
	if (f < 0 || (f > (s32)b->scene_polls + 120
#ifndef AP_SMALL
		      && f > b->played + 120
#endif
		      ))
		f = (s32)b->scene_polls;
	u32 bit = b->round <= 8 ? 1u << (b->round ? b->round - 1 : 0) : 0;	/* (a game the count missed: as the first) */
#ifdef AP_RANKED
	u32 g = b->round ? b->round - 1u : 0, outcome = g < PLAN_MAX ? (b->outcome[g >> 2] >> ((g & 3) * 2)) & 3 : 0;
	u32 tie = outcome == OUT_TIE;	/* (a tie: a game left to the timer, nobody KO'd, as an idle round's) */
#else
	u32 tie = 0;
#endif
	short_timer(b, tie || (b->timer_rounds & bit));
#ifdef AP_RANKED
	u32 calm = ledge_over(b, g);
#else
	u32 calm = 0;
	ledge_grabs(b, bit);
	no_text_fix(b, bit);
#endif
	if (tie || (b->idle_rounds & bit)) {
		/* (with `person`: the stick wiggles inside the deadzone, a new input every frame
		 * that moves nobody, so every prediction is wrong and every frame rolls back:
		 * a stage's own events, a Stadium transformation, inside rollbacks) */
		if (b->person && f >= 60 && !calm)
			o->sx = (s8)((f % 7) * 3 - 9);	/* (never the last frame's) */
		return;
	}
#ifndef AP_RANKED	/* (Ranked has no pause) */
	if (b->lras_s && f > (s32)b->lras_s * 60) {
		/* Quit the game as a player does: pause (Start), then hold L+R+A
		 * and press Start again (Melee wants a fresh press, so it repeats). */
		u32 t = (u32)f - (u32)b->lras_s * 60;
		if (t < 2) {
			o->button = B_START;
		} else if (t >= 30) {
			o->button = B_L | B_R | B_A;
			o->l = o->r = 255;
			if (t >= 40 && (t - 40) % 60 < 50)
				o->button |= B_START;
		}
		return;
	}
#endif
	if (f < 60)
		return;
#ifdef AP_RANKED
	if (outcome == OUT_LOSE && f > (s32)b->lras_s * 60) {	/* (--ranked-play-s: a game before it is lost) */
		lose_stocks(b, o, f);
		return;
	}
#endif
#ifdef AP_FULL
	if (b->grabby || b->shieldy) {
		grabby(b, f, o);
		return;
	}
	if (b->hand) {
		hand_pad(b, o);
		return;
	}
#endif
	if (b->played < 60) {
		b->played = 60;
		b->rng = 0x9E3779B9u ^ b->seed ^ ((u32)b->round << 8);
		b->hold = 0;
	}
	while (b->played < f) {
		b->played++;
		next_frame(b);
		/* A person's stick is never still: real games change input on about half of all
		 * frames, mostly the stick by a little, which is what makes a person cost several
		 * times a plain bot's rollbacks. */
		if (b->person) {
			u32 r = next_rand(b);
			b->jx = b->jy = 0;
			if ((b->sx || b->sy) && (r & 1)) {
				b->jx = (s8)((r >> 8) % 7) - 3;
				b->jy = (s8)((r >> 16) % 7) - 3;
			}
		}
	}
	o->button = b->buttons;
	o->sx = stick_plus(b->sx, b->jx);
	o->sy = stick_plus(b->sy, b->jy);
	o->cx = b->cx;
	o->cy = b->cy;
	o->l = b->tl;
	o->r = b->tr;
#ifdef AP_RANKED
	if (outcome == OUT_WIN)
		stay_on(b, o);
#else
	if (b->clock) {
		/* (its game is the sticks' and the triggers' alone, so the probe follows only the clock's
		 * presses; from frame 84, when the players can move, to its quitting) */
		o->button = 0;
		if (f >= 84)
			clock_press(b, o);
	}
#endif
}

#ifdef AP_FULL
/* A hand on a controller (run_sweep.py --hand). The bot's plan goes by the game's frames, so each of its
 * inputs begins at a read, and a read made early or twice (the Wii's early rollbacks) plays one twice or
 * leaves one out. A person's begin between reads, by nobody's clock. Here step k of the same plan begins
 * at a moment of its own within the k-th 16.683 ms of the game, and a read returns the newest step the
 * controller's last answer has: on a PC (a 1000 Hz adapter) the read's own moment, on a Wii the SI's last
 * poll, by the picture's line (two a refresh: SI_LINE and half a field on; `hand_polls` for more). On a Wii
 * the steps, those to come too, are left for the kernel, whose input suggestions ask the SI between the
 * game's reads and find nobody there (so_exi.c, hand_pad: --kernel test_hand=1). */
#define HAND_OUT 0xD15BF000u	/* the engine's scratch + 0x4F000 (rollback.c: T_TRACE's end, no player's build uses it), uncached */
#define FIELD_LINES 525u	/* in half lines */
#define SI_HALF_LINE 18u	/* the first answer of a field, in half lines: 0.57 ms after the retrace */
static void hand_pad(Bot *b, Pad *o)
{
	u32 ms = rd32(0x800000F8) / 4000, per = ms * 16683 / 1000, now = time_base(), at = now, k, i, wii = ms > 50000;
	volatile u32 *out = (volatile u32 *)HAND_OUT;
	u32 *w = (u32 *)o;
	if (!b->hand_t0) {
		b->hand_t0 = now | 1;
		b->hand_n = 0;
		b->rng = 0x9E3779B9u ^ b->seed ^ ((u32)b->round << 8);
		b->hold = 0;
	}
	if (wii) {
		u32 v = rd16(0xCC00202C) & 0x7FF, h = (v ? v - 1 : 0) * 2, step = FIELD_LINES / (b->hand_polls ? b->hand_polls : 2);
		h = (h >= FIELD_LINES ? h - FIELD_LINES : h) + FIELD_LINES - SI_HALF_LINE;
		at = now - (h % FIELD_LINES) % step * (per / FIELD_LINES);
	}
	/* (steps made to two past now's: the kernel looks up to a refresh ahead) */
	while ((s32)(b->hand_t0 + b->hand_n * per - now) < (s32)(per * 2)) {
		u32 r;
		k = b->hand_n++;
		next_frame(b);
		r = next_rand(b);
		b->jx = b->jy = 0;
		if ((b->sx || b->sy) && (r & 1)) {
			b->jx = (s8)((r >> 8) % 7) - 3;
			b->jy = (s8)((r >> 16) % 7) - 3;
		}
		i = k & 7;
		b->hands[i].at = b->hand_t0 + k * per + ((r >> 23) & 255) * (per >> 8);
		b->hands[i].w[0] = (u32)b->buttons << 16 | (u32)(u8)stick_plus(b->sx, b->jx) << 8 | (u8)stick_plus(b->sy, b->jy);
		b->hands[i].w[1] = (u32)(u8)b->cx << 24 | (u32)(u8)b->cy << 16 | (u32)b->tl << 8 | b->tr;
		if (wii) {
			out[8 + i * 4] = b->hands[i].at;
			out[9 + i * 4] = b->hands[i].w[0];
			out[10 + i * 4] = b->hands[i].w[1];
		}
	}
	for (k = b->hand_n; k-- && k + 8 > b->hand_n;) {
		if ((s32)(at - b->hands[k & 7].at) >= 0) {
			w[0] = b->hands[k & 7].w[0];
			w[1] = b->hands[k & 7].w[1];
			break;
		}
	}
	if (wii) {
		out[0] = 0;	/* (being written) */
		out[1] = at;
		out[2] = now;
		out[3] = rd32(0xCD800010);	/* Hollywood's timer: the time base / 32, the kernel's clock */
		out[4] = per / (b->hand_polls ? b->hand_polls : 2);
		__asm__ volatile ("sync");
		out[0] = b->hand_n;
	}
}

#endif
static void results(Bot *b, Pad *o)
{
	if (pulse(b, 30, 15))
		o->button = (b->scene_polls / 30) & 1 ? B_START : B_A;
}

#ifdef AP_RANKED
/* Ranked's GameSetup scene (online major 8, minor 5): slippi-ssbm-c a8623c8 Scenes/Ranked/GameSetup.c,
 * as built into Slippi 3.7.0's GameSetup.dat (sha256 7b3869a1..., tools/slippi_files.py pins it). Its
 * state is one static, `data` (GameSetup_Data, 176 bytes); its input handler, InputsThink, is a GObj
 * process that starts
 *     stwu r1,-24(r1); stw r30,16(r1); lis r30,data@ha; stw r31,20(r1); lwz r31,data@l(r30); lbz r9,32(r31)
 * (the file's code at +0x608; read in its disassembly, with the offsets below: state.is_disconnect at
 * 32, steps at 36, step_idx at 20, a step 56 bytes, match_state at 160). Found by that process, the
 * static's address read from the two instructions, and the struct checked before it is used: anything
 * else and this does nothing, and the scene's own timers end each step (GameSetup.c UpdateTimer). */
static u32 find_setup(void)
{
	u32 heads = rd32(0x804D7840), i;
	if (!valid_ptr(heads))
		return 0;
	for (i = 0; i < 32; i++) {
		u32 p = rd32(heads + i * 4), n;
		for (n = 0; valid_ptr(p) && n < 256; n++, p = rd32(p + 4)) {
			u32 f = rd32(p + 0x14), at, d, steps, count;
			if (!valid_ptr(f) || rd32(f) != 0x9421FFE8u || rd32(f + 4) != 0x93C10010u || rd32(f + 8) >> 16 != 0x3FC0u
			    || rd32(f + 16) >> 16 != 0x83FEu || rd32(f + 20) != 0x893F0020u)
				continue;
			at = (rd32(f + 8) << 16) + (u32)(s32)(short)rd32(f + 16);
			d = valid_ptr(at) ? rd32(at) : 0;
			if (!valid_ptr(d))
				continue;
			steps = rd32(d + 36);
			count = rd32(d + 40);
			if ((rd32(d) == 1 || rd32(d) == 2) && valid_ptr(steps) && (count == 4 || count == 5) && rd32(d + 20) < count
			    && valid_ptr(rd32(d + 160)))
				return at;
		}
	}
	return 0;
}

/* The pause before GameSetup's step `step` of the game to come: the first game's three strikes 3, 4 and
 * 2 s, a later game's four steps 3, 4, 3 and 3 s (60 polls a second), none in a game the plan leaves
 * instant (a tiebreak's too: build_autoplay.py). The seconds a step, 4 bits each, in an immediate (the
 * code has no constant data). */
static u32 dwell_polls(const Bot *b, u32 step)
{
	u32 kind = b->round < 64 ? b->dwell[b->round >> 2] >> (b->round & 3) * 2 & 3 : 0;
	u32 secs = kind == 2 ? 0x0243 : kind == 1 ? 0x3343 : 0;
	return step < 4 ? (secs >> step * 4 & 15) * 60 : 0;
}

/* The bot's choices in GameSetup, made with the buttons a player uses (A, B unused, X for a colour,
 * the d-pad right to move), one press every 20 polls, held 3 (the scene reads presses by their edge).
 * Its plan's stage byte for the game: the strike selector to keep (low 4 bits: 0 Fountain, 1 Dream
 * Land, 2 Yoshi's, 3 Final Destination, 4 Battlefield) and the counterpick selector to choose (high
 * 4 bits: 0 Fountain, 1 Dream Land, 2 Yoshi's, 3 Battlefield, 4 Final Destination, 5 Stadium), 15:
 * none (GameSetup.c InitAllSelectorJobjs' orders). A strike or ban takes the first selectors that are
 * not the one to keep; a pick moves to its selector, or after a full turn of moves (it is banned or
 * Dave's rule took it) takes where it is. A character step keeps the character (OK); a colour step
 * (the same character and colour in game 1) changes the colour (X), then OK. In a game its plan
 * marks (dwell), each of this bot's steps waits first, as a player does (dwell_polls). */
static void game_setup(Bot *b, Pad *o)
{
	u32 at, d, st, t = b->scene_polls % 20, type, want;
	s32 sel;
	if (t >= 3)
		return;
	if (t) {
		o->button = b->buttons;	/* (the press made at t 0, held) */
		return;
	}
	b->buttons = 0;
	if (!b->cursor)
		b->cursor = find_setup();
	at = b->cursor;
	d = at ? rd32(at) : 0;
	if (!valid_ptr(d) || b->scene_polls < 60)
		return;
	if (rd8(d + 32)) {	/* disconnected: A takes it back to the CSS (HandleDisconnectInputs) */
		b->buttons = B_A;
	} else if (!rd8(d + 24)) {	/* (24: the set-up complete, waiting for the opponent) */
		u32 idx = rd32(d + 20);
		st = rd32(d + 36) + idx * 56;
		if (rd8(st) != rd8(rd32(d + 160) + 3))	/* the step's player is not this one (match_state local_player_idx) */
			return;
		if (idx != b->gs_step) {
			b->gs_step = (u8)idx;
			b->gs_mask = b->gs_moves = 0;
			b->gs_at = b->scene_polls;
		}
		if (b->scene_polls - b->gs_at < dwell_polls(b, idx))
			return;	/* (a player's pause before the step) */
		type = rd32(st + 4);
		sel = (s32)rd32(d + 4);	/* state.selector_idx: -1 once the selections are made (the OK and Redo buttons) */
		want = b->round < b->plan_len ? b->plan[b->round][1] : 0xFF;	/* (round: games started; this set-up is for the next) */
		want = rd32(st + 44) == 6 ? want >> 4 : want & 15;
		if (type == 4) {	/* a colour: X, then OK */
			b->buttons = (b->gs_moves++ & 1) ? B_A : B_X;
		} else if (type == 3 || sel < 0) {	/* a character, or the buttons: OK (btn_hover_idx 0) */
			b->buttons = rd32(d + 16) ? B_RIGHT : B_A;
		} else if (type == 1 ? sel == (s32)want || (b->gs_mask >> sel & 1)
				     : sel != (s32)want && b->gs_moves < 7) {
			b->buttons = B_RIGHT;
			b->gs_moves++;
		} else {
			b->buttons = B_A;
			b->gs_mask |= 1 << sel;
		}
	}
	o->button = b->buttons;
}
#else
/* Whether this poll is the controller's own (hands_off, in a game, the bot not quitting it). Not inlined:
 * inside autoplay_poll it changed what the compiler did with the rest (the bot 1136 bytes larger). */
static __attribute__((noinline)) int hands_off(const Bot *b, const Pad *o, u32 scene)
{
	return b->hands_off && scene >> 24 == 8 && (scene & 0xFF) == 2 && o->button != B_START &&
		(o->button & (B_L | B_R | B_A)) != (B_L | B_R | B_A);
}
#endif

void autoplay_poll(Pad *status, Bot *b)
{
	Pad o;
	u32 scene, major, minor;
	if (b->magic != MAGIC)
		return;
	b->polls++;
	scene = rd32(0x80479D30);
	major = scene >> 24;
	minor = scene & 0xFF;
	if (scene != b->scene) {
		/* a game started: the scene's major and minor (its other bytes
		 * change during a game too) */
		if (major == 8 && minor == 2 && !(b->scene >> 24 == 8 && (b->scene & 0xFF) == 2))
			b->round++;
		b->scene = scene;
		b->scene_polls = 0;
		b->played = 0;
		b->step = 0;
		b->hold = 0;
		b->scan_t = 0;
		b->cursor = 0;
#ifdef AP_RANKED
		b->gs_step = 0xFF;
#else
		b->clock_at = 0;
		b->hand_t0 = 0;
#endif
	} else {
		b->scene_polls++;
	}
	o.button = 0;
	o.sx = o.sy = o.cx = o.cy = 0;
	o.l = o.r = o.aa = o.ab = 0;
	o.err = 0;
	o.pad = 0;
#ifdef AP_RANKED
	/* (Ranked has no name entry and no stage select: its GameSetup scene chooses the stage) */
	if (major == 1) {
		main_menu(b, &o);
	} else if (major == 8 && minor == 0) {
		css(b, &o);
	} else if (major == 8 && minor == 5) {
		game_setup(b, &o);
	} else if (major == 8 && minor == 2) {
#else
	if (rd8(0x804D6643) != 1)
		b->entry_polls = 0;
	if (major == 1) {
		if (rd8(0x804D6643) == 1)
			name_entry(b, &o);
		else
			main_menu(b, &o);
	} else if (major == 8 && minor == 0) {
		if (rd8(0x804D6643) == 1 && rd8(0x804A04F0) != 0)
			name_entry(b, &o);
		else
			css(b, &o);
	} else if (major == 8 && minor == 1) {
		sss(b, &o);
	} else if (major == 8 && minor == 2) {
#endif
		in_game(b, &o);
	} else if (major == 8 && minor == 3) {
		results(b, &o);
	}
#ifdef AP_STAGE_DPAD
	/* (tools/stage_delay/: one press on each stage screen, before the bot's own: up for the 2nd, 4th... game, down
	 * for the ones between, so the delay goes up a frame, comes back, and so on) */
	if (major == 8 && (minor == 1 || minor == 5) && b->scene_polls >= 40 && b->scene_polls < 43)
		o.button = (b->round & 1) ? B_UP : B_DOWN;
#endif
	/* (hands_off: in a game the controller's own answer stays, every byte as it came, for the pad record
	 * and the test controller's time in its analog values. The bot plays the menus, and quits the game
	 * when its time is up: its Start, and L, R and A together, are the only inputs of its own that count.) */
#ifndef AP_RANKED
	if (!hands_off(b, &o, scene))
#endif
	{
		if (o.button & B_A)
			o.aa = 255;
		/* (a real controller's d-pad left stays: the latency test's controller presses it by itself,
		 * tools/latency/tadpole, and the game must see it beside the bot's inputs) */
		if (status[b->port & 3].err == 0)
			o.button |= status[b->port & 3].button & B_LEFT;
		status[b->port & 3] = o;
	}
	tell_probe(status);
}
