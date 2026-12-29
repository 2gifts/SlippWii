/* The online delay on the stage screens (see glue.s): "Delay Frames: N - D-Pad
 * Up or Down" (Melee's text has no "/") on Slippi's online stage select (Direct, Teams) and on
 * Ranked's GameSetup (strikes, counterpicks), so a player who meets a laggy
 * opponent can raise the delay in the middle of a set. Ranked has no character
 * select between its games, so the buttons there (tools/css_delay/) can't be
 * reached until the set is over.
 *
 * D-pad up is one frame more, down one less, 1 to 9 (EXI 0xDC, as the CSS's
 * buttons; the kernel saves it on the SD card). Slippi's code reads the delay
 * at the start of each game: a change is for the next one. It is this player's
 * own; the opponent's game is not told.
 *
 * GameSetup's character picker uses the D-pad to move and covers the panel this
 * is in: while it is open the line is hidden and nothing here moves. Everything else in both scenes leaves up and down alone
 * (slippi-ssbm-c a8623c8 Scenes/Ranked/GameSetup.c, Melee's mnstagesel.c).
 *
 * Built position independent (tools/pic_code.py checks): no globals, no
 * constant data; floats, colours and strings come from struct Ui. Addresses
 * are Melee NTSC 1.02 and Slippi's online code (slippi-ssbm-asm):
 *   0x80479D30 scene controller (major << 24 ... minor)
 *   0x804D6598 the controller port in use (r13 - 0x5108)
 *   0x804C20BC HSD_PadCopyStatus[4], 0x44 each; trigger at +0x08
 *   0x804D782C HSD_GObjPLinkHead: the GObjs' lists, by p_link
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

typedef struct {
	void *text;		/* 0x00 */
	int delay;		/* 0x04 */
	u8 sub[4];		/* 0x08 the line's shadow, the line */
	float x;		/* 0x0C */
	float y_select;		/* 0x10 Melee's stage select */
	float y_setup;		/* 0x14 Ranked's GameSetup */
	float shadow;		/* 0x18 */
	float size;		/* 0x1C */
	float one;		/* 0x20 */
	u32 white;		/* 0x24 */
	u32 black;		/* 0x28 */
	char fmt[40];		/* 0x2C */
} Ui;

#define SCENE_MAJOR_ONLINE 8
#define SCENE_MINOR_SELECT 1
#define SCENE_MINOR_SETUP 5
#define DPAD_DOWN 0x4
#define DPAD_UP 0x8
#define CMD_SET_DELAY 0xDC
#define GX_LINK 12		/* (Slippi's in-game HUD's: neither scene's cameras draw it) */
#define TEXT_HIDDEN 0x4D
#define PICKER_OPEN 0x84	/* CharPickerDialog.state.is_open */

#define Text_CreateCanvas ((int (*)(int, void *, int, int, int, int, int, int))0x803A611C)
#define Text_CreateStruct ((void *(*)(int, int))0x803A6754)
#define Text_InitializeSubtext ((int (*)(void *, float, float, const char *, ...))0x803A6B98)
#define Text_UpdateSubtextContents ((int (*)(void *, int, const char *, ...))0x803A70A0)
#define Text_ChangeTextColor ((void (*)(void *, int, u32 *))0x803A74F0)
#define Text_UpdateSubtextSize ((void (*)(void *, int, float, float))0x803A7548)
#define GObj_Create ((void *(*)(int, int, int))0x803901F0)
#define GObj_AddProc ((void *(*)(void *, void *, int))0x8038FD54)
#define FN_EXITransferBuffer ((void (*)(void *, int, int))0x800055F0)
#define SFX_Menu_CommonSound ((void (*)(int))0x80024030)

static u32 rd32(u32 a) { return *(volatile u32 *)a; }
static u8 rd8(u32 a) { return *(volatile u8 *)a; }

static int valid_ptr(u32 p)
{
	return p >= 0x80000000u && p < 0x81800000u && !(p & 3);
}

/* 0xDC [step]: the delay after the step (0: as it is); 0 if unknown */
static int step_delay(int step)
{
	u8 raw[64];
	u8 *buf = (u8 *)(((u32)raw + 31) & ~31u);
	int d;
	buf[0] = CMD_SET_DELAY;
	buf[1] = (u8)step;
	FN_EXITransferBuffer(buf, 2, 1);
	buf[0] = 0;
	FN_EXITransferBuffer(buf, 1, 0);
	d = buf[0];
	return d >= 1 && d <= 9 ? d : 0;
}

/* GameSetup's character picker is open. Its input handler is a GObj of p_link 0
 * whose user data (kind 4) is the CharPickerDialog: its first word is its model's
 * GObj, whose object is its second. */
static int picker_open(void)
{
	u32 heads = rd32(0x804D782C), gobj, cpd, model;
	int n;
	if (!valid_ptr(heads))
		return 0;
	gobj = rd32(heads);
	for (n = 0; n < 64 && valid_ptr(gobj); n++, gobj = rd32(gobj + 0x08)) {
		cpd = rd32(gobj + 0x2C);
		if (rd8(gobj + 0x07) != 4 || !valid_ptr(cpd))
			continue;
		model = rd32(cpd);
		if (valid_ptr(model) && valid_ptr(rd32(cpd + 4)) && rd32(model + 0x28) == rd32(cpd + 4))
			return rd8(cpd + PICKER_OPEN) != 0;
	}
	return 0;
}

static u8 add(Ui *u, float x, float y, float size, u32 *color, const char *what)
{
	int i = Text_InitializeSubtext(u->text, x, y, what, u->delay);
	Text_UpdateSubtextSize(u->text, i, size, size);
	Text_ChangeTextColor(u->text, i, color);
	return (u8)i;
}

void stage_delay_load(Ui *u, void *think)
{
	u32 minor = rd8(0x80479D33);
	void *t, *gobj;
	float y;
	u->text = 0;
	if (rd8(0x80479D30) != SCENE_MAJOR_ONLINE || (minor != SCENE_MINOR_SELECT && minor != SCENE_MINOR_SETUP))
		return;
	u->delay = step_delay(0);
	if (!u->delay)
		return;
	t = Text_CreateStruct(0, Text_CreateCanvas(0, 0, 9, 13, 0, GX_LINK, 80, 8));
	if (!t)
		return;
	*((u8 *)t + 0x49) = 1;	/* close kerning, as Slippi's */
	*((u8 *)t + 0x4A) = 1;	/* centred */
	*(u32 *)((u8 *)t + 0x08) = 0;	/* Z 0.0f */
	*(float *)((u8 *)t + 0x24) = u->one;
	*(float *)((u8 *)t + 0x28) = u->one;
	u->text = t;
	y = minor == SCENE_MINOR_SETUP ? u->y_setup : u->y_select;
	u->sub[0] = add(u, u->x + u->shadow, y + u->shadow, u->size, &u->black, u->fmt);
	u->sub[1] = add(u, u->x, y, u->size, &u->white, u->fmt);
	gobj = GObj_Create(4, 5, 0x80);
	if (gobj)
		GObj_AddProc(gobj, think, 4);
}

void stage_delay_think(void *gobj, Ui *u)
{
	u32 port = rd8(0x804D6598), pressed;
	int d, picking;
	(void)gobj;
	if (!u->text || port > 3)
		return;
	picking = rd8(0x80479D33) == SCENE_MINOR_SETUP && picker_open();
	*((u8 *)u->text + TEXT_HIDDEN) = (u8)picking;
	pressed = rd32(0x804C20BC + port * 0x44 + 0x08) & (DPAD_UP | DPAD_DOWN);
	if (picking || (pressed != DPAD_UP && pressed != DPAD_DOWN))
		return;
	d = step_delay(pressed == DPAD_UP ? 1 : -1);
	if (!d || d == u->delay)
		return;
	u->delay = d;
	Text_UpdateSubtextContents(u->text, u->sub[0], u->fmt, d);
	Text_UpdateSubtextContents(u->text, u->sub[1], u->fmt, d);
	SFX_Menu_CommonSound(2);
}
