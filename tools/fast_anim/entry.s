# HSD_FObjInterpretAnim's entry (0x8036B030): r3 the FObj, r4 and r5 the callback's object and the callback,
# f1 how many frames to go on. The case with no key to read, here with no register saved for it; else on to
# fobj_keys (fobj.c, which says what must stay as the game has it). A Gecko C2 code at the function's first
# instruction, built by tools/pic_code.py: it returns to the caller itself, never past the hook.
	.set FRAME, 168			# (the game's: fobj.c)
	.section .pic_start, "ax"
	.global fobj_interpret
fobj_interpret:
	cmplwi	r3,0
	beqlr
	lbz	r6,0x10(r3)		# flags; the state in the low 4 bits
	andi.	r7,r6,15
	beqlr
	lwz	r8,0(r3)
	cmplwi	r8,0
	beq	1f
	dcbt	0,r8			# the caller's next one: seldom in the cache after a savestate's load
1:	lfs	f0,0x1C(r3)
	lfs	f3,-5392(r2)		# 0.0
	fadds	f1,f1,f0
	stfs	f1,0x1C(r3)
	fcmpo	cr0,f1,f3
	bltlr
	cmplwi	r7,4
	blt	fobj_keys
	cmplwi	r7,6
	psq_l	f2,0x1A(r3),1,3	# fterm, a halfword: the game sets GQR3 for these when it starts
	beq	fobj_keys
	fcmpo	cr0,f2,f1
	cror	eq,lt,eq
	beq	fobj_keys
	mflr	r0
	stw	r0,4(r1)
	stwu	r1,-FRAME(r1)
	rlwinm	r6,r6,0,24,27
	stw	r31,FRAME-4(r1)
	mr	r31,r3
	ori	r6,r6,4
	stb	r6,0x10(r3)
	lis	r12,0x8036
	ori	r12,r12,0xAE70		# FObjUpdateAnim
	mtctr	r12
	bctrl
	lbz	r6,0x10(r31)
	rlwinm	r6,r6,0,24,27
	ori	r6,r6,5
	stb	r6,0x10(r31)
	lwz	r31,FRAME-4(r1)
	lwz	r0,FRAME+4(r1)
	addi	r1,r1,FRAME
	mtlr	r0
	blr

	.global _restfpr_31_x		# what GCC -Os ends fobj_keys with
_restfpr_31_x:
	lwz	r0,4(r11)
	lfd	f31,-8(r11)
	mr	r1,r11
	mtlr	r0
	blr

	.section .pic_tail, "ax"
	.global tail
tail:
	mflr	r0			# the replaced instruction (not reached)
