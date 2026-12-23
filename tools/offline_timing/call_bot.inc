# CALL_BOT offset: calls an entry of the bot's code (bot_glue.s) with r3 as it is, through the
# branch the code handler put at 0x8034DD94. Keeps r3-r10 and lr. Does nothing until it is there.
.macro CALL_BOT offset
	stwu	r1, -0x40(r1)
	mflr	r0
	stw	r0, 0x44(r1)
	stmw	r24, 0x20(r1)
	mr	r24, r3
	mr	r25, r4
	mr	r26, r5
	mr	r27, r6
	lis	r12, 0x8034
	ori	r12, r12, 0xDD94
	lwz	r11, 0(r12)
	rlwinm	r0, r11, 6, 26, 31
	cmpwi	r0, 18			# a b?
	bne	9f
	slwi	r11, r11, 6
	srawi	r11, r11, 6
	rlwinm	r11, r11, 0, 0, 29
	add	r12, r12, r11
	addi	r12, r12, \offset
	mtctr	r12
	ARG
	bctrl
9:	mr	r3, r24
	mr	r4, r25
	mr	r5, r26
	mr	r6, r27
	lmw	r24, 0x20(r1)
	lwz	r0, 0x44(r1)
	mtlr	r0
	addi	r1, r1, 0x40
.endm
