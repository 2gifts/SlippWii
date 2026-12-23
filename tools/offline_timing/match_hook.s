# Offline timing tests: a match is about to be set up. With TRAINING=0 at gmVsMelee_EnterVs's entry
# (0x801A583C; r4 = its VsModeData), with 1 at training's (0x801B1F70; its data is 0x780 past VS's).
.macro ARG
.if TRAINING
	lis	r3, 0x804D
	lwz	r3, 0x3EE0(r3)		# gmMainLib_804D3EE0, the save data
	addi	r3, r3, VS_DATA + 0x780
.else
	mr	r3, r4
.endif
.endm
	.include "call_bot.inc"
	CALL_BOT 4
	mflr	r0			# the replaced instruction
